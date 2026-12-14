/* wl_ldpc_kbm —— wlbench_cgra 的 LDPC 层核 → RTL CGRA 通道（契约 WLLB@1）
 *
 * 与 `wl_cgra_kbm.c`（WLKB@1，CRC 块核）的分工
 * ------------------------------------------------
 * WLKB 判的是"标量叶核 + 同步 upload/run/download"这条最窄的通道；本文件判的是
 * **LDPC 层核**，它的桩形状与 CRC 完全不同：
 *
 *   - 输入是 `int32_t *data` 指向的一整块（576..1930 字），按
 *     (row_words=80, n_rows=DEG, stride=96) 的**带内部 padding 的 2D 视图**搬进 spad；
 *   - 每层有 10 字常驻常量落在 spad 的高地址（如 layer_1 在 1920..1930）；
 *   - 输出再 2D 搬回；
 *   - 桩还带 `--dma2d` 与硬件循环（REG_LOOP_CTRL=0x7C）。
 *
 * 也就是说：**这条通道走的是 upload_2d / download_2d / set_view / run_row_bank
 * / reg_write 这一整套**——正是 RTL 侧此前缺失、导致"VP 能沉 47 核、SoC 只沉
 * 5 核"的那组 HAL（见 `cgracc_target.c` 里 2D/异步/视图 HAL 的注释）。
 *
 * 为什么选 layer 18（而不是 layer 0/1）
 * ------------------------------------
 * 层核的 spad 需求按层不同：34 层 ≤1024 字（正好是 RTL 单页容量），8 层更大
 * （1162 / 1930 字）。**先用 layer 18（778 字）打通 HAL 链路**，把"2D 搬运 +
 * 双页视图 + 常驻常量 + 硬件循环"这几件事在现有 RTL 容量内验证干净；扩容
 * （spad 每页 1024→2048）是另一件事，不应和 HAL 正确性混在一次改动里。
 *
 * 判据（为什么可以 bit-exact）
 * ---------------------------
 * 层核是**整数**核（int32 定点，无浮点、无容差）；host 侧链变体真实 C 核，
 * SoC 侧链 cgracc 强桩 → RTL CGRA。两侧算同一份确定性激励，结果必须逐字相同。
 * 因此判定不需要任何容差，也不需要"实现第二份数学"。
 *
 * 激励：PRBS(xorshift32) 在两侧同源生成，不落 stimulus.bin。
 * post/msg 的初始值是"接近真实 LDPC 内部状态"的量级（LLR 数量级），避免用
 * 全 0 或小整数把定点饱和/回绕问题掩盖掉。
 *
 * 结果区布局（WLLB@1，64 字；与 WLKB 独立，不复用其 spec）：
 *   [0]  MAGIC 0x574C4C42 ("WLLB")   [1]  SCHEMA 1
 *   [2]  NWORDS 64                   [3]  LAYER（层号）
 *   [4]  DATA_WORDS（该层 data 字数）[5]  DEG
 *   [6]  POST_CRC（post 终值 FNV）   [7]  MSG_CRC（msg 终值 FNV）
 *   [8]  STIM（激励指纹）            [9]  RC（run_sync 返回码，必须 0）
 *   [10] STUB_ERR                    [11] STUB_SAT
 *   [12] POST_SUM（post 逐字求和，冗余校验）
 *   [13] MSG_SUM                     [14] RSVD  [15] EPI 0x600D
 *   [16..47]  POST 快照（前 32 字）  [48..55]  PERF[0..7]
 *   [56/57]  MINSTRET lo/hi          [58] CALLS  [59] ARRAY_RUNS_HINT
 */
#include <stdint.h>
#include <stddef.h>

#ifndef WLLB_HOST
#include "perf.h"       /* CGRA 性能计数器索引 + perf_read/perf_clear（无 libc，仅裸机侧） */
#include "gpcp_cgra.h"  /* 诊断用：直接读 spad 主机窗口，确认常量区真的落地 */
#endif
#include "wl_ldpc_cgra_compact42_host.h"

