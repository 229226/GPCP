/* wl_fft_pipeline_bm —— R2.0 FFT64 全流水软件原型（2 符号/批）
 *
 * 流程（16 tile = 2 个符号）：
 *   fft8 原地 0..15 → AGU copy 0..15→48..63 → shuffle 实 48..55→0..7
 *   → shuffle 虚 56..63→8..15 → 每批装 W64 到16..31 →
 *   cmul16x8 (0..15, 常量16..31) → fft8 原地 0..15 → 下载 0..15。
 *
 * 结果区 16 字 @0x81E00000：
 *   [0] MAGIC 0x46503230 ("FP20")  [1] schema=1
 *   [2] diff_total  [3] first_bad_idx  [4] batches  [5] symbols
 *   [6] perf_cycles_total  [7] cycles_per_batch
 *   [8] stub_err  [9] 0x600D
 */
#include <stdint.h>
#include "cgracc_target.h"

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u

extern int cgracc_spad_only;
extern uint32_t cgracc_stub_err;
extern void wl_tslice_fft8_spad(void);
extern void wl_tslice_cmul16x8_spad(void);

#define FP_MAGIC 0x46503230u
#define FP_EPI   0x600Du
#define FP_WORDS 16u
#define FP_BATCHES 4u          /* 4 批 × 2 符号 = 8 符号 */
#define FP_SYMBOLS (FP_BATCHES * 2u)

static uint32_t s_rng = 0x12345678u;
static uint32_t fp_prbs(void)
{
    uint32_t x = s_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s_rng = x;
    return x;
}
static int32_t fp_rand(void) { return (int32_t)(fp_prbs() & 0x1FFFu) - 4096; }

static const int32_t w64r[64] = {
    32767,32610,32138,31357,30274,28899,27246,25330,23170,20788,18205,15447,12540,9512,6393,3212,
    0,-3212,-6393,-9512,-12540,-15447,-18205,-20788,-23170,-25330,-27246,-28899,-30274,-31357,-32138,-32610,
    -32767,-32610,-32138,-31357,-30274,-28899,-27246,-25330,-23170,-20788,-18205,-15447,-12540,-9512,-6393,-3212,
    0,3212,6393,9512,12540,15447,18205,20788,23170,25330,27246,28899,30274,31357,32138,32610
};
static const int32_t w64i[64] = {
    0,-3212,-6393,-9512,-12540,-15447,-18205,-20788,-23170,-25330,-27246,-28899,-30274,-31357,-32138,-32610,
    -32767,-32610,-32138,-31357,-30274,-28899,-27246,-25330,-23170,-20788,-18205,-15447,-12540,-9512,-6393,-3212,
    0,3212,6393,9512,12540,15447,18205,20788,23170,25330,27246,28899,30274,31357,32138,32610,
    32767,32610,32138,31357,30274,28899,27246,25330,23170,20788,18205,15447,12540,9512,6393,3212
};

/* 与 wl_tslice_fft8 同语义的 8 点 DIF 定点 FFT */
static void ref_fft8(int32_t *d)
{
    int32_t re[8], im[8], ur, ui, vr, vi, dr, di, tr, ti;
    int n, g, m;
    static const int rev[8] = {0, 4, 2, 6, 1, 5, 3, 7};
    for (n = 0; n < 8; n++) { re[n] = d[n]; im[n] = d[8 + n]; }
    for (n = 0; n < 4; n++) {
        ur = re[n]; ui = im[n]; vr = re[n + 4]; vi = im[n + 4];
        re[n] = (ur + vr) >> 1; im[n] = (ui + vi) >> 1;
        dr = ur - vr; di = ui - vi;
        if (n == 0) { tr = dr >> 1; ti = di >> 1; }
        else if (n == 1) {
            tr = (dr * 11585 + di * 11585) >> 15;
            ti = (di * 11585 - dr * 11585) >> 15;
        } else if (n == 2) { tr = di >> 1; ti = (-dr) >> 1; }
        else {
            tr = (di * 11585 - dr * 11585) >> 15;
            ti = (-(dr * 11585 + di * 11585)) >> 15;
        }
        re[n + 4] = tr; im[n + 4] = ti;
    }
    for (g = 0; g < 8; g += 4) {
        ur = re[g]; ui = im[g]; vr = re[g + 2]; vi = im[g + 2];
        re[g] = (ur + vr) >> 1; im[g] = (ui + vi) >> 1;
        re[g + 2] = (ur - vr) >> 1; im[g + 2] = (ui - vi) >> 1;
        ur = re[g + 1]; ui = im[g + 1]; vr = re[g + 3]; vi = im[g + 3];
        re[g + 1] = (ur + vr) >> 1; im[g + 1] = (ui + vi) >> 1;
        dr = ur - vr; di = ui - vi;
        re[g + 3] = di >> 1; im[g + 3] = (-dr) >> 1;
    }
    for (m = 0; m < 8; m += 2) {
        ur = re[m]; ui = im[m]; vr = re[m + 1]; vi = im[m + 1];
        re[m] = (ur + vr) >> 1; im[m] = (ui + vi) >> 1;
        re[m + 1] = (ur - vr) >> 1; im[m + 1] = (ui - vi) >> 1;
    }
    for (n = 0; n < 8; n++) { d[n] = re[rev[n]]; d[8 + n] = im[rev[n]]; }
}

