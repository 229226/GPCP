/* wlbench —— PCG32 确定性 RNG 与复数/内存工具
 * 由原 wlbench.c 按职责拆分；纯 C11，无 libc/libm。
 */
#include "wl_internal.h"

/* ---------------------------------------------------------------- 基础工具 */
void wl_memzero(void *p, uint64_t n)
{
    unsigned char *b = (unsigned char *)p;
    uint64_t i;
    for (i = 0; i < n; i++) b[i] = 0;
}

wl_cplx wl_mkc(double re, double im)
{
    wl_cplx z;
    z.re = re;
    z.im = im;
    return z;
}

wl_cplx wl_cadd(wl_cplx a, wl_cplx b)
{
    return wl_mkc(a.re + b.re, a.im + b.im);
}

wl_cplx wl_cmul(wl_cplx a, wl_cplx b)
{
    return wl_mkc(a.re * b.re - a.im * b.im,
                  a.re * b.im + a.im * b.re);
}

double wl_cabs2(wl_cplx a)
{
    return a.re * a.re + a.im * a.im;
}

/* ---------------------------------------------------------------- PCG32 */
void wl_rng_seed(wl_rng *r, uint64_t seed)
{
    r->state = 0;
    r->inc = (seed << 1u) | 1u;
    r->has_spare = 0;
    r->spare = 0.0;
    {
        uint64_t old = r->state;
        r->state = old * 6364136223846793005ULL + r->inc;
    }
    r->state += seed;
    {
        uint64_t old = r->state;
        r->state = old * 6364136223846793005ULL + r->inc;
    }
}

uint32_t wl_rng_u32(wl_rng *r)
{
    uint64_t old = r->state;
    uint32_t xs;
    uint32_t rot;
    r->state = old * 6364136223846793005ULL + r->inc;
    xs = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    rot = (uint32_t)(old >> 59u);
    return (xs >> rot) | (xs << ((-rot) & 31u));
}

double wl_rng_random(wl_rng *r)
{
    return wl_rng_u32(r) * (1.0 / 4294967296.0);
}

double wl_rng_uniform(wl_rng *r, double lo, double hi)
{
    return lo + (hi - lo) * wl_rng_random(r);
}

int wl_rng_randrange(wl_rng *r, int hi)
{
    if (hi <= 0) return 0;
    return (int)(wl_rng_u32(r) % (uint32_t)hi);
}

int wl_rng_randint(wl_rng *r, int lo, int hi)
{
    return lo + wl_rng_randrange(r, hi - lo + 1);
}

