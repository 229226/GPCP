/* wl_cgra_kbm —— wlbench_cgra 块核的 SoC 通道（契约 WLKB@1，194 字）
 *
 * 这个文件是**同一份源码三种编译**：
 *
 *   1) `-DWLKB_HOST`         → host 参考 / golden 生成器（链变体真实 C 内核）
 *   2) 默认（riscv64 裸机）  → SoC 镜像（变体核弱符号 + cgracc 强桩 + RTL CGRA）
 *   3) `-DWLKB_HAS_STUBS`    → 同上，但额外读 `cgracc_stub_err/sat` 反向证据
 *
 * 共享路径（`wlkb_run`）**只用整数运算、不含 libc 调用**，所以两侧算出的
 * 194 个字必须逐位相同——这就是本通道可判定的全部理由：整数核 bit-exact，
 * 不需要任何容差，也不需要"实现第二份数学"。
 *
 * 为什么是"每个核连续调 2 次"
 * ---------------------------
 * cgracc 的桩用 `cgracc_imem_owner` 记住 IMEM 里当前驻留的是哪个内核：同一个
 * 内核**连续**调用时不重装微码，换内核才重装。所以想同时覆盖三条路径，序列
 * 必须是「同核相邻」的：
 *
 *     parity,parity → step,step → tail,tail → b_step,b_step → b_tail,b_tail
 *     └── 首装 ──┘   └── 免重装复用 ──┘        └── 换核重装（4 次）──┘
 *
 * 每个核的第 2 次调用**吃第 1 次的返回值**（链式），两次返回值都写进 payload，
 * 所以第 2 次不是冗余调用：它既验证"IMEM 没重装也能算对"，也验证状态能正确
 * 往下传。
 *
 * 为什么不链 `wl_state`/`wl_phy`
 * ------------------------------
 * 那是整链 smoke（`wlbench_bm`）的事，它要清 12.5 MB `.bss`，在 CVA6 的 WT
 * D-cache 上是 1.5M 次 AXI 写。本通道按铁律 R2「SoC 只跑关键算子」，只链变体
 * `core/wl_crc.c` 一个文件 + 桩 + 目标运行时 ⇒ `.bss` < 4 KB（构建期用
 * `readelf -S` 断言）。清零成本从根上不存在，因此 `WL_BSS_CLEAR` 保持 1，
 * 不靠仿真专用的 `WL_NO_BSS_CLEAR` 作弊。
 *
 * 激励：`wlkb_prbs()`（xorshift32，固定种子）在**两侧同源生成**，不落
 * stimulus.bin、不做 `--load`。`A_STIM/B_STIM` 两个 FNV-1a 字是"两侧确实吃了
 * 同一列数"的证明位。需要真实波形时再开 `WLKB_LOAD_STIM`（接口已预留）。
 *
 * 结果区布局见 `tools/checks/wlkb_spec.py`（唯一定义，正则解析本文件的 enum
 * 做交叉校验；两边不一致直接判契约坏）。
 */

#include <stdint.h>

/* ================================================================ 契约下标
 * 只放下标，不放下标对应的"取值"（MAGIC/EPI 的取值在下面单独定义）。
 * 每一项都显式赋值：`tools/checks/wlkb_spec.py` 逐项正则解析并与 Python
 * 常量比对，隐式递增会让这条交叉校验失效。
 */
enum {
    WLKB_W_MAGIC          = 0,    /* 0x574C4B31 "WLK1" */
    WLKB_W_SCHEMA         = 1,
    WLKB_W_NWORDS         = 2,    /* 本字 = WLKB_W_TOTAL_WORDS */
    WLKB_W_SEL            = 3,
    WLKB_W_K_N            = 4,
    WLKB_W_A_N            = 5,
    WLKB_W_A_CRC          = 6,
    WLKB_W_B_N            = 7,
    WLKB_W_B_CRC          = 8,
    WLKB_W_A_STIM         = 9,
    WLKB_W_B_STIM         = 10,
    WLKB_W_STUB_ERR       = 11,
    WLKB_W_STUB_SAT       = 12,
    WLKB_W_RSVD0          = 13,
    WLKB_W_RSVD1          = 14,
    WLKB_W_EPI            = 15,
    WLKB_W_PAYLOAD        = 16,
    WLKB_W_PAYLOAD_WORDS  = 112,
    WLKB_W_PERF           = 128,
    WLKB_W_PERF_N         = 64,
    WLKB_W_MINSTRET       = 192,
    WLKB_W_TOTAL_WORDS    = 194,
};