static void golden_symbol(const int32_t *xr, const int32_t *xi,
                          int32_t *or_, int32_t *oi)
{
    int32_t s1r[8][8], s1i[8][8], d[16];
    int n0, n1, k0, k1, w;
    /* tile = n0；每 tile 内 word = n1，输入 X[8*n1 + n0] */
    for (n0 = 0; n0 < 8; n0++) {
        for (n1 = 0; n1 < 8; n1++) { d[n1] = xr[8 * n1 + n0]; d[8 + n1] = xi[8 * n1 + n0]; }
        ref_fft8(d);
        for (k1 = 0; k1 < 8; k1++) { s1r[n0][k1] = d[k1]; s1i[n0][k1] = d[8 + k1]; }
    }
    /* 转置到 tile = k1, word = n0；乘 W64[n0*k1]；stage2 对 n0 做 FFT8 */
    for (k1 = 0; k1 < 8; k1++) {
        for (n0 = 0; n0 < 8; n0++) {
            int32_t zr = s1r[n0][k1], zi = s1i[n0][k1];
            w = (k1 * n0) & 63;
            d[n0] = (zr * w64r[w] - zi * w64i[w] + 16384) >> 15;
            d[8 + n0] = (zr * w64i[w] + zi * w64r[w] + 16384) >> 15;
        }
        ref_fft8(d);
        for (k0 = 0; k0 < 8; k0++) {
            or_[8 * k1 + k0] = d[k0];
            oi[8 * k1 + k0] = d[8 + k0];
        }
    }
}

#define AGU_CTRL 0x0400u
#define AGU_SHAPE 0x0408u
#define AGU_STEP 0x0410u
#define AGU_DST 0x0418u
#define AGU_LANE 0x0420u
#define REG32(a) (*(volatile uint32_t *)(0x50000000u + (a)))
#define REG64(a) (*(volatile uint64_t *)(0x50000000u + (a)))

static void agu_shuffle(uint32_t src_base, uint32_t dst_base,
                        uint32_t tiles, uint32_t lanes)
{
    uint32_t l;
    for (l = 0; l < lanes; l++)
        REG64(AGU_LANE + 8u * l) = (uint64_t)(l * 128u) | ((uint64_t)l << 48);
    REG64(AGU_SHAPE) = ((uint64_t)lanes << 32) | tiles;
    REG64(AGU_STEP) = 1ull;
    REG64(AGU_DST) = ((uint64_t)dst_base << 32) | 128ull;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    REG64(AGU_CTRL) = ((uint64_t)src_base << 32) | 1ull | (2ull << 15);
    for (l = 0; l < 100000u; l++)
        if ((REG32(AGU_CTRL) & 2u) && !(REG32(AGU_CTRL) & 1u)) break;
}

/* tile 内平搬：每 tile word src..src+lanes-1 → dst..dst+lanes-1 */
static uint32_t g_last_agu_st;
static void agu_copy(uint32_t src_word, uint32_t dst_word,
                     uint32_t tiles, uint32_t lanes)
{
    uint32_t l;
    for (l = 0; l < lanes; l++)
        REG64(AGU_LANE + 8u * l) = (uint64_t)l | ((uint64_t)(dst_word + l) << 48);
    REG64(AGU_SHAPE) = ((uint64_t)lanes << 32) | tiles;
    REG64(AGU_STEP) = 128ull;          /* tile 步进 = 128 字 */
    REG64(AGU_DST) = 128ull;           /* 目的 tile 步进 = 128 字 */
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    REG64(AGU_CTRL) = ((uint64_t)src_word << 32) | 1ull | (2ull << 15);
    for (l = 0; l < 100000u; l++)
        if ((REG32(AGU_CTRL) & 2u) && !(REG32(AGU_CTRL) & 1u)) break;
    g_last_agu_st = REG32(AGU_CTRL);
}

static uint32_t g_got[16][16] __attribute__((aligned(8)));
static uint32_t g_dbg[16] __attribute__((aligned(8)));

