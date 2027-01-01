"""M9：把内核 ABI 变成主机侧调用桩（与具体 SoC 解耦）。

生成物与源码里内核同名同签名：主程序一行不改。源码有 CGRA_HOST_ONLY 守卫时，
主机编译单元只保留内核声明；没有守卫的既有源码用 `compile-c --auto
--emit-build` 生成的 partition.mk，在目标文件里把原内核降为弱符号，
由本文件提供的同名强符号接管——量化 → HAL 上传 spad → 逐段装 IMEM 并启动
→ HAL 下载 → 反量化。

主机 HAL 只有三个函数，由硬件项目实现（见 runtime_header()）：

    cgracc_target_upload(base, spad_word, src, words)
    cgracc_target_run(base, prog, prog_words, cycles)
    cgracc_target_download(base, spad_word, dst, words)

编译器不包含任何 SoC 的寄存器名、DMA 描述符格式或缓存维护细节。
"""
from __future__ import annotations

import os
import re
import struct

from .frontend.llvm import _params
from . import tiled_big

RUNTIME_HEADER = "cgracc_target.h"
DEFAULT_SPAD_WORDS = 2048
DMA_MAX_WORDS = 1024            # GPCP DMA_LEN 上限；超过会被硬件静默截断
SPAD_PAGE_WORDS = 1024          # spad 页字数：跨页内核的 DMA 按页分块，每块 ≤ 该值

_C_TYPE = {
    "double*": "double *", "float*": "float *", "i32*": "int *",
    "i16*": "short *", "i8*": "unsigned char *",
    "double": "double", "float": "float",
    "i64": "long long", "i32": "int", "i16": "short", "i8": "signed char",
    # i1 是布尔标量（FFT 的 inverse 标志）：主机侧按 int 传，桩里 0/1 量化
    "i1": "int",
}

# 整数指针（i8*/i16*/i32*）：不做 Q 定点编解码，按原始整数逐元素搬运。
_INT_PTR = {"i8*", "i16*", "i32*"}
_INT_CTYPE = {"i8*": "unsigned char", "i16*": "short", "i32*": "int"}


def _sym(name: str) -> str:
    return "".join(c if c.isalnum() else "_" for c in name).lower()


def _ptag(key: str) -> str:
    d = "".join(c for c in key if c.isdigit())
    return "P" + (d or "0")


def _enter_kernel_lines(name: str) -> list[str]:
    """CGRA_KERNEL_PROFILE 下把「当前内核」告诉 VP，供 busy 分解归账；
    未定义宏时生成物与旧版逐字相同。"""
    return [
        "#ifdef CGRA_KERNEL_PROFILE",
        '    { extern void gpcp_vp_enter_kernel(const char *); '
        'gpcp_vp_enter_kernel("%s"); }' % name,
        "#endif",
    ]


def _ret_type(sig: str) -> str:
    m = re.match(r"define\s+(?:[\w-]+\s+)*?([\w]+\*?)\s+@", sig)
    return m.group(1) if m else "void"


def _c_param(ptype: str, idx: int) -> tuple[str, str]:
    if ptype == "ptr":
        raise RuntimeError("主机桩暂不支持 opaque ptr 参数（%d）" % idx)
    ty = _C_TYPE.get(ptype)
    if ty is None:
        raise RuntimeError("主机桩不认识的参数类型 %s（%%%d）" % (ptype, idx))
    return ty, "p%d" % idx