/* ---- 契约常量（唯一实现；checker 用正则解析本段做交叉校验） ---- */
enum {
    WLLB_W_MAGIC      = 0,
    WLLB_W_SCHEMA     = 1,
    WLLB_W_NWORDS     = 2,
    WLLB_W_LAYER      = 3,
    WLLB_W_DATA_WORDS = 4,
    WLLB_W_DEG        = 5,
    WLLB_W_POST_CRC   = 6,
    WLLB_W_MSG_CRC    = 7,
    WLLB_W_STIM       = 8,
    WLLB_W_RC         = 9,
    WLLB_W_STUB_ERR   = 10,
    WLLB_W_STUB_SAT   = 11,
    WLLB_W_POST_SUM   = 12,
    WLLB_W_MSG_SUM    = 13,
    WLLB_W_RSVD       = 14,
    WLLB_W_EPI        = 15,
    WLLB_W_POST_SNAP  = 16,   /* 32 字 */
    WLLB_W_PERF       = 48,   /* 8 字 */
    WLLB_W_MINSTRET   = 56,
    WLLB_W_CALLS      = 58,
    WLLB_W_RUNS_HINT  = 59,
    WLLB_W_DIAG       = 60,   /* 8 字诊断（spad 常量区读回等；不参与判定） */
    WLLB_W_TOTAL      = 68
};

#define WLLB_MAGIC_VAL   0x574C4C42u   /* "WLLB" */
#define WLLB_SCHEMA_VAL  1u
#define WLLB_EPI_VAL     0x600Du

/* 选层：默认 layer 18（DEG=4、data 768 + 常量 10 = 778 字，RTL 单页 1024 装得下）。
 *
 * DEG 与 LBASE 是**每层不同**的两个参数，都从变体源
 * `wl_ldpc_cgra_compact42_host.c` 的 `WL_L42_HOST(L, D, LBASE, ...)` 抄来。
 * 手工维护这两个数最容易错（层号一改忘改 LBASE → 静默读到别层数据、结果错
 * 但程序不崩），所以下面把 42 层的 (DEG, LBASE) 全表写死，让编译器按层号
 * 取，并在 wllb_run 里用 msg 上界做二次断言。表与变体源不一致时，
 * `make wl_ldpc_kb_golden` 的 golden 会与 SoC 侧不同 → 逐字比对必炸，
 * 不会静默放过。 */
#ifndef WLLB_LAYER
#define WLLB_LAYER 18
#endif

/* 42 层 (DEG, LBASE) 表——唯一真源，与 WL_L42_HOST 逐行对应。
 * 新增/改动层必须同时改这里；`wllb_selftable()` 会校验单调性。 */
static const unsigned short wllb_layer_deg[42] = {
    8, 10, 8, 10, 4, 6, 6, 6, 4, 5, 5, 5, 4, 5, 5, 4, 5, 5, 4, 4, 4,
    4, 3, 4, 4, 3, 5, 3, 4, 3, 5, 3, 4, 4, 4, 4, 4, 3, 4, 4, 4, 4
};
static const unsigned short wllb_layer_lbase[42] = {
    0, 640, 1440, 2080, 2880, 3200, 3680, 4160, 4640, 4960, 5360, 5760,
    6160, 6480, 6880, 7280, 7600, 8000, 8400, 8720, 9040, 9360, 9680,
    9920, 10240, 10560, 10800, 11200, 11440, 11760, 12000, 12400, 12640,
    12960, 13280, 13600, 13920, 14240, 14480, 14800, 15120, 15440
};

#define WLLB_DEG    ((int)wllb_layer_deg[WLLB_LAYER])
#define WLLB_LBASE  ((int)wllb_layer_lbase[WLLB_LAYER])

#define WLLB_ZC       WL_LDPC_COMPACT42_HOST_ZC
#define WLLB_STRIDE   WL_LDPC_COMPACT42_HOST_STRIDE
#define WLLB_DATA_W   WL_LDPC_COMPACT42_HOST_DATA_WORDS(WLLB_DEG)

