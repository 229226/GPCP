"""tiled LDPC 大层（DEG 8/10）内核微码链与 SPAD 常量池重定位配置。

仅在环境变量 ``CGRACC_TILED_BIG_CHAIN=1`` 时启用（``GPCP_RTL/sw/soc/Makefile``
在 ``WCC_TILED=1`` 的 emit 口径里设置）。当前分两步：

1. 常量池重定位（``CONST_RELOC``）：大层 8 个切片核的 SPAD 常量池原本都落在
   各数据块后面的空洞里（A 族 11..16、B 族 51..56、C 族 71..76），不同核在同一
   地址放不同常量，所以每换一次核主机都得重传常量（LDPC 一迭代 131 次 ≈ 9k 拍）。
   这里把 8 个核的常量池搬到互不重叠的空闲区（32..59 / 96..109），并把微码里
   直接寻址的 LD/ST imm 同步改写。小层 5 个切片核（ldpc6/i0/deg4/deg3/deg5）的
   常量池另搬到 fixed bank1 区 88..123，配合 pe_flip32 模式一张表两 bank 共用。
   配合 hostgen 的常量常驻位图，常量只需传一次。

2. 微码链（``BIG_CHAIN``）：8 个核的微码在 IMEM 里固定区间不重叠，把每个核最后
   一条指令置 jmp 位（bit34）+ jtgt=链上下一个核的起始行，主机一次 ``run_row``
   就能连续跑完 8 个核（首核放在 base row 0，总拍数 454）。各核常量池互不冲突
   且已常驻，所以链内不需要再回主机换常量。

顺序满足数据依赖且首核 base row=0：
    st4_b → st4 → merge_ab → st2_c → merge_abc → ap2_c → ap4 → ap4_b
（st4_b/st4 独立；merge_ab 需 st4+st4_b；merge_abc 需 merge_ab+st2_c；
ap2_c/ap4/ap4_b 在 merge_abc 之后。DEG8 运行期把 merge_ab 的 jmp 目标改到
ap4 跳过 C 块三核：st4_b→st4→merge_ab→ap4→ap4_b = 353 拍，见 DEG8_MEMBERS。）
"""
from __future__ import annotations

import os
import re

# 链顺序（默认 8 核，DEG10 用全链；DEG8 在运行期把 merge_ab 末行的 jmp
# 改到 ap4，跳过 C 块三核 st2_c/merge_abc/ap2_c）：
#   st4_b → st4 → merge_ab → [DEG8 直接 → ap4] / DEG10 → st2_c → merge_abc
#          → ap2_c → ap4 → ap4_b
# 依赖：merge_ab 需 st4+st4_b；merge_abc 需 merge_ab+st2_c；ap2_c/ap4/ap4_b
# 都在 merge_abc 之后（DEG8 时 A/B 合并结果即最终结果）。ap4_b 为链尾。
BIG_CHAIN = [
    "wl_tslice_ldpcst4_b",
    "wl_tslice_ldpcst4",
    "wl_tslice_ldpcmerge_ab",
    "wl_tslice_ldpcst2_c",
    "wl_tslice_ldpcmerge_abc",
    "wl_tslice_ldpcap2_c",
    "wl_tslice_ldpcap4",
    "wl_tslice_ldpcap4_b",
]
# DEG8 5 核链拍数 = 成员行数之和 + 核数（每条核间 jmp 多 1 拍 + 排空）。
# 由 348 + 5 = 353 得出；test_tiled_big_chain.py 会用取指模拟校验。
DEG8_MEMBERS = [
    "wl_tslice_ldpcst4_b",
    "wl_tslice_ldpcst4",
    "wl_tslice_ldpcmerge_ab",
    "wl_tslice_ldpcap4",
    "wl_tslice_ldpcap4_b",
]
CHAIN_NAME = "wl_tslice_ldpcbig"

