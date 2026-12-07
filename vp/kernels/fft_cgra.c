/* vp：把一次 n 点 radix-4 FFT 记成阵列工作量（数值由 wl_fft_cgra 宿主模型给出）。
 *
 * 只在 vp 的 RV 构建里链接；host/SoC 用 wl_phy_fixed.c 的 weak 空实现。
 * 周期口径：每蝶形 29 拍（与 ITER-13/15 的 46,592 蝶形 ~ 1.35M 拍一致）。
 */
#include <stdint.h>

extern void gpcp_vp_account_array(uint32_t cycles, uint32_t runs);

#define CYCLES_PER_BFLY 29u
#define RUN_MAX_CYCLES  512u   /* GPCP 阵列单次 run 上限 */

void wl_fft_cgra_account(int n, int inverse)
{
    uint32_t k4 = 0u, bfly, cyc, runs, m;
    (void)inverse;
    if (n < 4) return;
    for (m = (uint32_t)n; m > 1u; m >>= 2) k4++;
    bfly = (uint32_t)(n / 4) * k4;
    cyc  = bfly * CYCLES_PER_BFLY;
    runs = (cyc + RUN_MAX_CYCLES - 1u) / RUN_MAX_CYCLES;
    gpcp_vp_account_array(cyc, runs);
}