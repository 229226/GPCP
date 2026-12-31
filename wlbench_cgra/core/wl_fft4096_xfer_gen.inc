/* 生成物：cgracc.fft4096_xfer 从 LevelSpec 自动生成，勿手改。
 * 重生成：
 *   python3 -m cgracc.fft4096_xfer --out wlbench_cgra/core/wl_fft4096_xfer_gen.inc
 *
 * 每 level 的 data lane 表/形状由 cgracc.xfer.plan_pairs 规划（L0-L2 spair、
 * L3 tburst）；W 表由 level spec 生成（wr/wi 各 8 lane 单拍）。
 */

#ifndef WL_FFT4096_XFER_GEN_INC
#define WL_FFT4096_XFER_GEN_INC

#define FFT4096_XFER_NLEVEL 4


typedef struct {
    unsigned          lanes;      /* 每 run lane 数（data） */
    unsigned          tiles;      /* tile 数 = beats（spair）/ shine */
    unsigned          tstep;      /* spair 0；tburst = beats */
    unsigned          ctrl;       /* CTRL[13]|SPAIR/TBURST */
    const uint64_t   *data_tab;
    unsigned          w_lanes;
    unsigned          w_tiles;
    unsigned          w_tstep;
    unsigned          w_ctrl;     /* W 的 CTRL（spair）或 0（旧单拍） */
    unsigned          w_base;     /* W-spair 区起始 word（tw 表内） */
    const uint64_t   *w_tab;      /* NULL = 本 level 无 W */
} fft4096_xfer_desc_t;

/* L0: L=4096 M=512 groups=1 tiles=16 → spair 8 lanes × 16 beats */
static const uint64_t fft4096_xfer_data_l0[8] = {
    0x0000000000000000ULL, 0x0001000000000400ULL, 0x0002000000000800ULL, 0x0003000000000c00ULL,
    0x0004000000001000ULL, 0x0005000000001400ULL, 0x0006000000001800ULL, 0x0007000000001c00ULL
};
static const uint64_t fft4096_xfer_w_l0[8] = {
    0x0008000000000000ULL, 0x0009000000000400ULL, 0x000a000000000800ULL, 0x000b000000000c00ULL,
    0x000c000000001000ULL, 0x000d000000001400ULL, 0x000e000000001800ULL, 0x000f000000001c00ULL
};

/* L1: L=512 M=64 groups=8 tiles=16 → spair 8 lanes × 16 beats */
static const uint64_t fft4096_xfer_data_l1[8] = {
    0x0000000000000000ULL, 0x0001000000000080ULL, 0x0002000000000100ULL, 0x0003000000000180ULL,
    0x0004000000000200ULL, 0x0005000000000280ULL, 0x0006000000000300ULL, 0x0007000000000380ULL
};
static const uint64_t fft4096_xfer_w_l1[8] = {
    0x0008000000000000ULL, 0x0009000000000080ULL, 0x000a000000000100ULL, 0x000b000000000180ULL,
    0x000c000000000200ULL, 0x000d000000000280ULL, 0x000e000000000300ULL, 0x000f000000000380ULL
};

/* L2: L=64 M=8 groups=64 tiles=8 → spair 8 lanes × 8 beats */
static const uint64_t fft4096_xfer_data_l2[8] = {
    0x0000000000000000ULL, 0x0001000000000010ULL, 0x0002000000000020ULL, 0x0003000000000030ULL,
    0x0004000000000040ULL, 0x0005000000000050ULL, 0x0006000000000060ULL, 0x0007000000000070ULL
};
static const uint64_t fft4096_xfer_w_l2[8] = {
    0x0008000000000000ULL, 0x0009000000000010ULL, 0x000a000000000020ULL, 0x000b000000000030ULL,
    0x000c000000000040ULL, 0x000d000000000050ULL, 0x000e000000000060ULL, 0x000f000000000070ULL
};

/* L3: L=8 M=1 groups=512 tiles=16 → tburst 16 lanes × 8 beats */
static const uint64_t fft4096_xfer_data_l3[16] = {
    0x0000000000000000ULL, 0x0000000000000010ULL, 0x0000000000000020ULL, 0x0000000000000030ULL,
    0x0000000000000040ULL, 0x0000000000000050ULL, 0x0000000000000060ULL, 0x0000000000000070ULL,
    0x0000000000000080ULL, 0x0000000000000090ULL, 0x00000000000000a0ULL, 0x00000000000000b0ULL,
    0x00000000000000c0ULL, 0x00000000000000d0ULL, 0x00000000000000e0ULL, 0x00000000000000f0ULL
};

static const fft4096_xfer_desc_t fft4096_xfer_desc[FFT4096_XFER_NLEVEL] = {
    { 8u, 16u, 0u, 0x82000u, fft4096_xfer_data_l0, 8u, 16u, 0u, 0x82000u, 32768u, fft4096_xfer_w_l0 },
    { 8u, 16u, 0u, 0x82000u, fft4096_xfer_data_l1, 8u, 16u, 0u, 0x82000u, 40960u, fft4096_xfer_w_l1 },
    { 8u, 8u, 0u, 0x82000u, fft4096_xfer_data_l2, 8u, 8u, 0u, 0x82000u, 41984u, fft4096_xfer_w_l2 },
    { 16u, 8u, 8u, 0x102000u, fft4096_xfer_data_l3, 0u, 0u, 0u, 0x00000u, 0u, 0 },
};

#endif /* WL_FFT4096_XFER_GEN_INC */