# ---- P4.1b：BG1/Zc=80 deg19 行两相位微码链（P4.1b-degree20 原型）----
# 5 block x 4 edge 单 bank SPAD 布局（data 0..54），每相位一条链：
#   stats: d19st0..4 -> mg01 -> mg23 -> mg0123 -> mg4（全局 stats 落 data[8..10]）
#   apply: d19ap0..4（读 data[8..10]，写各块 x/msg 槽）
# 两条链各自作为独立 IMEM 段由主机按 chunk 交替装载（行 0 起，行≤512）。
D19_STATS_CHAIN = [
    "wl_tslice_d19st0", "wl_tslice_d19st1", "wl_tslice_d19st2",
    "wl_tslice_d19st3", "wl_tslice_d19st4",
    "wl_tslice_d19mg01", "wl_tslice_d19mg23", "wl_tslice_d19mg0123",
    "wl_tslice_d19mg4",
]
D19_APPLY_CHAIN = [
    "wl_tslice_d19ap0", "wl_tslice_d19ap1", "wl_tslice_d19ap2",
    "wl_tslice_d19ap3", "wl_tslice_d19ap4",
]
EXTRA_CHAINS = [
    ("wl_tslice_d19st", D19_STATS_CHAIN),
    ("wl_tslice_d19ap", D19_APPLY_CHAIN),
]
EXTRA_MEMBERS = set(D19_STATS_CHAIN) | set(D19_APPLY_CHAIN)

# 每内核常量池的新基址（flat SPAD word）。大层双 bank 流水布局：
#   逻辑数据区压缩到 0..28（A 0..10 / B 11..21 / C 22..28），PE 端
#   pe_flip32 模式下整个数据区随 pe_bank_flip 在物理 bank0 0..28 与
#   bank1 64..92 间切换；常量区必须避开这两段且地址 >=32（不参与 flip）：
#   32..59 与 96..109（96..109 与 signpack 常量区重叠，靠 signpack 后
#   清 const 位图、下一迭代大层首层重新上传保证）。
#   总长 42 字。
CONST_RELOC = {
    "wl_tslice_ldpcst4": 32,      # 6 -> 32..37
    "wl_tslice_ldpcap4": 38,      # 6 -> 38..43
    "wl_tslice_ldpcst4_b": 44,    # 6 -> 44..49
    "wl_tslice_ldpcap4_b": 50,    # 6 -> 50..55
    "wl_tslice_ldpcmerge_ab": 56, # 4 -> 56..59
    "wl_tslice_ldpcmerge_abc": 96,# 4 -> 96..99
    "wl_tslice_ldpcst2_c": 100,   # 4 -> 100..103
    "wl_tslice_ldpcap2_c": 104,   # 6 -> 104..109
    # 小层核常量池：全部重定位到 88..123（fixed bank1 地址）。小层改用
    # pe_flip32 模式（只翻数据 0..31），常量在 >=32 不随 bank 翻转，因此
    # 一张表两个 bank 都能读，不再需要 bank1 副本；同时避开各核 spill
    # 33..58。地址范围 88..95 / 96..103 / 104..109 / 110..117 / 118..123。
    # 运行到小层段时大层常量已完成使命（下一迭代首大层桩会重传）。
    "wl_tslice_ldpc6": 88,        # 8 -> 88..95 (原 12..19)
    "wl_tslice_ldpc6_i0": 96,     # 8 -> 96..103 (原 12..19)
    "wl_tslice_ldpc4_i0": 104,    # 6 -> 104..109 (原 10..15)
    "wl_tslice_ldpc3_i0": 110,    # 8 -> 110..117 (原 9..16)
    "wl_tslice_ldpc5_i0": 118,    # 6 -> 118..123 (原 11..16；避开 spill 33..50)
}
# deg19 两相位核常量池：三组共用各自基址（同组核代码模板一致，常量值/偏移
# 必须逐字相同，hostgen 会校验）。P4.1b 优化：迁到 119..123（逻辑 bit6=1，
# 物理 word55..59），并在 bank0/bank1 的 word55..59 各放一份相同副本
# （hostgen 用 upload_bcast local 55 与 119 分别上传）。这样 deg19 数据区
# 0..54 可以按 pe_bank_flip(全范围, flip32=0) 在两个 bank 间交替复用：
#   bank p 的 SPAD 物理布局都是 数据 words0..54 + 常量 words55..59。
# 原 64 基址在双 bank 流水中会与另一 bank 的数据 0..4 撞写，不能复用。
D19_CONST_BASE = 119
for _i in range(5):
    CONST_RELOC["wl_tslice_d19st%d" % _i] = D19_CONST_BASE
    CONST_RELOC["wl_tslice_d19ap%d" % _i] = D19_CONST_BASE
for _n in ("wl_tslice_d19mg01", "wl_tslice_d19mg23", "wl_tslice_d19mg0123",
           "wl_tslice_d19mg4"):
    CONST_RELOC[_n] = D19_CONST_BASE