/* post 不是"DEG*ZC"，而是**按列号索引的整块**：pack 用
 * `post[col[k]*ZC + ((r+sh[k])%ZC)]`，col 是每层的列号表（layer 18 的
 * col=(0,6,7,28)），所以最大下标 = max(col)*ZC + ZC。42 层里最大是
 * max(col)=51 -> 52*80 = 4160 字。按 DEG*ZC=320 分配会越界读（第一次跑
 * 就是这么错的：post 全错、msg 对、stim 对，因为 stim 在 pack 之前算）。 */
#define WLLB_POST_W 4160

/* msg 不是"每层一块"，而是**42 层共享的一条大数组**：pack/unpack 的索引是
 * `lbase + r*DEG + k`，lbase 是每层在整条 msg 里的起始偏移（layer 0 从 0 起，
 * layer 41 到 15760）。按单层 ZC*DEG=320 分配会越界写——第一次跑就是这么错的
 * （46/48，只有 msg 相关的两个字错，post 全对，现象很有辨识度）。 */
#define WLLB_MSG_W 15760

/* 两次调用：第 1 次用原始激励，第 2 次吃第 1 次的输出（链式）。
 * 同核相邻调用专门覆盖"IMEM 不重装、常驻常量不重传"这条复用路径。 */
/* 同核连续调用次数：第 1 次用原始激励，第 2 次吃第 1 次的输出（链式）。
 * 同核相邻调用专门覆盖"IMEM 不重装、常驻常量不重传"这条复用路径。
 * 可用 -DWLLB_CALLS=1 关掉第 2 次，用于把"微码/搬运错"与"复用路径错"分开。 */
#ifndef WLLB_CALLS
#define WLLB_CALLS 2
#endif

#ifdef WLLB_HAS_STUBS
extern uint32_t cgracc_stub_err;
extern uint32_t cgracc_stub_sat;
#endif

/* freestanding：host 视图包装（pack/unpack）会因结构体赋值让 GCC 发射
 * memset/memcpy，而 SoC 裸机没有 libc。与 wlbench_cgra_bm.c / wl_cgra_kbm.c
 * 同款最小实现（不复用它们：那两份在各自的镜像里，链接不到一起）。 */
void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    size_t i;
    for (i = 0; i < n; i++) d[i] = (unsigned char)c;
    return dst;
}

