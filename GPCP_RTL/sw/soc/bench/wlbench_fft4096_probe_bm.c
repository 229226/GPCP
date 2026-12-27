/* P4.5 S1 probe: tiled CGRA FFT4096 (8^4 radix-8 DIF, wl_tiled_fft4096.c)
 * vs the CPU reference fft4096_cpu (fft_cpu.inc, loaded twiddle ROM @0x80100000).
 *
 * Input: deterministic LCG, |re|,|im| <= 2000 (same range as LTE QPSK grid).
 * Result area @0x81E00000 (32-bit words):
 *   [0]=MAGIC("F496") [1]=EPI [2]=t_tiled [3]=t_cpu [4]=rel2*1e12
 *   [5]=max_abs_diff [6]=stub_err
 *   [7]=prof_total [8..14]=prof[1..7] (only with -DWL_FFT4096_PROF)
 */
#include <stdint.h>
#include "host_stubs.c"
#include "cgracc_target.h"
#include "wl_tiled_fft4096.h"

/* fft_cpu.inc needs these constants (same values as ssb_fft.inc) */
#define FFT_LUT_RAM     0x80100000ul
#define FFT_LUT_TAIL    21888ul
#define FFT_LUT_4096    3456ul
#define FFT_TW_WORDS    384
#define FFT_TILE_BFLIES 64
#define FFT_TAIL_BLOCK  64
#include "fft_cpu.inc"

#define FFP_BASE  0x81E00000u
#define FFP_EXIT  0x40010000u
#define FFP_MAGIC 0x46343936u   /* "F496" */
#define FFP_EPI   0x46343945u   /* "F49E" */

#ifdef WL_FFT4096_PROF
extern uint32_t g_fft_prof[8];
#endif

static uint32_t s_rng = 0x1234abcdu;
static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static inline uint32_t cyc(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

/* base-4 digit reversal of 12-bit index (fft4096_cpu storage order: X[k] at rev4(k)) */
static uint32_t rev4_12(uint32_t v)
{
    uint32_t r = 0;
    int d;
    for (d = 0; d < 6; d++) {
        r = (r << 2) | (v & 3u);
        v >>= 2;
    }
    return r;
}

int main(void)
{
    uint32_t *out = (uint32_t *)FFP_BASE;
    static int32_t x[2 * 4096] __attribute__((aligned(8)));
    static int32_t y[2 * 4096] __attribute__((aligned(8)));
    int i, k;
    uint32_t t0, t_tiled, t_cpu;

    for (i = 0; i < 4096; i++) {
        x[2 * i] = (int32_t)(rnd() % 4001u) - 2000;
        x[2 * i + 1] = (int32_t)(rnd() % 4001u) - 2000;
        y[2 * i] = x[2 * i];
        y[2 * i + 1] = x[2 * i + 1];
    }

#ifdef WL_FFT4096_PROBE_ST
    {
        static int32_t stg[2 * 4096], dst[2 * 4096];
        uint64_t lanes[32];
        uint32_t l, m;
        uint32_t M = 512;
        for (i = 0; i < 2 * 4096; i++) {
            stg[i] = (int32_t)((uint32_t)i % 2000u) - 1000;
            dst[i] = 0x7fffffff;
        }
        for (l = 0; l < 16; l++) {
            uint32_t j = (l < 8) ? l : (l - 8);
            uint32_t src = 2u * j * M + ((l >= 8) ? 1u : 0u);
            lanes[l] = ((uint64_t)l << 48) | (uint64_t)src;
        }
        for (m = 0; m < 8; m++) {
            lanes[16 + m] = ((uint64_t)(32u + m) << 48) | (uint64_t)(m * 2u * M);
            lanes[24 + m] = ((uint64_t)(40u + m) << 48) | (uint64_t)(16u * M + m * 2u * M);
        }
        cgracc_target_gather_setup_tab((uintptr_t)CGRA_TARGET_BASE, 0u, 16u, 16u,
                                       2u, 0u, 128u, 0u, lanes, 32u);
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 0, 0u,
                                    (uint32_t)(uintptr_t)stg);
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 1, 0u,
                                    (uint32_t)(uintptr_t)dst);
        for (i = 0; i < 64; i++) out[416 + i] = (uint32_t)dst[i];
    }
#endif
#ifdef WL_FFT4096_PROBE_K16
    {
        static int32_t kbuf[16 * 16];
        int t, j;
        for (t = 0; t < 16; t++)
            for (j = 0; j < 8; j++) {
                kbuf[t * 16 + j] = x[2 * (t + 512 * j)];
                kbuf[t * 16 + 8 + j] = x[2 * (t + 512 * j) + 1];
            }
        wl_tslice_fft8(kbuf);
        for (i = 0; i < 64; i++) out[352 + i] = (uint32_t)kbuf[i];
    }
