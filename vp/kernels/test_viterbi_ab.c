/* ph_viterbi 的定格对拍：CPU 参考实现 vs CGRA 强符号实现。
 *
 * 参考实现逐字复制自 wlbench/src/wl_phy.c（含 ph_trellis 的生成方式），
 * 覆盖不同帧长 n（1..1200）与随机 LLR，验证「任意 n 都逐位一致」，
 * 而不只是 wlbench 用到的那一种帧长。
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "wl_phy.h"

/* ---- 参考实现（与 wl_phy.c 相同算法） ---- */
static uint8_t r_o0[64][2], r_o1[64][2];

static void ref_trellis(void)
{
    static int ready;
    int s, b;
    if (ready) return;
    for (s = 0; s < 64; s++) {
        for (b = 0; b < 2; b++) {
            uint32_t reg = ((uint32_t)b << 6) | (uint32_t)s;
            uint32_t p0 = reg & 0x5Bu;
            uint32_t p1 = reg & 0x79u;
            uint32_t v0 = 0, v1 = 0;
            int i;
            for (i = 0; i < 7; i++) {
                v0 ^= (p0 >> i) & 1u;
                v1 ^= (p1 >> i) & 1u;
            }
            r_o0[s][b] = (uint8_t)v0;
            r_o1[s][b] = (uint8_t)v1;
        }
    }
    ready = 1;
}

static void ref_viterbi(const int16_t *llr, int n, uint8_t *out, uint64_t *dec)
{
    int32_t pm[64], npm[64];
    int t, s;

    ref_trellis();
    for (s = 0; s < 64; s++) pm[s] = (s == 0) ? 0 : -1000000000;

    for (t = 0; t < n; t++) {
        int32_t l0 = llr[2 * t];
        int32_t l1 = llr[2 * t + 1];
        uint64_t d = 0;
        for (s = 0; s < 64; s++) {
            int b = (s >> 5) & 1;
            int p0 = (s & 31) << 1;
            int p1 = p0 | 1;
            int32_t m0 = pm[p0] + (r_o0[p0][b] ? -l0 : l0) + (r_o1[p0][b] ? -l1 : l1);
            int32_t m1 = pm[p1] + (r_o0[p1][b] ? -l0 : l0) + (r_o1[p1][b] ? -l1 : l1);
            if (m1 > m0) { npm[s] = m1; d |= (uint64_t)1 << s; }
            else         { npm[s] = m0; }
        }
        for (s = 0; s < 64; s++) pm[s] = npm[s];
        dec[t] = d;
    }

    {
        int cur = 0;
        for (t = n - 1; t >= 0; t--) {
            int bit = (cur >> 5) & 1;
            int prev = ((cur & 31) << 1) | (int)((dec[t] >> cur) & 1u);
            out[t] = (uint8_t)bit;
            cur = prev;
        }
    }
}

/* ---- 被测实现（viterbi_cgra.c 提供的强符号） ---- */
extern void ph_viterbi(const int16_t *llr, int n, uint8_t *out, wl_phy_ctx *p);

extern void gpcp_vp_reset(void);
extern unsigned gpcp_vp_errors(void);
extern uint64_t gpcp_vp_cycles(void);
extern uint32_t gpcp_vp_perf(uint32_t);

#define MAXN 1200
static int16_t llr[2 * MAXN];
static uint8_t out_ref[MAXN], out_hw[MAXN];
static uint64_t dec_ref[MAXN];
static wl_phy_ctx ctx;

static uint32_t rng_state = 12345u;
static uint32_t rnd(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return (rng_state >> 8) & 0xFFFFFFu;
}

int main(void)
{
    static const int lens[] = {1, 2, 6, 7, 64, 200, 511, 512, 900, 1194, 1200};
    uint32_t total_bad = 0, i, k;

    gpcp_vp_reset();

    for (k = 0; k < sizeof(lens) / sizeof(lens[0]); k++) {
        int n = lens[k];
        uint32_t bad_dec = 0, bad_out = 0;

        for (i = 0; i < (uint32_t)(2 * n); i++)
            llr[i] = (int16_t)((int)(rnd() % 801u) - 400);

        memset(&ctx, 0, sizeof ctx);
        ref_viterbi(llr, n, out_ref, dec_ref);

        memset(&ctx, 0, sizeof ctx);
        ph_viterbi(llr, n, out_hw, &ctx);

        for (i = 0; i < (uint32_t)n; i++) {
            if (ctx.dec[i] != dec_ref[i]) bad_dec++;
            if (out_hw[i] != out_ref[i]) bad_out++;
        }
        total_bad += bad_dec + bad_out;
        printf("n=%5d  dec差异 %u  out差异 %u  %s\n",
               n, bad_dec, bad_out, (bad_dec | bad_out) ? "**FAIL**" : "一致");
    }

    printf("---- 合计差异 %u 处，HAL errors %u ----\n", total_bad, gpcp_vp_errors());
    printf("阵列忙 %u 拍 / 运行 %u 次 / 总周期 %llu\n",
           gpcp_vp_perf(1), gpcp_vp_perf(2),
           (unsigned long long)gpcp_vp_cycles());
    return total_bad ? 1 : 0;
}
