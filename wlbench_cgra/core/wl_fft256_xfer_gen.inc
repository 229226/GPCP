/* 生成物：cgracc.xfer_gen 由 xfer 规划自动生成搬运 lane 表与参数宏。勿手改；重生成：
 *   python3 -m cgracc.xfer_gen --out <此文件>
 * 规划：xfer.plan_pairs(fft256_stage1/2/3) + 布局派生 lane 表
 */
#ifndef CGRA_WL_FFT256_XFER_GEN_INC
#define CGRA_WL_FFT256_XFER_GEN_INC

#include <stdint.h>

/* stage1 三搬合并表（data/W spair 8 lane×16 beat + scatter 单拍 16 lane） */
#define WL_FFT256_S1_DATA_LANE_BASE 0u
#define WL_FFT256_S1_DATA_CTRL 0x82000u
#define WL_FFT256_S1_DATA_TILES 16u
#define WL_FFT256_S1_DATA_LANES 8u
#define WL_FFT256_S1_DATA_TSTEP 0u
#define WL_FFT256_S1_DATA_N 8u
#define WL_FFT256_S1_W_LANE_BASE 8u
#define WL_FFT256_S1_W_CTRL 0x82000u
#define WL_FFT256_S1_W_TILES 16u
#define WL_FFT256_S1_W_LANES 8u
#define WL_FFT256_S1_W_TSTEP 0u
#define WL_FFT256_S1_W_N 8u
#define WL_FFT256_S1_SCATTER_LANE_BASE 16u
#define WL_FFT256_S1_SCATTER_CTRL 0x0u
#define WL_FFT256_S1_SCATTER_TILES 16u
#define WL_FFT256_S1_SCATTER_LANES 16u
#define WL_FFT256_S1_SCATTER_TSTEP 4u
#define WL_FFT256_S1_SCATTER_N 16u
#define WL_FFT256_S1_TAB_N 32u
static const uint64_t wl_fft256_s1_tab[32] = {
    /* WL_FFT256_S1_DATA @ lane 0 */
    0x0000000000000000ull,   /* WL_FFT256_S1_DATA[0]: off=0 dst=0 */
    0x0001000000000020ull,   /* WL_FFT256_S1_DATA[1]: off=32 dst=1 */
    0x0002000000000040ull,   /* WL_FFT256_S1_DATA[2]: off=64 dst=2 */
    0x0003000000000060ull,   /* WL_FFT256_S1_DATA[3]: off=96 dst=3 */
    0x0004000000000080ull,   /* WL_FFT256_S1_DATA[4]: off=128 dst=4 */
    0x00050000000000a0ull,   /* WL_FFT256_S1_DATA[5]: off=160 dst=5 */
    0x00060000000000c0ull,   /* WL_FFT256_S1_DATA[6]: off=192 dst=6 */
    0x00070000000000e0ull,   /* WL_FFT256_S1_DATA[7]: off=224 dst=7 */
    /* WL_FFT256_S1_W @ lane 8 */
    0x0000000000000000ull,   /* WL_FFT256_S1_W[0]: off=0 dst=0 */
    0x0001000000000040ull,   /* WL_FFT256_S1_W[1]: off=64 dst=1 */
    0x0002000000000080ull,   /* WL_FFT256_S1_W[2]: off=128 dst=2 */
    0x00030000000000c0ull,   /* WL_FFT256_S1_W[3]: off=192 dst=3 */
    0x0004000000000100ull,   /* WL_FFT256_S1_W[4]: off=256 dst=4 */
    0x0005000000000140ull,   /* WL_FFT256_S1_W[5]: off=320 dst=5 */
    0x0006000000000180ull,   /* WL_FFT256_S1_W[6]: off=384 dst=6 */
    0x00070000000001c0ull,   /* WL_FFT256_S1_W[7]: off=448 dst=7 */
    /* WL_FFT256_S1_SCATTER @ lane 16 */
    0x0008000000000000ull,   /* WL_FFT256_S1_SCATTER[0]: off=0 dst=8 */
    0x0009000000000080ull,   /* WL_FFT256_S1_SCATTER[1]: off=128 dst=9 */
    0x000a000000000100ull,   /* WL_FFT256_S1_SCATTER[2]: off=256 dst=10 */
    0x000b000000000180ull,   /* WL_FFT256_S1_SCATTER[3]: off=384 dst=11 */
    0x000c000000000002ull,   /* WL_FFT256_S1_SCATTER[4]: off=2 dst=12 */
    0x000d000000000082ull,   /* WL_FFT256_S1_SCATTER[5]: off=130 dst=13 */
    0x000e000000000102ull,   /* WL_FFT256_S1_SCATTER[6]: off=258 dst=14 */
    0x000f000000000182ull,   /* WL_FFT256_S1_SCATTER[7]: off=386 dst=15 */
    0x0048000000000001ull,   /* WL_FFT256_S1_SCATTER[8]: off=1 dst=72 */
    0x0049000000000081ull,   /* WL_FFT256_S1_SCATTER[9]: off=129 dst=73 */
    0x004a000000000101ull,   /* WL_FFT256_S1_SCATTER[10]: off=257 dst=74 */
    0x004b000000000181ull,   /* WL_FFT256_S1_SCATTER[11]: off=385 dst=75 */
    0x004c000000000003ull,   /* WL_FFT256_S1_SCATTER[12]: off=3 dst=76 */
    0x004d000000000083ull,   /* WL_FFT256_S1_SCATTER[13]: off=131 dst=77 */
    0x004e000000000103ull,   /* WL_FFT256_S1_SCATTER[14]: off=259 dst=78 */
    0x004f000000000183ull,   /* WL_FFT256_S1_SCATTER[15]: off=387 dst=79 */
};