def _const_raw(lang, a):
    qq = lang.scales.get(a)
    return int(round(lang.consts[a] * (1 << qq))) & 0xFFFFFFFF


def d19_const_table(built):
    """deg19 全部核的共享常量表：按值去重排序（地址 = D19_CONST_BASE + 下标）。"""
    by = {b["name"]: b for b in built}
    vals = set()
    for _m in sorted(EXTRA_MEMBERS):
        if _m not in by:
            continue
        lang = by[_m]["lang"]
        split, span = const_region(lang)
        for j in range(span):
            a = split + j
            if a in lang.consts:
                vals.add(_const_raw(lang, a))
    return sorted(vals)


def _data_reloc(old: int):
    """大层数据区重排：原 A 0..10 / B 40..50 / C 64..70 → 紧凑 0..28。"""
    if 0 <= old <= 10:
        return old
    if 40 <= old <= 50:
        return old - 29
    if 64 <= old <= 70:
        return old - 42
    return None

# 参与常量常驻位图（互不冲突）的切片核。
WHITELIST = set(BIG_CHAIN) | {"wl_tslice_ldpc6"}

# signpack 的输入改用 dpair burst gather 布局（见 _spk_addr）：
#   每个 4 元素组旧地址 4i+b -> b0: bank0 word 2i（兼输出字）、b1: bank1 word 2i、
#   b2: bank0 word 2i+1、b3: bank1 word 2i+1（bank1 即 +64）。
# 数据占 bank0 words0..47 + bank1 words0..47（物理 0..47 / 64..111），原常量池
# 96..109 与数据冲突，迁到 112..125（bank1 words48..61）。
SIGNPACK_CONST_BASE = 112


def _spk_addr(old: int):
    """signpack 地址重定位：数据 0..95 -> 双 bank 布局；常量 96..109 -> +16。"""
    if 0 <= old <= 95:
        i, b = divmod(old, 4)
        if b == 0:
            return 2 * i
        if b == 1:
            return 64 + 2 * i
        if b == 2:
            return 2 * i + 1
        return 64 + 2 * i + 1
    if 96 <= old <= 109:
        return old + 16
    return None

_OP_LD = 0xE
_OP_ST = 0xF


def enabled() -> bool:
    return os.environ.get("CGRACC_TILED_BIG_CHAIN") == "1"


def _sym(name: str) -> str:
    return "".join(c if c.isalnum() else "_" for c in name).lower()


def _even(n: int) -> int:
    return (n + 1) & ~1


def const_region(lang):
    """与 hostgen._layout 同口径计算切片核的 (split, const_span)。

    这些核都是单指针 void 切片核：dyn_end = input_words，split=dyn_end，
    const_span 覆盖 [split, max(consts)+1) 并向偶对齐。
    """
    in_base = min(lang.inputs.values()) if lang.inputs else 0
    dyn_end = in_base
    for k, b in lang.inputs.items():
        dyn_end = max(dyn_end, b + lang.input_words.get(k, 0))
    for k, b in lang.outputs.items():
        dyn_end = max(dyn_end, b + lang.output_words.get(k, 0))
    if lang.scalars:
        dyn_end = max(dyn_end, max(lang.scalars.values()) + 1)
    scratch = getattr(lang, "scratch", None)
    if scratch:
        dyn_end = max(dyn_end, scratch[1])
    split = dyn_end
    in_end = split
    if lang.consts:
        in_end = max(in_end, max(lang.consts) + 1)
    ret = getattr(lang, "ret_addr", None)
    if ret is not None:
        in_end = max(in_end, ret + 1)
    return split, _even(max(in_end, split) - split)


def chain_plan(built, rows_per_bank: int = 512):
    """按 hostgen 的固定基址算法算各内核 (base_row, rows)；返回链信息。

    hostgen.render 的固定基址算法：按 kernels 顺序累加，超过 rows_per_bank
    回绕到 0 行（允许区间重叠 + 冲突掩码）。
    """
    if not enabled():
        return None
    bases = {}
    cur = 0
    for b in built:
        name = b["name"]
        rows = sum(int(p.cycles) for p in b["parts"])
        if cur + rows > rows_per_bank:
            cur = 0
        bases[name] = (cur, rows)
        cur += rows
    if any(m not in bases for m in BIG_CHAIN):
        return None
    # 链周期 = 各核行数之和 + 每核一次跳转气泡。jmp 在阵列里多花 1 拍
    # 取指（跳转行本身执行完再取目标行），8 核链 7 条 jmp 加上最后一拍
    # 排空共需 +len(BIG_CHAIN) 拍；少给会让最后一个核 ap2_c 的尾部指令
    # （行 325..332，C 块 apply 的 ST）被截断，大层最后一列静默不写回。
    total = sum(bases[m][1] for m in BIG_CHAIN) + len(BIG_CHAIN)
    start = bases[BIG_CHAIN[0]][0]
    return {"bases": bases, "total": total, "start": start}


