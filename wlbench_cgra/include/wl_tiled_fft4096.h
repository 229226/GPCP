#ifndef WL_TILED_FFT4096_H
#define WL_TILED_FFT4096_H

#include <stdint.h>

/* P4.5: tiled CGRA 4096-point FFT (8^4 radix-8 DIF, 16 tiles, Q15 twiddle).
 *
 * 输入/输出：x[2*i] = re, x[2*i+1] = im（int32，原地）。
 * 输入为自然序；输出为 base-8 位反序（4 位 × 3 bit）：
 *   自然频率 k 的频点 X[k] 位于 x[2*rev8_4(k)] / x[2*rev8_4(k)+1]。
 * 定标：每级 /8（fft8 三级 >>1），4 级共 /4096（与 1/N 归一化一致）；
 *      级间 twiddle 乘 = Q15 舍入 (zr*wr - zi*wi + 16384) >> 15。
 * 依赖：RAM 0x80700000 处已加载 wlbench_cgra/tools/gen_fft4096_tw.py 生成的
 *       fft4096_tw.bin（9344 words）；tiled stubs 含 wl_tslice_fft8_spad /
 *       wl_tslice_cmul16x8_w64hi_spad 与 AGU HAL。
 */
#ifndef WL_FFT4096_TW_ADDR
#define WL_FFT4096_TW_ADDR 0x80700000ul
#endif

void wl_tiled_fft4096(int32_t *x);

/* base-8 digit reversal of a 12-bit index (4096 = 8^4) */
static inline uint32_t wl_fft4096_rev8(uint32_t v)
{
    return ((v & 7u) << 9) | ((v & 0x38u) << 3) | ((v & 0x1C0u) >> 3)
         | ((v & 0xE00u) >> 9);
}

#endif /* WL_TILED_FFT4096_H */
