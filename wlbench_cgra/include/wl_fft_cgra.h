#ifndef WL_FFT_CGRA_H
#define WL_FFT_CGRA_H

/* wl_fft_cgra.h —— 4096 点 FFT/IFFT 固定形状叶核（契约 C-FFT@1）
 *
 * 迭代 radix-2 DIT：主机侧统一入口先做位反转，再按固定顺序调用 12 级原地蝶形。
 * 每级入口 wl_fft_stage_<i>/wl_ifft_stage_<i> 由宏展开为编译期常量循环上界的
 * 纯叶函数，只接受裸指针，twiddle 取自 static const 表，运行期不做三角计算。
 * 逆变换逐级用共轭 twiddle，末级（stage_11）内含 1/N 缩放。
 *
 * 数值单一实现：复数乘走 wl_fixed.h 的 wl_q16_mul，host 与 CGRA 下沉结果逐位一致。
 */
#include <stdint.h>

#include "wl_compat.h"
#include "wl_fixed.h"

WL_EXTERN_C_BEGIN

#define WL_FFT_CGRA_N 4096 /* 固定 4096 点 */

/* 填充/校验内部 twiddle 常量表；幂等、无副作用。消费者先调用一次。 */
void wl_fft_cgra_init(void);

/* 正/逆变换逐级入口，宏生成 i = 0..11。 */
#define WL_FFT_STAGE_DECL(i)                     \
    void wl_fft_stage_##i(wl_q16 *re, wl_q16 *im);    \
    void wl_ifft_stage_##i(wl_q16 *re, wl_q16 *im);

WL_FFT_STAGE_DECL(0)
WL_FFT_STAGE_DECL(1)
WL_FFT_STAGE_DECL(2)
WL_FFT_STAGE_DECL(3)
WL_FFT_STAGE_DECL(4)
WL_FFT_STAGE_DECL(5)
WL_FFT_STAGE_DECL(6)
WL_FFT_STAGE_DECL(7)
WL_FFT_STAGE_DECL(8)
WL_FFT_STAGE_DECL(9)
WL_FFT_STAGE_DECL(10)
WL_FFT_STAGE_DECL(11)

#undef WL_FFT_STAGE_DECL

/* 主机侧统一入口：位反转 + 依次 12 级；主机循环，不下沉。 */
void wl_fft4096_cgra(wl_q16 *re, wl_q16 *im);
void wl_ifft4096_cgra(wl_q16 *re, wl_q16 *im);

WL_EXTERN_C_END

#endif /* WL_FFT_CGRA_H */