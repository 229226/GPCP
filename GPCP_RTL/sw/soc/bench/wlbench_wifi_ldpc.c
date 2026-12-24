/* GPCP SoC — WiFi LDPC（N648_R12, Z=27）tiled 差分门
 *
 *   A. 24 组单组差分（组 = 层 L 的行区间 [row0, row0+tiles)）
 *      每组填确定性 post/msg（|post|<=10000、|msg|<=4000），跑 tiled 路径
 *      wl_wifi_test_group(g)（单组 gather+内核+scatter），与 host 金版
 *      wl_wifi_layer_L 的层内更新逐字对比 post（被该组触碰的变量）与 msg
 *      （该组行区间的 msg 段）。
 *
 *   B. 整解码差分
 *      金标准 = wl_wifi_decode_layers（host 宏版），硬件 = 
 *      wl_wifi_decode_cgra_tiled，逐字对比 post、cw 与迭代数。
 *
 * 结果区（0x81E00000，32-bit words）：
 *   [0]  groups_total      固定 24
 *   [1]  groups_failed
 *   [2]  first_bad_group   0xFFFFFFFF = 无
 *   [3]  first_bad_kind    0 = post, 1 = msg
 *   [4]  first_bad_index
 *   [5]  hw_val / [6] gold_val
 *   [7]  stub_err
 *   [8+4k .. ] 解码 case k: post_diffs, cw_diffs, it_hw, it_gold
 *   [20] 0x600D
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "wl_compat.h"
#include "wl_wifi_ldpc.h"
#include "wl_wifi_lanes.h"

extern uint32_t cgracc_stub_err;

#define RESULT_BASE   0x81E00000u
#define EXIT_ADDR     0x40010000u
#define EXIT_MAGIC    0x600Du
#define NONE_U32      0xFFFFFFFFu

#define WW_N   WL_WIFI_N
#define WW_E   WL_WIFI_E
#define WW_MB  WL_WIFI_MB
#define WW_ZC  WL_WIFI_ZC

static int32_t g_post_hw[WW_N] __attribute__((aligned(8)));
static int32_t g_msg_hw[WL_WIFI_MSG_WORDS] __attribute__((aligned(8)));
static int32_t g_post_ref[WW_N] __attribute__((aligned(8)));
static int32_t g_msg_ref[WW_E] __attribute__((aligned(8)));
static int32_t g_llr_hw[WW_N] __attribute__((aligned(8)));
static int32_t g_llr_ref[WW_N] __attribute__((aligned(8)));
static uint8_t g_cw_hw[WW_N];
static uint8_t g_cw_ref[WW_N];

/* 层元数据与 lane 表同在生成的 wl_wifi_lanes.h（static 数组，bench 直接
 * 包含同一份头，不再依赖驱动侧转出的 pub 别名）。 */