int main(void)
{
    uint32_t *out = (uint32_t *)RESULT_BASE;
    int32_t xr[64], xi[64], goldr[2][64], goldi[2][64], er[64], ei[64];
    uint32_t inbuf[16];
    uint32_t b, s, t, w, diff = 0, first_bad = 0xFFFFFFFFu;
    uint32_t c0, c1;
    uint32_t dbg_got0 = 0, dbg_exp0 = 0, dbg_got1 = 0, dbg_exp1 = 0;
    uint32_t st_dbg_copy0 = 0, st_dbg_mid0 = 0;

    for (w = 0; w < FP_WORDS; w++) out[w] = 0;
    out[0] = FP_MAGIC;
    out[1] = 1u;
    cgracc_spad_only = 1;

    c0 = REG32(0x0100);   /* perf_cycles */
    for (b = 0; b < FP_BATCHES; b++) {
        for (s = 0; s < 2u; s++) {
            for (w = 0; w < 64u; w++) { xr[w] = fp_rand(); xi[w] = fp_rand(); }
            golden_symbol(xr, xi, er, ei);
            for (w = 0; w < 64u; w++) { goldr[s][w] = er[w]; goldi[s][w] = ei[w]; }
            for (t = 0; t < 8u; t++) {
                for (w = 0; w < 8u; w++) {
                    inbuf[w] = (uint32_t)xr[8u * w + t];
                    inbuf[8u + w] = (uint32_t)xi[8u * w + t];
                }
                if (cgracc_target_upload(CGRA_TARGET_BASE,
                        (s * 8u + t) * 128u, inbuf, 16u)) cgracc_stub_err++;
            }
        }

        wl_tslice_fft8_spad();
        agu_copy(0u, 48u, 16u, 16u);       /* stage1 输出 0..15 → 48..63 */
        (void)cgracc_target_download(CGRA_TARGET_BASE, 16u, g_dbg, 16u);
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
        st_dbg_copy0 = g_dbg[0];
        for (s = 0; s < 2u; s++) {
            uint32_t base = s * 8u * 128u;
            agu_shuffle(base + 48u, base + 0u, 8u, 8u);   /* re 48..55→0..7 */
            agu_shuffle(base + 56u, base + 8u, 8u, 8u);   /* im 56..63→8..15 */
        }
        for (t = 0; t < 16u; t++) {
            uint32_t k1 = t & 7u, n0;
            for (n0 = 0; n0 < 8u; n0++) {
                uint32_t ix = (k1 * n0) & 63u;
                inbuf[n0] = (uint32_t)w64r[ix];
                inbuf[8u + n0] = (uint32_t)w64i[ix];
            }
            if (cgracc_target_upload(CGRA_TARGET_BASE, t * 128u + 16u, inbuf, 16u))
                cgracc_stub_err++;
        }
        wl_tslice_cmul16x8_spad();
        (void)cgracc_target_download(CGRA_TARGET_BASE, 0u, g_dbg, 16u);
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
        st_dbg_mid0 = g_dbg[0];
        wl_tslice_fft8_spad();

        for (t = 0; t < 16u; t++)
            if (cgracc_target_download(CGRA_TARGET_BASE, t * 128u, g_got[t], 16u))
                cgracc_stub_err++;
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);

        for (s = 0; s < 2u; s++) {
            for (t = 0; t < 8u; t++) {
                for (w = 0; w < 8u; w++) {
                    uint32_t idx = s * 64u + t * 8u + w;
                    if (b == 0u && s == 0u && t == 0u && w == 0u) {
                        dbg_got0 = g_got[0][0]; dbg_exp0 = (uint32_t)goldr[0][0];
                        dbg_got1 = g_got[0][8]; dbg_exp1 = (uint32_t)goldi[0][0];
                    }
                    if (g_got[s * 8u + t][w] != (uint32_t)goldr[s][8u * t + w] ||
                        g_got[s * 8u + t][8u + w] != (uint32_t)goldi[s][8u * t + w]) {
                        if (diff == 0) first_bad = idx;
                        diff++;
                    }
                }
            }
        }
    }
    c1 = REG32(0x0100);

    out[2] = diff;
    out[3] = first_bad;
    out[4] = FP_BATCHES;
    out[5] = FP_SYMBOLS;
    out[6] = c1 - c0;
    out[7] = (c1 - c0) / FP_BATCHES;
    out[8] = cgracc_stub_err;
    out[9] = FP_EPI;
    out[10] = dbg_got0; out[11] = dbg_exp0;
    out[12] = dbg_got1; out[13] = dbg_exp1;
    out[14] = st_dbg_copy0; out[15] = st_dbg_mid0;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = FP_EPI;
    return 0;
}
