/* GPCP SoC — NR BG1/Zc=80 hybrid tiled decode gate (P4.1b).
 *
 * 46 rows in original 38.212 row order: 32 small rows (deg<=6) run on the
 * tiled CGRA small-layer kernels; 4 deg19 + 10 deg7-10 rows run the CPU
 * layered min-sum.  TD (bg=1, zc=80) is loaded at 0x80400000 by
 * `tools/models/nr_ldpc.py dump`.
 *
 * Results (0x80010000, 32-bit words):
 *   [0] marker 'LGB1' 0x3142474C   [1] info mismatches
 *   [2] zc   [3] iterations   [4] syndrome   [5] FNV(all decoded bits)
 *   [6] FNV(TD info bits)   [7] cycles   [8] 0x600D
 */
#include <stdint.h>

#include "wl_ldpc_bg1_cgra.h"
#include "wl_ldpc_bg1.h"

#define TD_BASE       0x80400000u
#define RESULT_BASE   ((volatile uint32_t *)0x80010000u)
#define EXIT_ADDR     0x40010000u
#define TD_MAGIC      0x5A433634u
#define MARKER        0x3142474Cu
#define EXIT_MAGIC    0x600Du

static int32_t s_post[WL_BG1_CGRA_N] __attribute__((aligned(8)));
static int32_t s_msg[WL_BG1_CGRA_E] __attribute__((aligned(8)));
static uint8_t s_cw[WL_BG1_CGRA_N] __attribute__((aligned(8)));

static uint32_t fnv_all(const uint8_t *p, int n)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i < n; i++) {
        h ^= (uint32_t)(p[i] & 1u);
        h *= 16777619u;
    }
    return h;
}

static uint32_t rdcycles(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

int main(void)
{
    const volatile uint32_t *td = (const volatile uint32_t *)TD_BASE;
    int zc, cols, iters, nllr, ninfo, i, bad = 0, syn;
    uint32_t h_dec, h_ref, t0, t1;
    int32_t *llr;

    if (td[0] != TD_MAGIC || td[1] != 1u) {
        RESULT_BASE[0] = MARKER;
        RESULT_BASE[1] = 0xFFFFFFFFu;
        RESULT_BASE[8] = EXIT_MAGIC;
        *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
        return 0;
    }
    zc = (int)td[2];
    cols = (int)td[4];
    iters = (int)td[5];
    nllr = (int)td[6];
    ninfo = (int)td[7];
    if (zc != WL_BG1_CGRA_ZC || cols * zc > WL_BG1_CGRA_N || nllr > WL_BG1_CGRA_N) {
        RESULT_BASE[0] = MARKER;
        RESULT_BASE[1] = 0xFFFFFFFEu;
        RESULT_BASE[8] = EXIT_MAGIC;
        *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
        return 0;
    }
    llr = (int32_t *)(uintptr_t)(TD_BASE + 32u);

    t0 = rdcycles();
    iters = wl_ldpc_bg1_decode_tiled_hybrid(llr, iters,
                                            s_post, s_msg, s_cw);
    t1 = rdcycles();

    syn = wl_ldpc_bg1_syndrome_ok(zc, s_cw);
    for (i = 0; i < ninfo; i++)
        if ((uint32_t)(s_cw[i] & 1u) != td[8 + nllr + i]) bad++;
    h_dec = fnv_all(s_cw, cols * zc);
    {
        uint32_t h = 2166136261u;
        for (i = 0; i < ninfo; i++) {
            h ^= (td[8 + nllr + i] & 1u);
            h *= 16777619u;
        }
        h_ref = h;
    }

    RESULT_BASE[0] = MARKER;
    RESULT_BASE[1] = (uint32_t)bad;
    RESULT_BASE[2] = (uint32_t)zc;
    RESULT_BASE[3] = (uint32_t)iters;
    RESULT_BASE[4] = (uint32_t)syn;
    RESULT_BASE[5] = h_dec;
    RESULT_BASE[6] = h_ref;
    RESULT_BASE[7] = t1 - t0;
    RESULT_BASE[8] = EXIT_MAGIC;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