def _patch_prog_block(body: str, units: int, reloc, patches, addr_fn=None,
                      data_reloc=True):
    """改写一个 <sym>_prog 数组块里的 40-bit 字。

    reloc: {old_addr: new_addr} 直接寻址 LD/ST 的 imm 改写；
    patches: {row_index: jtgt_row} 在指定行末加 jmp 位 + jtgt。
    """
    toks = re.findall(r"0x[0-9a-fA-F]+u", body)
    words = [int(t[:-1], 16) for t in toks]
    nrows = len(words) // units
    if len(words) % units:
        raise RuntimeError("prog 字数 %d 不是 PES %d 的整数倍" % (len(words), units))
    for ri in range(nrows):
        base = ri * units
        row0 = words[base]
        for c in range(1, units):
            if words[base + c] != row0:
                raise RuntimeError("prog 第 %d 行各 PE 槽不一致，无法安全改写" % ri)
        w = row0
        op = (w >> 30) & 0xF
        imm = w & 0xFFFF
        if op in (_OP_LD, _OP_ST) and (imm & 0x7800) == 0:
            a = imm & 0x7FF
            new_a = None
            if addr_fn is not None:
                new_a = addr_fn(a)
            elif reloc and a in reloc:
                new_a = reloc[a]
            elif data_reloc:
                nd = _data_reloc(a)
                if nd is not None:
                    new_a = nd
            if new_a is not None and new_a != a:
                w = (w & ~0xFFFF) | (imm - a + new_a)
        if ri in patches:
            tgt = patches[ri]
            if tgt & ~0x7FF:
                raise RuntimeError("jmp 目标越界: %d" % tgt)
            if (w >> 34) & 1:
                raise RuntimeError("第 %d 行已有 jmp，重复打补丁" % ri)
            w = (w & ~(((1 << 11) - 1) << 35)) | ((tgt & 0x7FF) << 35)
            w |= 1 << 34
        for c in range(units):
            words[base + c] = w
    lines = []
    for ri in range(nrows):
        lines.append(",".join("0x%010xu" % w for w in words[ri * units:(ri + 1) * units]) + ",")
    out = "\n".join(lines)
    # 与 emitter 输出布局一致：块头换行后每行一条（行尾逗号），块尾由外层补
    return out


def extra_chain_plan(built):
    """deg19 两相位链的 (members, rows, total, cycles)；内核不齐返回 None。"""
    if not enabled():
        return None
    by = {b["name"]: b for b in built}
    if not EXTRA_MEMBERS.issubset(by):
        return None
    out = {}
    for cname, members in EXTRA_CHAINS:
        rows = [sum(int(p.cycles) for p in by[m]["parts"]) for m in members]
        total = sum(rows)
        out[cname] = {"members": list(members), "rows": rows,
                      "total_rows": total, "cycles": total + len(members)}
    return out


def extra_jmp_targets(built):
    """成员名 -> 链内下一成员起始行（用于末行 jmp 补丁）。"""
    by = {b["name"]: b for b in built}
    tgt = {}
    for _cname, members in EXTRA_CHAINS:
        cum = 0
        for i, m in enumerate(members):
            cum += sum(int(p.cycles) for p in by[m]["parts"])
            if i + 1 < len(members):
                tgt[m] = cum
    return tgt


