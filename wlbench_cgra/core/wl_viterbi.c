/* wl_viterbi.c —— K=7 软判决 Viterbi：host 参考 + compact 单缓冲 ABI 内核
 *
 * 见 wl_viterbi.h 的语义说明。整文件纯整数，无浮点/无 libc。
 */
#include "wl_internal.h"

#include "wl_viterbi.h"

static uint8_t g_o0[WL_VIT_STATES][2];
static uint8_t g_o1[WL_VIT_STATES][2];
static uint8_t g_nx[WL_VIT_STATES][2];
static int g_ready;

void wl_viterbi_tables(void)
{
    int st, b, i;
    if (g_ready)
        return;
    for (st = 0; st < WL_VIT_STATES; st++) {
        for (b = 0; b < 2; b++) {
            uint32_t reg = ((uint32_t)b << 6) | (uint32_t)st;
            uint32_t p0 = reg & 0x5Bu;
            uint32_t p1 = reg & 0x79u;
            uint32_t v0 = 0, v1 = 0;
            for (i = 0; i < 7; i++) {
                v0 ^= (p0 >> i) & 1u;
                v1 ^= (p1 >> i) & 1u;
            }
            g_o0[st][b] = (uint8_t)v0;
            g_o1[st][b] = (uint8_t)v1;
            g_nx[st][b] = (uint8_t)(((b << 5) | (st >> 1)) & 63);
        }
    }
    g_ready = 1;
}

/* ---------------------------------------------------------------- host 参考 */
int wl_viterbi_ref(const int16_t *llr, int n, uint8_t *out, uint64_t *dec)
{
    int32_t pm[WL_VIT_STATES];
    int32_t npm[WL_VIT_STATES];
    int t, st;

    if (!llr || !out || !dec || n < 0)
        return -1;
    wl_viterbi_tables();

    for (st = 0; st < WL_VIT_STATES; st++)
        pm[st] = (st == 0) ? 0 : WL_VIT_NULL;

    for (t = 0; t < n; t++) {
        int32_t l0 = llr[2 * t];
        int32_t l1 = llr[2 * t + 1];
        uint64_t d = 0;
        for (st = 0; st < WL_VIT_STATES; st++) {
            int b = (st >> 5) & 1;
            int p0 = (st & 31) << 1;
            int p1 = p0 | 1;
            int32_t m0 = pm[p0] + (g_o0[p0][b] ? -l0 : l0) + (g_o1[p0][b] ? -l1 : l1);
            int32_t m1 = pm[p1] + (g_o0[p1][b] ? -l0 : l0) + (g_o1[p1][b] ? -l1 : l1);
            if (m1 > m0) { npm[st] = m1; d |= (uint64_t)1 << st; }
            else         { npm[st] = m0; }
        }
        for (st = 0; st < WL_VIT_STATES; st++)
            pm[st] = npm[st];
        dec[t] = d;
    }

    /* 回溯（串行，留 host） */
    {
        int cur = 0;
        for (t = n - 1; t >= 0; t--) {
            int bit = (cur >> 5) & 1;
            int prev = ((cur & 31) << 1) | (int)((dec[t] >> cur) & 1u);
            out[t] = (uint8_t)bit;
            cur = prev;
        }
    }
    return 0;
}