#endif
#ifdef WL_FFT4096_PROBE_RT
    {
        /* pure AGU round-trip: gather level-0 batch0 (16 tiles), scatter back */
        uint64_t lanes[32];
        uint32_t l, m;
        uint32_t M = 512;
        for (l = 0; l < 16; l++) {
            uint32_t j = (l < 8) ? l : (l - 8);
            uint32_t src = 2u * j * M + ((l >= 8) ? 1u : 0u);
            lanes[l] = ((uint64_t)l << 48) | (uint64_t)src;
        }
        for (m = 0; m < 8; m++) {
            lanes[16 + m] = ((uint64_t)(32u + m) << 48) | (uint64_t)(m * 2u * M);
            lanes[24 + m] = ((uint64_t)(40u + m) << 48) | (uint64_t)(16u * M + m * 2u * M);
        }
        cgracc_target_gather_setup_tab((uintptr_t)CGRA_TARGET_BASE, 0u, 16u, 16u,
                                       2u, 0u, 128u, 0u, lanes, 32u);
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 0, 0u,
                                    (uint32_t)(uintptr_t)x);
        cgracc_target_download((uintptr_t)CGRA_TARGET_BASE, 128u,
                               (uint32_t *)&out[240], 16);
        cgracc_target_download((uintptr_t)CGRA_TARGET_BASE, 256u,
                               (uint32_t *)&out[256], 16);
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 1, 0u,
                                    (uint32_t)(uintptr_t)x);
        for (i = 0; i < 64; i++) out[176 + i] = (uint32_t)x[i];
    }
#endif
#ifdef WL_FFT4096_PROBE_AGUTEST
    {
        /* level-0 first batch gather self-test (tile0 spad 0..15) */
        uint64_t lanes[32];
        uint32_t l, m;
        uint32_t M = 512;
        for (l = 0; l < 16; l++) {
            uint32_t j = (l < 8) ? l : (l - 8);
            uint32_t src = 2u * j * M + ((l >= 8) ? 1u : 0u);
            lanes[l] = ((uint64_t)l << 48) | (uint64_t)src;
        }
        for (m = 0; m < 8; m++) {
            lanes[16 + m] = ((uint64_t)(32u + m) << 48) | (uint64_t)(m * M);
            lanes[24 + m] = ((uint64_t)(40u + m) << 48) | (uint64_t)(8u * M + m * M);
        }
        cgracc_target_gather_setup_tab((uintptr_t)CGRA_TARGET_BASE, 0u, 16u, 16u,
                                       2u, 0u, 128u, 0u, lanes, 32u);
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 0, 0u,
                                    (uint32_t)(uintptr_t)x);
        cgracc_target_download((uintptr_t)CGRA_TARGET_BASE, 0u,
                               (uint32_t *)&out[96], 16);
        wl_tslice_fft8_spad();
        cgracc_target_download((uintptr_t)CGRA_TARGET_BASE, 0u,
                               (uint32_t *)&out[112], 16);
        /* W gather self-test: tstep=1, lane_base=16, src = tw table base */
        cgracc_target_gather_tstep((uintptr_t)CGRA_TARGET_BASE, 1u, 0u);
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 0, 16u,
                                    (uint32_t)WL_FFT4096_TW_ADDR);
        cgracc_target_download((uintptr_t)CGRA_TARGET_BASE, 32u,
                               (uint32_t *)&out[128], 16);
        wl_tslice_cmul16x8_w64hi_spad();
        cgracc_target_download((uintptr_t)CGRA_TARGET_BASE, 0u,
                               (uint32_t *)&out[144], 16);
        /* scatter back to x and read RAM (x[0..15]) */
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 1, 0u,
                                    (uint32_t)(uintptr_t)x);
        for (i = 0; i < 16; i++)
            out[160 + i] = (uint32_t)x[i];
        /* --- t=1 test on tile0: data src base xb+8, W src TW+8 --- */
        cgracc_target_gather_setup_tab((uintptr_t)CGRA_TARGET_BASE, 0u, 16u, 16u,
                                       2u, 0u, 128u, 0u, lanes, 32u);
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 0, 0u,
                                    (uint32_t)((uintptr_t)x + 8u));
        cgracc_target_gather_run_lb((uintptr_t)CGRA_TARGET_BASE, 0, 16u,
                                    (uint32_t)(WL_FFT4096_TW_ADDR + 8u));
        wl_tslice_fft8_spad();
        cgracc_target_download((uintptr_t)CGRA_TARGET_BASE, 0u,
                               (uint32_t *)&out[272], 16);
        wl_tslice_cmul16x8_w64hi_spad();
        cgracc_target_download((uintptr_t)CGRA_TARGET_BASE, 0u,
                               (uint32_t *)&out[288], 16);
        cgracc_target_gather_tstep((uintptr_t)CGRA_TARGET_BASE, 2u, 0u);
    }