def patch_kernels_h(text: str, built, chain: bool = True):
    """在 emit 产物 kernels.h 文本上做常量池重定位（以及可选的链 jmp）。"""
    if not enabled():
        return text
    by_name = {b["name"]: b for b in built}
    plan = chain_plan(built)
    if plan is None:
        raise RuntimeError("tiled_big: 大层链内核不齐")
    bases = plan["bases"]
    _extra_tgt = {}
    if all(m in by_name for m in EXTRA_MEMBERS):
        _extra_tgt = extra_jmp_targets(built)
    for name, new_base in CONST_RELOC.items():
        if name not in by_name:
            raise RuntimeError("tiled_big: 缺内核 %s" % name)
        split, span = const_region(by_name[name]["lang"])
        if new_base + span > 128:
            raise RuntimeError("tiled_big: %s 常量池 [%d,%d) 超出 128 字/tile"
                               % (name, new_base, new_base + span))
        if name in EXTRA_MEMBERS:
            _vals = d19_const_table(built)
            _vmap = {v: D19_CONST_BASE + i for i, v in enumerate(_vals)}
            _lang = by_name[name]["lang"]
            reloc = {}
            for j in range(span):
                a = split + j
                if a in _lang.consts:
                    reloc[a] = _vmap[_const_raw(_lang, a)]
        else:
            reloc = {split + j: new_base + j for j in range(span)}
        sym = _sym(name)
        m_pes = re.search(r"#define\s+%s_PES\s+(\d+)" % sym.upper(), text)
        if not m_pes:
            raise RuntimeError("tiled_big: 找不到 %s_PES" % sym)
        units = int(m_pes.group(1))
        m_prog = re.search(
            r"(static const uint64_t %s_prog\[\d+\][^=]*= \{\n)(.*?)(\n\};)"
            % re.escape(sym), text, re.S)
        if not m_prog:
            raise RuntimeError("tiled_big: 找不到 %s_prog" % sym)
        body = m_prog.group(2)
        # 该内核的段行数 / 拍数自检。大层链成员必须单段直线（rows ==
        # cycles），这样最后一行 prog 就是最后执行的一行；小层 deg 特化核
        # 只需 prox 行数等于各段行数之和（可以是多段，不打 jmp 补丁）。
        m_sr = re.search(r"%s_seg_rows\[\d+\]\s*=\s*\{([^}]*)\}" % re.escape(sym), text)
        m_sc = re.search(r"%s_seg_cycles\[\d+\]\s*=\s*\{([^}]*)\}" % re.escape(sym), text)
        if not m_sr or not m_sc:
            raise RuntimeError("tiled_big: 找不到 %s 的段表" % sym)
        seg_rows = [int(x) for x in re.findall(r"\d+", m_sr.group(1))]
        seg_cyc = [int(x) for x in re.findall(r"\d+", m_sc.group(1))]
        nrows = len(re.findall(r"0x[0-9a-fA-F]+u", body)) // units
        patches = {}
        if name in BIG_CHAIN:
            if len(seg_rows) != 1 or seg_rows != seg_cyc:
                raise RuntimeError("tiled_big: %s 不是单段直线核 rows=%s cycles=%s"
                                   % (name, seg_rows, seg_cyc))
            if nrows != seg_rows[0]:
                raise RuntimeError("tiled_big: %s prog 行数 %d != seg_rows %d"
                                   % (name, nrows, seg_rows[0]))
            if nrows != bases[name][1]:
                raise RuntimeError("tiled_big: %s 行数 %d 与链规划 %d 不一致"
                                   % (name, nrows, bases[name][1]))
            if chain:
                idx = BIG_CHAIN.index(name)
                if idx + 1 < len(BIG_CHAIN):
                    nxt = BIG_CHAIN[idx + 1]
                    patches[nrows - 1] = bases[nxt][0]
        else:
            if nrows != sum(seg_rows):
                raise RuntimeError("tiled_big: %s prog 行数 %d != 段行和 %d"
                                   % (name, nrows, sum(seg_rows)))
            if name in _extra_tgt:
                if len(seg_rows) != 1 or seg_rows != seg_cyc:
                    raise RuntimeError("tiled_big: %s 不是单段直线核 rows=%s cycles=%s"
                                       % (name, seg_rows, seg_cyc))
                patches = {nrows - 1: _extra_tgt[name]}
        # 小层特化核的 spill 区（33..50）不是大层数据布局，绝不能走
        # _data_reloc（否则会把 spill 地址 40..46 误映射成 11..17）。
        new_body = _patch_prog_block(body, units, reloc, patches,
                                     data_reloc=(name in BIG_CHAIN))
        text = text[:m_prog.start(2)] + new_body + text[m_prog.end(2):]
    # signpack：输入数据双 bank 重排 + 常量池迁到 112..125。
    if "wl_tslice_signpack" in by_name:
        sym = "wl_tslice_signpack"
        m_pes = re.search(r"#define\s+%s_PES\s+(\d+)" % sym.upper(), text)
        if not m_pes:
            raise RuntimeError("tiled_big: 找不到 signpack_PES")
        units = int(m_pes.group(1))
        m_prog = re.search(
            r"(static const uint64_t %s_prog\[\d+\][^=]*= \{\n)(.*?)(\n\};)"
            % re.escape(sym), text, re.S)
        if not m_prog:
            raise RuntimeError("tiled_big: 找不到 signpack_prog")
        new_body = _patch_prog_block(m_prog.group(2), units, {}, {},
                                     addr_fn=_spk_addr)
        text = text[:m_prog.start(2)] + new_body + text[m_prog.end(2):]
    return text

