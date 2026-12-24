/* GPCP SoC — LDPC 分层差分门（tiled CGRA，42 层单层 + 整解码 2 迭代）
 *
 * 背景：2026-12-21 修复的 c=0 msg gather 漏加 lbase 偏移，被 smoke 的
 * 首迭代 zero_msg=1（const-0 广播）掩盖，只有多迭代/非零 msg 才暴露。
 * 本门禁把这两类路径固化成固定回归：
 *
 *   A. 42 层单层差分（L=0..41）
 *      每层填确定性 post/msg（|post|<=10000、|msg|<=4000，保证 |x|<=14000
 *      < 32000，避开 |x|>32000 时“硬件不夹 x / 金版夹 x”的既有语义差异），
 *      跑 RTL 切片核路径 wl_tiled_test_layer（非零 msg，scatter 写回 msg），
 *      与 host 金版 wl_ldpc_layer_L_cgra(scale=49152) 逐字对比 post 与
 *      msg 的层区 [lbase, lbase+80*deg)。
 *      小层前调用 wl_tiled_preheat_small()（等价解码主循环的 small_ready
 *      预热：装 ldpc6 常量/IMEM），大层走 8 核链。
 *
 *   B. 整解码差分（混合 LLR，与 perf/smoke 同源：前 160 打孔、其余 ±1000）
 *      case0: max_iter=1
 *      case1: max_iter=2（非零 msg 迭代，覆盖首迭代掩盖的路径）
 *      case2: 再次 max_iter=1（检查跨调用状态残留：常量位图/掩码/msg）
 *      参考 = 用 host 金版 42 层逐层拼出的 layered 解码（含伴随式提前终止），
 *      逐字对比 post、cw 与迭代数。
 *
 * 结果区（0x81E00000，32-bit words，共 30 字）：
 *   [0]  layers_total      固定 42
 *   [1]  layers_failed     单层失败层数
 *   [2]  first_bad_layer   首个失败层（0xFFFFFFFF = 无）
 *   [3]  first_bad_kind    0 = post，1 = msg
 *   [4]  first_bad_index   全局下标（post 用 j，msg 用 lbase+r*deg+k）
 *   [5]  hw_val / [6] gold_val
 *   [7]  stub_err
 *   [8+7k .. 8+7k+6] 解码 case k：
 *        post_diffs, cw_diffs, it_hw, it_gold, first_post_diff,
 *        neg_hw, neg_gold
 *   [29] 0x600D
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_ldpc.h"
#include "wl_ldpc_cgra.h"

extern int wl_ldpc_decode_cgra_inplace(int32_t *llr, int max_iter, uint8_t *cw);
extern int wl_tiled_layer_desc(int L, int *deg, int *lbase, int *cols, int *shs);
extern void wl_tiled_preheat_small(void);
extern void wl_tiled_test_layer(int L, int32_t *post, int32_t *msg);
extern void cgracc_spad_invalidate(void);
extern uint32_t cgracc_stub_err;

#define RESULT_BASE   0x81E00000u
#define EXIT_ADDR     0x40010000u
#define EXIT_MAGIC    0x600Du
#define NONE_U32      0xFFFFFFFFu
#define LAYER_SCALE   49152   /* WL_LDPC_CGRA_SCALE_Q16 */