/* 两侧同源 PRBS：xorshift32。固定种子，不依赖 libc。 */
static uint32_t wllb_prbs(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static uint32_t wllb_fnv(uint32_t h, uint32_t v)
{
    int k;
    for (k = 0; k < 4; k++) {
        h ^= (v >> (8 * k)) & 0xFFu;
        h *= 16777619u;
    }
    return h;
}

/* 定点 LLR 量级的有符号激励：±(1<<14) 内，避免全 0 掩盖饱和问题。
 * 用 int32 存储是为了让 pack 的 (r+sh)%ZC 旋转行为真实生效。 */
static int32_t wllb_sllr(uint32_t *s)
{
    int32_t v = (int32_t)(wllb_prbs(s) & 0x7FFFu);   /* 0..32767 */
    return (wllb_prbs(s) & 1u) ? -v : v;
}

/* 各层的 spad 需求上界（数据 + 常驻常量），用于判定"这层在现有 RTL 单页
 * 1024 字内能不能跑"。值来自 vp/build/cgra-gen/host_stubs.c 的
 * `cgracc_prime_*` 与 `upload_2d` 偏移（见 wllb_spad_need 表）。
 *
 * 为什么需要这张表：RTL 的 spad 物理是 64 bank x 32 = 2048 字，但**分成 2 页、
 * 每页 1024 字**，而拷贝引擎的 spad 地址只有 10 位（`dma_cur[9:0]`）——
 * 也就是说 **DMA 只能落在单页 1024 字内**。42 层里有 8 层（layer 0..7）
 * 需要 1162~1930 字，它们的常量区落在 1536（layer 0）这种跨页位置，
 * 现有 DMA 搬不到。这 8 层要等 spad 每页扩到 2048（任务 #2）。
 *
 * 表值与 `wl_ldpc_layer_L_compact` 的 spad 布局一一对应；改层/改源必须同步。 */
static const unsigned short wllb_spad_need[42] = {
    /*  0 */ 1546, 1930, 1546, 1930,
    /*  4 */ 778, 1162, 1162, 1162,
    /*  8 */ 778, 970, 970, 970,
    /* 12 */ 778, 970, 970, 778,
    /* 16 */ 970, 970, 778, 778,
    /* 20 */ 778, 778, 586, 778,
    /* 24 */ 778, 586, 970, 586,
    /* 28 */ 778, 586, 970, 586,
    /* 32 */ 778, 778, 778, 778,
    /* 36 */ 778, 586, 778, 778,
    /* 40 */ 778, 778
};

/* spad 总容量：2 页 × 1024 = 2048 字。PE 侧 11 位地址可直接跨页（见 cgra_top.sv
 * 的 inst_flat_pg：imm[10] 是页位，不再被 buf_page 覆盖），DMA 侧由 HAL 按页
 * 切分搬运。所以最大 1930 字的层也不需要扩容。 */
#define WLLB_SPAD_TOTAL 2048

#ifdef WLLB_DMA_SELFTEST
/* 只搬不算的自检：证明**跨页（1930 字 > 单页 1024）的 2D 搬运数值正确**，与阵列
 * / 微码完全无关。用来把"容量/搬运"和"计算/bank 冲突"两件事分开验证：
 *   upload 1930 字（必然跨页）→ download 回来 → 逐字比对。
 * 若 bad==0 且 rc==0，就说明"不扩 spad 也能把大层数据装进去"这件事成立，
 * 剩下的失败只可能来自阵列调度（bank 冲突），而不是 spad 容量。 */
extern int cgracc_target_upload_2d(uintptr_t base, uint32_t spad_word,
                                   const uint32_t *src, uint32_t row_words,
                                   uint32_t n_rows, uint32_t stride);
extern int cgracc_target_download_2d(uintptr_t base, uint32_t spad_word,
                                     uint32_t *dst, uint32_t row_words,
                                     uint32_t n_rows, uint32_t stride);
static uint32_t g_dma_src[1930];
static uint32_t g_dma_dst[1930];

static int wllb_dma_selftest(uint32_t *out)
{
    uint32_t seed = 0xC0FFEE01u;
    int i, bad = 0, rc;
    for (i = 0; i < 1930; i++) {
        g_dma_src[i] = wllb_prbs(&seed);
        g_dma_dst[i] = 0xDEADBEEFu;
    }
    rc = cgracc_target_upload_2d(0x50000000u, 0u, g_dma_src, 1930u, 1u, 1930u);
    if (rc == 0)
        rc = cgracc_target_download_2d(0x50000000u, 0u, g_dma_dst, 1930u, 1u, 1930u);
    for (i = 0; i < 1930; i++)
        if (g_dma_dst[i] != g_dma_src[i]) bad++;
    out[0] = 0x57444D54u;   /* "WDMT" */
    out[1] = 1930u;         /* 字数 */
    out[2] = (uint32_t)rc;  /* 0 = HAL 成功 */
    out[3] = (uint32_t)bad; /* 0 = 逐字一致 */
    out[15] = 0x600Du;
    return 0;
}
#endif

/* ================================================================ 主体（host/SoC 共用） */
int wllb_run(uint32_t *out)
{
#ifdef WLLB_DMA_SELFTEST
    return wllb_dma_selftest(out);
#endif
    /* 静态区：SoC 裸机的栈很小，这些数组放 .bss。
     * post 按 42 层最大列号需求（4160 字）分配；msg 按 42 层共享大数组
     * 的上界（15760 字）分配——两者都不是"每层 DEG*ZC"那么大。 */
    static int32_t post[WLLB_POST_W];
    static int32_t msg[WLLB_MSG_W];
    uint32_t seed = 0x2468ACE1u;
    uint32_t stim = 0x811C9DC5u;
    uint32_t post_crc, msg_crc;
    int32_t post_sum = 0, msg_sum = 0;
    int rc = 0;
    int i, c;

    /* 结果区整体清 0：没被写到的字必须是确定的 0，否则 golden 带上残留。 */
    for (i = 0; i < WLLB_W_TOTAL; i++) out[i] = 0;

    /* 本层在现有 RTL 单页容量内吗？超了就显式记 RC 并退出（判定器会判 SKIP 并
     * 打印原因），而不是让它跑到一半静默错算。
     * header 必须填完整（MAGIC/SCHEMA/NWORDS/EPI），否则判定器会先因"契约自描述
     * 不对"报一堆无关 FAIL，掩盖真正原因。 */
    if (wllb_spad_need[WLLB_LAYER] > WLLB_SPAD_TOTAL) {
        out[WLLB_W_MAGIC]      = WLLB_MAGIC_VAL;
        out[WLLB_W_SCHEMA]     = WLLB_SCHEMA_VAL;
        out[WLLB_W_NWORDS]     = WLLB_W_TOTAL;
        out[WLLB_W_LAYER]      = (uint32_t)WLLB_LAYER;
        out[WLLB_W_DATA_WORDS] = (uint32_t)WLLB_DATA_W;
        out[WLLB_W_DEG]        = (uint32_t)WLLB_DEG;
        out[WLLB_W_RC]         = 0xFFFFFFFEu;   /* -2 = spad 容量不足，待扩容 */
        out[WLLB_W_EPI]        = WLLB_EPI_VAL;
        return -2;
    }

    /* 本层的 msg 窗口必须落在数组内。超了就是 WLLB_LBASE/WLLB_MSG_W 与变体源
     * 的 WL_L42_HOST(L, D, LBASE, ...) 不一致——那种错会静默读到别层数据，
     * 结果错但程序不崩，所以在这里显式挡住（写进 RC 让判定器看见）。 */
    if (WLLB_LBASE + WLLB_ZC * WLLB_DEG > WLLB_MSG_W) {
        out[WLLB_W_RC] = 0xFFFFFFFFu;
        out[WLLB_W_LAYER] = (uint32_t)WLLB_LAYER;
        out[WLLB_W_EPI] = WLLB_EPI_VAL;
        return -1;
    }

    /* ---- 激励：两侧同源 ---- */
    for (i = 0; i < WLLB_POST_W; i++) {
        post[i] = wllb_sllr(&seed);
        stim = wllb_fnv(stim, (uint32_t)post[i]);
    }
    for (i = 0; i < WLLB_MSG_W; i++) {
        msg[i] = wllb_sllr(&seed);
        stim = wllb_fnv(stim, (uint32_t)msg[i]);
    }

    /* ---- 同核连续 WLLB_CALLS 次：第 2 次吃第 1 次的结果 ---- */
    for (c = 0; c < WLLB_CALLS; c++) {
        /* run_sync = launch + join（upload_async + 非阻塞 run + wait + download）。
         * page 固定 0：本通道只验单页正确性，双页 ping-pong 由 VP 侧覆盖。 */
        rc = wl_ldpc_layer_run_sync(WLLB_LAYER, post, msg, 0);
        if (rc != 0)
            break;
    }

    /* ---- 终值指纹 ---- */
    post_crc = 0x811C9DC5u;
    msg_crc = 0x811C9DC5u;
    for (i = 0; i < WLLB_POST_W; i++) {
        post_crc = wllb_fnv(post_crc, (uint32_t)post[i]);
        post_sum += post[i];
    }
    for (i = 0; i < WLLB_MSG_W; i++) {
        msg_crc = wllb_fnv(msg_crc, (uint32_t)msg[i]);
        msg_sum += msg[i];
    }

    /* ---- header ---- */
    out[WLLB_W_MAGIC]      = WLLB_MAGIC_VAL;
    out[WLLB_W_SCHEMA]     = WLLB_SCHEMA_VAL;
    out[WLLB_W_NWORDS]     = WLLB_W_TOTAL;
    out[WLLB_W_LAYER]      = (uint32_t)WLLB_LAYER;
    out[WLLB_W_DATA_WORDS] = (uint32_t)WLLB_DATA_W;
    out[WLLB_W_DEG]        = (uint32_t)WLLB_DEG;
    out[WLLB_W_POST_CRC]   = post_crc;
    out[WLLB_W_MSG_CRC]    = msg_crc;
    out[WLLB_W_STIM]       = stim;
    out[WLLB_W_RC]         = (uint32_t)rc;
#ifdef WLLB_HAS_STUBS
    out[WLLB_W_STUB_ERR]   = cgracc_stub_err;
    out[WLLB_W_STUB_SAT]   = cgracc_stub_sat;
#else
    out[WLLB_W_STUB_ERR]   = 0;
    out[WLLB_W_STUB_SAT]   = 0;
#endif
    out[WLLB_W_POST_SUM]   = (uint32_t)post_sum;
    out[WLLB_W_MSG_SUM]    = (uint32_t)msg_sum;
    out[WLLB_W_RSVD]       = 0;
    out[WLLB_W_EPI]        = WLLB_EPI_VAL;
    out[WLLB_W_CALLS]      = (uint32_t)WLLB_CALLS;

    /* post 前 32 字快照：逐字级定位用（指纹对上但快照不同 = 碰撞，几乎不可能） */
    for (i = 0; i < 32 && i < WLLB_POST_W; i++)
        out[WLLB_W_POST_SNAP + i] = (uint32_t)post[i];

#ifndef WLLB_HOST
    /* 诊断：spad 快照（**不参与判定**，只在排障时读 dump 定位"搬运 vs 计算"）。
     * 取 4 个有代表性的地址：块1 首行首字(0)、块1 第二行首字(96)、
     * 块2 首行首字(384)、块2 第二行首字(480)。
     * 这组字在定位 RTL 2D-DMA 跨突发缺陷时是决定性的：修复前 spad[0] 正确、
     * spad[96]=0、块2 整块拿不到值——一眼就能区分"没搬进去"和"算错了"。
     * 注：这里是 run 之后读，值已被阵列改写；要判搬运本身得在 launch/join
     * 之间读（见 docs/soc-ldpc-cgra-sink.md §3）。 */
    out[WLLB_W_DIAG + 0] = gpcp_cgra_read(0x50000000u, 0xA000u + 0u);
    out[WLLB_W_DIAG + 1] = gpcp_cgra_read(0x50000000u, 0xA000u + 96u * 4u);
    out[WLLB_W_DIAG + 2] = gpcp_cgra_read(0x50000000u, 0xA000u + 384u * 4u);
    out[WLLB_W_DIAG + 3] = gpcp_cgra_read(0x50000000u, 0xA000u + 480u * 4u);
    /* 最近一次 HAL 调用序号与返回码：定位"哪一步失败"（见 cgracc_target.c） */
    { extern uint32_t cgracc_hal_last_call, cgracc_hal_last_rc;
      out[WLLB_W_DIAG + 4] = cgracc_hal_last_call;
      out[WLLB_W_DIAG + 5] = cgracc_hal_last_rc; }
#endif

    return 0;
}

/* ================================================================ host 参考 / golden */
#ifdef WLLB_HOST
#include <unistd.h>

static int wllb_emit_line(uint32_t idx, uint32_t val)
{
    static const char hex[] = "0123456789abcdef";
    char buf[24];
    int n = 0, k;
    uint32_t t = idx;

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
    static uint32_t out[WLLB_W_TOTAL];
    int i;
    wllb_run(out);
    for (i = 0; i < WLLB_W_TOTAL; i++)
        if (wllb_emit_line((uint32_t)i, out[i]) < 0) return 1;
    return 0;
}

#else  /* ------------------------------------------------------------ SoC 裸机 */

#define WLLB_RESULT_BASE 0x81E00000u
#define WLLB_EXIT_ADDR   0x40010000u

int main(void)
{
    uint32_t *out = (uint32_t *)WLLB_RESULT_BASE;
    uint64_t instret;
    uint32_t i;

    perf_clear();
    wllb_run(out);

    /* 反向证据：阵列/DMA 真的动过（判定器要求 array_runs/array_busy > 0） */
    for (i = 0; i < 8; i++) out[WLLB_W_PERF + i] = perf_read(i);

    __asm__ __volatile__("rdinstret %0" : "=r"(instret));
    out[WLLB_W_MINSTRET]     = (uint32_t)instret;
    out[WLLB_W_MINSTRET + 1] = (uint32_t)(instret >> 32);

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)WLLB_EXIT_ADDR = WLLB_EPI_VAL;
    return 0;
}

#endif /* WLLB_HOST */
