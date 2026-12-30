/* 生成物：cgracc.xfer_gen 由 xfer 规划自动生成搬运 lane 表与参数宏。勿手改；重生成：
 *   python3 -m cgracc.xfer_gen --out <此文件>
 * 规划：xfer.plan_pairs(fft256_stage2_pairs / fft256_stage3_pairs)
 */
#ifndef CGRA_WL_FFT256_XFER_GEN_INC
#define CGRA_WL_FFT256_XFER_GEN_INC

#include <stdint.h>

/* WL_FFT256_S2_SPAIR — stage2 数据 spair（8 lane × 8 beat）: mode=spair lanes=8 beats=8 ctrl=0x82000 */
#define WL_FFT256_S2_SPAIR_CTRL 0x82000u
#define WL_FFT256_S2_SPAIR_TILES 8u
#define WL_FFT256_S2_SPAIR_LANES 8u
#define WL_FFT256_S2_SPAIR_TSTEP 0u
#define WL_FFT256_S2_SPAIR_N 8u
static const uint64_t wl_fft256_s2_spair_tab[8] = {
    0x0000000000000000ull,   /* lane 0: off=0 dst=0 */
    0x0001000000000010ull,   /* lane 1: off=16 dst=1 */
    0x0002000000000020ull,   /* lane 2: off=32 dst=2 */
    0x0003000000000030ull,   /* lane 3: off=48 dst=3 */
    0x0004000000000040ull,   /* lane 4: off=64 dst=4 */
    0x0005000000000050ull,   /* lane 5: off=80 dst=5 */
    0x0006000000000060ull,   /* lane 6: off=96 dst=6 */
    0x0007000000000070ull,   /* lane 7: off=112 dst=7 */
};

/* WL_FFT256_S3_TBURST — stage3 gather/scatter tburst（16 lane × 8 beat）: mode=tburst lanes=16 beats=8 ctrl=0x102000 */
#define WL_FFT256_S3_TBURST_CTRL 0x102000u
#define WL_FFT256_S3_TBURST_TILES 16u
#define WL_FFT256_S3_TBURST_LANES 16u
#define WL_FFT256_S3_TBURST_TSTEP 8u
#define WL_FFT256_S3_TBURST_N 16u
static const uint64_t wl_fft256_s3_tburst_tab[16] = {
    0x0000000000000000ull,   /* lane 0: off=0 dst=0 */
    0x0000000000000010ull,   /* lane 1: off=16 dst=0 */
    0x0000000000000020ull,   /* lane 2: off=32 dst=0 */
    0x0000000000000030ull,   /* lane 3: off=48 dst=0 */
    0x0000000000000040ull,   /* lane 4: off=64 dst=0 */
    0x0000000000000050ull,   /* lane 5: off=80 dst=0 */
    0x0000000000000060ull,   /* lane 6: off=96 dst=0 */
    0x0000000000000070ull,   /* lane 7: off=112 dst=0 */
    0x0000000000000080ull,   /* lane 8: off=128 dst=0 */
    0x0000000000000090ull,   /* lane 9: off=144 dst=0 */
    0x00000000000000a0ull,   /* lane 10: off=160 dst=0 */
    0x00000000000000b0ull,   /* lane 11: off=176 dst=0 */
    0x00000000000000c0ull,   /* lane 12: off=192 dst=0 */
    0x00000000000000d0ull,   /* lane 13: off=208 dst=0 */
    0x00000000000000e0ull,   /* lane 14: off=224 dst=0 */
    0x00000000000000f0ull,   /* lane 15: off=240 dst=0 */
};

#endif /* CGRA_WL_FFT256_XFER_GEN_INC */