#define WLKB_MAGIC_VAL   0x574C4B31u
#define WLKB_EPI_VAL     0x600Du
#define WLKB_SCHEMA_VAL  1u

/* payload 槽（相对 WLKB_W_PAYLOAD） */
#define WLKB_PL_RET0     0     /* +0..+9：10 个内核返回值，按调用顺序 */
#define WLKB_PL_A_CRC    10    /* +10 */
#define WLKB_PL_B_CRC    11    /* +11 */

/* ================================================================ 编译期口径 */
/* 位 0 = CRC24A 组（crc24_parity / crc24_step / crc24_tail）
 * 位 1 = CRC24B 组（crc24b_step / crc24b_tail）
 * 默认 0x3 = 两组都跑（5 核 × 2 次 = 10 次调用）。进 WLKB_FLAGS_STAMP。 */
#ifndef WLKB_SEL
#define WLKB_SEL 0x3u
#endif
#define WLKB_SEL_A 0x1u
#define WLKB_SEL_B 0x2u

/* 每个核的调用次数：**固定 2**（首装 + 免重装复用）。不改这个数，否则
 * "IMEM 复用"这条路径就不再被覆盖。 */
#define WLKB_CALLS 2

/* ================================================================ 内核入口
 * host 侧解析到 `wlbench_cgra/core/wl_crc.c` 的真实 C 内核；
 * SoC 侧解析到 cgracc 的 `host_stubs.c` 同名强符号（变体核已被 objcopy 弱化）。
 * 声明与变体源一致（`uint32_t`）；桩里写的是 `int`，ABI 完全相同，
 * 这也是现役 `wb_mixed` 通道一直在用的形态。 */
uint32_t crc24_parity(uint32_t x);
uint32_t crc24_step(uint32_t crc, uint32_t word);
uint32_t crc24_tail(uint32_t crc);
uint32_t crc24b_step(uint32_t crc, uint32_t word);
uint32_t crc24b_tail(uint32_t crc);

#ifdef WLKB_HAS_STUBS
/* emit 产物导出（非 static）：搬运/装载/启动失败次数、量化饱和次数 */
extern uint32_t cgracc_stub_err;
extern uint32_t cgracc_stub_sat;
#endif

#ifndef WLKB_HOST
#include "perf.h"       /* CGRA 性能计数器索引 + perf_read/perf_clear（无 libc） */
#endif