#endif
    t0 = cyc();
    wl_tiled_fft4096(x);
    t_tiled = cyc() - t0;

    t0 = cyc();
#ifndef WL_FFT4096_PROBE_SKIP_CPU
    fft4096_cpu(y);
#endif
    t_cpu = cyc() - t0;

    {
        double err = 0.0, ref = 0.0;
        double errq[4] = {0, 0, 0, 0};
        int32_t maxd = 0;
        for (k = 0; k < 4096; k++) {
            uint32_t pt = wl_fft4096_rev8((uint32_t)k);
            uint32_t pc = rev4_12((uint32_t)k);
            double tr = (double)x[2 * pt], ti = (double)x[2 * pt + 1];
            double cr = (double)y[2 * pc], ci = (double)y[2 * pc + 1];
            double dr = tr - cr, di = ti - ci;
            int32_t ad;
            err += dr * dr + di * di;
            errq[k >> 10] += dr * dr + di * di;
            ref += cr * cr + ci * ci;
            ad = (int32_t)(dr < 0 ? -dr : dr);
            if (ad > maxd) maxd = ad;
            ad = (int32_t)(di < 0 ? -di : di);
            if (ad > maxd) maxd = ad;
        }
        out[4] = (uint32_t)((err / ref) * 1e12 + 0.5);
        out[5] = (uint32_t)maxd;
        out[29] = (uint32_t)((errq[0] / ref) * 1e12 + 0.5);
        out[30] = (uint32_t)((errq[1] / ref) * 1e12 + 0.5);
        out[31] = (uint32_t)((errq[2] / ref) * 1e12 + 0.5);
        out[32] = (uint32_t)((errq[3] / ref) * 1e12 + 0.5);
    }
    out[0] = FFP_MAGIC;
    out[1] = FFP_EPI;
    out[2] = t_tiled;
    out[3] = t_cpu;
    out[6] = (uint32_t)cgracc_stub_err;
    out[15] = (uint32_t)x[0]; out[16] = (uint32_t)y[0];
    out[17] = (uint32_t)x[1]; out[18] = (uint32_t)y[1];
    out[19] = (uint32_t)x[2]; out[20] = (uint32_t)y[2];
    out[21] = (uint32_t)x[3]; out[22] = (uint32_t)y[3];
    out[23] = (uint32_t)x[2 * 512]; out[24] = (uint32_t)y[2 * 512];
    {
        double ex = 0.0, ey = 0.0, mx = 0.0, my = 0.0;
        for (i = 0; i < 4096; i++) {
            double a = (double)x[2 * i], b = (double)x[2 * i + 1];
            double c = (double)y[2 * i], d = (double)y[2 * i + 1];
            ex += a * a + b * b; ey += c * c + d * d;
            if (a < 0) a = -a; if (b < 0) b = -b; if (a > mx) mx = a; if (b > mx) mx = b;
            if (c < 0) c = -c; if (d < 0) d = -d; if (c > my) my = c; if (d > my) my = d;
        }
        out[25] = (uint32_t)(ex / 1000.0 + 0.5);
        out[26] = (uint32_t)(ey / 1000.0 + 0.5);
        out[27] = (uint32_t)mx;
        out[28] = (uint32_t)my;
    }
#ifdef WL_FFT4096_PROF
    for (i = 0; i < 8; i++) out[7 + i] = g_fft_prof[i];
#else
    for (i = 0; i < 8; i++) out[7 + i] = 0;
#endif
    for (i = 0; i < 64; i++) out[32 + i] = (uint32_t)x[i];
#ifdef WL_FFT4096_DBG
    {
        extern uint32_t g_fft_dbg_a[16], g_fft_dbg_b[16];
        for (i = 0; i < 16; i++) { out[320 + i] = g_fft_dbg_a[i]; out[336 + i] = g_fft_dbg_b[i]; }
    }
#endif
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)FFP_EXIT = FFP_EPI;
    return 0;
}