def add_chain_prog_array(text: str, built) -> str:
    """在 kernels.h 末尾追加合并的大层链微码数组（IMEM 行序，0 填隙）。

    大层链 8 个核在 IMEM 里按 hostgen 固定基址分区散布（0..489 含 388..423
    空洞）。桩一次 ``load_segment_bcast`` 把整段 490 行装进去，省掉 8 次
    装载调用（其中 3 个小核走 MMIO）；空洞行填 0（运行时不会跳进去，
    冲突位图与原逐核装载一致）。
    """
    if not enabled():
        return text
    plan = chain_plan(built)
    if plan is None:
        raise RuntimeError("tiled_big: 大层链内核不齐")
    bases = plan["bases"]
    start = plan["start"]
    end = max(bases[m][0] + bases[m][1] for m in BIG_CHAIN)
    span = end - start
    arr = [0] * span
    for name in BIG_CHAIN:
        sym = _sym(name)
        m = re.search(
            r"static const uint64_t %s_prog_b\[(\d+)\][^=]*=\s*\{(.*?)\};"
            % re.escape(sym), text, re.S)
        if not m:
            raise RuntimeError("tiled_big: 找不到 %s_prog_b" % sym)
        vals = [int(x.rstrip("uUlL"), 16)
                for x in re.findall(r"0x[0-9a-fA-F]+[uUlL]*", m.group(2))]
        base, rows = bases[name]
        if len(vals) != rows or int(m.group(1)) != rows:
            raise RuntimeError("tiled_big: %s prog_b 行数 %d != %d"
                               % (name, len(vals), rows))
        for i, v in enumerate(vals):
            arr[base - start + i] = v
    lines = []
    for i in range(0, span, 8):
        lines.append(",".join("0x%016xu" % v for v in arr[i:i + 8]))
    block = ("static const uint64_t %s_prog_b[%d]\n"
             "    __attribute__((aligned(8))) = {\n%s\n};\n"
             % (CHAIN_NAME, span, ",\n".join(lines)))
    return text + "\n" + block


def add_extra_chain_arrays(text: str, built) -> str:
    """把 deg19 两相位链的成员 prog_b 拼成连续 IMEM 数组（行 0 起）。

    成员装载时整段 load_segment_bcast 到 row 0；成员内 jmp 目标已在
    patch_kernels_h 里按链内相对行号写好。
    """
    if not enabled():
        return text
    plan = extra_chain_plan(built)
    if plan is None:
        return text
    out = text
    for cname, info in plan.items():
        arr = []
        for m in info["members"]:
            sym = _sym(m)
            mm = re.search(
                r"static const uint64_t %s_prog_b\[(\d+)\][^=]*=\s*\{(.*?)\};"
                % re.escape(sym), out, re.S)
            if not mm:
                raise RuntimeError("tiled_big: 找不到 %s_prog_b" % sym)
            vals = [int(x.rstrip("uUlL"), 16)
                    for x in re.findall(r"0x[0-9a-fA-F]+[uUlL]*", mm.group(2))]
            if len(vals) != int(mm.group(1)):
                raise RuntimeError("tiled_big: %s prog_b 行数 %d != %s"
                                   % (sym, len(vals), mm.group(1)))
            arr.extend(vals)
        if len(arr) != info["total_rows"]:
            raise RuntimeError("tiled_big: %s 链行数 %d != %d"
                               % (cname, len(arr), info["total_rows"]))
        lines = []
        for i in range(0, len(arr), 8):
            lines.append(",".join("0x%016xu" % v for v in arr[i:i + 8]))
        out += ("\n\nstatic const uint64_t %s_img[%d]\n"
                "    __attribute__((aligned(8))) = {\n%s\n};\n"
                % (cname, len(arr), ",\n".join(lines)))
    return out