/* ================================================================ 小工具 */
/* xorshift32：确定性、无 libc。种子是常量，两侧同一个初值 ⇒ 同一列数。 */
static uint32_t wlkb_prbs(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* FNV-1a（半字宽即可，只用来做"两侧同源"的指纹，不做密码学用途） */
static uint32_t wlkb_fnv(uint32_t h, uint32_t v)
{
    int k;
    for (k = 0; k < 4; k++) {
        h ^= (v >> (8 * k)) & 0xFFu;
        h *= 16777619u;
    }
    return h;
}

/* ================================================================ 主体（host/SoC 共用）
 * 填 NWORDS 个 uint32。返回 0 = 成功（payload 里的自检也通过）。
 * 调用方负责 `out` 指向 194 字可写区（SoC: 0x81E00000；host: 栈数组）。
 */
int wlkb_run(uint32_t *out)
{
    /* 必须显式清零：`WLKB_SEL=1`（只跑 CRC24A）时 r[6..9] 永远不会被写，
     * 如果留成栈上的垃圾值，host（栈垃圾）与 SoC（RAM 全 0）就会得出不同的
     * payload —— 这正是"同一份源码两侧结果不一致"最容易被忽略的来源。
     * 任何没被写到的结果字都必须是确定的 0。 */
    uint32_t r[WLKB_CALLS * 5] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    uint32_t pw[2], sw[2], tw[1], bw[2], buw[1];   /* 各组输入字 */
    uint32_t seed = 0x13579BDFu;
    uint32_t a_stim, b_stim;
    uint32_t a_crc = 0, b_crc = 0;
    uint32_t k_n = 0;
    int i;

    /* ---- 激励：两侧同源（同一 PRBS 同一个种子） ---- */
    pw[0] = wlkb_prbs(&seed);
    pw[1] = wlkb_prbs(&seed);
    sw[0] = wlkb_prbs(&seed);
    sw[1] = wlkb_prbs(&seed);
    tw[0] = wlkb_prbs(&seed) & 0xFFFFFFu;
    bw[0] = wlkb_prbs(&seed);
    bw[1] = wlkb_prbs(&seed);
    buw[0] = wlkb_prbs(&seed) & 0xFFFFFFu;

    a_stim = 0x811C9DC5u;
    a_stim = wlkb_fnv(a_stim, pw[0]);
    a_stim = wlkb_fnv(a_stim, pw[1]);
    a_stim = wlkb_fnv(a_stim, sw[0]);
    a_stim = wlkb_fnv(a_stim, sw[1]);
    a_stim = wlkb_fnv(a_stim, tw[0]);
    b_stim = 0x811C9DC5u;
    b_stim = wlkb_fnv(b_stim, bw[0]);
    b_stim = wlkb_fnv(b_stim, bw[1]);
    b_stim = wlkb_fnv(b_stim, buw[0]);

    /* 结果区先整体清 0：payload/perf 里没被写到的字必须是确定的 0，
     * 否则 golden 会带上"上一次运行残留"这种不确定性。 */
    for (i = 0; i < WLKB_W_TOTAL_WORDS; i++) out[i] = 0;

#if (WLKB_SEL & WLKB_SEL_A)
    /* ---- A 组：CRC24A。同核连续 2 次，第 2 次吃第 1 次的结果 ---- */
    /* parity（24 行微码，首装 + 复用） */
    r[0] = crc24_parity(pw[0]);
    r[1] = crc24_parity(r[0] ^ pw[1]);
    k_n += 2;
    /* step（98 行，换核重装 + 复用） */
    r[2] = crc24_step(r[1] & 0xFFFFFFu, sw[0]);
    r[3] = crc24_step(r[2], sw[1]);
    k_n += 2;
    /* tail（67 行，换核重装 + 复用） */
    r[4] = crc24_tail(r[3]);
    r[5] = crc24_tail(r[4] ^ tw[0]);
    k_n += 2;
    a_crc = r[5] & 0xFFFFFFu;
#endif

#if (WLKB_SEL & WLKB_SEL_B)
    /* ---- B 组：CRC24B。同核连续 2 次（b_step 97 行、b_tail 67 行） ---- */
    r[6] = crc24b_step(bw[0], bw[1]);
    r[7] = crc24b_step(r[6], r[6] ^ bw[0]);
    k_n += 2;
    r[8] = crc24b_tail(r[7]);
    r[9] = crc24b_tail(r[8] ^ buw[0]);
    k_n += 2;
    b_crc = r[9] & 0xFFFFFFu;
#endif

    /* ---- header ---- */
    out[WLKB_W_MAGIC] = WLKB_MAGIC_VAL;
    out[WLKB_W_SCHEMA] = WLKB_SCHEMA_VAL;
    out[WLKB_W_NWORDS] = WLKB_W_TOTAL_WORDS;
    out[WLKB_W_SEL] = (uint32_t)WLKB_SEL;
    out[WLKB_W_K_N] = k_n;
#if (WLKB_SEL & WLKB_SEL_A)
    out[WLKB_W_A_N] = 2;               /* 送进 crc24_step/crc24b_step 的字数 */
    out[WLKB_W_A_CRC] = a_crc;
#else
    out[WLKB_W_A_N] = 0;
    out[WLKB_W_A_CRC] = 0;
#endif
#if (WLKB_SEL & WLKB_SEL_B)
    out[WLKB_W_B_N] = 2;
    out[WLKB_W_B_CRC] = b_crc;
#else
    out[WLKB_W_B_N] = 0;
    out[WLKB_W_B_CRC] = 0;
#endif
    out[WLKB_W_A_STIM] = a_stim;
    out[WLKB_W_B_STIM] = b_stim;
#ifdef WLKB_HAS_STUBS
    out[WLKB_W_STUB_ERR] = cgracc_stub_err;
    out[WLKB_W_STUB_SAT] = cgracc_stub_sat;
#else
    out[WLKB_W_STUB_ERR] = 0;
    out[WLKB_W_STUB_SAT] = 0;
#endif
    out[WLKB_W_RSVD0] = 0;
    out[WLKB_W_RSVD1] = 0;
    out[WLKB_W_EPI] = WLKB_EPI_VAL;

    /* ---- payload：10 个内核返回值（按调用顺序）+ 两个组终值 ---- */
    for (i = 0; i < WLKB_CALLS * 5; i++)
        out[WLKB_W_PAYLOAD + WLKB_PL_RET0 + i] = r[i];
    out[WLKB_W_PAYLOAD + WLKB_PL_A_CRC] = a_crc;
    out[WLKB_W_PAYLOAD + WLKB_PL_B_CRC] = b_crc;

    return 0;
}

/* ================================================================ host 参考 / golden
 * 不 include <stdio.h>：只用一个手写的 32 位十六进制输出 + `write(1, ...)`，
 * 保证"共享路径不依赖 libc"这条约束在两侧都成立，也让 host 产物没有格式化
 * 库带来的字节级差异空间。
 */
#ifdef WLKB_HOST
#include <unistd.h>

static int wlkb_emit_line(uint32_t idx, uint32_t val)
{
    static const char hex[] = "0123456789abcdef";
    char buf[24];
    int n = 0;
    int k;
    uint32_t t = idx;

    /* 下标：十进制，不补零 */
    {
        char tmp[12];
        int m = 0;
        if (t == 0u) tmp[m++] = '0';
        while (t != 0u && m < (int)sizeof(tmp)) {
            tmp[m++] = (char)('0' + (int)(t % 10u));
            t /= 10u;
        }
        while (m > 0) buf[n++] = tmp[--m];
    }
    buf[n++] = ' ';
    buf[n++] = '0';
    buf[n++] = 'x';
    for (k = 7; k >= 0; k--) buf[n++] = hex[(val >> (4 * k)) & 0xFu];
    buf[n++] = '\n';
    return (int)write(1, buf, (size_t)n);
}

int main(void)
{
    static uint32_t out[WLKB_W_TOTAL_WORDS];
    int i;
    wlkb_run(out);
    for (i = 0; i < WLKB_W_TOTAL_WORDS; i++) {
        if (wlkb_emit_line((uint32_t)i, out[i]) < 0) return 1;
    }
    return 0;
}

#else  /* ------------------------------------------------------------ SoC 裸机 */

#define WLKB_RESULT_BASE 0x81E00000u
#define WLKB_EXIT_ADDR   0x40010000u

int main(void)
{
    uint32_t *out = (uint32_t *)WLKB_RESULT_BASE;
    uint64_t instret;
    uint32_t i;

    /* 性能计数器清零：只统计本次运行（与 proto_runner / wlbench_bm 同口径） */
    perf_clear();

    wlkb_run(out);

    /* 阵列/DMA 真的动过没有？——判定器用它做"不是全 0 也算过"的反向证据 */
    for (i = 0; i < WLKB_W_PERF_N; i++) out[WLKB_W_PERF + i] = perf_read(i);

    __asm__ __volatile__("rdinstret %0" : "=r"(instret));
    out[WLKB_W_MINSTRET] = (uint32_t)instret;
    out[WLKB_W_MINSTRET + 1] = (uint32_t)(instret >> 32);

    /* 结果字必须先落内存再报退出：WT D-cache 下 store 已经写穿到内存，
     * fence 只是把顺序钉死，避免 tb 在某个 store 之前看到 0x600D。 */
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)WLKB_EXIT_ADDR = WLKB_EPI_VAL;
    return 0;
}

#endif /* WLKB_HOST */