/* stage2 W 常驻 gather（16 lane 单拍，TILES=8/TSTEP=2） */
#define WL_FFT256_S2_W_LANE_BASE 0u
#define WL_FFT256_S2_W_CTRL 0x0u
#define WL_FFT256_S2_W_TILES 8u
#define WL_FFT256_S2_W_LANES 16u
#define WL_FFT256_S2_W_TSTEP 2u
#define WL_FFT256_S2_W_N 16u
#define WL_FFT256_S2_W_TAB_N 16u
static const uint64_t wl_fft256_s2_w_tab[16] = {
    0x0010000000000000ull,   /* lane 0: off=0 dst=16 */
    0x0011000000000010ull,   /* lane 1: off=16 dst=17 */
    0x0012000000000020ull,   /* lane 2: off=32 dst=18 */
    0x0013000000000030ull,   /* lane 3: off=48 dst=19 */
    0x0014000000000040ull,   /* lane 4: off=64 dst=20 */
    0x0015000000000050ull,   /* lane 5: off=80 dst=21 */
    0x0016000000000060ull,   /* lane 6: off=96 dst=22 */
    0x0017000000000070ull,   /* lane 7: off=112 dst=23 */
    0x0018000000000080ull,   /* lane 8: off=128 dst=24 */
    0x0019000000000090ull,   /* lane 9: off=144 dst=25 */
    0x001a0000000000a0ull,   /* lane 10: off=160 dst=26 */
    0x001b0000000000b0ull,   /* lane 11: off=176 dst=27 */
    0x001c0000000000c0ull,   /* lane 12: off=192 dst=28 */
    0x001d0000000000d0ull,   /* lane 13: off=208 dst=29 */
    0x001e0000000000e0ull,   /* lane 14: off=224 dst=30 */
    0x001f0000000000f0ull,   /* lane 15: off=240 dst=31 */
};

/* stage2 数据 spair（8 lane × 8 beat） */
#define WL_FFT256_S2_SPAIR_LANE_BASE 0u
#define WL_FFT256_S2_SPAIR_CTRL 0x82000u
#define WL_FFT256_S2_SPAIR_TILES 8u
#define WL_FFT256_S2_SPAIR_LANES 8u
#define WL_FFT256_S2_SPAIR_TSTEP 0u
#define WL_FFT256_S2_SPAIR_N 8u
#define WL_FFT256_S2_SPAIR_TAB_N 8u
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

/* stage3 gather/scatter tburst（16 lane × 8 beat） */
#define WL_FFT256_S3_TBURST_LANE_BASE 0u
#define WL_FFT256_S3_TBURST_CTRL 0x102000u
#define WL_FFT256_S3_TBURST_TILES 16u
#define WL_FFT256_S3_TBURST_LANES 16u
#define WL_FFT256_S3_TBURST_TSTEP 8u
#define WL_FFT256_S3_TBURST_N 16u
#define WL_FFT256_S3_TBURST_TAB_N 16u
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

/* stage1 scatter tburst（H-06：16 lane × 2 beat，dstbase=8+2q；布局 b2） */
#define WL_FFT256_S1SCT_LANE_BASE 16u
#define WL_FFT256_S1SCT_CTRL 0x102000u
#define WL_FFT256_S1SCT_TILES 16u
#define WL_FFT256_S1SCT_LANES 16u
#define WL_FFT256_S1SCT_TSTEP 2u
#define WL_FFT256_S1SCT_N 16u
#define WL_FFT256_S1SCT_DSTB0 8u
#define WL_FFT256_S1SCT_DSTB_STEP 2u
#define WL_FFT256_S1SCT_TAB_N 16u
static const uint64_t wl_fft256_s1sct_tab[16] = {
    0x0000000000000000ull,   /* lane 0: off=0 dst=0 */
    0x0000000000000004ull,   /* lane 1: off=4 dst=0 */
    0x0000000000000008ull,   /* lane 2: off=8 dst=0 */
    0x000000000000000cull,   /* lane 3: off=12 dst=0 */
    0x0000000000000010ull,   /* lane 4: off=16 dst=0 */
    0x0000000000000014ull,   /* lane 5: off=20 dst=0 */
    0x0000000000000018ull,   /* lane 6: off=24 dst=0 */
    0x000000000000001cull,   /* lane 7: off=28 dst=0 */
    0x0000000000000020ull,   /* lane 8: off=32 dst=0 */
    0x0000000000000024ull,   /* lane 9: off=36 dst=0 */
    0x0000000000000028ull,   /* lane 10: off=40 dst=0 */
    0x000000000000002cull,   /* lane 11: off=44 dst=0 */
    0x0000000000000030ull,   /* lane 12: off=48 dst=0 */
    0x0000000000000034ull,   /* lane 13: off=52 dst=0 */
    0x0000000000000038ull,   /* lane 14: off=56 dst=0 */
    0x000000000000003cull,   /* lane 15: off=60 dst=0 */
};

#endif /* CGRA_WL_FFT256_XFER_GEN_INC */
