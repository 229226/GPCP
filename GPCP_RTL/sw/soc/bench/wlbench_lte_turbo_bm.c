/* GPCP SoC — LTE Turbo K=104 CPU reference decode gate (P4.2 first step).
 *
 * TD loaded at 0x80400000 by tools/models/lte_turbo_td.py:
 *   header 32B (magic/K/NPOL/iters/E/...), E doubles (rate-matched LLR),
 *   NPOL expected bits.
 * Results 0x80010000:
 *   [0] marker 0x5255544C ('LTUR')  [1] mismatches  [2] NPOL [3] iters
 *   [4] FNV(hard)  [5] FNV(expected)  [6] cycles  [7] 0x600D
 */
#include <stdint.h>

#include "wl_turbo.h"

#define TD_BASE     0x80400000u
#define RESULT_BASE ((volatile uint32_t *)0x80010000u)
#define EXIT_ADDR   0x40010000u
#define TD_MAGIC    0x42555254u
#define MARKER      0x5255544Cu
#define EXIT_MAGIC  0x600Du

static uint8_t s_hard[WL_TURBO_NPOL] __attribute__((aligned(8)));

static uint32_t fnv_bits(const uint8_t *p, int n)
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
    const volatile uint32_t *hdr = (const volatile uint32_t *)TD_BASE;
    const double *e_llr = (const double *)(uintptr_t)(TD_BASE + 32u);
    const volatile uint32_t *exp;
    int npol, iters, e_bits, i, bad = 0, ret;
    uint32_t t0, t1, f_dec, f_exp;
    double d0[WL_TURBO_NPOL], p1[WL_TURBO_NPOL], p2[WL_TURBO_NPOL];

    if (hdr[0] != TD_MAGIC) {
        RESULT_BASE[0] = MARKER;
        RESULT_BASE[1] = 0xFFFFFFFFu;
        RESULT_BASE[7] = EXIT_MAGIC;
        *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
        return 0;
    }
    npol = (int)hdr[2];
    iters = (int)hdr[3];
    e_bits = (int)hdr[4];
    exp = (const volatile uint32_t *)(uintptr_t)(TD_BASE + 32u +
                                                  (uint32_t)e_bits * 8u);
    if (npol != WL_TURBO_NPOL || e_bits != WL_TURBO_E) {
        RESULT_BASE[0] = MARKER;
        RESULT_BASE[1] = 0xFFFFFFFEu;
        RESULT_BASE[7] = EXIT_MAGIC;
        *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
        return 0;
    }

    t0 = rdcycles();
    wl_turbo_de_rate_match(e_llr, d0, p1, p2);
    ret = wl_turbo_decode(iters, d0, p1, p2, s_hard);
    t1 = rdcycles();

    for (i = 0; i < npol; i++)
        if ((uint32_t)(s_hard[i] & 1u) != (exp[i] & 1u)) bad++;
    f_dec = fnv_bits(s_hard, npol);
    {
        uint32_t h = 2166136261u;
        for (i = 0; i < npol; i++) {
            h ^= (exp[i] & 1u);
            h *= 16777619u;
        }
        f_exp = h;
    }

    RESULT_BASE[0] = MARKER;
    RESULT_BASE[1] = (uint32_t)bad;
    RESULT_BASE[2] = (uint32_t)npol;
    RESULT_BASE[3] = (uint32_t)ret;
    RESULT_BASE[4] = f_dec;
    RESULT_BASE[5] = f_exp;
    RESULT_BASE[6] = t1 - t0;
    RESULT_BASE[7] = EXIT_MAGIC;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
