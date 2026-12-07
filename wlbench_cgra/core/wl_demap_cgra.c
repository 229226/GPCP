/* wl_demap_cgra.c —— 逐符号 max-log LLR 叶核（QPSK/16QAM/64QAM） */
#include "wl_demap_cgra.h"

/* 星座轴电平（Q16）：amp[k] = (2k - (1 << m) + 1) / sqrt(N)，
 * 与 wl_phy.c 的 ph_axis_amp / s_norm 同一套常量。
 */
static const wl_q16 s_axis_qpsk[2] = { -46341, 46341 };
static const wl_q16 s_axis_qam16[4] = {
    -62173, -20724, 20724, 62173
};
static const wl_q16 s_axis_qam64[8] = {
    -70787, -50562, -30337, -10112, 10112, 30337, 50562, 70787
};

/* Gray 反查：s_ginv[m - 1][k] = v 且 v ^ (v >> 1) == k，
 * 与 wl_phy.c 的 s_ginv 同源。 */
static const uint8_t s_ginv[3][8] = {
    { 0, 1, 0, 0, 0, 0, 0, 0 },
    { 0, 1, 3, 2, 0, 0, 0, 0 },
    { 0, 1, 3, 2, 7, 6, 4, 5 }
};

#define WL_DEMAP_ONE     ((wl_q16)65536)          /* 1.0 */
#define WL_DEMAP_LLR_MAX ((wl_q16)(64 << 16))     /* 限幅 ±64 的 Q16 表示 */

/* 单轴 m 比特 LLR：逐 bit 求两类最近星座点的平方距离差，乘 1/sigma2，
 * 限幅 ±64 后按 ×64 定标舍入到 int16。 */
#define WL_DEMAP_AXIS(y, AXIS, M, MB, INV, OUT, BASE)                        \
    do {                                                                     \
        int j;                                                               \
        for (j = 0; j < (MB); j++) {                                         \
            wl_q16 best0 = INT32_MAX;                                        \
            wl_q16 best1 = INT32_MAX;                                        \
            wl_q16 diff, v;                                                  \
            int lv;                                                          \
            for (lv = 0; lv < (M); lv++) {                                   \
                wl_q16 d = (y) - (AXIS)[lv];                                 \
                wl_q16 d2 = wl_q16_mul(d, d);                                \
                if (((s_ginv[(MB) - 1][lv] >> ((MB) - 1 - j)) & 1) == 0) {   \
                    if (d2 < best0) best0 = d2;                              \
                } else {                                                     \
                    if (d2 < best1) best1 = d2;                              \
                }                                                            \
            }                                                                \
            diff = (best1 >= best0) ? (best1 - best0) : -(best0 - best1);    \
            v = wl_q16_mul(diff, (INV));                                     \
            if (v > WL_DEMAP_LLR_MAX) v = WL_DEMAP_LLR_MAX;                  \
            if (v < -WL_DEMAP_LLR_MAX) v = -WL_DEMAP_LLR_MAX;                \
            (OUT)[(BASE) + j] = (v >= 0)                                     \
                ? (int16_t)((v + 512) >> 10)                                 \
                : (int16_t)-(((-v) + 512) >> 10);                            \
        }                                                                    \
    } while (0)

/* 生成一个逐符号入口：I/Q 两轴各 MB 个 LLR，输出顺序与
 * wl_phy_demap 的 k*m + j 布局一致。sigma2 <= 0 时退化为硬判限幅。 */
#define WL_DEMAP_DEFINE(NAME, OUT, AXIS, M, MB)                              \
    void NAME(wl_q16 yr, wl_q16 yi, wl_q16 sigma2, int16_t *OUT)             \
    {                                                                        \
        const wl_q16 inv = (sigma2 > 0)                                      \
            ? wl_q16_div(WL_DEMAP_ONE, sigma2) : INT32_MAX;                  \
        WL_DEMAP_AXIS(yr, AXIS, M, MB, inv, OUT, 0);                         \
        WL_DEMAP_AXIS(yi, AXIS, M, MB, inv, OUT, (MB));                      \
    }

WL_DEMAP_DEFINE(wl_demap_qpsk_sym_cgra, llr2, s_axis_qpsk, 2, 1)
WL_DEMAP_DEFINE(wl_demap_qam16_sym_cgra, llr4, s_axis_qam16, 4, 2)
WL_DEMAP_DEFINE(wl_demap_qam64_sym_cgra, llr6, s_axis_qam64, 8, 3)