static int32_t g_post_hw[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
static int32_t g_msg_hw[WL_LDPC_CGRA_E] __attribute__((aligned(8)));
static int32_t g_post_ref[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
static int32_t g_msg_ref[WL_LDPC_CGRA_E] __attribute__((aligned(8)));
static int32_t g_llr_in[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
static int32_t g_llr[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
static int32_t g_post_hw_save[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
static int32_t g_post_gold[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
static uint8_t g_cw_hw[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
static uint8_t g_cw_gold[WL_LDPC_CGRA_N] __attribute__((aligned(8)));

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

/* host 金版逐层函数分派（与共享构建 wl_ldpc_decode_cgra 的调度逐字一致）。 */
static void golden_layer(int L, int32_t *post, int32_t *msg)
{
    switch (L) {
    case 0:  wl_ldpc_layer_0_cgra(post, msg, LAYER_SCALE); break;
    case 1:  wl_ldpc_layer_1_cgra(post, msg, LAYER_SCALE); break;
    case 2:  wl_ldpc_layer_2_cgra(post, msg, LAYER_SCALE); break;
    case 3:  wl_ldpc_layer_3_cgra(post, msg, LAYER_SCALE); break;
    case 4:  wl_ldpc_layer_4_cgra(post, msg, LAYER_SCALE); break;
    case 5:  wl_ldpc_layer_5_cgra(post, msg, LAYER_SCALE); break;
    case 6:  wl_ldpc_layer_6_cgra(post, msg, LAYER_SCALE); break;
    case 7:  wl_ldpc_layer_7_cgra(post, msg, LAYER_SCALE); break;
    case 8:  wl_ldpc_layer_8_cgra(post, msg, LAYER_SCALE); break;
    case 9:  wl_ldpc_layer_9_cgra(post, msg, LAYER_SCALE); break;
    case 10: wl_ldpc_layer_10_cgra(post, msg, LAYER_SCALE); break;
    case 11: wl_ldpc_layer_11_cgra(post, msg, LAYER_SCALE); break;
    case 12: wl_ldpc_layer_12_cgra(post, msg, LAYER_SCALE); break;
    case 13: wl_ldpc_layer_13_cgra(post, msg, LAYER_SCALE); break;
    case 14: wl_ldpc_layer_14_cgra(post, msg, LAYER_SCALE); break;
    case 15: wl_ldpc_layer_15_cgra(post, msg, LAYER_SCALE); break;
    case 16: wl_ldpc_layer_16_cgra(post, msg, LAYER_SCALE); break;
    case 17: wl_ldpc_layer_17_cgra(post, msg, LAYER_SCALE); break;
    case 18: wl_ldpc_layer_18_cgra(post, msg, LAYER_SCALE); break;
    case 19: wl_ldpc_layer_19_cgra(post, msg, LAYER_SCALE); break;
    case 20: wl_ldpc_layer_20_cgra(post, msg, LAYER_SCALE); break;
    case 21: wl_ldpc_layer_21_cgra(post, msg, LAYER_SCALE); break;
    case 22: wl_ldpc_layer_22_cgra(post, msg, LAYER_SCALE); break;
    case 23: wl_ldpc_layer_23_cgra(post, msg, LAYER_SCALE); break;
    case 24: wl_ldpc_layer_24_cgra(post, msg, LAYER_SCALE); break;
    case 25: wl_ldpc_layer_25_cgra(post, msg, LAYER_SCALE); break;
    case 26: wl_ldpc_layer_26_cgra(post, msg, LAYER_SCALE); break;
    case 27: wl_ldpc_layer_27_cgra(post, msg, LAYER_SCALE); break;
    case 28: wl_ldpc_layer_28_cgra(post, msg, LAYER_SCALE); break;
    case 29: wl_ldpc_layer_29_cgra(post, msg, LAYER_SCALE); break;
    case 30: wl_ldpc_layer_30_cgra(post, msg, LAYER_SCALE); break;
    case 31: wl_ldpc_layer_31_cgra(post, msg, LAYER_SCALE); break;
    case 32: wl_ldpc_layer_32_cgra(post, msg, LAYER_SCALE); break;
    case 33: wl_ldpc_layer_33_cgra(post, msg, LAYER_SCALE); break;
    case 34: wl_ldpc_layer_34_cgra(post, msg, LAYER_SCALE); break;
    case 35: wl_ldpc_layer_35_cgra(post, msg, LAYER_SCALE); break;
    case 36: wl_ldpc_layer_36_cgra(post, msg, LAYER_SCALE); break;
    case 37: wl_ldpc_layer_37_cgra(post, msg, LAYER_SCALE); break;
    case 38: wl_ldpc_layer_38_cgra(post, msg, LAYER_SCALE); break;
    case 39: wl_ldpc_layer_39_cgra(post, msg, LAYER_SCALE); break;
    case 40: wl_ldpc_layer_40_cgra(post, msg, LAYER_SCALE); break;
    case 41: wl_ldpc_layer_41_cgra(post, msg, LAYER_SCALE); break;
    default: break;
    }
}

/* 参考解码：42 层 host 金版 + 首迭代 msg=0 + 伴随式提前终止（同主机调度）。 */
static int golden_decode(const int32_t *llr, int max_iter, uint8_t *cw,
                         int32_t *post_out)
{
    static int32_t msg[WL_LDPC_CGRA_E];
    int it, v, L;

    for (v = 0; v < WL_LDPC_CGRA_N; v++)
        post_out[v] = llr[v];
    for (v = 0; v < WL_LDPC_CGRA_E; v++)
        msg[v] = 0;
    if (max_iter < 1)
        max_iter = 1;
    for (it = 0; it < max_iter; it++) {
        for (L = 0; L < WL_LDPC_CGRA_MB; L++)
            golden_layer(L, post_out, msg);
        for (v = 0; v < WL_LDPC_CGRA_N; v++)
            cw[v] = (uint8_t)(post_out[v] < 0);
        if (it + 1 < max_iter && wl_ldpc_syndrome_ok(WL_LDPC_CGRA_ZC, cw))
            return it + 1;
    }
    return max_iter;
}

/* 整解码用的确定性 LLR（与 perf/smoke 同源：前 160 打孔、其余 ±1000）。 */
static int32_t pat_llr(int j)
{
    return (j < 160) ? 0 : (int32_t)((unsigned)(j * 37) % 2001u) - 1000;
}

static void fill_llr(int32_t *llr)
{
    int i;
    for (i = 0; i < WL_LDPC_CGRA_N; i++)
        llr[i] = pat_llr(i);
}

/* 单层测试输入：无除法（避免 CVA6 上 42 层 × 4160/15760 次整数取模拖慢仿真）。
 * post ∈ [-8192, 8191]、msg ∈ [-4096, 4095] → |x| ≤ 12287 < 32000，
 * 保证与 host 金版在“|x| 是否夹到 32000”上语义一致。 */
static int32_t pat_post(int L, int j)
{
    uint32_t h = ((uint32_t)j * 40503u + (uint32_t)L * 7919u) >> 4;
    return (int32_t)(h & 0x3FFFu) - 8192;
}

static int32_t pat_msg(int L, int j)
{
    uint32_t h = ((uint32_t)j * 2654435761u + (uint32_t)L * 40503u) >> 16;
    return (int32_t)(h & 0x1FFFu) - 4096;
}

/* 单层输入的“预热”与逐层复位：
 *   msg 各层区间 [lbase, lbase+80*deg) 互不重叠（合计 = 15760），所以整表
 *   只需在开头按“所属层”填一次；post 列会跨层复用，每层只复位本层用到的
 *   deg 列（≤800 字）。这样 42 层只需 ~2 万次存储而不是 84 万次（CVA6 是
 *   WT 写穿，每次 CPU store 都是一次 AXI 写，全表逐层重填会把仿真拖到
 *   1600 万拍）。未触及的 post 列保持初值，硬件若错写到别的列也会被发现。 */
/* tiled 切片核路径的边消息布局：按 16 行 chunk 转置为 [chunk][边 k][行 i]，
 * 使每条 AGU lane 的 16 个字在 RAM 中连续（burst gather/scatter）。
 * 下标 = lbase + (r/16)*16*deg + k*16 + (r%16)，其中 j = r*deg + k 为
 * host 金版的自然顺序下标。 */
static int tiled_msg_idx(int lbase, int deg, int j)
{
    int r = j / deg, k = j % deg;
    return lbase + (r / 16) * 16 * deg + k * 16 + (r % 16);
}

static void fill_msg_all(int32_t *msg, int hw)
{
    int L, j;
    for (L = 0; L < WL_LDPC_CGRA_MB; L++) {
        int deg = 0, lbase = 0, cols[10], shs[10];
        (void)wl_tiled_layer_desc(L, &deg, &lbase, cols, shs);
        for (j = 0; j < 80 * deg; j++)
            msg[hw ? tiled_msg_idx(lbase, deg, j) : (lbase + j)] =
                pat_msg(L, j);
    }
    (void)hw;
}

static void fill_post_base(int32_t *post)
{
    int j;
    for (j = 0; j < WL_LDPC_CGRA_N; j++)
        post[j] = pat_post(0, j);
}

int main(void)
{
    uint32_t *res = (uint32_t *)RESULT_BASE;
    int L, j, k, layers_failed = 0;
    uint32_t first_bad_layer = NONE_U32, first_bad_kind = 0;
    uint32_t first_bad_index = 0, first_bad_hw = 0, first_bad_gold = 0;
    int c;

    /* ---------------- A. 42 层单层差分 ---------------- */
    fill_post_base(g_post_hw);
    fill_post_base(g_post_ref);
    fill_msg_all(g_msg_hw, 1);
    fill_msg_all(g_msg_ref, 0);
    for (L = 0; L < WL_LDPC_CGRA_MB; L++) {
        int deg = 0, lbase = 0, cols[10], shs[10];
        int msg_n, post_bad = 0, msg_bad = 0;
        int k, off;

        (void)wl_tiled_layer_desc(L, &deg, &lbase, cols, shs);
        msg_n = 80 * deg;

        /* 复位本层 deg 个 post 列（每列 80 字）为 L 相关图案 */
        for (k = 0; k < deg; k++) {
            const int cb = cols[k] * 80;
            for (off = 0; off < 80; off++) {
                int32_t v = pat_post(L, cb + off);
                g_post_hw[cb + off] = v;
                g_post_ref[cb + off] = v;
            }
        }
        __asm__ __volatile__("fence" ::: "memory");

        if (deg <= 6)
            wl_tiled_preheat_small();
        wl_tiled_test_layer(L, g_post_hw, g_msg_hw);

        golden_layer(L, g_post_ref, g_msg_ref);

        for (j = 0; j < WL_LDPC_CGRA_N; j++) {
            if (g_post_hw[j] != g_post_ref[j]) {
                post_bad++;
                if (layers_failed == 0 && first_bad_layer == NONE_U32) {
                    first_bad_layer = (uint32_t)L;
                    first_bad_kind = 0u;
                    first_bad_index = (uint32_t)j;
                    first_bad_hw = (uint32_t)g_post_hw[j];
                    first_bad_gold = (uint32_t)g_post_ref[j];
                }
            }
        }
        for (j = 0; j < msg_n; j++) {
            int idx = lbase + j;
            int idx_hw = tiled_msg_idx(lbase, deg, j);
            if (g_msg_hw[idx_hw] != g_msg_ref[idx]) {
                msg_bad++;
                if (first_bad_layer == NONE_U32) {
                    first_bad_layer = (uint32_t)L;
                    first_bad_kind = 1u;
                    first_bad_index = (uint32_t)idx;
                    first_bad_hw = (uint32_t)g_msg_hw[idx_hw];
                    first_bad_gold = (uint32_t)g_msg_ref[idx];
                }
            }
        }
        if (post_bad || msg_bad)
            layers_failed++;
    }

    res[0] = (uint32_t)WL_LDPC_CGRA_MB;
    res[1] = (uint32_t)layers_failed;
    res[2] = first_bad_layer;
    res[3] = first_bad_kind;
    res[4] = first_bad_index;
    res[5] = first_bad_hw;
    res[6] = first_bad_gold;
    res[7] = cgracc_stub_err;

    /* ---------------- B. 整解码差分（3 个 case） ----------------
     * 单层测试直接经 AGU/内核改写 SPAD、绕过桩，桩的常量/IMEM 位图不再
     * 可信；按 host_stubs 约定先整体失效，模拟“另一段程序刚跑完”的状态。 */
    cgracc_spad_invalidate();
    fill_llr(g_llr_in);

    for (c = 0; c < 3; c++) {
        const int iters = (c == 1) ? 2 : 1;
        int it_hw, it_gold, post_bad = 0, cw_bad = 0;
        int neg_hw = 0, neg_gold = 0;
        uint32_t first_diff = NONE_U32;
        uint32_t *o = &res[8 + 7 * c];

        for (j = 0; j < WL_LDPC_CGRA_N; j++)
            g_llr[j] = g_llr_in[j];
        __asm__ __volatile__("fence" ::: "memory");
        it_hw = wl_ldpc_decode_cgra_inplace(g_llr, iters, g_cw_hw);
        for (j = 0; j < WL_LDPC_CGRA_N; j++)
            g_post_hw_save[j] = g_llr[j];

        it_gold = golden_decode(g_llr_in, iters, g_cw_gold, g_post_gold);

        for (j = 0; j < WL_LDPC_CGRA_N; j++) {
            if (g_post_hw_save[j] != g_post_gold[j]) {
                post_bad++;
                if (first_diff == NONE_U32)
                    first_diff = (uint32_t)j;
            }
            if (g_cw_hw[j] != g_cw_gold[j])
                cw_bad++;
            if (g_post_hw_save[j] < 0)
                neg_hw++;
            if (g_post_gold[j] < 0)
                neg_gold++;
        }
        o[0] = (uint32_t)post_bad;
        o[1] = (uint32_t)cw_bad;
        o[2] = (uint32_t)it_hw;
        o[3] = (uint32_t)it_gold;
        o[4] = first_diff;
        o[5] = (uint32_t)neg_hw;
        o[6] = (uint32_t)neg_gold;
    }

    res[29] = EXIT_MAGIC;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
