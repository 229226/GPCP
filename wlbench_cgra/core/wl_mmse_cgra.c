/* wl_mmse_cgra.c —— 单抽头 MMSE 均衡叶核实现（C-MMSE@1）
 *
 * 逐 SC：out = y * conj(h) / (|h|^2 + sigma2)
 *   |h|^2      = hr*hr + hi*hi
 *   y*conj(h)  = (yr*hr + yi*hi) + j*(yi*hr - yr*hi)
 * 固定 3276 次循环，全部 Q16 运算经 wl_fixed.h 原语，host/CGRA 逐位一致。
 */
#include "wl_mmse_cgra.h"

void wl_mmse_eq_cgra(const wl_q16 *yr, const wl_q16 *yi,
                     const wl_q16 *hr, const wl_q16 *hi,
                     wl_q16 sigma2, wl_q16 *or_, wl_q16 *oi)
{
    int i;

    for (i = 0; i < WL_MMSE_CGRA_NSC; i++) {
        wl_q16 den = wl_q16_mul(hr[i], hr[i]) + wl_q16_mul(hi[i], hi[i]) + sigma2;
        wl_q16 num_r = wl_q16_mul(yr[i], hr[i]) + wl_q16_mul(yi[i], hi[i]);
        wl_q16 num_i = wl_q16_mul(yi[i], hr[i]) - wl_q16_mul(yr[i], hi[i]);

        or_[i] = wl_q16_div(num_r, den);
        oi[i] = wl_q16_div(num_i, den);
    }
}