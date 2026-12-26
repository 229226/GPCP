/* G3：纯 CGRA BFP16 等价性自校验（max + apply 两个 tslice 核）。
 * 结果区 @0x81E00000：[0]=MAGIC [1]=fails [2]=passes [3]=first_bad
 *   [4]=batches [5]=EPI [6]=stub_err [7]=stub_sat
 */
#include <stdint.h>
#include "host_stubs.c"
#include "cgracc_target.h"

#define BFP_RESULT_BASE 0x81E00000u
#define BFP_EXIT_ADDR   0x40010000u
#define BFP_MAGIC       0x42465031u   /* "BFP1" */
#define BFP_EPI         0x42465045u   /* "BFPE" */

static uint32_t g_fail, g_pass, g_first, g_got, g_want;
static uint32_t s_rng = 0x12345678u;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static int32_t ref_abs(int32_t v) { return v < 0 ? (int32_t)(0u - (uint32_t)v) : v; }

static int ref_clz(uint32_t x)
{
    int n = 0;
    if (!x) return 32;
    while (!(x & 0x80000000u)) { n++; x <<= 1; }
    return n;
}

/* 参考：wl_tslice_bfp16 原语义；data[16] 输出 bl（与 max 核一致）。 */
static void ref_bfp16(int32_t *d)
{
    int i, mb = 0, bl, sh;
    for (i = 0; i < 16; i++) {
        int32_t a = ref_abs(d[i]);
        if (a > mb) mb = a;
    }
    bl = 32 - ref_clz((uint32_t)mb | 1u);
    sh = bl > 0 ? 13 - bl : 0;
    if (sh >= 0) {
        for (i = 0; i < 16; i++) d[i] = (int32_t)((uint32_t)d[i] << (uint32_t)sh);
    } else {
        int k = -sh;
        for (i = 0; i < 16; i++) d[i] = (d[i] + (1 << (k - 1))) >> k;
    }
    d[16] = bl;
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
    uint32_t *out = (uint32_t *)BFP_RESULT_BASE;
    /* tslice 桩的调用约定：16 个 tile × 18 字/ tile（每 tile 一份相同输入）。 */
    int32_t buf[16 * 18], ref[18];
    int b, i;

    for (b = 0; b < 8; b++) {
        for (i = 0; i < 16 * 18; i++) buf[i] = 0;
        for (i = 0; i < 18; i++) ref[i] = 0;
        for (i = 0; i < 16; i++) {
            uint32_t r = rnd();
            int32_t v = (int32_t)(r & 0x3FFFu) - 8192;  /* [-8192, 8191] */
            ref[i] = v;
        }
        for (i = 0; i < 16; i++)
            for (int t = 0; t < 16; t++) buf[t * 18 + i] = ref[i];
        ref_bfp16(ref);
        wl_tslice_bfp16_max(buf);
        wl_tslice_bfp16_apply(buf);
        for (i = 0; i < 17; i++)
            chk((uint32_t)buf[i], (uint32_t)ref[i],
                (uint32_t)b * 17u + (uint32_t)i);
    }

    out[0] = BFP_MAGIC;
    out[1] = g_fail;
    out[2] = g_pass;
    out[3] = g_first;
    out[4] = 8u;
    out[5] = BFP_EPI;
    out[6] = (uint32_t)cgracc_stub_err;
    out[7] = (uint32_t)cgracc_stub_sat;
    out[8] = g_got;
    out[9] = g_want;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)BFP_EXIT_ADDR = BFP_EPI;
    return 0;
}
