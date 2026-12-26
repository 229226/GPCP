/* P3.1 原型自检：64QAM max-log demap 三组 tslice 核（g0/g1/g2，16 tile = 16 SC）。
 * 每核每 tile 输入 4 字（yr, yi, i1=invs>>14, i0=invs&16383）：
 *   g0 → 输出 data[4,5]（跨度 6）；g1 → data[6,7]（跨度 8）；g2 → data[8,9]（跨度 10）。
 * 参考 = wl_phy.c FX 路径 fx_demap_axis3 + fx_llr_d2（int64）逐位一致。
 * 结果区 @0x81E00000：[0]=MAGIC [1]=fails [2]=passes [3]=first_bad
 *   [4]=batches [5]=EPI [6]=stub_err [7]=stub_sat
 * 16 批 × 16 tile × 6 LLR = 1536 个逐字检查。
 */
#include <stdint.h>
#include "host_stubs.c"
#include "cgracc_target.h"

#define DM_RESULT_BASE 0x81E00000u
#define DM_EXIT_ADDR   0x40010000u
#define DM_MAGIC       0x444d3634u   /* "DM64" */
#define DM_EPI         0x444d3645u   /* "DM6E" */

static uint32_t g_fail, g_pass, g_first, g_got, g_want;
static uint32_t s_rng = 0x13579bdfu;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static int32_t ref_d2(int32_t y, int32_t a) { int32_t d = y - a; return d * d; }
static int32_t ref_min2(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t ref_min4(int32_t a, int32_t b, int32_t c, int32_t d)
{ return ref_min2(ref_min2(a, b), ref_min2(c, d)); }

static int32_t ref_llr(int32_t b0, int32_t b1, uint32_t invs)
{
    int64_t diff = (int64_t)b1 - (int64_t)b0;
    int64_t v = (diff * (int64_t)invs +
                 (diff >= 0 ? (1LL << 25) : -(1LL << 25))) >> 26;
    if (v > 4096) v = 4096;
    if (v < -4096) v = -4096;
    return (int32_t)v;
}

/* grp: 0/1/2（与 fx_demap_axis3 相同分组） */
static int32_t ref_grp(int32_t y, uint32_t invs, int grp)
{
    int32_t d0 = ref_d2(y, -4424), d1 = ref_d2(y, -3160);
    int32_t d2 = ref_d2(y, -1896), d3 = ref_d2(y, -632);
    int32_t d4 = ref_d2(y, 632), d5 = ref_d2(y, 1896);
    int32_t d6 = ref_d2(y, 3160), d7 = ref_d2(y, 4424);
    if (grp == 0)
        return ref_llr(ref_min4(d0, d1, d2, d3),
                       ref_min4(d4, d5, d6, d7), invs);
    if (grp == 1)
        return ref_llr(ref_min4(d0, d1, d6, d7),
                       ref_min4(d2, d3, d4, d5), invs);
    return ref_llr(ref_min4(d0, d3, d5, d6),
                   ref_min4(d1, d2, d4, d7), invs);
}

static void chk(uint32_t got, uint32_t want, uint32_t idx)
{
    if (got != want) {
        if (g_fail == 0) { g_first = idx; g_got = got; g_want = want; }
        g_fail++;
    } else {
        g_pass++;
    }
}

int main(void)
{
    uint32_t *out = (uint32_t *)DM_RESULT_BASE;
    int32_t b0[16 * 6], b1[16 * 8], b2[16 * 10];
    int32_t ref[16][6];
    static const uint32_t invs_tbl[8] = {
        1u, 10u, 100u, 1024u, 4096u, 10240u, 65536u, 1u << 28
    };
    int b, t, i;

    for (b = 0; b < 16; b++) {
        for (t = 0; t < 16; t++) {
            uint32_t invs;
            int32_t yr, yi;
            if (b < 8) invs = invs_tbl[(b + t) & 7];
            else invs = 1u + (rnd() & 0x0FFFFFFFu);
            if (b == 0 && t == 0) { yr = 16384; yi = -16384; }
            else if (b == 0 && t == 1) { yr = -16384; yi = 16384; }
            else if (b == 0 && t == 2) { yr = 0; yi = 0; }
            else {
                yr = (int32_t)(rnd() % 32769u) - 16384;
                yi = (int32_t)(rnd() % 32769u) - 16384;
            }
            for (i = 0; i < 6; i++) b0[t * 6 + i] = 0;
            for (i = 0; i < 8; i++) b1[t * 8 + i] = 0;
            for (i = 0; i < 10; i++) b2[t * 10 + i] = 0;
            b0[t * 6 + 0] = yr; b0[t * 6 + 1] = yi;
            b0[t * 6 + 2] = (int32_t)(invs >> 14);
            b0[t * 6 + 3] = (int32_t)(invs & 16383u);
            b1[t * 8 + 0] = yr; b1[t * 8 + 1] = yi;
            b1[t * 8 + 2] = (int32_t)(invs >> 14);
            b1[t * 8 + 3] = (int32_t)(invs & 16383u);
            b2[t * 10 + 0] = yr; b2[t * 10 + 1] = yi;
            b2[t * 10 + 2] = (int32_t)(invs >> 14);
            b2[t * 10 + 3] = (int32_t)(invs & 16383u);
            ref[t][0] = ref_grp(yr, invs, 0);
            ref[t][1] = ref_grp(yi, invs, 0);
            ref[t][2] = ref_grp(yr, invs, 1);
            ref[t][3] = ref_grp(yi, invs, 1);
            ref[t][4] = ref_grp(yr, invs, 2);
            ref[t][5] = ref_grp(yi, invs, 2);
        }
        wl_tslice_demap64_g0(b0);
        wl_tslice_demap64_g1(b1);
        wl_tslice_demap64_g2(b2);
        for (t = 0; t < 16; t++) {
            uint32_t idx0 = (uint32_t)b * 96u + (uint32_t)t * 6u;
            chk((uint32_t)b0[t * 6 + 4], (uint32_t)ref[t][0], idx0 + 0u);
            chk((uint32_t)b0[t * 6 + 5], (uint32_t)ref[t][1], idx0 + 1u);
            chk((uint32_t)b1[t * 8 + 6], (uint32_t)ref[t][2], idx0 + 2u);
            chk((uint32_t)b1[t * 8 + 7], (uint32_t)ref[t][3], idx0 + 3u);
            chk((uint32_t)b2[t * 10 + 8], (uint32_t)ref[t][4], idx0 + 4u);
            chk((uint32_t)b2[t * 10 + 9], (uint32_t)ref[t][5], idx0 + 5u);
        }
    }

    out[0] = DM_MAGIC;
    out[1] = g_fail;
    out[2] = g_pass;
    out[3] = g_first;
    out[4] = 16u;
    out[5] = DM_EPI;
    out[6] = (uint32_t)cgracc_stub_err;
    out[7] = (uint32_t)cgracc_stub_sat;
    out[8] = g_got;
    out[9] = g_want;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)DM_EXIT_ADDR = DM_EPI;
    return 0;
}
