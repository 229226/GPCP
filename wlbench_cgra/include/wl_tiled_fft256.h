#ifndef WL_TILED_FFT256_H
#define WL_TILED_FFT256_H

#include <stdint.h>

/* P4.6: tiled CGRA 256-point FFT chain (4x8x8 mixed-radix DIF, 16 tiles).
 *
 * Processes nsym independent 256-point complex symbols in one call:
 *   input : interleaved int32 re/im at td[s*td_stride_words + td_off_words .. +511]
 *           (raw TD samples; stage1 gather reads TD directly and the fft4x2
 *            kernel prescales each input by (x+16)>>5)
 *   output: out[s*512 ..] in mixed-radix digit-reversed order:
 *           natural frequency k -> slot wl_fft256_idx(k)
 *           value = DFT/256 scaled by 1/32 (fixed-point, >> per stage);
 *           X ~ (out << 5), measured max |diff| vs CPU fft256 = 72 LSB.
 * Dependencies: fft256_tw.bin loaded at WL_FFT256_TW_ADDR; tiled stubs with
 *   wl_tslice_fft8 / wl_tslice_cmul16x8 / wl_tslice_fft4x2.
 */
#ifndef WL_FFT256_TW_ADDR
#define WL_FFT256_TW_ADDR 0x80800000ul
#endif

#define WL_FFT256_MAX_SYM 8

void wl_tiled_fft256_chain(const int32_t *td, int td_stride_words,
                           int td_off_words, int nsym, int32_t *out);

/* natural frequency k (0..255) -> digit-reversed storage slot (0..255):
 * k = m0 + 4*m1 + 32*q2 -> slot 64*m0 + 8*m1 + q2 */
static inline uint32_t wl_fft256_idx(uint32_t k)
{
    return ((k & 3u) << 6) | (((k >> 2) & 7u) << 3) | (k >> 5);
}


/* Per-RE word offsets in the 512-word per-symbol output buffer for the 234
 * data subcarriers in -117..117 order (skipping DC), matching the
 * wifi_y[s][idx] ordering of wifi_stages.inc. */
static const uint16_t wl_fft256_yoff[234] = {
    424, 56, 184, 312, 440, 72, 200, 328, 456, 88, 216, 344,
    472, 104, 232, 360, 488, 120, 248, 376, 504, 10, 138, 266,
    394, 26, 154, 282, 410, 42, 170, 298, 426, 58, 186, 314,
    442, 74, 202, 330, 458, 90, 218, 346, 474, 106, 234, 362,
    490, 122, 250, 378, 506, 12, 140, 268, 396, 28, 156, 284,
    412, 44, 172, 300, 428, 60, 188, 316, 444, 76, 204, 332,
    460, 92, 220, 348, 476, 108, 236, 364, 492, 124, 252, 380,
    508, 14, 142, 270, 398, 30, 158, 286, 414, 46, 174, 302,
    430, 62, 190, 318, 446, 78, 206, 334, 462, 94, 222, 350,
    478, 110, 238, 366, 494, 126, 254, 382, 510, 128, 256, 384,
    16, 144, 272, 400, 32, 160, 288, 416, 48, 176, 304, 432,
    64, 192, 320, 448, 80, 208, 336, 464, 96, 224, 352, 480,
    112, 240, 368, 496, 2, 130, 258, 386, 18, 146, 274, 402,
    34, 162, 290, 418, 50, 178, 306, 434, 66, 194, 322, 450,
    82, 210, 338, 466, 98, 226, 354, 482, 114, 242, 370, 498,
    4, 132, 260, 388, 20, 148, 276, 404, 36, 164, 292, 420,
    52, 180, 308, 436, 68, 196, 324, 452, 84, 212, 340, 468,
    100, 228, 356, 484, 116, 244, 372, 500, 6, 134, 262, 390,
    22, 150, 278, 406, 38, 166, 294, 422, 54, 182, 310, 438,
    70, 198, 326, 454, 86, 214
};

#endif /* WL_TILED_FFT256_H */