static uint32_t rs = 77u;
static uint32_t rnd(void)
{
    rs ^= rs << 13;
    rs ^= rs >> 17;
    rs ^= rs << 5;
    return rs;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

/* tiled 转置 msg 下标：[layer][chunk][k][i]（chunk = 16 行，行 16..26 在
 * chunk1 的 i=0..10，i=11..15 是 pad）。 */
static inline int wifi_msg_tidx(int lbase_t, int deg, int row, int k)
{
    return lbase_t + (row / 16) * 16 * deg + k * 16 + (row % 16);
}

int main(void)
{
    volatile uint32_t *res = (volatile uint32_t *)RESULT_BASE;
    uint32_t w = 0;
    int groups_failed = 0;
    uint32_t first_bad_group = NONE_U32;
    uint32_t first_bad_kind = 0, first_bad_index = 0;
    int32_t first_hw = 0, first_gold = 0;

    /* ---- A（修正口径）：12 层整层差分（硬件 2 组连续 vs 金版整层）---- */
    wl_wifi_preheat();     /* 常量/IMEM 装载 + DEG8 链 patch */
    groups_failed = 0;
    first_bad_group = NONE_U32;
    for (int L = 0; L < WW_MB; L++) {
        int bad = 0;
        uint32_t bad_kind = 0, bad_idx = 0;
        int32_t bad_hw = 0, bad_gold = 0;

        rs = 900u + (uint32_t)L * 17u;
        for (int i = 0; i < WW_N; i++) {
            g_post_hw[i] = (int32_t)(rnd() % 20001u) - 10000;
            g_post_ref[i] = g_post_hw[i];
        }
        /* 金标准 msg 是自然序；硬件 msg 是转置序（每层独立区域），
         * 按层把随机值映射进硬件缓冲（pad 位置清零）。 */
        for (int i = 0; i < WL_WIFI_MSG_WORDS; i++)
            g_msg_hw[i] = 0;
        for (int L2 = 0; L2 < WW_MB; L2++) {
            int deg2 = wl_wifi_layer_deg[L2];
            int bt = wl_wifi_layer_lbase[L2];
            int bn = wl_wifi_layer_lbase_nat[L2];
            for (int row = 0; row < WW_ZC; row++) {
                for (int k = 0; k < deg2; k++) {
                    int32_t v = (int32_t)(rnd() % 8001u) - 4000;
                    g_msg_ref[bn + row * deg2 + k] = v;
                    g_msg_hw[wifi_msg_tidx(bt, deg2, row, k)] = v;
                }
            }
        }

        /* 硬件：层 L 的两组（g = 2L 行 0..15、g = 2L+1 行 16..26；后者
         * 由描述符/生成器给出）。 */
        {
            int gbase = 2 * L;
            wl_wifi_test_group(gbase, g_post_hw, g_msg_hw);
            wl_wifi_test_group(gbase + 1, g_post_hw, g_msg_hw);
        }

        /* 金标准：整层宏版。 */
        wl_wifi_layers[L](g_post_ref, g_msg_ref);

        /* 对比整层 post（648）+ 该层 msg（硬件转置 vs 金标准自然序）。 */
        uint32_t lbase = (uint32_t)wl_wifi_layer_lbase[L];
        uint32_t lbase_nat = (uint32_t)wl_wifi_layer_lbase_nat[L];
        int deg_l = wl_wifi_layer_deg[L];
        for (int i = 0; i < WW_N; i++) {
            if (g_post_hw[i] != g_post_ref[i]) {
                bad = 1; bad_kind = 0; bad_idx = (uint32_t)i;
                bad_hw = g_post_hw[i]; bad_gold = g_post_ref[i];
                break;
            }
        }
        if (!bad) {
            for (int row = 0; row < WW_ZC && !bad; row++) {
                for (int k = 0; k < deg_l; k++) {
                    int hidx = wifi_msg_tidx((int)lbase, deg_l, row, k);
                    int nidx = (int)lbase_nat + row * deg_l + k;
                    if (g_msg_hw[hidx] != g_msg_ref[nidx]) {
                        bad = 1; bad_kind = 1; bad_idx = (uint32_t)nidx;
                        bad_hw = g_msg_hw[hidx];
                        bad_gold = g_msg_ref[nidx];
                        break;
                    }
                }
            }
        }
        if (bad) {
            if (groups_failed == 0) {
                first_bad_group = (uint32_t)L;
                first_bad_kind = bad_kind;
                first_bad_index = bad_idx;
                first_hw = bad_hw;
                first_gold = bad_gold;
            }
            groups_failed++;
        }
    }

    /* ---- B. 整解码差分（确定性 LLR，max_iter 1/2/3）---- */
    uint32_t dec_fail = 0;
    for (int cs = 0; cs < 3; cs++) {
        int it_hw, it_ref;
        wl_wifi_test_llr(1234u + (uint32_t)cs, g_llr_hw);
        wl_wifi_test_llr(1234u + (uint32_t)cs, g_llr_ref);
        it_hw = wl_wifi_decode_cgra_tiled(g_llr_hw, cs + 1, g_cw_hw);
        it_ref = wl_wifi_decode_layers(g_llr_ref, cs + 1, g_cw_ref);
        uint32_t pd = 0, cd = 0;
        for (int i = 0; i < WW_N; i++) {
            if (g_llr_hw[i] != g_llr_ref[i]) pd++;
            if (g_cw_hw[i] != g_cw_ref[i]) cd++;
        }
        res[8 + 4 * (uint32_t)cs + 0] = pd;
        res[8 + 4 * (uint32_t)cs + 1] = cd;
        res[8 + 4 * (uint32_t)cs + 2] = (uint32_t)it_hw;
        res[8 + 4 * (uint32_t)cs + 3] = (uint32_t)it_ref;
        if (pd || cd || it_hw != it_ref)
            dec_fail++;
    }

    res[w++] = (uint32_t)WW_MB;         /* [0] 整层差分层数 */
    res[w++] = (uint32_t)groups_failed; /* [1] */
    res[w++] = first_bad_group;         /* [2] */
    res[w++] = first_bad_kind;          /* [3] */
    res[w++] = first_bad_index;         /* [4] */
    res[w++] = (uint32_t)first_hw;      /* [5] */
    res[w++] = (uint32_t)first_gold;    /* [6] */
    res[w++] = cgracc_stub_err;         /* [7] */
    /* [8..19] 解码 case 0..2（上面已写） */
    w = 20;
    res[w] = EXIT_MAGIC;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