def _even(n: int) -> int:
    """DMA 按 8B 拍搬运：跨度取偶。"""
    return max(0, (n + 1) // 2 * 2)


def _even_down(n: int) -> int:
    """向下取偶：GPCP 的 AXI 复制引擎要求 RAM 地址 8 字节对齐。

    下载区间的起点可能是奇数（例如返回字在 spad[135]），必须从 134 开始搬，
    多读一个字，再按原地址取数——否则 m_axi_awaddr[2:0] != 0，RTL 直接报错。
    """
    return n - (n & 1)


def _layout(lang) -> dict:
    """内核的 spad 布局：动态前缀 + 常驻区 + 输出区间。

    [in_base, dyn_end)   输入数组 / 标量：每次调用都要重新上传（值会变）。
    [split, in_end)      全局常量表 / 常量 / 返回字：内核只读，spad 常驻，
                          每个内核只在第一次调用（或换内核后）上传一次。
    `split` 是 `dyn_end` 向偶对齐的结果（DMA 8B 拍）；多出来的那一字
    属于常量区，动态缓冲要带上它的原值，避免每次调用把它清零。

    输出按真实区间下载：数组输出一段、返回值单独一段（不把中间的常量区
    一起读回来）。`buf_base` 是输出缓冲的相对零点。
    """
    in_base = min(lang.inputs.values()) if lang.inputs else 0
    dyn_end = in_base
    for k, b in lang.inputs.items():
        dyn_end = max(dyn_end, b + lang.input_words.get(k, 0))
    # 输出区也在动态前缀里：in/out 分离的内核若只算 inputs，常量区会从 in_end
    # 开始，正好压在输出区上（out 与 const 同址 → 输出逐字覆盖常量）。
    for k, b in lang.outputs.items():
        dyn_end = max(dyn_end, b + lang.output_words.get(k, 0))
    if lang.scalars:
        dyn_end = max(dyn_end, max(lang.scalars.values()) + 1)
    # 局部数组每次调用前清零（旧行为是整块缓冲清零）；把它并入动态前缀。
    scratch = getattr(lang, "scratch", None)
    if scratch:
        dyn_end = max(dyn_end, scratch[1])
    # 常量区紧跟动态区（不向上取偶）。原实现 split=_even(dyn_end) 会跳过
    # 一个"补齐字"，而那个字如果恰好是全局表首项（如 s_tw[0]=1.0），
    # 常量上传从 split 开始就永远漏掉它 → 内核读到 0，蝶形退化成加法。
    split = dyn_end
    in_end = split
    if lang.consts:
        in_end = max(in_end, max(lang.consts) + 1)
    ret = getattr(lang, "ret_addr", None)
    if ret is not None:
        in_end = max(in_end, ret + 1)

    ranges: list[tuple[int, int]] = []
    # 硬件循环（hw-loop）的写地址是 imm + loop_idx（0..trip-1），静态分析
    # 只看到 imm 基址；输出/回写跨度必须补上循环平移，否则最后几轮结果
    # 留在 spad 里（LDPC compact 实测少回写 78 字，码字错）。
    trip_extra = max(int(getattr(lang, "trip_count", 1) or 1) - 1, 0)
    if lang.outputs:
        lo = min(lang.outputs.values())
        hi = max(b + lang.output_words.get(k, 0) + trip_extra
                 for k, b in lang.outputs.items())
        if hi > lo:
            ranges.append((lo, hi))
    # in-place 内核（输出写回输入数组，如 h[i] *= w）：写过的输入地址也要下载，
    # 否则结果留在 spad 里，主机调用者拿不到。
    ip = sorted(getattr(lang, "inplace_writes", ()) or ())
    if ip:
        ranges.append((min(ip), max(ip) + 1 + trip_extra))
    if ret is not None and not any(lo <= ret < hi for lo, hi in ranges):
        ranges.append((ret, ret + 1))
    # 每段下载都从偶地址开始（RAM 缓冲 8B 对齐），跨度取偶；
    # 多读进来的那一个字落在缓冲里，不影响按原地址取值。
    downloads: list[tuple[int, int]] = []
    if ranges:
        buf_base = _even_down(min(lo for lo, _ in ranges))
        for lo, hi in ranges:
            dlo = _even_down(lo)
            downloads.append((dlo, _even(hi - dlo)))
        buf_end = max(dlo + span for dlo, span in downloads)
    else:
        buf_base = buf_end = 0

    return {
        "in_base": in_base,
        "dyn_end": dyn_end,
        "split": split,
        "in_end": max(in_end, split),
        "dyn_span": split - in_base,
        "const_span": _even(max(in_end, split) - split),
        "downloads": downloads,
        "buf_base": buf_base,
        "buf_words": _even(buf_end - buf_base),
    }



def runtime_header() -> str:
    """编译器拥有的主机 HAL 头文件；硬件项目提供这三个函数的实现。"""
    return """/* 由 cgracc 生成，勿手改：目标运行时 HAL。
 *
 * 硬件项目在自己的 BSP/驱动里实现下面三个函数（建议放在 target 目录的
 * runtime/ 下），即可让编译器生成的主机桩跑在该硬件上。
 *
 * 约定：
 *   - spad_word 是 spad 的**字索引**（与微码 ld/st 的 imm 一致）；
 *   - upload/download 必须保证数据对阵列可见（缓存维护、写缓冲排空由实现负责）；
 *   - run 负责装载 prog 并启动阵列，等待 cycles 拍执行结束；
 *   - 返回值 0 = 成功，非 0 = 失败（生成的桩会累加 cgracc_stub_err）。
 */
#ifndef CGRACC_TARGET_H
#define CGRACC_TARGET_H

#include <stdint.h>

#ifndef CGRA_TARGET_BASE
#define CGRA_TARGET_BASE 0x50000000u
#endif

#ifdef __cplusplus
extern "C" {
#endif

int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words);
/* 私有 SPAD 常量广播：同一 (bank,word) 一次写进全部 tile（tiled 切片核的
 * 常量区 16 个 tile 内容相同，避免 16 倍重复 MMIO）。 */
int cgracc_target_upload_bcast(uintptr_t base, uint32_t local_word,
                               const uint32_t *src, uint32_t words);
int cgracc_target_run(uintptr_t base, const uint64_t *prog,
                      uint32_t prog_words, uint32_t cycles);
int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words);
/* 地址生成拷贝引擎（C-AGU@1，tiled 私有 SPAD）：主机给 lane 表 + 步进，
 * 硬件自己算源地址并直接读写各 tile 的 SPAD（gather/scatter）。 */
void cgracc_target_gather_cfg(uintptr_t base, uint32_t src_byte,
                              uint32_t tiles, uint32_t lanes,
                              uint32_t tstep, uint32_t mod,
                              uint32_t tdst, uint32_t dstbase);
void cgracc_target_gather_lane(uintptr_t base, uint32_t lane,
                               uint32_t src_off, uint32_t shift,
                               uint32_t dst_off, int is_const, uint32_t cval);
void cgracc_target_gather_setup(uintptr_t base, uint32_t src_byte,
                                uint32_t tiles, uint32_t lanes,
                                uint32_t tstep, uint32_t mod,
                                uint32_t tdst, uint32_t dstbase,
                                const uint64_t *lane_e01);
/* lane 基址版：写 tab_entries 条表项（可多于 lanes=每 run 条数），cfg 同上。 */
void cgracc_target_gather_setup_tab(uintptr_t base, uint32_t src_byte,
                                    uint32_t tiles, uint32_t lanes,
                                    uint32_t tstep, uint32_t mod,
                                    uint32_t tdst, uint32_t dstbase,
                                    const uint64_t *lane_e01,
                                    uint32_t tab_entries);
/* 轻量寄存器写：形状/TSTEP 分块改，lane 表按基址批量装。 */
void cgracc_target_gather_tiles(uintptr_t base, uint32_t tiles, uint32_t lanes);
void cgracc_target_gather_tstep(uintptr_t base, uint32_t tstep, uint32_t mod);
void cgracc_target_gather_dst(uintptr_t base, uint32_t tdst, uint32_t dstbase);
void cgracc_target_gather_load(uintptr_t base, uint32_t lane_base,
                               const uint64_t *lane_e01, uint32_t n);
int  cgracc_target_gather_run(uintptr_t base, int dir);
/* lane 基址版：一次 64 位写启动（高 32 位=SRC，低 32 位=CTRL{dir,[11:6]基址}）；
 * lane 表已常驻时整层只需装一次表、每次搬运一笔 MMIO。 */
int  cgracc_target_gather_run_lb(uintptr_t base, int dir,
                                 uint32_t lane_base, uint32_t src_byte);

/* 2D 搬运（LDPC stride=96 视图）：每行 row_words 有效字、行间隔 stride，
 * 只搬有效字、跳过 interior padding。 */
int cgracc_target_upload_2d(uintptr_t base, uint32_t spad_word,
                            const uint32_t *src, uint32_t row_words,
                            uint32_t n_rows, uint32_t stride);
int cgracc_target_download_2d(uintptr_t base, uint32_t spad_word,
                              uint32_t *dst, uint32_t row_words,
                              uint32_t n_rows, uint32_t stride);

/* 多段内核常驻 IMEM（2026-11-23 新增，需 RTL 支持 NUM_CYCLES[30:17] 起始行）：
 *   load_segment  把一段微码装到 IMEM 的指定 word 偏移
 *   run_row       从 IMEM 的第 row 行开始跑一段
 * 逐段装 + 按行跑，避免每切一段就重装整个镜像。必须逐段装：整镜像
 * 一次装（多块 DMA）实测会内容错位。 */
int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset);
/* 16 tile 微码完全相同时的广播装载：rows = 总槽数/16。 */
int cgracc_target_load_segment_bcast(uintptr_t base, const uint64_t *seg,
                                     uint32_t rows, uint32_t word_offset);
/* 非阻塞版：只发起广播装载、不等待；由 cgracc_target_dma_wait 收敛。
 * 仅支持 rows>=32 的 DMA 范围（小段同步 MMIO 完成）。 */
int cgracc_target_load_segment_bcast_async(uintptr_t base,
                                           const uint64_t *seg,
                                           uint32_t rows, uint32_t word_offset);
/* 改写 IMEM 指定行（广播 16 tile；大层链 DEG8/DEG10 jmp 目标切换用）。 */
int cgracc_target_patch_imem_row_bcast(uintptr_t base, uint32_t row,
                                       uint64_t word);
int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles);
/* 双 bank 常驻：微码装到指定 IMEM bank，并从这个 bank 取指运行。 */
int cgracc_target_load_segment_bank(uintptr_t base, const uint64_t *seg,
                                    uint32_t words, uint32_t word_offset,
                                    uint32_t bank);
int cgracc_target_run_row_bank(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t bank);


/* ---- 流式批处理（双页 ping-pong，DMA 与阵列重叠） ----
 * 页由 spad 逻辑地址的 bit10 选择：page k 的数据放在 k*1024 起。
 * run_row_page 同步跑完；upload/download_async 发起后立即返回，
 * 由 dma_wait 收敛——这样"预取下一批"可以与"当前批计算"重叠。 */
int cgracc_target_run_row_page(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t page);
/* 非阻塞版：发起阵列后立即返回（不 array_wait），由 cgracc_target_wait 收敛。
 * 仅能取指 bank0（无 bank 参）——用于 IMEM 位于 bank0 的层。 */
int cgracc_target_run_row_page_async(uintptr_t base, uint32_t row,
                                     uint32_t cycles, uint32_t page);
/* 非阻塞 + bank 感知：可指定取指 bank(0/1)，仍由 cgracc_target_wait 收敛。 */
int cgracc_target_run_row_page_bank_async(uintptr_t base, uint32_t row,
                                          uint32_t cycles, uint32_t bank,
                                          uint32_t page);
/* 阵列等待（array_wait）：收敛 run_row_page(_bank)_async 发起的阵列计算。 */
int cgracc_target_wait(uintptr_t base);
/* 视图组选择：view 0 -> spad 基址 +0（页组 0/1）；view 1 -> +2048（页组 2/3）。 */
int cgracc_target_set_view(uintptr_t base, unsigned int view);
int cgracc_target_upload_async(uintptr_t base, uint32_t spad_word,
                               const uint32_t *src, uint32_t words);
int cgracc_target_download_async(uintptr_t base, uint32_t spad_word,
                                 uint32_t *dst, uint32_t words);
/* C13b：发射-only 下行（不读 STAT；收敛用 dma_wait2，见 runtime 实现）。 */
int cgracc_target_download_launch(uintptr_t base, uint32_t spad_word,
                                  uint32_t *dst, uint32_t words);
int cgracc_target_dma_wait2(uintptr_t base);
int cgracc_target_upload_2d_async(uintptr_t base, uint32_t spad_word,
                                  const uint32_t *src, uint32_t row_words,
                                  uint32_t n_rows, uint32_t stride);
int cgracc_target_download_2d_async(uintptr_t base, uint32_t spad_word,
                                    uint32_t *dst, uint32_t row_words,
                                    uint32_t n_rows, uint32_t stride);
int cgracc_target_dma_wait(uintptr_t base);
/* C10：CPU 快速写 scratch（base + 0x0100_0000，4 KiB）-> RAM 内部突发 DMA。
 * scr_word 为 64-bit 字索引（0..511），ram_bytes 须 8B 对齐，words <= 512。 */
int cgracc_target_scr_dma_write(uintptr_t base, uint32_t scr_word,
                                uint32_t ram_bytes, uint32_t words);

#ifdef __cplusplus
}
#endif

#endif /* CGRACC_TARGET_H */
"""


def _kernel_segments(k: dict) -> list:
    """内核各段的行数（每段对应一次 run）。"""
    if k.get("segments"):
        return [int(x) for x in k["segments"]]
    return [int(p.cycles) for p in (k.get("parts") or [])]


def _kernel_rows(k: dict) -> int:
    """内核在 IMEM 里占的行数（= 各段周期数之和）。"""
    return sum(_kernel_segments(k))


def _imem_placement(kernels: list, banks: int = 2,
                    rows_per_bank: int = 512):
    """把内核微码静态分配到 (bank, 起始行)。返回 (place, dyn)。

    - 全部装得下：每内核独占区间，dyn 为空（全常驻）。
    - 装不下：按行数贪心常驻尽可能多的内核；剩余内核共享最后 bank 末尾的
      staging 区（最大内核的全部段），换内核时重装（owner 机制），但不会覆盖
      常驻区。42 层 LDPC（Σcycles=3591 > 1024 行）可常驻约 13 层，
      load_segment 从 42 次/迭代降到约 29 次/迭代。
    放不下（单段超 bank、或常驻+staging 超容量）时返回 (None, set())，
    调用方退回「换内核重装」的老路径。
    """
    segs_all = [_kernel_segments(k) for k in kernels]
    for segs in segs_all:
        for cycles in segs:
            if cycles > rows_per_bank:
                return None, set()
    total = banks * rows_per_bank
    if sum(sum(s) for s in segs_all) <= total:
        place = []
        bank, row = 0, 0
        for segs in segs_all:
            p = []
            for cycles in segs:
                if row + cycles > rows_per_bank:
                    bank, row = bank + 1, 0
                if bank >= banks:
                    return None, set()
                p.append((bank, row))
                row += cycles
            place.append(p)
        return place, set()

    # 部分常驻：staging（最大内核的全部段）固定在最后 bank 末尾。
    max_seg = max(sum(s) for s in segs_all)
    if max_seg > rows_per_bank:
        return None, set()
    staging_bank = banks - 1
    staging_row = rows_per_bank - max_seg
    budget = staging_bank * rows_per_bank + staging_row
    order = sorted(range(len(kernels)), key=lambda i: (sum(segs_all[i]), i))
    resident, used = set(), 0
    for i in order:
        r = sum(segs_all[i])
        if used + r <= budget:
            resident.add(i)
            used += r

    place = [None] * len(kernels)
    bank, row = 0, 0
    for i in order:
        if i not in resident:
            continue
        p = []
        for cycles in segs_all[i]:
            if row + cycles > rows_per_bank:
                bank, row = bank + 1, 0
            if bank > staging_bank or (bank == staging_bank
                                       and row + cycles > staging_row):
                return None, set()
            p.append((bank, row))
            row += cycles
        place[i] = p

    dyn = set(range(len(kernels))) - resident
    for i in dyn:
        p, off = [], 0
        for cycles in segs_all[i]:
            p.append((staging_bank, staging_row + off))
            off += cycles
        place[i] = p
    return place, dyn


# 字段类型的 C 字节宽度（'i32' 在 struct_fields 里也代表 i16/i8 字段，
# 按相邻字段偏移再截断；最后一个字段用它自己的类型宽度）
_RT_KIND_BYTES = {"f64": 8, "f32": 4, "i64": 8, "i32": 4, "i16": 2, "i8": 1}


def _rt_field_widths(fields) -> dict:
    """元素内每个字段的 C 字节宽度（按相邻字段字节偏移与类型宽度推）。"""
    offs = sorted({bo for _wo, bo, _k in fields})
    kind_at = {bo: k for _wo, bo, k in fields}
    widths = {}
    for i, bo in enumerate(offs):
        kb = _RT_KIND_BYTES.get(kind_at.get(bo), 4)
        if i + 1 < len(offs):
            widths[bo] = max(1, min(kb, offs[i + 1] - bo))
        else:
            widths[bo] = kb
    return widths


def _rt_upload_code(name: str, sym: str, lang, rts: dict) -> list[str]:
    """一个内核的运行期全局表上传代码（C-RTGLOB@1 的 hostgen 侧）。

    spad 里表的窗口是 [base, base+words)（窗口从元素 0 起，见 llvm.py 的
    RT_WINDOW_WORDS）；每个元素按字段逐字写入：浮点字段用内核读该字时的 Q
    重新编码，整数字段按原始字。值来源是主机侧同名全局（source 函数已在
    调用前算好），所以每次调用都重传——既保证数值正确，也扛住表被重算。
    """
    out = ["/* ---- %s：运行期全局表上传（值来自主机侧同名全局） ---- */" % name]
    bufs = []
    for gi, (gn, d) in enumerate(sorted(rts.items(), key=lambda kv: kv[1]["base"])):
        b = "cgracc_rt_%s_%d" % (sym, gi)
        bufs.append((gn, d, b))
        out.append("extern const char %s[] __attribute__((aligned(8)));" % gn)
        out.append("static uint32_t %s[%d] __attribute__((aligned(8)));"
                   % (b, max(1, d["words"])))
    out.append("")
    out.append("static int cgracc_rt_prime_%s(void)" % sym)
    out.append("{")
    out.append("    unsigned i;")
    for gn, d, b in bufs:
        fields = d["fields"]
        ew = max(1, d["elem_words"])
        lo, hi = d["lo"], d["hi"]
        widths = _rt_field_widths(fields)
        elem_bytes = max(bo + widths[bo] for _wo, bo, _k in fields)
        out.append("    /* @%s: %d 元素 × %d 字，spad[%d..%d)，来源 %s */"
                   % (gn, hi - lo + 1, ew, d["base"], d["base"] + d["words"],
                      d["source"] or "主机"))
        out.append("    for (i = 0; i < %du; i++) {" % (hi - lo + 1))
        for wo, bo, kind in sorted(fields):
            slot = "i * %d + %d" % (ew, wo) if ew > 1 else (
                "i + %d" % wo if wo else "i")
            ptr = ("(const char *)%s + (i + %du) * %du + %du"
                   % (gn, lo, elem_bytes, bo))
            if kind == "f64":
                q = lang.scales.get(d["base"] + wo, d["q"])
                out.append("        %s[%s] = q_enc(q_rd_f64(%s), %d);"
                           % (b, slot, ptr, q))
                continue
            w = widths.get(bo, 4)
            if kind == "i64" and w >= 8:
                out.append("        { uint64_t v_ = q_rd_u64(%s);" % ptr)
                out.append("          %s[%s] = (uint32_t)v_;" % (b, slot))
                out.append("          %s[i * %d + %d] = (uint32_t)(v_ >> 32); }"
                           % (b, ew, wo + 1))
            elif w >= 4:
                out.append("        %s[%s] = (uint32_t)q_rd_u64(%s) & 0xFFFFFFFFu;"
                           % (b, slot, ptr))
            elif w == 2:
                out.append("        { uint64_t v_ = q_rd_u64(%s) & 0xFFFFu;"
                           % ptr)
                out.append("          %s[%s] = (uint32_t)v_; }" % (b, slot))
            else:
                out.append("        { uint64_t v_ = q_rd_u64(%s) & 0xFFu;" % ptr)
                out.append("          %s[%s] = (uint32_t)v_; }" % (b, slot))
        out.append("    }")
        out.append("    if (cgracc_target_upload(CGRA_TARGET_BASE, %du, %s, %du))"
                   % (d["base"], b, max(1, d["words"])))
        out.append("        { cgracc_stub_err++; return -1; }")
    out.append("    return 0;")
    out.append("}")
    out.append("")
    return out


def _dma_chunks(base: int, span: int) -> list[tuple[int, int]]:
    """把 [base, base+span) 按 spad 页（SPAD_PAGE_WORDS 字）边界切块。

    硬件单次 DMA_LEN ≤ 1024，跨页内核（如 DEG8/10 的 1280/1600 字输入）必须
    逐页搬。不跨页时只返回一个块，调用方据此生成与原来逐字相同的单次调用。
    """
    chunks: list[tuple[int, int]] = []
    start, end = base, base + span
    while start < end:
        stop = min(end, (start // SPAD_PAGE_WORDS + 1) * SPAD_PAGE_WORDS)
        chunks.append((start, stop - start))
        start = stop
    return chunks


def _tile_dsts(base: int, tiles: int, wpt: int) -> list[int]:
    """私有 spad 下同一段数据要落到每个 tile 的同一偏移；非私有只返回原地址。"""
    if tiles <= 1 or wpt <= 0:
        return [base]
    return [t * wpt + base for t in range(tiles)]


def _is_tslice(name: str) -> bool:
    """tiled 切片核（`wl_tslice_*`）。

    这类核的微码只写 PE0 一列，tiled 发射器把它原样广播到 16 个 tile；每个
    tile 跑同一份程序、处理自己那 128 字 SPAD 里的一份数据切片。主机侧因此
    不做"同一份数据复制 16 份"，而是把调用者传进来的 16*span 字数组按
    `src + t*span` 切成 16 份，分别 upload 到 tile t 的 base 偏移（下载同理）。
    """
    return name.startswith("wl_tslice_")


def _producer_map(parts, tiles: int, wpt: int, lo: int, span: int) -> list[int] | None:
    """每个输出字由哪个 tile 产出（-1 = 本轮没人写）。

    私有 spad 里 PE u 的写落在 tile u，所以主机必须知道每个字是谁算的才能
    把它从对应 tile 读回来。信息来自调度：Slot(space='spad', addr=k) 的
    unit 就是产出者；addr 的低位（addr % words_per_tile）是 tile 内偏移。
    注意不能用 `addr // words_per_tile` 当 tile 号：`--spad-addressing
    replicate` 的地址是每 tile 本地偏移（0..wpt-1），否则所有输出都会
    被归到 tile 0（CRC/标量输出全读 0）。
    """
    if tiles <= 1 or wpt <= 0:
        return None
    tbl = [-1] * span
    for p in parts:
        sched = getattr(p, "sched", None)
        if sched is None:
            continue
        for slot in sched.slots:
            if slot.op != "st" or slot.addr is None or slot.space != "spad":
                continue
            local = slot.addr % wpt
            if lo <= local < lo + span:
                tbl[local - lo] = slot.unit
    return tbl


def _chunked_dma(api: str, base: int, span: int, src: str, ret_expr: str,
                 src_multi: str | None = None) -> list[str]:
    """生成按页分块的 upload/download 调用；单块时与原单次调用逐字一致。

    `src` 是单块（不跨页）时的源/目标表达式；`src_multi`（含 {off}）用于
    多块时按相对 base 的字偏移展开。"""
    chunks = _dma_chunks(base, span)
    if len(chunks) == 1:
        return ["    if (%s(CGRA_TARGET_BASE, %d, %s, %d))" % (api, base, src, span),
                "        { cgracc_stub_err++; return %s; }" % ret_expr]
    tmpl = src_multi if src_multi is not None else src
    lines: list[str] = []
    for cb, clen in chunks:
        sub = tmpl.format(off=cb - base) if "{off}" in tmpl else tmpl
        lines.append("    if (%s(CGRA_TARGET_BASE, %d, %s, %d))"
                     % (api, cb, sub, clen))
        lines.append("        { cgracc_stub_err++; return %s; }" % ret_expr)
    return lines


def _emit_input_fill(out: list[str], lang, sym: str, in_base: int, dyn_end: int,
                     split: int, dyn_span: int, param_types: dict,
                     pname: dict, buf: str) -> None:
    """把内核动态输入前缀编码进 `buf`（异步叶核的分页输入缓冲）。

    布局与同步桩的 `cgracc_in_buf` 逐字一致（索引 = 地址 - in_base），
    只是写到按页分开的缓冲上，使相邻两组可在不同页上重叠。仅支持非结构体
    参数（调用方已用 async_ok 过滤）。"""
    if dyn_span:
        out.append("    for (i = 0; i < %d; i++) %s[i] = 0;" % (dyn_span, buf))
    for key, base in sorted(lang.inputs.items(), key=lambda kv: kv[1]):
        cnt = lang.input_words.get(key, 0)
        q = "%s_in_%s_q" % (sym, _ptag(key).lower())
        off = base - in_base
        out.append("    for (i = 0; i < %d; i++)" % cnt)
        if param_types.get(key) in _INT_PTR:
            out.append("        %s[%d + i] = (uint32_t)%s[i];"
                       % (buf, off, pname[key]))
        else:
            out.append("        %s[%d + i] = q_enc(%s[i], %s[i]);"
                       % (buf, off, pname[key], q))
    for si, (key, addr) in enumerate(
            sorted(lang.scalars.items(), key=lambda kv: kv[1])):
        out.append("    %s[%d] = q_enc(%s, %s_scalar_q[%d]);"
                   % (buf, addr - in_base, pname[key], sym, si))
    # 偶对齐补齐字属于常量区，动态缓冲要带上原值，否则会把常驻常量清零。
    for a in range(dyn_end, split):
        if a in lang.consts:
            qq = lang.scales.get(a, 0)
            raw = int(round(lang.consts[a] * (1 << qq))) & 0xFFFFFFFF
        else:
            raw = 0
        out.append("    %s[%d] = 0x%08xu;" % (buf, a - in_base, raw))


def _emit_output_writeback(out: list[str], lang, sym: str, param_types: dict,
                           pname: dict, buf_base: int, buf: str) -> None:
    """把分页输出缓冲 `buf` 解码回调用者参数（void 内核，索引 = 地址 - buf_base）。

    与同步桩的回写逻辑一致（整数指针原样、浮点指针 q_dec），只是源缓冲按页分开。"""
    writeback = dict(lang.outputs)
    ip_writes = getattr(lang, "inplace_writes", ()) or ()
    if ip_writes:
        for key, base in lang.inputs.items():
            cnt = lang.input_words.get(key, 0)
            if any(base <= a < base + max(cnt, 1) for a in ip_writes):
                writeback[key] = base
    for key, base in sorted(writeback.items(), key=lambda kv: kv[1]):
        cnt = (lang.output_words.get(key, 0) if key in lang.outputs
               else lang.input_words.get(key, 0))
        sfx = "out" if key in lang.outputs else "in"
        q = "%s_%s_%s_q" % (sym, sfx, _ptag(key).lower())
        off = base - buf_base
        out.append("    for (i = 0; i < %d; i++)" % cnt)
        if param_types.get(key) in _INT_PTR:
            out.append("        %s[i] = (%s)%s[%d + i];"
                       % (pname[key],
                          _INT_CTYPE.get(param_types.get(key), "int"),
                          buf, off))
        else:
            out.append("        %s[i] = q_dec(%s[%d + i], %s[i]);"
                       % (pname[key], buf, off, q))


def render(kernels: list[dict], header: str = "kernels.h",
           spad_words: int = DEFAULT_SPAD_WORDS, float32: bool = False,
           spad_tiles: int = 1, spad_words_per_tile: int = 0) -> str:
    """生成主机桩。

    `spad_words` 来自目标模型（spad 总字数），只用于校验内核 ABI 是否越界。

    每次调用只搬动态前缀（输入/标量）；全局常量表、常量与返回字占用的
    spad 区域由第一个调用它的内核上传一次后常驻。不同内核的常驻区互相
    覆盖，所以用一个 owner 标记在换内核时重传——主机如果绕过桩直接写
    spad，必须调用 `cgracc_spad_invalidate()` 让缓存失效。
    """
    layouts = []
    big_on = tiled_big.enabled()
    for idx_k, k in enumerate(kernels):
        lay = _layout(k["lang"])
        if _is_tslice(k["name"]) and lay["dyn_span"] > 0:
            # 切片核是整块 in-place：所有写（含只写不读的 stats 输出槽）都要
            # 下载回来。inplace_writes 只记“先读后写”的地址，会漏掉纯输出
            # 槽（如 stats4 的 min1/min2/sign、merge 的结果），实测会导致
            # 分块 LDPC 层在 RTL 上少回写、结果错。
            lay["downloads"] = [(0, _even(lay["dyn_span"]))]
            lay["buf_base"] = 0
            lay["buf_words"] = _even(lay["dyn_span"])
        # 常量池基址：默认紧跟动态区；tiled 大层链重定位到 bank1 空闲区
        # （见 tiled_big.py），8 个核的常量区互不重叠、可同时常驻。
        lay["const_base"] = lay["split"]
        if big_on and k["name"] in tiled_big.CONST_RELOC:
            cb = tiled_big.CONST_RELOC[k["name"]]
            old_split, old_span = tiled_big.const_region(k["lang"])
            if (lay["split"] != old_split
                    or lay["const_span"] != old_span):
                raise RuntimeError(
                    "tiled_big: %s 常量区 %s 与重定位规划 (%d,%d) 不一致"
                    % (k["name"], (lay["split"], lay["const_span"]),
                       old_split, old_span))
            lim = spad_words_per_tile if (_is_tslice(k["name"])
                                          and spad_words_per_tile > 0) \
                else spad_words
            if lay["const_span"] and cb + lay["const_span"] > lim:
                raise RuntimeError(
                    "tiled_big: %s 重定位常量区 [%d,%d) 超出 %d"
                    % (k["name"], cb, cb + lay["const_span"], lim))
            lay["const_base"] = cb
        if big_on and k["name"] == "wl_tslice_signpack":
            # signpack 输入已重排到双 bank 0..47/64..111，常量池从 96 迁到 112。
            if lay["split"] != 96 or lay["const_span"] != 14:
                raise RuntimeError(
                    "tiled_big: signpack 常量区 (%d,%d) 与规划 (96,14) 不一致"
                    % (lay["split"], lay["const_span"]))
            lay["const_base"] = tiled_big.SIGNPACK_CONST_BASE
        if lay["const_base"] + lay["const_span"] > spad_words:
            raise RuntimeError(
                "内核 %s 的常量区 [%d, %d) 超出 spad 的 %d 字"
                % (k["name"], lay["const_base"],
                   lay["const_base"] + lay["const_span"], spad_words))
        if lay["dyn_span"] and lay["in_base"] + lay["dyn_span"] > spad_words:
            raise RuntimeError(
                "内核 %s 的输入区 [%d, %d) 超出 spad 的 %d 字"
                % (k["name"], lay["in_base"], lay["in_base"] + lay["dyn_span"],
                   spad_words))
        # 跨页内核（输入/输出/常量区 >1024 字）的 DMA 由生成代码按 spad 页
        # 分块（每块 ≤DMA_MAX_WORDS），此处不再拒绝；单页内核路径不受影响。
        layouts.append(lay)

    in_buf = max([((lay["dyn_span"] + 1) & ~1) * spad_tiles
                  if _is_tslice(k["name"]) else lay["dyn_span"]
                  for k, lay in zip(kernels, layouts)] + [2])
    out_buf = max([max((max(lay["buf_words"], lay["dyn_span"]) + 1) & ~1, 1)
                   * spad_tiles if _is_tslice(k["name"])
                   else max(lay["buf_words"], lay["dyn_span"])
                   for k, lay in zip(kernels, layouts)] + [2])

    # 静态 IMEM 分区 + 整内核单次 run。
    # 2026-11-26：在真实 SoC（Verilator + CVA6）上实测异常——加上这套改动后
    # wlbench 1 slot 跑到 90M 周期仍未结束（原基线 51.5M），说明真机语义与
    # 虚拟原型不一致，尚在定位。因此改为显式开关，默认关闭，产物保持原有
    # 「换内核重装、逐段 run」的行为，保证固件可直接链接运行。
    optimize_imem = os.environ.get("CGRACC_IMEM_PARTITION") == "1"
    # 每 bank 行数（默认 512 = 8192 字 / 16 PE）；不同目标可用环境变量覆盖。
    rows_per_bank = int(os.environ.get("CGRACC_IMEM_ROWS_PER_BANK", "512"))
    if optimize_imem:
        place, dyn = _imem_placement(kernels, rows_per_bank=rows_per_bank)
    else:
        place, dyn = None, set()

    # 流式批处理桩依赖 HAL 的异步原语（upload_async / run_row_page / dma_wait）。
    # 真实 SoC 运行时（GPCP_RTL/.../cgracc_target.c）目前没有这几个函数，默认不生成，
    # 否则固件链接失败。需要时显式打开：CGRACC_EMIT_STREAM=1。
    emit_stream = os.environ.get("CGRACC_EMIT_STREAM") == "1"

    # 固定基址 IMEM 分区（默认路径）：所有内核按 manifest 顺序顺序排布、
    # 放不下就从第 0 行回绕（允许区间重叠）；运行时用「常驻位图 + 冲突掩码」
    # 判断命中/驱逐。不重叠的内核可同时常驻（LDPC 大层 5 个核共 261 行一次
    # 装齐，4 个大层不再反复换核重装），重叠的内核装载时互相驱逐。
    # 单内核超过单 bank 行数、或开启实验性流式批处理时不启用。
    imem_bases = None
    imem_conflicts = None
    if place is None and not emit_stream and all(
            _kernel_rows(k) <= rows_per_bank for k in kernels):
        _bases, _cur = [], 0
        for _k in kernels:
            _r = _kernel_rows(_k)
            if _cur + _r > rows_per_bank:
                _cur = 0
            _bases.append(_cur)
            _cur += _r
        imem_bases = _bases
        _rows_all = [_kernel_rows(k) for k in kernels]
        imem_conflicts = []
        for _i in range(len(kernels)):
            _m = 0
            for _j in range(len(kernels)):
                if (_i != _j
                        and imem_bases[_i] < imem_bases[_j] + _rows_all[_j]
                        and imem_bases[_j] < imem_bases[_i] + _rows_all[_i]):
                    _m |= 1 << _j
            imem_conflicts.append(_m)

    # 运行时全局表清单（C-RTGLOB@1）：这些表的内容由主机在运行期填充
    # （zeroinitializer + internal），编译器生成不了。桩必须把它们列出来并
    # 在每次调用前上传 —— 否则内核静默读到 0（FFT 的 s_tw 就这么退化成 u±0）。
    _rt_lines: list[str] = []
    for _k in kernels:
        _rt = getattr(_k["lang"], "runtime_globals", None)
        if not _rt:
            continue
        _rt_lines.append("/*")
        _rt_lines.append(" * [%s] 依赖运行时全局表，桩在每次调用前按下面地址上传：" % _k["name"])
        for _gn, _d in sorted(_rt.items(), key=lambda kv: kv[1]["base"]):
            _rt_lines.append(
                " *   @%-10s spad[%d..%d)  %d 字（来源：%s）"
                % (_gn, _d["base"], _d["base"] + _d["words"], _d["words"],
                   _d["source"] or "主机"))
        _rt_lines.append(" * 未填则内核读到 0，结果会静默出错。")
        _rt_lines.append(" */")
        _rt_lines.append("")

    if float32:
        # fp32 数据通路：host ABI 位型直传（double↔float32），忽略 Q。
        _qenc_lines = [
            "static uint32_t q_enc(double x, int q)",
            "{",
            "    float f = (float)x;",
            "    uint32_t u;",
            "    (void)q;",
            "    memcpy(&u, &f, sizeof f);",
            "    return u;",
            "}",
            "static double q_dec(uint32_t u, int q)",
            "{",
            "    float f;",
            "    (void)q;",
            "    memcpy(&f, &u, sizeof f);",
            "    return (double)f;",
            "}",
            "",
        ]
    else:
        _qenc_lines = [
            "static uint32_t q_enc(double x, int q)",
            "{",
            "    double v = x * q_pow2(q), r;",
            "    r = (v >= 0.0) ? (v + 0.5) : (v - 0.5);",
            "    if (r > 2147483647.0) { cgracc_stub_sat++; return 0x7FFFFFFFu; }",
            "    if (r < -2147483648.0) { cgracc_stub_sat++; return 0x80000000u; }",
            "    {",
            "        int32_t iv = (int32_t)r;",
            "        uint32_t a = (iv < 0) ? (uint32_t)(-(int64_t)iv) : (uint32_t)iv;",
            "        if (a > cgracc_stub_max) cgracc_stub_max = a;",
            "        return (uint32_t)iv;",
            "    }",
            "}",
            "static double q_dec(uint32_t u, int q)",
            "{",
            "    return (double)(int32_t)u * q_pow2(-q);",
            "}",
            "",
        ]

    out = [
        "/* 由 cgracc 生成，勿手改：内核的主机调用桩。",
        " * 与源码同名同签名；量化/搬运/启动/读回都在这里，主程序不需要改。",
        " * 运行时只依赖 cgracc_target.h 的三个 HAL 函数，不含任何 SoC 细节。",
        " * spad 地址是字索引（与硬件 ld/st 的 imm 一致）。",
        " *",
        " * 常量常驻：全局常量表/常量/返回字只在换内核后上传一次，之后每次调用",
        " * 只搬输入前缀和输出区间。主机若绕过桩直接改写 spad，请先调用",
        " * cgracc_spad_invalidate()。",
        " */",
        "#include <stdint.h>",
        "#include <string.h>",
        '#include "%s"' % header,
        '#include "%s"' % RUNTIME_HEADER,
        "",
        "uint32_t cgracc_stub_sat;      /* 量化饱和次数 */",
        "uint32_t cgracc_stub_max;      /* 量化后最大 |raw| */",
        "uint32_t cgracc_stub_err;      /* 搬运/装载/启动失败次数 */",
        "",
        "/* 当前常驻在 spad 里的内核编号；-1 = 无常驻（外部改写过 spad） */",
        "static int cgracc_spad_owner = -1;",
        "",
        "/* 当前 IMEM 镜像属于哪个内核；-1 = 空。",
        " * 各内核的段装在自己的 word 偏移上会互相覆盖（wl_exp 的 3088 字从 0",
        " * 装入会压掉 crc24_step 偏移 1360 的第 1 段），所以换内核必须重装。",
        " * 2026-11-25：此前每个内核用各自的 static s_mirror_loaded 只装一次，",
        " * 两个多段内核交替调用时第二个内核跑到第一个内核的微码上（CRC24A",
        " * step/tail 交替实测 step 全错 tail 全对）。 */",
        "static int cgracc_imem_owner = -1;",
        "",
        "/* 静态 IMEM 分区位图：第 k 位 = 第 k 个内核的微码已常驻。",
        " * 各内核被分配到互不重叠的 (bank, 行) 区间，所以换内核不再重装。 */",
        "static unsigned long long cgracc_imem_loaded;",
        *((
            [
                "/* 常量池常驻位图（仅大层链白名单核）：常量池已重定位到互不",
                " * 重叠的 SPAD 区，上传一次后长期有效；任何其它核运行或",
                " * 整块动态上传前后会清 0 失效。 */",
                "static unsigned long long cgracc_const_loaded;",
            ]
        ) if big_on else []),
        *((
            [
                "/* IMEM 固定基址 + 冲突掩码：固定行区间；常驻位图命中即免重装，",
                " * 装载新内核时只驱逐区间重叠的已驻留内核（清对应位图位）。 */",
                "static const uint16_t cgracc_imem_base_row[%d] = {%s};"
                % (len(kernels), ", ".join(str(b) for b in imem_bases)),
                "static const unsigned long long cgracc_imem_conflict[%d] = {%s};"
                % (len(kernels), ", ".join("0x%xULL" % m for m in imem_conflicts)),
            ]
        ) if imem_bases is not None else []),
        "",
        "/* 通用异步叶核的常量常驻属主（按视图组 page 0/1 各一）。异步叶核",
        " * 的常量区随视图组各传一份；不同内核常量区可能落在同一偏移，故用",
        " * 属主标记在换内核时重传，避免第二次调用读到别层常量。 */",
        "static int cgracc_async_const_owner[2] = { -1, -1 };",
        "",
        "/* ---- 分核运行统计（-DCGRACC_STATS 打开；默认不编译，零开销）----",
        " * 记录每个内核的调用次数、常量区重传次数（换核）、微码重装次数。",
        " * 基准/性能分析用；不改变搬运/执行语义。 */",
        "#ifdef CGRACC_STATS",
        "struct cgracc_kernel_stat {",
        "    uint32_t calls;        /* 桩被调用次数 */",
        "    uint32_t const_loads;  /* 常量区重传次数（换核后首次调用） */",
        "    uint32_t imem_loads;   /* 微码重装次数（换核后首次调用） */",
        "};",
        "#define CGRACC_STAT_N %d" % len(kernels),
        "static struct cgracc_kernel_stat cgracc_stats[CGRACC_STAT_N];",
        "static const char *const cgracc_stat_names[CGRACC_STAT_N] = {",
        "    " + ", ".join('"%s"' % _sym(k["name"]) for k in kernels),
        "};",
        "void cgracc_stats_reset(void)",
        "{",
        "    int _i;",
        "    for (_i = 0; _i < CGRACC_STAT_N; _i++) {",
        "        cgracc_stats[_i].calls = 0;",
        "        cgracc_stats[_i].const_loads = 0;",
        "        cgracc_stats[_i].imem_loads = 0;",
        "    }",
        "}",
        "/* out[0]=calls, out[1]=const_loads, out[2]=imem_loads */",
        "int cgracc_stats_get(int idx, uint32_t *out)",
        "{",
        "    if (!out || idx < 0 || idx >= CGRACC_STAT_N) return -1;",
        "    out[0] = cgracc_stats[idx].calls;",
        "    out[1] = cgracc_stats[idx].const_loads;",
        "    out[2] = cgracc_stats[idx].imem_loads;",
        "    return 0;",
        "}",
        "const char *cgracc_stats_name(int idx)",
        "{",
        "    if (idx < 0 || idx >= CGRACC_STAT_N) return 0;",
        "    return cgracc_stat_names[idx];",
        "}",
        "#define CGRACC_STAT_CALL(i)    (cgracc_stats[(i)].calls++)",
        "#define CGRACC_STAT_CONST(i)   (cgracc_stats[(i)].const_loads++)",
        "#define CGRACC_STAT_IMEM(i)    (cgracc_stats[(i)].imem_loads++)",
        "#else",
        "#define CGRACC_STAT_CALL(i)    ((void)0)",
        "#define CGRACC_STAT_CONST(i)   ((void)0)",
        "#define CGRACC_STAT_IMEM(i)    ((void)0)",
        "#endif",
        "",
        "void cgracc_spad_invalidate(void)",
        "{",
        "    cgracc_spad_owner = -1;",
        "    cgracc_imem_owner = -1;",
        "    cgracc_imem_loaded = 0ull;",
        *(["    cgracc_const_loaded = 0ull;"] if big_on else []),
        "    cgracc_async_const_owner[0] = -1;",
        "    cgracc_async_const_owner[1] = -1;",
        "}",
        "",
        "/* 只失效 spad 常驻区，保留 IMEM 分区（别的内核改写了 spad 数据时用；",
        " * 阵列/模型被复位后必须用 cgracc_spad_invalidate() 连 IMEM 一起失效）。 */",
        "void cgracc_spad_invalidate_keep_imem(void)",
        "{",
        "    cgracc_spad_owner = -1;",
        *(["    cgracc_const_loaded = 0ull;"] if big_on else []),
        "    cgracc_async_const_owner[0] = -1;",
        "    cgracc_async_const_owner[1] = -1;",
        "}",
        "",
        "#define CGRACC_IN_BUF_WORDS %d" % in_buf,
        "#define CGRACC_OUT_BUF_WORDS %d" % out_buf,
        "",
        "static uint32_t cgracc_in_buf[CGRACC_IN_BUF_WORDS]"
        " __attribute__((aligned(8)));",
        "static uint32_t cgracc_out_buf[CGRACC_OUT_BUF_WORDS]"
        " __attribute__((aligned(8)));",
        "",
        "/* 切片核的 SPAD 常驻开关：地址生成引擎已把数据摆进 SPAD 时，",
        " * *_spad() 版本跳过上传/下载/回写，只做换核+装段+run。 */",
        "int cgracc_spad_only = 0;",
        "",
        "/* 2^q 用指数位直接构造（一次乘法），不走 for 循环的 14 步",
        " * 串行 double 乘法链 —— 实测它占一次 CGRA 调用的 ~83%，",
        " * 是单调用开销的最大头。乘 2 的幂在 FP 里是精确操作，语义不变。 */",
        "static double q_pow2(int q)",
        "{",
        "    union { double d; uint64_t u; } c;",
        "    c.u = (uint64_t)(1023 + q) << 52;",
        "    return c.d;",
        "}",
        "",
        *_qenc_lines,
        "/* 运行期全局表按字节地址取值（表在源码里是 double/结构体数组，",
        " * 桩只知道 spad 字布局，用 memcpy 避免对齐/别名问题）。 */",
        "static double q_rd_f64(const void *p)",
        "{",
        "    double d;",
        "    memcpy(&d, p, sizeof d);",
        "    return d;",
        "}",
        "",
        "static uint64_t q_rd_u64(const void *p)",
        "{",
        "    uint64_t u;",
        "    memcpy(&u, p, sizeof u);",
        "    return u;",
        "}",
        "",
    ]

    # 仅在存在硬件循环内核时才声明寄存器写原语，保证非循环内核生成的
    # host_stubs.c / cgracc_target.h 与现状逐字一致。目标 HAL 提供实现：
    # 写 REG_LOOP_CTRL(0x7C) = (count<<18)|(end<<9)|start，返回 0 表示成功。
    out += [
        "/* 硬件循环寄存器写（REG_LOOP_CTRL 0x7C），由目标 HAL 实现；value=0 关闭 */",
        "int cgracc_target_reg_write(uintptr_t base, uint32_t reg, uint32_t value);",
        "/* 私有 spad 逐 tile 下载后的一次性 D$ 同步（目标 HAL 实现，无私有 spad 的",
        " * 目标可只保留声明）；比每次 download 都整片失效便宜得多。 */",
        "int cgracc_target_dcache_sync(uintptr_t base);",
        "",
    ]

    for idx, k in enumerate(kernels):
        name, lang = k["name"], k["lang"]
        lay = layouts[idx]
        in_base = lay["in_base"]
        dyn_end = lay["dyn_end"]
        split = lay["split"]
        dyn_span = lay["dyn_span"]
        const_span = lay["const_span"]
        const_base = lay["const_base"]
        buf_base = lay["buf_base"]
        sym, macro = _sym(name), _sym(name).upper()
        slice_mode = _is_tslice(name)
        if slice_mode:
            if spad_tiles <= 1 or spad_words_per_tile <= 0:
                raise RuntimeError(
                    "切片核 %s 需要私有 spad 模型（tiles/words_per_tile）" % name)
            if in_base != 0 or getattr(lang, "scalars", None) \
                    or getattr(lang, "ret_addr", None) is not None:
                raise RuntimeError(
                    "切片核 %s 只支持单输入指针（in-place）；不支持标量/返回值"
                    % name)
            if dyn_span <= 0 or const_base + const_span > spad_words_per_tile:
                raise RuntimeError(
                    "切片核 %s 每 tile 工作集 [0,%d) 超过 words_per_tile=%d"
                    % (name, max(split, const_base) + const_span,
                       spad_words_per_tile))
        # 切片跨度按偶数字对齐：切片 t 的起止地址 = t*stride 字（8 字节对齐），
        # 上传/下载才能走 DMA（逐字 MMIO 的代价是 30+ 拍/字）。
        slice_stride = ((dyn_span + 1) & ~1) if slice_mode else dyn_span
        if slice_mode and slice_stride > spad_words_per_tile:
            raise RuntimeError(
                "切片核 %s 对齐后跨度 %d 超过 words_per_tile=%d"
                % (name, slice_stride, spad_words_per_tile))
        # 循环内核：任一段为硬件循环（DFG.trip_count>1）时，emitter 头文件
        # 定义 {MACRO}_PROG_HW_LOOP 并导出 {sym}_seg_loop_ctrl[N]；此时每段
        # run 之前要写 0x7C。非循环内核此标志为假，生成代码逐字不变。
        # 只有「真硬件循环」才写 0x7C；分支循环（dfg.jump）微码自带 jmp，
        # kernels.h 不导出 seg_loop_ctrl，这里必须排除。
        hw_loop = (any(getattr(getattr(p, "dfg", None), "trip_count", 1) > 1
                       and not getattr(getattr(p, "dfg", None), "jump", False)
                       for p in (k.get("parts") or []))
                   or bool(getattr(lang, "trip_expr", None)))
        rty = _ret_type(lang.sig)
        c_ret = {"void": "void", "double": "double", "float": "float",
                 "i32": "int", "i64": "long long"}.get(rty)
        if c_ret is None:
            raise RuntimeError("内核 %s 的返回类型 %s 主机桩不支持" % (name, rty))
        ret_zero = "0" if rty != "void" else ""

        params = _params(lang.sig, name)
        param_types = {"%" + str(pi): pt for pt, pi in params}
        decl, pname = [], {}
        for ptype, pi in params:
            key = "%" + str(pi)
            if ptype.startswith("%struct."):
                # 生成的 kernels.h 里没有结构体定义，桩里一律按 uint32_t* 访问：
                # 纯 i32 结构体整块拷贝，混合字段按 (字偏移, 字节偏移) 逐字段搬运
                if (key not in getattr(lang, "struct_params", {})
                        and key not in getattr(lang, "struct_fields", {})):
                    raise RuntimeError(
                        "内核 %s 的结构体参数 %s 含不支持的字段，主机桩暂不支持"
                        % (name, key))
                ty, nm = "uint32_t *", "p%d" % pi
            else:
                ty, nm = _c_param(ptype, pi)
            pname[key] = nm
            decl.append("%s %s" % (ty, nm))

        # 常驻区：全局常量表 / 常量 / 返回字。内核只读，spad 一次上传后常驻；
        # 不同内核的常驻区会互相覆盖，所以用 owner 标记在换内核时重传。
        # tiled 大层链白名单核的常量池重定位到互不重叠的区（见 tiled_big.py），
        # 改用 cgracc_const_loaded 位图常驻，不必每次换核重传。
        white = big_on and name in tiled_big.WHITELIST
        if const_span:
            out.append("/* %s 的常驻区：spad[%d..%d)，%s */"
                       % (name, const_base, const_base + const_span,
                          "常驻位图（互不重叠）" if white else "换内核后才重传"))
            out.append("static const uint32_t cgracc_const_%s[%d]"
                       " __attribute__((aligned(8))) = {" % (sym, const_span))
            for j in range(const_span):
                a = split + j
                if a in lang.consts and float32:
                    raw = struct.unpack("<I", struct.pack(
                        "<f", float(lang.consts[a])))[0]
                    note = "const fp32"
                elif a in lang.consts:
                    qq = lang.scales.get(a)
                    raw = int(round(lang.consts[a] * (1 << qq))) & 0xFFFFFFFF
                    note = "const Q%d" % qq
                else:
                    raw = 0
                    note = "零填充/输出区"
                out.append("    0x%08xu,   /* spad[%d] %s */"
                           % (raw, const_base + j, note))
            out.append("};")
            out.append("")
            out.append("int cgracc_prime_%s(void)" % sym)
            out.append("{")
            if white:
                out.append("    if (cgracc_const_loaded & (1ull << %d)) return 0;"
                           % idx)
            else:
                out.append("    if (cgracc_spad_owner == %d) return 0;" % idx)
            out.append("    CGRACC_STAT_CONST(%d);" % idx)
            if big_on and not white:
                out.append("    cgracc_const_loaded = 0ull;")
            if _is_tslice(name) and spad_tiles > 1:
                out.append("    if (cgracc_target_upload_bcast(CGRA_TARGET_BASE, %d,"
                           " cgracc_const_%s, %d))" % (const_base, sym, const_span))
                out.append("        { cgracc_stub_err++; return -1; }")
            else:
                for _dst in _tile_dsts(const_base, spad_tiles, spad_words_per_tile):
                    out.extend(_chunked_dma(
                        "cgracc_target_upload", _dst, const_span,
                        "cgracc_const_%s" % sym, "-1",
                        "cgracc_const_%s + {off}" % sym))
            if white:
                out.append("    cgracc_const_loaded |= 1ull << %d;" % idx)
            else:
                out.append("    cgracc_spad_owner = %d;" % idx)
            out.append("    return 0;")
            out.append("}")
            out.append("")

        out.append("/* ---- %s：%d 段，共 %d 拍 ---- */" % (
            name, len(k["parts"]), sum(p.cycles for p in k["parts"])))
        # 运行期全局表上传（C-RTGLOB@1）：表内容由主机运行期填充，spad 里的
        # 那份必须每次调用前重读，否则表被主机改过（如 s_tw 换点数重算）后
        # 内核还在读旧的。上传函数放到桩函数之前定义。
        rts = getattr(lang, "runtime_globals", None) or {}
        if rts:
            out.extend(_rt_upload_code(name, sym, lang, rts))
        out.append("void %s(%s)" % (name, ", ".join(decl))
                   if c_ret == "void" else
                   "%s %s(%s)" % (c_ret, name, ", ".join(decl)))
        out.append("{")
        out.extend(_enter_kernel_lines(name))
        out.append("    CGRACC_STAT_CALL(%d);" % idx)
        out.append("    int i, s;")
        rt_expr = getattr(lang, "trip_expr", None)
        if rt_expr:
            rt_c = re.sub(r"%(\d+)",
                          lambda m: pname.get("%" + m.group(1), m.group(0)),
                          rt_expr)
            out.append("    uint32_t _trip0 = (uint32_t)(%s);" % rt_c)
            out.append("    if (_trip0 > %du) { cgracc_stub_err++; return %s; }"
                       % (2048, ret_zero))
        if big_on:
            # 完整桩会整块上传动态输入（可能盖到别的核的常量池区），先让
            # 白名单常量位图整体失效，避免后续 spad 直通桩误以为常量还在。
            out.append("    cgracc_const_loaded = 0ull;")
        if const_span:
            out.append("    if (cgracc_prime_%s()) return %s;" % (sym, ret_zero))
        if rts:
            out.append("    if (cgracc_rt_prime_%s()) return %s;" % (sym, ret_zero))
        if dyn_span and not slice_mode:
            # 切片核的每个输入字都会被下面的逐字拷贝覆盖，不需要先清零
            out.append("    for (i = 0; i < %d; i++) cgracc_in_buf[i] = 0;"
                       % dyn_span)

        if slice_mode:
            # 数据已由地址生成引擎直接写进 SPAD 时（*_spad 版本），跳过
            # 输入编码+上传：这些字一个都不会被用到。
            out.append("    if (!cgracc_spad_only) {")
        for key, base in sorted(lang.inputs.items(), key=lambda kv: kv[1]):
            cnt = lang.input_words.get(key, 0)
            if slice_mode:
                cnt = slice_stride * spad_tiles
            q = "%s_in_%s_q" % (sym, _ptag(key).lower())
            off = base - in_base
            if key in getattr(lang, "struct_params", {}):
                out.append("    for (i = 0; i < %d; i++)" % cnt)
                out.append("        cgracc_in_buf[%d + i] = %s[i];"
                           % (off, pname[key]))
                continue
            fields = getattr(lang, "struct_fields", {}).get(key)
            if fields is not None:
                # 单元素结构体按字段逐字搬；字段列表也可能是"结构体数组的一个
                # 元素"（字段提升的子内核，如复数数组 h_ir[i]）——此时 cnt 会
                # 大于字段字数，需要按元素步长重复搬运。
                elem_words = max((wo for wo, _bo, _k in fields), default=0) + 1
                n_elem = max(1, cnt // elem_words) if elem_words else 1
                # 字段 bo 是字节偏移，元素字节跨度 = 各字段字节宽之和。
                elem_bytes = sum(8 if k == "f64" else 4 if k == "f32" else 4
                                 for _wo, _bo, k in fields)
                for e in range(n_elem):
                    for wo, bo, kind in fields:
                        a = base + e * elem_words + wo
                        ptr_off = e * elem_bytes + bo
                        if kind == "i64":
                            if a in lang.scales:
                                out.append("    cgracc_in_buf[%d] = (uint32_t)"
                                           "(*(const uint64_t *)((const char *)%s + %d));"
                                           % (a - in_base, pname[key], ptr_off))
                            if a + 1 in lang.scales:
                                out.append("    cgracc_in_buf[%d] = (uint32_t)"
                                           "(*(const uint64_t *)((const char *)%s + %d) >> 32);"
                                           % (a + 1 - in_base, pname[key], ptr_off))
                            continue
                        if a not in lang.scales:
                            continue        # 内核没读写这个字段，不必上传
                        if kind == "f64":
                            out.append("    cgracc_in_buf[%d] = q_enc(*(const double *)"
                                       "((const char *)%s + %d), %d);"
                                       % (a - in_base, pname[key], ptr_off,
                                          lang.scales[a]))
                        else:
                            out.append("    cgracc_in_buf[%d] = *(const uint32_t *)"
                                       "((const char *)%s + %d);"
                                       % (a - in_base, pname[key], ptr_off))
                continue
            out.append("    for (i = 0; i < %d; i++)" % cnt)
            if param_types.get(key) in _INT_PTR:
                # 整数指针：原始整数搬运，不做 Q 编解码
                out.append("        cgracc_in_buf[%d + i] = (uint32_t)%s[i];"
                           % (off, pname[key]))
            else:
                out.append("        cgracc_in_buf[%d + i] = q_enc(%s[i], %s[i]);"
                           % (off, pname[key], q))
        for si, (key, addr) in enumerate(sorted(lang.scalars.items(), key=lambda kv: kv[1])):
            out.append("    cgracc_in_buf[%d] = q_enc(%s, %s_scalar_q[%d]);"
                       % (addr - in_base, pname[key], sym, si))
        # 常量已进常驻区；偶对齐补齐的那一字属于常量区，动态缓冲要带上
        # 它的原值，否则每次调用都会把常驻的常量清零。
        for a in range(dyn_end, split):
            if a in lang.consts:
                qq = lang.scales.get(a, 0)
                raw = int(round(lang.consts[a] * (1 << qq))) & 0xFFFFFFFF
                note = "常量区补齐 Q%d" % qq
            else:
                raw, note = 0, "常量区补齐"
            out.append("    cgracc_in_buf[%d] = 0x%08xu;   /* %s */"
                       % (a - in_base, raw, note))

        d2 = k.get("dma2d")
        emit_2d = False
        if dyn_span and d2:
            row_words, stride, views = d2
            view_span = (dyn_span // views) if views else 0
            n_rows = (view_span // stride) if stride else 0
            if (views > 0 and row_words > 0 and stride >= row_words
                    and view_span * views == dyn_span
                    and n_rows * stride == view_span
                    and spad_tiles <= 1):
                emit_2d = True
                for v in range(views):
                    out.append("    if (cgracc_target_upload_2d(CGRA_TARGET_BASE, %d, "
                               "cgracc_in_buf + %d, %d, %d, %d))"
                               % (in_base + v * view_span, v * view_span,
                                  row_words, n_rows, stride))
                    out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
        if dyn_span and not emit_2d:
            if slice_mode:
                # 每个 tile 取 src 的不同切片：src[t*span .. t*span+span) → tile t 的 base 偏移。
                # 循环变量用 _t：check_stub_contract 按 _t 展开 16 个 tile。
                out.append("    {")
                out.append("        uint32_t _t;")
                out.append("        for (_t = 0; _t < %du; _t++) {" % spad_tiles)
                out.append("            if (cgracc_target_upload(CGRA_TARGET_BASE,")
                out.append("                    _t * %du + %du, cgracc_in_buf + _t * %d, %d))"
                           % (spad_words_per_tile, in_base, slice_stride,
                              slice_stride))
                out.append("                { cgracc_stub_err++; return %s; }" % ret_zero)
                out.append("        }")
                out.append("    }")
            else:
                for _dst in _tile_dsts(in_base, spad_tiles, spad_words_per_tile):
                    out.extend(_chunked_dma(
                        "cgracc_target_upload", _dst, dyn_span,
                        "cgracc_in_buf", ret_zero,
                        "cgracc_in_buf + {off}"))

        if slice_mode:
            # 输入编码+上传结束：_spad 版本整体跳过
            out.append("    }")
        # 多段内核：各段只装一次到自己的 IMEM word 偏移，之后从自己的行开始跑。
        # 旧做法每段都用 cgracc_target_run（内部 imem_load 固定从 word 0 装）
        # → 段切换必然重装整个镜像，实测让 FFT 慢 19.6 倍。
        # 注意必须逐段装：整镜像一次装（2800 字/3 块 DMA）实测会内容错位。
        rows_total = sum(k["segments"]) if k.get("segments") else \
            sum(p.cycles for p in (k.get("parts") or []))

        if place is not None and idx not in dyn:
            # 静态 IMEM 分区：每个内核的各段独占「(bank, 行)」区间，装一次常驻。
            # 段可以跨 bank，因此 run 必须逐段——把跨 bank 的多段合并成一次
            # run 的取指语义在真机上未验证（见 check_stub_contract 的
            # --allow-merged-run / --allow-bank1）。
            segs = place[idx]
            out.append("    /* IMEM 静态分区：逐段 (bank,行)，装一次常驻 */")
            out.append("    if (!(cgracc_imem_loaded & (1ull << %d))) {" % idx)
            for si, (pbank, prow) in enumerate(segs):
                out.append("        if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,")
                out.append("                %s_prog + %s_seg_offset[%d],"
                           % (sym, sym, si))
                out.append("                %s_seg_rows[%d] * %s_PES,"
                           % (sym, si, macro))
                out.append("                %d * %s_PES, %du))"
                           % (prow, macro, pbank))
                out.append("            { cgracc_stub_err++; return %s; }" % ret_zero)
            out.append("        cgracc_imem_loaded |= 1ull << %d;" % idx)
            out.append("    }")
            for si, (pbank, prow) in enumerate(segs):
                if rt_expr and si == 0:
                    # 运行期 trip：count 由标量实参算，start/end 保留在头文件里
                    out.append("    if (_trip0 > 0u) {")
                    out.append("        if (cgracc_target_reg_write(CGRA_TARGET_BASE, 0x7Cu,")
                    out.append("                (%s_seg_loop_ctrl[0] & 0x3FFFFu)"
                               " | ((_trip0 - 1u) << 18)))" % sym)
                    out.append("            { cgracc_stub_err++; return %s; }" % ret_zero)
                    out.append("        if (cgracc_target_run_row_bank(CGRA_TARGET_BASE,")
                    out.append("                %du, %s_seg_cycles[0], %du))"
                               % (prow, sym, pbank))
                    out.append("            { cgracc_stub_err++; return %s; }" % ret_zero)
                    out.append("    }")
                else:
                    if hw_loop:
                        out.append("    if (cgracc_target_reg_write(CGRA_TARGET_BASE, 0x7Cu,")
                        out.append("            %s_seg_loop_ctrl[%d]))" % (sym, si))
                        out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
                    out.append("    if (cgracc_target_run_row_bank(CGRA_TARGET_BASE,")
                    out.append("            %du, %s_seg_cycles[%d], %du))"
                               % (prow, sym, si, pbank))
                    out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
        elif place is not None:
            # 部分常驻：非驻留层共享最后 bank 末尾的 staging，换内核才重装。
            segs = place[idx]
            out.append("    /* 动态层共享 IMEM staging：换内核重装 */")
            out.append("    {")
            out.append("        if (cgracc_imem_owner != %d) {" % idx)
            out.append("            CGRACC_STAT_IMEM(%d);" % idx)
            for si, (pbank, prow) in enumerate(segs):
                out.append("            if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,")
                out.append("                    %s_prog + %s_seg_offset[%d],"
                           % (sym, sym, si))
                out.append("                    %s_seg_rows[%d] * %s_PES,"
                           % (sym, si, macro))
                out.append("                    %d * %s_PES, %du))"
                           % (prow, macro, pbank))
                out.append("                { cgracc_stub_err++; return %s; }" % ret_zero)
            out.append("            cgracc_imem_owner = %d;" % idx)
            out.append("        }")
            out.append("    }")
            for si, (pbank, prow) in enumerate(segs):
                if rt_expr and si == 0:
                    # 运行期 trip：count 由标量实参算，start/end 保留在头文件里
                    out.append("    if (_trip0 > 0u) {")
                    out.append("        if (cgracc_target_reg_write(CGRA_TARGET_BASE, 0x7Cu,")
                    out.append("                (%s_seg_loop_ctrl[0] & 0x3FFFFu)"
                               " | ((_trip0 - 1u) << 18)))" % sym)
                    out.append("            { cgracc_stub_err++; return %s; }" % ret_zero)
                    out.append("        if (cgracc_target_run_row_bank(CGRA_TARGET_BASE,")
                    out.append("                %du, %s_seg_cycles[0], %du))"
                               % (prow, sym, pbank))
                    out.append("            { cgracc_stub_err++; return %s; }" % ret_zero)
                    out.append("    }")
                else:
                    if hw_loop:
                        out.append("    if (cgracc_target_reg_write(CGRA_TARGET_BASE, 0x7Cu,")
                        out.append("            %s_seg_loop_ctrl[%d]))" % (sym, si))
                        out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
                    out.append("    if (cgracc_target_run_row_bank(CGRA_TARGET_BASE,")
                    out.append("            %du, %s_seg_cycles[%d], %du))"
                               % (prow, sym, si, pbank))
                    out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
        else:
            # 放不下静态分区（内核总行数超出 IMEM）：保持原有行为——换内核
            # 重装全部段、逐段 run。旧做法（每个内核各自的 static
            # s_mirror_loaded 只装一次）在两个内核交替调用时，后装的内核会
            # 盖掉先装内核的 IMEM 区间（实测 CRC24A step/tail 互踩）。
            if imem_bases is not None:
                out.append("    /* IMEM 固定基址 + 冲突驱逐：不冲突的核可共存 */")
                out.append("    {")
                out.append("        if (!(cgracc_imem_loaded & (1ull << %d))) {" % idx)
                out.append("            CGRACC_STAT_IMEM(%d);" % idx)
                out.append("            cgracc_imem_loaded &= ~cgracc_imem_conflict[%d];" % idx)
                out.append("            for (s = 0; s < %s_SEGMENTS; s++)" % macro)
                _load_fn = ("cgracc_target_load_segment_bcast" if slice_mode
                            else "cgracc_target_load_segment")
                out.append("                if (%s(CGRA_TARGET_BASE," % _load_fn)
                if slice_mode:
                    out.append("                        %s_prog_b + %s_seg_offset[s] / %s_PES,"
                               % (sym, sym, macro))
                    out.append("                        %s_seg_rows[s]," % sym)
                else:
                    out.append("                        %s_prog + %s_seg_offset[s]," % (sym, sym))
                    out.append("                        %s_seg_rows[s] * %s_PES," % (sym, macro))
                out.append("                        %d * %s_PES + %s_seg_offset[s]))"
                           % (imem_bases[idx], macro, sym))
                out.append("                    { cgracc_stub_err++; return %s; }" % ret_zero)
                out.append("            cgracc_imem_loaded |= 1ull << %d;" % idx)
                out.append("        }")
                out.append("    }")
            else:
                out.append("    /* 换内核则重装自己的全部段（IMEM 属主检查） */")
                out.append("    {")
                out.append("        if (cgracc_imem_owner != %d) {" % idx)
                out.append("            CGRACC_STAT_IMEM(%d);" % idx)
                out.append("            for (s = 0; s < %s_SEGMENTS; s++)" % macro)
                _load_fn = ("cgracc_target_load_segment_bcast" if slice_mode
                            else "cgracc_target_load_segment")
                out.append("                if (%s(CGRA_TARGET_BASE," % _load_fn)
                if slice_mode:
                    out.append("                        %s_prog_b + %s_seg_offset[s] / %s_PES,"
                               % (sym, sym, macro))
                    out.append("                        %s_seg_rows[s]," % sym)
                else:
                    out.append("                        %s_prog + %s_seg_offset[s]," % (sym, sym))
                    out.append("                        %s_seg_rows[s] * %s_PES," % (sym, macro))
                out.append("                        %s_seg_offset[s]))" % sym)
                out.append("                    { cgracc_stub_err++; return %s; }" % ret_zero)
                out.append("            cgracc_imem_owner = %d;" % idx)
                out.append("        }")
                out.append("    }")
            # 段可合并：无 hw_loop/运行期 trip，且段在 IMEM 行连续（下一段
            # offset == 本段 offset + rows*PES）、拍数和 == 总行数。直线微码
            # 下分段 run 与整段 run 等价——段边界只是软件等待点（每边界
            # ~170 拍 run_row 调用/轮询 + 使能排空）。ldpc6 190 次 × 3 边界
            # 实测省 5.7 万拍。契约检查器对应 --allow-merged-run。
            # 段偏移 = 前段行数累计 × 16 槽/行（emitter emit_segments 的
            # 打包规则），直线段天然连续；这里验证而不是假设。
            _seg_row_v = _kernel_segments(kernels[idx])
            _k_parts = kernels[idx].get("parts") or []
            _seg_off_v = []
            _acc = 0
            for _p in _k_parts:
                _seg_off_v.append(_acc)
                _acc += int(_p.cycles) * 16
            _contig = all(
                _seg_off_v[r + 1] == _seg_off_v[r] + _seg_row_v[r] * 16
                for r in range(len(_seg_off_v) - 1)) and (
                    len(_seg_off_v) == len(_seg_row_v))
            _mergeable = (not rt_expr and not hw_loop and _contig and _k_parts
                          and sum(_seg_row_v) == _kernel_rows(kernels[idx]))
            if _mergeable:
                _total = sum(_seg_row_v)
                out.append("    /* 段行连续无段间控制：合并一次 run（IMEM 基址起，")
                out.append("       %d 拍）——段边界只是软件等待点 */" % _total)
                out.append("    if (cgracc_target_run_row(CGRA_TARGET_BASE,")
                out.append("            %d, %du))" % (imem_bases[idx] if imem_bases is not None else 0, _total))
                out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
            else:
                out.append("    for (s = 0; s < %s_SEGMENTS; s++) {" % macro)
                if rt_expr:
                    out.append("        if (_trip0 == 0u) continue;")
                    out.append("        if (cgracc_target_reg_write(CGRA_TARGET_BASE, 0x7Cu,")
                    out.append("                (%s_seg_loop_ctrl[0] & 0x3FFFFu)"
                               " | ((_trip0 - 1u) << 18)))" % sym)
                    out.append("            { cgracc_stub_err++; return %s; }" % ret_zero)
                elif hw_loop:
                    out.append("        if (cgracc_target_reg_write(CGRA_TARGET_BASE, 0x7Cu,")
                    out.append("                %s_seg_loop_ctrl[s]))" % sym)
                    out.append("            { cgracc_stub_err++; return %s; }" % ret_zero)
                out.append("        if (cgracc_target_run_row(CGRA_TARGET_BASE,")
                out.append("                %s%s_seg_offset[s] / %s_PES, %s_seg_cycles[s]))"
                           % (("%d + " % imem_bases[idx]) if imem_bases is not None else "",
                              sym, macro, sym))
                out.append("            { cgracc_stub_err++; return %s; }" % ret_zero)
                out.append("    }")

        if slice_mode:
            out.append("    if (!cgracc_spad_only) {")
        if emit_2d:
            for v in range(views):
                out.append("    if (cgracc_target_download_2d(CGRA_TARGET_BASE, %d, "
                           "cgracc_out_buf + %d, %d, %d, %d))"
                           % (in_base + v * view_span,
                              v * view_span - lay["buf_base"],
                              row_words, n_rows, stride))
                out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
        else:
            # 私有 spad：每个输出字只存在于产出它的那个 tile 里，逐 tile 读回后
            # 用静态表挑出属于该 tile 的字。
            #
            # 两个阶段分开：先把全部 tile 的 tilerow 下载完（16 个缓冲各存一份），
            # 再整片 D$ 失效一次，最后做合并回写。旧写法是"下载一个 tile 就立刻
            # 读它合并"，所以每次 download 后都必须失效 D$（一次 ~900 拍，16 个
            # tile 就是 14k 拍/段，14 段 scr_llr 白白多花 ~200k 拍）；合并后只需
            # 一次 sync。合并阶段读的是 16 份缓冲里的数据，因此 download 之后、
            # 读之前不能有任何一次读取——这就是必须等全部下载完成的原因。
            tmaps = []
            for di, (lo, span) in enumerate(lay["downloads"]):
                if slice_mode:
                    # 切片核：tile t 的 [lo, lo+span) 下到 out_buf 的第 t 个切片
                    # （循环变量 _t：check_stub_contract 按 _t 展开 16 个 tile）
                    out.append("    {")
                    out.append("        uint32_t _t;")
                    out.append("        for (_t = 0; _t < %du; _t++) {" % spad_tiles)
                    out.append("            if (cgracc_target_download(CGRA_TARGET_BASE,")
                    out.append("                    _t * %du + %du, cgracc_out_buf + %d + _t * %d, %d))"
                               % (spad_words_per_tile, lo, lo - lay["buf_base"],
                                  slice_stride, (span + 1) & ~1))
                    out.append("                { cgracc_stub_err++; return %s; }" % ret_zero)
                    out.append("        }")
                    out.append("    }")
                    continue
                tmap = _producer_map(k.get("parts") or (), spad_tiles,
                                     spad_words_per_tile, lo, span)
                if tmap is None:
                    out.extend(_chunked_dma(
                        "cgracc_target_download", lo, span,
                        "cgracc_out_buf + %d" % (lo - lay["buf_base"]), ret_zero,
                        "cgracc_out_buf + %d + {off}" % (lo - lay["buf_base"])))
                    continue
                tmaps.append((di, lo, span, tmap))
                tbl = "cgracc_tilemap_%s_%d" % (sym, di)
                row = "cgracc_tilerow_%s_%d" % (sym, di)
                out.append("    static const signed char %s[%d] = {"
                           % (tbl, span))
                out.append("        " + ",".join(str(v) for v in tmap) + " };")
                out.append("    static uint32_t %s[%du][%d] "
                           "__attribute__((aligned(8)));"
                           % (row, spad_tiles, span))
                out.append("    {")
                out.append("        uint32_t _t;")
                out.append("        for (_t = 0; _t < %du; _t++) {" % spad_tiles)
                out.append("            if (cgracc_target_download(CGRA_TARGET_BASE,")
                out.append("                    _t * %du + %du, %s[_t], %du))"
                           % (spad_words_per_tile, lo, row, span))
                out.append("                { cgracc_stub_err++; return %s; }" % ret_zero)
                out.append("        }")
                out.append("    }")
            if slice_mode and lay["downloads"]:
                out.append("    if (cgracc_target_dcache_sync(CGRA_TARGET_BASE))")
                out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
            if tmaps:
                out.append("    if (cgracc_target_dcache_sync(CGRA_TARGET_BASE))")
                out.append("        { cgracc_stub_err++; return %s; }" % ret_zero)
                out.append("    {")
                out.append("        uint32_t _t; int _i;")
                for di, lo, span, tmap in tmaps:
                    tbl = "cgracc_tilemap_%s_%d" % (sym, di)
                    row = "cgracc_tilerow_%s_%d" % (sym, di)
                    out.append("        for (_t = 0; _t < %du; _t++)" % spad_tiles)
                    out.append("            for (_i = 0; _i < %d; _i++)" % span)
                    out.append("                if (%s[_i] == (signed char)_t)" % tbl)
                    out.append("                    cgracc_out_buf[%d + _i] = %s[_t][_i];"
                               % (lo - lay["buf_base"], row))
                out.append("    }")
        # 回写目标 = 正常 outputs + in-place 写过的 input 参数
        writeback = dict(lang.outputs)
        ip_writes = getattr(lang, "inplace_writes", ()) or ()
        if ip_writes:
            for key, base in lang.inputs.items():
                cnt = lang.input_words.get(key, 0)
                if any(base <= a < base + max(cnt, 1) for a in ip_writes):
                    writeback[key] = base
        if slice_mode:
            # 切片核是整块 in-place：即使某个输出槽只写不读（merge 的
            # data[6..8] 从未被读），也要把整个切片缓冲写回调用者。
            for key, base in lang.inputs.items():
                writeback[key] = base
        for key, base in sorted(writeback.items(), key=lambda kv: kv[1]):
            cnt = (lang.output_words.get(key, 0) if key in lang.outputs
                   else lang.input_words.get(key, 0))
            if slice_mode:
                cnt = slice_stride * spad_tiles
            sfx = "out" if key in lang.outputs else "in"
            q = "%s_%s_%s_q" % (sym, sfx, _ptag(key).lower())
            off = base - buf_base
            if key in getattr(lang, "struct_params", {}):
                out.append("    for (i = 0; i < %d; i++)" % cnt)
                out.append("        %s[i] = cgracc_out_buf[%d + i];"
                           % (pname[key], off))
                continue
            fields = getattr(lang, "struct_fields", {}).get(key)
            if fields is not None:
                elem_words = max((wo for wo, _bo, _k in fields), default=0) + 1
                n_elem = max(1, cnt // elem_words) if elem_words else 1
                elem_bytes = sum(8 if k == "f64" else 4 if k == "f32" else 4
                                 for _wo, _bo, k in fields)
                for e in range(n_elem):
                    for wo, bo, kind in fields:
                        a = base + e * elem_words + wo
                        ptr_off = e * elem_bytes + bo
                        if kind == "i64":
                            if a in lang.scales or a + 1 in lang.scales:
                                out.append("    *(uint64_t *)((char *)%s + %d) = "
                                           "(uint64_t)cgracc_out_buf[%d] | "
                                           "((uint64_t)cgracc_out_buf[%d] << 32);"
                                           % (pname[key], ptr_off, a - buf_base,
                                              a + 1 - buf_base))
                            continue
                        if a not in lang.scales:
                            continue        # 内核没写这个字段，保持调用者原值
                        if kind == "f64":
                            out.append("    *(double *)((char *)%s + %d) = q_dec("
                                       "cgracc_out_buf[%d], %d);"
                                       % (pname[key], ptr_off, a - buf_base,
                                          lang.scales[a]))
                        else:
                            out.append("    *(uint32_t *)((char *)%s + %d) = "
                                       "cgracc_out_buf[%d];"
                                       % (pname[key], ptr_off, a - buf_base))
                continue
            out.append("    for (i = 0; i < %d; i++)" % cnt)
            if param_types.get(key) in _INT_PTR:
                # 整数指针：原始整数搬运，不做 Q 解码
                out.append("        %s[i] = (%s)cgracc_out_buf[%d + i];"
                           % (pname[key],
                              _INT_CTYPE.get(param_types.get(key), "int"),
                              off))
            else:
                out.append("        %s[i] = q_dec(cgracc_out_buf[%d + i], %s[i]);"
                           % (pname[key], off, q))
        if slice_mode:
            out.append("    }")
        if rty != "void" and lang.ret_addr is not None:
            ra = lang.ret_addr
            if rty in ("double", "float"):
                out.append("    return (%s)q_dec(cgracc_out_buf[%d], %d);"
                           % (c_ret, ra - buf_base, lang.scales.get(ra, 0)))
            else:
                out.append("    return (%s)cgracc_out_buf[%d];"
                           % (c_ret, ra - buf_base))
        out.append("}")
        out.append("")
        if slice_mode:
            # SPAD 常驻版：不碰内存，只做换核+装段+run。给"地址生成引擎
            # 已经把数据摆进每个 tile 的 SPAD"的场景用（LDPC 层核）。
            # 精简直通：直接内联常量属主检查 + IMEM 常驻位图 + run_row，
            # 不再绕完整桩（spad_only 保存/恢复 + 两次 if 判断）——实测每次
            # 调用省 ~60 拍（LDPC 320 次调用约 -1.5 万拍）。
            _segs_v = _kernel_segments(k)
            _parts_v = k.get("parts") or []
            _lean_ok = (imem_bases is not None and not rt_expr and not hw_loop
                        and bool(_parts_v) and len(_parts_v) == len(_segs_v)
                        and (not const_span or (_is_tslice(name) and spad_tiles > 1)))
            if _lean_ok:
                _offs_v = []
                _acc_v = 0
                for _pv in _parts_v:
                    _offs_v.append(_acc_v)
                    _acc_v += int(_pv.cycles) * 16
                _contig_v = all(
                    _offs_v[_r + 1] == _offs_v[_r] + _segs_v[_r] * 16
                    for _r in range(len(_segs_v) - 1))
                _lean_ok = (_contig_v and sum(_segs_v) == _kernel_rows(k))
            out.append("/* %s 的 SPAD 常驻版%s：数据已由地址生成引擎写入 SPAD。 */"
                       % (name, "（精简直通）" if _lean_ok else ""))
            out.append("void %s_spad(void)" % sym)
            out.append("{")
            if _lean_ok:
                _base_v = imem_bases[idx]
                _total_v = sum(_segs_v)
                out.append("    CGRACC_STAT_CALL(%d);" % idx)
                if big_on and not white:
                    out.append("    cgracc_const_loaded = 0ull;")
                if const_span:
                    if white:
                        out.append("    if (!(cgracc_const_loaded & (1ull << %d))) {"
                                   % idx)
                        out.append("        CGRACC_STAT_CONST(%d);" % idx)
                        out.append("        if (cgracc_target_upload_bcast(CGRA_TARGET_BASE, %d,"
                                   " cgracc_const_%s, %d))" % (const_base, sym, const_span))
                        out.append("            { cgracc_stub_err++; return; }")
                        out.append("        cgracc_const_loaded |= 1ull << %d;" % idx)
                        out.append("    }")
                    else:
                        out.append("    if (cgracc_spad_owner != %d) {" % idx)
                        out.append("        CGRACC_STAT_CONST(%d);" % idx)
                        out.append("        if (cgracc_target_upload_bcast(CGRA_TARGET_BASE, %d,"
                                   " cgracc_const_%s, %d))" % (const_base, sym, const_span))
                        out.append("            { cgracc_stub_err++; return; }")
                        out.append("        cgracc_spad_owner = %d;" % idx)
                        out.append("    }")
                out.append("    if (!(cgracc_imem_loaded & (1ull << %d))) {" % idx)
                out.append("        int s;")
                out.append("        CGRACC_STAT_IMEM(%d);" % idx)
                out.append("        cgracc_imem_loaded &= ~cgracc_imem_conflict[%d];" % idx)
                out.append("        for (s = 0; s < %s_SEGMENTS; s++)" % macro)
                _load_fn = ("cgracc_target_load_segment_bcast" if slice_mode
                            else "cgracc_target_load_segment")
                out.append("            if (%s(CGRA_TARGET_BASE," % _load_fn)
                if slice_mode:
                    out.append("                    %s_prog_b + %s_seg_offset[s] / %s_PES,"
                               % (sym, sym, macro))
                    out.append("                    %s_seg_rows[s]," % sym)
                else:
                    out.append("                    %s_prog + %s_seg_offset[s]," % (sym, sym))
                    out.append("                    %s_seg_rows[s] * %s_PES," % (sym, macro))
                out.append("                    %d * %s_PES + %s_seg_offset[s]))"
                           % (_base_v, macro, sym))
                out.append("                { cgracc_stub_err++; return; }")
                out.append("        cgracc_imem_loaded |= 1ull << %d;" % idx)
                out.append("    }")
                out.append("    if (cgracc_target_run_row(CGRA_TARGET_BASE, %d, %du))"
                           % (_base_v, _total_v))
                out.append("        cgracc_stub_err++;")
            else:
                out.append("    int _sv = cgracc_spad_only;")
                out.append("    cgracc_spad_only = 1;")
                out.append("    %s(0);" % name)
                out.append("    cgracc_spad_only = _sv;")
            out.append("}")
            out.append("")

        # ---- 通用异步叶核（C-HAL-ASYNC@1，T23）----
        # 对任意「单段、无可变 trip、无结构体参数、有动态输入区、返回 void」的内核
        # 生成通用异步桩（LDPC 层与 FFT16 共用同一机制）：
        #   *_async_upload(<原参数>, page)：set_view(page) → 按视图组上传常量
        #     （属主变化时重传）→ 装 IMEM（一次）→ 编码本页输入并 upload_async。
        #   *_async_run(page)      ：非阻塞 run_row_page_bank_async（不 wait）。
        #   *_async_wait(page)     ：array_wait + dma_wait。
        #   *_async_fetch(<原参数>, page)：download_async（各页独立缓冲）→
        #     dma_wait → 回写调用者参数。
        #   *_async_begin = upload + run，*_async_end = wait + fetch（兼容
        #     C-LDPC-ASYNC@1 的 launch/join 消费方，语义与 T22 一致）。
        # 输入/输出缓冲按页 0/1 双份。host 可按 upload(g+1) → wait(g) →
        # run(g+1) → fetch(g) 的顺序跨 group ping-pong：上传与下载都落在
        # 另一组的阵列忙碌窗口内，从而同时增大重叠、降低周期。
        async_ok = (os.environ.get("CGRACC_EMIT_ASYNC", "1") != "0"
                    and dyn_span > 0
                    and not rts
                    and rt_expr is None
                    and len(_kernel_segments(k)) == 1
                    and not any(pt.startswith("%struct.") for pt, _pi in params)
                    and buf_base <= in_base
                    and rty == "void")
        if async_ok:
            d2 = k.get("dma2d")
            a_2d = False
            row_words = stride = views = view_span = n_rows = 0
            if d2:
                row_words, stride, views = d2
                view_span = (dyn_span // views) if views else 0
                n_rows = (view_span // stride) if stride else 0
                a_2d = (views > 0 and row_words > 0 and stride >= row_words
                        and view_span * views == dyn_span
                        and n_rows * stride == view_span)
            # 与同步桩一致的 IMEM 放置：分区启用时用 place[idx] 的 (bank,row)。
            if place is not None:
                seg_pb, seg_prow = place[idx][0]
                row_expr = "%du" % seg_prow
                cyc_expr = "%s_seg_cycles[0]" % sym
                load_off = "%d * %s_PES" % (seg_prow, macro)
                load_bank = "%du" % seg_pb
            elif imem_bases is not None:
                row_expr = "%d + %s_seg_offset[0] / %s_PES" % (
                    imem_bases[idx], sym, macro)
                cyc_expr = "%s_seg_cycles[0]" % sym
                load_off = "%d * %s_PES + %s_seg_offset[0]" % (
                    imem_bases[idx], macro, sym)
                load_bank = "0u"
            else:
                row_expr = "%s_seg_offset[0] / %s_PES" % (sym, macro)
                cyc_expr = "%s_seg_cycles[0]" % sym
                load_off = "%s_seg_offset[0]" % sym
                load_bank = "0u"
            async_sig = ", ".join(decl + ["int page"])
            argparse = ", ".join(pname["%%%d" % pi] for _pt, pi in params)
            call_upload = "%s_async_upload(%s)" % (
                sym, ", ".join([argparse, "page"] if argparse else ["page"]))
            call_fetch = "%s_async_fetch(%s)" % (
                sym, ", ".join([argparse, "page"] if argparse else ["page"]))
            out.append("/* %s 的通用异步叶核（T23）：upload/run/wait/fetch 四段，"
                       "并附 begin=upload+run / end=wait+fetch 兼容桩。 */" % name)
            out.append("static uint32_t cgracc_async_%s_in[2][CGRACC_IN_BUF_WORDS];"
                       % sym)
            out.append("static uint32_t cgracc_async_%s_out[2][CGRACC_OUT_BUF_WORDS];"
                       % sym)
            out.append("")

            # ---- upload：常量/IMEM/输入搬运（不启动阵列）----
            out.append("int %s_async_upload(%s)" % (sym, async_sig))
            out.append("{")
            out.extend(_enter_kernel_lines(name))
            out.append("    int i;")
            out.append("    uint32_t pg = (uint32_t)(page & 1);")
            out.append("    uint32_t *cin = cgracc_async_%s_in[pg];" % sym)
            out.append("    (void)cin;")
            out.append("    cgracc_target_set_view(CGRA_TARGET_BASE, pg);")
            if const_span:
                out.append("    /* 常量区随视图组各一份；换内核（属主变化）后重传 */")
                out.append("    if (cgracc_async_const_owner[pg] != %d) {" % idx)
                for _ln in _chunked_dma(
                        "cgracc_target_upload_async", split, const_span,
                        "cgracc_const_%s" % sym, "-1",
                        "cgracc_const_%s + {off}" % sym):
                    out.append("    " + _ln)
                out.append("        cgracc_async_const_owner[pg] = %d;" % idx)
                out.append("    }")
            if place is not None and idx not in dyn:
                out.append("    /* IMEM 静态分区常驻：装一次 */")
                out.append("    if (!(cgracc_imem_loaded & (1ull << %d))) {" % idx)
                out.append("        if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,")
                out.append("                %s_prog + %s_seg_offset[0]," % (sym, sym))
                out.append("                %s_seg_cycles[0] * %s_PES," % (sym, macro))
                out.append("                %s, %s))" % (load_off, load_bank))
                out.append("            { cgracc_stub_err++; return -1; }")
                out.append("        cgracc_imem_loaded |= 1ull << %d;" % idx)
                out.append("    }")
            elif imem_bases is not None:
                out.append("    if (!(cgracc_imem_loaded & (1ull << %d))) {" % idx)
                out.append("        cgracc_imem_loaded &= ~cgracc_imem_conflict[%d];" % idx)
                out.append("        if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,")
                out.append("                %s_prog + %s_seg_offset[0]," % (sym, sym))
                out.append("                %s_seg_cycles[0] * %s_PES," % (sym, macro))
                out.append("                %s, %s))" % (load_off, load_bank))
                out.append("            { cgracc_stub_err++; return -1; }")
                out.append("        cgracc_imem_loaded |= 1ull << %d;" % idx)
                out.append("    }")
            else:
                out.append("    if (cgracc_imem_owner != %d) {" % idx)
                out.append("        if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,")
                out.append("                %s_prog + %s_seg_offset[0]," % (sym, sym))
                out.append("                %s_seg_cycles[0] * %s_PES," % (sym, macro))
                out.append("                %s, %s))" % (load_off, load_bank))
                out.append("            { cgracc_stub_err++; return -1; }")
                out.append("        cgracc_imem_owner = %d;" % idx)
                out.append("    }")
            _emit_input_fill(out, lang, sym, in_base, dyn_end, split, dyn_span,
                             param_types, pname, "cin")
            if a_2d:
                for v in range(views):
                    out.append("    if (cgracc_target_upload_2d_async(CGRA_TARGET_BASE,"
                               " %d, cin + %d, %d, %d, %d))"
                               % (in_base + v * view_span, v * view_span,
                                  row_words, n_rows, stride))
                    out.append("        { cgracc_stub_err++; return -1; }")
            else:
                out.extend(_chunked_dma(
                    "cgracc_target_upload_async", in_base, dyn_span,
                    "cin", "-1", "cin + {off}"))
            out.append("    return 0;")
            out.append("}")
            out.append("")

            # ---- run：非阻塞启动阵列（输入已在 spad 本页）----
            out.append("int %s_async_run(int page)" % sym)
            out.append("{")
            out.extend(_enter_kernel_lines(name))
            out.append("    uint32_t pg = (uint32_t)(page & 1);")
            out.append("    cgracc_target_set_view(CGRA_TARGET_BASE, pg);")
            if hw_loop:
                out.append("    if (cgracc_target_reg_write(CGRA_TARGET_BASE, 0x7Cu,")
                out.append("            %s_seg_loop_ctrl[0]))" % sym)
                out.append("        { cgracc_stub_err++; return -1; }")
            out.append("    if (cgracc_target_run_row_page_bank_async(CGRA_TARGET_BASE,")
            out.append("            %s, %s, %s, pg))"
                       % (row_expr, cyc_expr, load_bank))
            out.append("        { cgracc_stub_err++; return -1; }")
            out.append("    return 0;")
            out.append("}")
            out.append("")

            # ---- wait：收敛阵列与 DMA ----
            out.append("int %s_async_wait(int page)" % sym)
            out.append("{")
            out.extend(_enter_kernel_lines(name))
            out.append("    cgracc_target_set_view(CGRA_TARGET_BASE, (uint32_t)(page & 1));")
            out.append("    if (cgracc_target_wait(CGRA_TARGET_BASE))")
            out.append("        { cgracc_stub_err++; return -1; }")
            out.append("    if (cgracc_target_dma_wait(CGRA_TARGET_BASE))")
            out.append("        { cgracc_stub_err++; return -1; }")
            out.append("    return 0;")
            out.append("}")
            out.append("")

            # ---- fetch：DMA 下载本页输出并回写调用者参数 ----
            out.append("int %s_async_fetch(%s)" % (sym, async_sig))
            out.append("{")
            out.extend(_enter_kernel_lines(name))
            out.append("    int i;")
            out.append("    uint32_t pg = (uint32_t)(page & 1);")
            out.append("    uint32_t *cout = cgracc_async_%s_out[pg];" % sym)
            out.append("    (void)cout;")
            out.append("    cgracc_target_set_view(CGRA_TARGET_BASE, pg);")
            if a_2d:
                for v in range(views):
                    out.append("    if (cgracc_target_download_2d_async(CGRA_TARGET_BASE,"
                               " %d, cout + %d, %d, %d, %d))"
                               % (in_base + v * view_span,
                                  in_base + v * view_span - buf_base,
                                  row_words, n_rows, stride))
                    out.append("        { cgracc_stub_err++; return -1; }")
            else:
                for lo, span in lay["downloads"]:
                    out.extend(_chunked_dma(
                        "cgracc_target_download_async", lo, span,
                        "cout + %d" % (lo - buf_base), "-1",
                        "cout + %d + {off}" % (lo - buf_base)))
            out.append("    if (cgracc_target_dma_wait(CGRA_TARGET_BASE))")
            out.append("        { cgracc_stub_err++; return -1; }")
            _emit_output_writeback(out, lang, sym, param_types, pname,
                                   buf_base, "cout")
            out.append("    cgracc_target_set_view(CGRA_TARGET_BASE, 0u);")
            out.append("    return 0;")
            out.append("}")
            out.append("")

            # ---- 兼容桩：begin = upload + run；end = wait + fetch ----
            out.append("int %s_async_begin(%s)" % (sym, async_sig))
            out.append("{")
            out.append("    if (%s) return -1;" % call_upload)
            out.append("    return %s_async_run(page);" % sym)
            out.append("}")
            out.append("")
            out.append("int %s_async_end(%s)" % (sym, async_sig))
            out.append("{")
            out.append("    if (%s_async_wait(page)) return -1;" % sym)
            out.append("    return %s;" % call_fetch)
            out.append("}")
            out.append("")


        # ---- 流式批处理（双页 ping-pong，DMA 预取与阵列计算重叠） ----
        # 仅对「所有参数都是标量」的内核生成：这类内核每批独立、无跨批状态，
        # 可以把不同批次放到 spad 页 0/1 上交替执行。
        # 流式化条件：没有结构体参数（数组指针和标量都支持）
        scalar_params = [(pt, pi) for pt, pi in params
                         if not pt.startswith("%struct.")]
        all_scalar = (len(scalar_params) == len(params) and params)
        # 流式批处理只支持 bank 0 的内核：run_row_page 没有 bank 参数。
        _p0ok = place is None or (place[idx] and
                                  all(b == 0 for b, _ in place[idx]))
        if emit_stream and all_scalar and dyn_span and lay["downloads"] and _p0ok:
            imem_bank, imem_row = place[idx][0] if place is not None else (0, 0)
            in_decl = []
            for pt, pi in scalar_params:
                key = "%" + str(pi)
                if key not in lang.inputs and key not in lang.scalars:
                    continue            # 输出参数，不是输入
                ty, _nm = _c_param(pt, pi)
                in_decl.append("const %s *s_in%d" % (ty.rstrip(" *"), pi))
            out_decl = []
            for key, base in sorted(lang.outputs.items(), key=lambda kv: kv[1]):
                cnt = lang.output_words.get(key, 0)
                if not cnt:
                    continue
                ty, _nm = _c_param("i32*", int(key[1:]))
                out_decl.append("%s *s_out%d" % (c_ret if c_ret != "void"
                                                 else "int", int(key[1:])))
            if rty != "void":
                out_decl.append("%s *s_ret" % c_ret)
            sig = ", ".join(in_decl + out_decl + ["int n"])
            out.append("/* %s 的流式批处理：n 批独立输入，双页 ping-pong。" % name)
            out.append(" * DMA 预取第 k+1 批（另一页）与第 k 批的阵列计算重叠。 */")
            out.append("void %s_stream(%s)" % (sym, sig))
            out.append("{")
            out.extend(_enter_kernel_lines(name))
            out.append("    static uint32_t st_in[2][%d] __attribute__((aligned(8)));"
                       % max(dyn_span, 1))
            out.append("    static uint32_t st_out[2][%d] __attribute__((aligned(8)));"
                       % max(sum(sp for _lo, sp in lay["downloads"]), 1))
            out.append("    int k, s, i;")
            if const_span:
                out.append("    if (cgracc_prime_%s()) { cgracc_stub_err++; return; }"
                           % sym)
            out.append("    if (!(cgracc_imem_loaded & (1ull << %d))) {" % idx)
            out.append("        for (s = 0; s < %s_SEGMENTS; s++)" % macro)
            out.append("            if (cgracc_target_load_segment_bank(CGRA_TARGET_BASE,")
            out.append("                    %s_prog + %s_seg_offset[s]," % (sym, sym))
            out.append("                    %s_seg_rows[s] * %s_PES," % (sym, macro))
            out.append("                    %d * %s_PES + %s_seg_offset[s], %du))"
                       % (imem_row, macro, sym, imem_bank))
            out.append("                { cgracc_stub_err++; return; }")
            out.append("        cgracc_imem_loaded |= 1ull << %d;" % idx)
            out.append("    }")
            # 常量区必须两页各一份：spad 页切换是全局的（BUF_PAGE 影响所有
            # ld/st），page=1 时阵列会从页 1 读常量，只传页 0 会静默读到 0。
            if const_span:
                out.append("    /* 常量区双份：页 1 也要有（页切换是全局的） */")
                out.append("    if (cgracc_target_upload(CGRA_TARGET_BASE, %d,"
                           " cgracc_const_%s, %d))"
                           % (split + 1024, sym, const_span))
                out.append("        { cgracc_stub_err++; return; }")
            out.append("    if (n <= 0) return;")
            # 预取第 0 批
            out.append("    {")
            out.append("        for (s = 0; s < %d; s++) st_in[0][s] = 0;"
                       % max(dyn_span, 1))
            # 数组参数与标量参数都要量化
            for key, addr in sorted(lang.inputs.items(), key=lambda kv: kv[1]):
                cnt = lang.input_words.get(key, 0)
                if not cnt:
                    continue
                pi = int(key[1:])
                q = "%s_in_%s_q" % (sym, _ptag(key).lower())
                out.append("        for (i = 0; i < %d; i++)" % cnt)
                out.append("            st_in[0][%d + i] = q_enc((double)"
                           "s_in%d[i], %s[i]);" % (addr - in_base, pi, q))
            for si, (key, addr) in enumerate(
                    sorted(lang.scalars.items(), key=lambda kv: kv[1])):
                out.append("        st_in[0][%d] = q_enc((double)s_in%d[0],"
                           " %s_scalar_q[%d]);"
                           % (addr - in_base, int(key[1:]), sym, si))
            out.append("        cgracc_target_upload_async(CGRA_TARGET_BASE, %d,"
                       " st_in[0], %d);" % (in_base, dyn_span))
            out.append("        cgracc_target_dma_wait(CGRA_TARGET_BASE);")
            out.append("    }")
            out.append("    for (k = 0; k < n; k++) {")
            out.append("        uint32_t page = (uint32_t)(k & 1);")
            out.append("        if (k + 1 < n) {")
            out.append("            for (s = 0; s < %d; s++)"
                       " st_in[page ^ 1][s] = 0;" % max(dyn_span, 1))
            for key, addr in sorted(lang.inputs.items(), key=lambda kv: kv[1]):
                cnt = lang.input_words.get(key, 0)
                if not cnt:
                    continue
                pi = int(key[1:])
                q = "%s_in_%s_q" % (sym, _ptag(key).lower())
                out.append("            for (i = 0; i < %d; i++)" % cnt)
                out.append("                st_in[page ^ 1][%d + i] = q_enc("
                           "(double)s_in%d[(k + 1) * %d + i], %s[i]);"
                           % (addr - in_base, pi, cnt, q))
            for si, (key, addr) in enumerate(
                    sorted(lang.scalars.items(), key=lambda kv: kv[1])):
                out.append("            st_in[page ^ 1][%d] = q_enc("
                           "(double)s_in%d[k + 1], %s_scalar_q[%d]);"
                           % (addr - in_base, int(key[1:]), sym, si))
            out.append("            cgracc_target_upload_async(CGRA_TARGET_BASE,")
            out.append("                %d + (page ^ 1) * 1024, st_in[page ^ 1], %d);"
                       % (in_base, dyn_span))
            out.append("        }")
            out.append("        if (cgracc_target_run_row_page(CGRA_TARGET_BASE,")
            out.append("                %du, %d, page))"
                       % (imem_row, max(rows_total, 1)))
            out.append("            { cgracc_stub_err++; return; }")
            out.append("        cgracc_target_dma_wait(CGRA_TARGET_BASE);")
            for dpos, (lo, span) in enumerate(lay["downloads"]):
                out.append("        cgracc_target_download(CGRA_TARGET_BASE,")
                out.append("            %d + page * 1024, st_out[page] + %d, %d);"
                           % (lo, sum(sp for _l, sp in lay["downloads"][:dpos]), span))
            for key, base in sorted(lang.outputs.items(), key=lambda kv: kv[1]):
                cnt = lang.output_words.get(key, 0)
                if not cnt:
                    continue
                pi = int(key[1:])
                q = "%s_out_%s_q" % (sym, _ptag(key).lower())
                out.append("        for (i = 0; i < %d; i++)" % cnt)
                out.append("            s_out%d[k * %d + i] = q_dec("
                           "st_out[page][%d + i], %s[i]);"
                           % (pi, cnt, base - buf_base, q))
            if rty != "void" and lang.ret_addr is not None:
                ra = lang.ret_addr
                if rty in ("double", "float"):
                    out.append("        *s_ret = (%s)q_dec(st_out[page][%d], %d);"
                               % (c_ret, ra - buf_base, lang.scales.get(ra, 0)))
                else:
                    out.append("        *s_ret = (%s)st_out[page][%d];"
                               % (c_ret, ra - buf_base))
            out.append("    }")
            out.append("}")
            out.append("")

    # ---- tiled LDPC 大层 8 核微码链（一次装载/常量常驻/一次 run）----
    if big_on:
        if imem_bases is None:
            raise RuntimeError("tiled_big: 需要固定 IMEM 基址分区")
        _cplan = tiled_big.chain_plan(kernels)
        if _cplan is None:
            raise RuntimeError("tiled_big: 大层链内核不齐")
        _kidx = {kk["name"]: ii for ii, kk in enumerate(kernels)}
        _m_list = []
        _cmask = 0
        for _m in tiled_big.BIG_CHAIN:
            if _m not in _kidx:
                raise RuntimeError("tiled_big: 缺内核 %s" % _m)
            _ii = _kidx[_m]
            _rows = _kernel_rows(kernels[_ii])
            _base_e, _rows_e = _cplan["bases"][_m]
            if _rows != _rows_e or imem_bases[_ii] != _base_e:
                raise RuntimeError(
                    "tiled_big: %s 基址/行数 (%d,%d) 与固定分区 (%d,%d) 不一致"
                    % (_m, imem_bases[_ii], _rows, _base_e, _rows_e))
            if layouts[_ii]["const_base"] != tiled_big.CONST_RELOC[_m]:
                raise RuntimeError("tiled_big: %s 常量池未重定位" % _m)
            _msym = _sym(_m)
            _m_list.append((_ii, _m, _msym, _msym.upper(),
                            _base_e, _kernel_segments(kernels[_ii])))
            _cmask |= 1 << _ii
        _cend = max(_cplan["bases"][_m][0] + _cplan["bases"][_m][1]
                    for _m in tiled_big.BIG_CHAIN)
        _cspan = _cend - _cplan["start"]
        _cfl = 0
        for _ii, _m, _msym, _mac, _base, _segs in _m_list:
            _cfl |= imem_conflicts[_ii]
        # 常量池合并：按重定位地址把连续区拼成一次 upload_bcast（32..59 / 96..109）
        _cregs = []
        for _ii, _m, _msym, _mac, _base, _segs in _m_list:
            _lay = layouts[_ii]
            _lang = kernels[_ii]["lang"]
            _cb = _lay["const_base"]
            _sp = _lay["const_span"]
            _split = _lay["split"]
            _vals = []
            for _j in range(_sp):
                _a = _split + _j
                if _a in _lang.consts:
                    if float32:
                        _raw = struct.unpack("<I", struct.pack(
                            "<f", float(_lang.consts[_a])))[0]
                    else:
                        _qq = _lang.scales.get(_a)
                        _raw = int(round(_lang.consts[_a] * (1 << _qq))) & 0xFFFFFFFF
                else:
                    _raw = 0
                _vals.append(_raw)
            _cregs.append((_cb, _cb + _sp, _vals))
        _cregs.sort()
        _cgroups = []
        for _cb, _ce, _vals in _cregs:
            if _cgroups and _cgroups[-1][1] == _cb:
                _cgroups[-1][1] = _ce
                _cgroups[-1][2].extend(_vals)
            else:
                _cgroups.append([_cb, _ce, list(_vals)])
        for _gi, (_cb, _ce, _vals) in enumerate(_cgroups):
            out.append("static const uint32_t cgracc_const_%s_%d[%d]"
                       " __attribute__((aligned(8))) = {"
                       % (tiled_big.CHAIN_NAME, _gi, _ce - _cb))
            out.append("    " + ", ".join("0x%08xu" % v for v in _vals) + ",")
            out.append("};")
            out.append("")
        out.append("/* ---- tiled LDPC 大层 8 核微码链（%s）---- */"
                   % tiled_big.CHAIN_NAME)
        out.append("/* CHAIN-ROOT row=%d cycles=%d span=%d members=%s bases=%s */"
                   % (_cplan["start"], _cplan["total"], _cspan,
                      ",".join(tiled_big.BIG_CHAIN),
                      ",".join(str(_cplan["bases"][_m][0])
                               for _m in tiled_big.BIG_CHAIN)))
        out.append("void %s_spad(void)" % tiled_big.CHAIN_NAME)
        out.append("{")
        for _ii, _m, _msym, _mac, _base, _segs in _m_list:
            out.append("    CGRACC_STAT_CALL(%d);" % _ii)
        out.append("    if ((cgracc_const_loaded & 0x%xULL) != 0x%xULL) {"
                   % (_cmask, _cmask))
        for _ii, _m, _msym, _mac, _base, _segs in _m_list:
            out.append("        if (!(cgracc_const_loaded & (1ull << %d)))"
                       " CGRACC_STAT_CONST(%d);" % (_ii, _ii))
        for _gi, (_cb, _ce, _vals) in enumerate(_cgroups):
            out.append("        if (cgracc_target_upload_bcast(CGRA_TARGET_BASE,"
                       " %d, cgracc_const_%s_%d, %d))"
                       % (_cb, tiled_big.CHAIN_NAME, _gi, _ce - _cb))
            out.append("            { cgracc_stub_err++; return; }")
        out.append("        cgracc_const_loaded |= 0x%xULL;" % _cmask)
        out.append("    }")
        out.append("    if ((cgracc_imem_loaded & 0x%xULL) != 0x%xULL) {"
                   % (_cmask, _cmask))
        for _ii, _m, _msym, _mac, _base, _segs in _m_list:
            out.append("        if (!(cgracc_imem_loaded & (1ull << %d)))"
                       " CGRACC_STAT_IMEM(%d);" % (_ii, _ii))
        out.append("        if (cgracc_target_load_segment_bcast(CGRA_TARGET_BASE,")
        out.append("                %s_prog_b, %du, %du))"
                   % (tiled_big.CHAIN_NAME, _cspan, _cplan["start"] * 16))
        out.append("            { cgracc_stub_err++; return; }")
        out.append("        cgracc_imem_loaded &= ~0x%xULL;" % _cfl)
        out.append("        cgracc_imem_loaded |= 0x%xULL;" % _cmask)
        out.append("    }")
        out.append("    if (cgracc_target_run_row(CGRA_TARGET_BASE, %d, %du))"
                   % (_cplan["start"], _cplan["total"]))
        out.append("        cgracc_stub_err++;")
        out.append("}")
        out.append("")
        _ab_name = "wl_tslice_ldpcmerge_ab"
        _ap4_name = "wl_tslice_ldpcap4"
        if _ab_name not in _cplan["bases"] or _ap4_name not in _cplan["bases"]:
            raise RuntimeError("tiled_big: 链缺少 merge_ab/ap4")
        _ab_base, _ab_rows = _cplan["bases"][_ab_name]
        _ap4_base, _ap4_rows = _cplan["bases"][_ap4_name]
        _ab_sym = _sym(_ab_name)
        out.append("/* DEG8 链切换：merge_ab 末行 jmp 改到 ap4（跳过 C 块三核），")
        out.append(" * DEG10 写回默认链目标 st2_c。只改 IMEM 一行（广播 16 tile）。 */")
        out.append("void %s_patch(int deg)" % tiled_big.CHAIN_NAME)
        out.append("{")
        out.append("    uint64_t w = %s_prog_b[%d];" % (_ab_sym, _ab_rows - 1))
        out.append("    uint64_t w8 = (w & ~(((1ull << 11) - 1) << 35)) |")
        out.append("                  ((uint64_t)%du << 35);" % _ap4_base)
        out.append("    if (cgracc_target_patch_imem_row_bcast(CGRA_TARGET_BASE,")
        out.append("            %du, deg == 8 ? w8 : w))"
                   % (_ab_base + _ab_rows - 1))
        out.append("        cgracc_stub_err++;")
        out.append("}")
        out.append("")

    # ---- P4.1b：deg19 两相位链（stats/apply）主机桩 ----
    if big_on:
        _xplan = tiled_big.extra_chain_plan(kernels)
        if _xplan is not None:
            _vals = tiled_big.d19_const_table(kernels)
            _cbase = tiled_big.D19_CONST_BASE
            out.append("/* deg19 两相位链共享常量表（按值去重，%d 字 @spad[%d..%d)） */"
                       % (len(_vals), _cbase, _cbase + len(_vals)))
            out.append("static const uint32_t cgracc_const_wl_tslice_d19[%d]"
                       " __attribute__((aligned(8))) = {" % len(_vals))
            out.append("    " + ", ".join("0x%08xu" % v for v in _vals) + ",")
            out.append("};")
            out.append("void wl_tslice_d19_consts(void)")
            out.append("{")
            out.append("    cgracc_spad_owner = -1;")
            out.append("    cgracc_const_loaded = 0ull;")
            # 两份物理副本：逻辑常量基址 119 在 pe bank 翻转下落到 (1^p) 的
            # bank words55..59；同时上传 local 119（bank1 w55..59）与 local 55
            # （bank0 w55..59），使 p=0/1 时 kernel 都能读同一份常量。
            out.append("    if (cgracc_target_upload_bcast(CGRA_TARGET_BASE,"
                       " %d, cgracc_const_wl_tslice_d19, %d))"
                       % (_cbase, len(_vals)))
            out.append("        cgracc_stub_err++;")
            out.append("    if (cgracc_target_upload_bcast(CGRA_TARGET_BASE,"
                       " %d, cgracc_const_wl_tslice_d19, %d))"
                       % (_cbase - 64, len(_vals)))
            out.append("        cgracc_stub_err++;")
            out.append("}")
            out.append("")
            for _cname, _info in _xplan.items():
                _N = _info["total_rows"]
                _CYC = _info["cycles"]
                _mask = 0
                for _ii in range(len(kernels)):
                    _b = imem_bases[_ii]
                    _r = _kernel_rows(kernels[_ii])
                    if _b < _N and _b + _r > 0:
                        _mask |= 1 << _ii
                out.append("/* deg19 两相位链 %s：%d 行 / %d 拍，装载到 row 0 */"
                           % (_cname, _N, _CYC))
                out.append("void %s_spad(void)" % _cname)
                out.append("{")
                out.append("    if (cgracc_target_load_segment_bcast(CGRA_TARGET_BASE,")
                out.append("            %s_img, %du, 0u))" % (_cname, _N))
                out.append("        { cgracc_stub_err++; return; }")
                out.append("    cgracc_imem_loaded &= ~0x%xULL;" % _mask)
                out.append("    if (cgracc_target_run_row(CGRA_TARGET_BASE, 0, %du))"
                           % _CYC)
                out.append("        cgracc_stub_err++;")
                out.append("}")
                out.append("")
                # 双 bank 批次调度用拆开版：同步/异步只装 IMEM，等待与运行由
                # 核心内联 MMIO 驱动（同一镜像连续服务 bank0/bank1 两个 chunk）。
                out.append("/* deg19 两相位链 %s：只装 IMEM（同步） */" % _cname)
                out.append("void %s_load(void)" % _cname)
                out.append("{")
                out.append("    if (cgracc_target_load_segment_bcast(CGRA_TARGET_BASE,")
                out.append("            %s_img, %du, 0u))" % (_cname, _N))
                out.append("        { cgracc_stub_err++; return; }")
                out.append("    cgracc_imem_loaded &= ~0x%xULL;" % _mask)
                out.append("}")
                out.append("")
                out.append("/* deg19 两相位链 %s：异步发起 DMA 装载（不等待） */" % _cname)
                out.append("void %s_load_async(void)" % _cname)
                out.append("{")
                out.append("    if (cgracc_target_load_segment_bcast_async(")
                out.append("            CGRA_TARGET_BASE, %s_img, %du, 0u))"
                           % (_cname, _N))
                out.append("        { cgracc_stub_err++; return; }")
                out.append("    cgracc_imem_loaded &= ~0x%xULL;" % _mask)
                out.append("}")
                out.append("")
                out.append("/* deg19 两相位链 %s：等待异步 DMA 装载完成 */" % _cname)
                out.append("void %s_load_wait(void)" % _cname)
                out.append("{")
                out.append("    if (cgracc_target_dma_wait(CGRA_TARGET_BASE))")
                out.append("        cgracc_stub_err++;")
                out.append("}")
                out.append("")

    out = _rt_lines + out
    return "\n".join(out)


__all__ = ["DEFAULT_SPAD_WORDS", "RUNTIME_HEADER", "render", "runtime_header"]
