/* exp_channel.c —— 信道估计 / 相关的元素级精度实验（契约 C-EXPIO@1）
 *
 * 模型与 core/wl_channel.c 的频域多径思路一致：3 径复信道在 32 个子载波上
 * 的频响 h[sc] = Σ_l g_l·e^{-j2π·sc·τ_l/N}，每子载波 2 个 DMRS 导频观测
 * y[sc][p] = h[sc]·p[sc][p] + n。实验比较两条“同一算法”的精度：
 *   1) LS 信道估计  he[sc] = Σ_p y·conj(p) / NP；
 *   2) 估计量的子载波相关 rho[lag] = Σ_sc he[sc+lag]·conj(he[sc]) / Σ|he|²。
 * double 为参考基线；其余类型每步经 nt_* 舍入。
 *
 * 用法：exp_channel --dtype <NT_NAME> --n <SAMPLES> [--snr <DB>]
 *   默认覆盖 10 与 20 dB 两组（各取半数样本），metric 为两组汇总。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qtypes.h"

#define NC      32                 /* 子载波数 */
#define NP      2                  /* 每子载波导频数 */
#define NPATH   3                  /* 多径数 */
#define NLAG    2                  /* 相关滞后数 */
#define REL_CAP (1u << 21)         /* 分位数统计的子样上限 */

typedef struct { double re, im; } nc;

typedef struct { uint64_t state, inc; } rng_t;

static uint32_t rng_u32(rng_t *r)
{
    uint64_t old = r->state;
    uint32_t x, rot;

    r->state = old * 6364136223846793005ULL + r->inc;
    x = (uint32_t)(((old >> 18) ^ old) >> 27);
    rot = (uint32_t)(old >> 59);
    return (x >> rot) | (x << ((-rot) & 31));
}

static double rng_u01(rng_t *r)
{
    return (double)(rng_u32(r) >> 8) * (1.0 / 16777216.0);
}

static void rng_init(rng_t *r, uint64_t seed)
{
    r->state = 0u;
    r->inc = (seed << 1) | 1u;
    rng_u32(r);
    r->state += seed;
    rng_u32(r);
}

static double rng_gauss(rng_t *r)
{
    double u1 = rng_u01(r);
    double u2 = rng_u01(r);

    if (u1 <= 1e-12) u1 = 1e-12;
    return sqrt(-2.0 * log(u1)) * cos(2.0 * NT_PI * u2);
}

static nc mk(double re, double im)
{
    nc z;

    z.re = re;
    z.im = im;
    return z;
}

static nc dmul(nc a, nc b)
{
    return mk(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}

static nc dadd(nc a, nc b)
{
    return mk(a.re + b.re, a.im + b.im);
}

/* ---- 类型上限（统计饱和次数；只影响 sat_cnt） ---- */
static double nt_maxmag(nt_kind k)
{
    switch (k) {
    case NT_DOUBLE:  return 0.0;
    case NT_F32:     return 3.4e38;
    case NT_BF16:    return 3.39e38;
    case NT_F16:     return 65504.0;
    case NT_Q32_8:   return 8388607.0;
    case NT_Q32_10:  return 2097151.0;
    case NT_Q32_12:  return 524287.0;
    case NT_Q32_14:  return 131071.0;
    case NT_Q32_16:  return 32767.0;
    case NT_Q64_18:  return 3.5184e13;
    case NT_Q64_20:  return 8.7961e12;
    case NT_Q64_24:  return 5.4976e11;
    case NT_BFP16:   return 1.99994;
    }
    return 0.0;
}

static double cst(nt_kind k, double v, long *sat)
{
    double m = nt_maxmag(k);

    if (sat && m > 0.0 && fabs(v) > m) (*sat)++;
    return nt_cast(k, v);
}

/* 一次信道估计 + 相关；double 与任意 nt_kind 共用同一结构。 */
static void est_run(nt_kind k, const nc y[NC][NP], const nc p[NC][NP],
                    nc he[NC], nc rho[NLAG], long *sat)
{
    int sc, pi, lag;

    for (sc = 0; sc < NC; sc++) {
        double ar = 0.0, ai = 0.0;

        for (pi = 0; pi < NP; pi++) {
            double yr = cst(k, y[sc][pi].re, sat);
            double yi = cst(k, y[sc][pi].im, sat);
            double pr = cst(k, p[sc][pi].re, sat);
            double pim = cst(k, p[sc][pi].im, sat);
            /* y·conj(p) = (yr·pr + yi·pi) + j(yi·pr − yr·pi) */
            double rr = nt_add(k, nt_mul(k, yr, pr), nt_mul(k, yi, pim));
            double ri = nt_sub(k, nt_mul(k, yi, pr), nt_mul(k, yr, pim));

            ar = nt_add(k, ar, rr);
            ai = nt_add(k, ai, ri);
        }
        he[sc].re = nt_div(k, ar, (double)NP);
        he[sc].im = nt_div(k, ai, (double)NP);
    }

    {
        double r0 = 0.0;

        for (sc = 0; sc < NC; sc++) {
            r0 = nt_add(k, r0, nt_add(k, nt_mul(k, he[sc].re, he[sc].re),
                                     nt_mul(k, he[sc].im, he[sc].im)));
        }
        for (lag = 1; lag <= NLAG; lag++) {
            double cr = 0.0, ci = 0.0;

            for (sc = 0; sc + lag < NC; sc++) {
                nc a = he[sc + lag], b = he[sc];
                /* a·conj(b) */
                double rr = nt_add(k, nt_mul(k, a.re, b.re), nt_mul(k, a.im, b.im));
                double ri = nt_sub(k, nt_mul(k, a.im, b.re), nt_mul(k, a.re, b.im));

                cr = nt_add(k, cr, rr);
                ci = nt_add(k, ci, ri);
            }
            rho[lag - 1].re = nt_div(k, cr, r0);
            rho[lag - 1].im = nt_div(k, ci, r0);
        }
    }
}

/* 生成真信道、导频与含噪观测（噪声每维方差 σ²/2）。 */
static void gen_sample(rng_t *r, double snr_db,
                       nc y[NC][NP], nc p[NC][NP])
{
    const double sh = 0.7071067811865476;
    nc g[NPATH];
    int l, sc, pi;

    for (l = 0; l < NPATH; l++) {
        double a = exp(-0.7 * (double)l);

        g[l] = mk(rng_gauss(r) * a, rng_gauss(r) * a);
    }

    {
        nc h[NC];

        for (sc = 0; sc < NC; sc++) {
            nc acc = mk(0.0, 0.0);

            for (l = 0; l < NPATH; l++) {
                double ph = -2.0 * NT_PI * (double)sc * (double)(l * 2) / (double)NC;

                acc = dadd(acc, dmul(g[l], mk(cos(ph), sin(ph))));
            }
            h[sc] = acc;
        }
        {
            double pw = 0.0;

            for (sc = 0; sc < NC; sc++)
                pw += h[sc].re * h[sc].re + h[sc].im * h[sc].im;
            pw /= (double)NC;
            if (pw > 1e-12) {
                double sc_ = 1.0 / sqrt(pw);

                for (sc = 0; sc < NC; sc++) h[sc] = mk(h[sc].re * sc_, h[sc].im * sc_);
            }
        }
        {
            double sig2 = pow(10.0, -snr_db / 10.0);
            double sl = sqrt(sig2 * 0.5);

            for (sc = 0; sc < NC; sc++) {
                for (pi = 0; pi < NP; pi++) {
                    nc t;

                    p[sc][pi] = mk((rng_u32(r) & 1u ? 1.0 : -1.0) * sh,
                                   (rng_u32(r) & 1u ? 1.0 : -1.0) * sh);
                    t = dmul(h[sc], p[sc][pi]);
                    y[sc][pi] = mk(t.re + rng_gauss(r) * sl,
                                   t.im + rng_gauss(r) * sl);
                }
            }
        }
    }
}

/* ---- 参数解析 ---- */
static int parse_dtype(const char *name, nt_kind *k)
{
    static const struct { const char *n; nt_kind k; } tab[] = {
        { "double", NT_DOUBLE }, { "f32", NT_F32 }, { "bf16", NT_BF16 },
        { "f16", NT_F16 }, { "q8", NT_Q32_8 }, { "q10", NT_Q32_10 },
        { "q12", NT_Q32_12 }, { "q14", NT_Q32_14 }, { "q16", NT_Q32_16 },
        { "q18", NT_Q64_18 }, { "q20", NT_Q64_20 }, { "q24", NT_Q64_24 },
        { "q64_18", NT_Q64_18 }, { "q64_20", NT_Q64_20 }, { "q64_24", NT_Q64_24 },
        { "bfp16", NT_BFP16 },
    };
    size_t i;

    for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) {
            *k = tab[i].k;
            return 0;
        }
    }
    return -1;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;

    return (x < y) ? -1 : (x > y) ? 1 : 0;
}

static void push_val(double r, double g, size_t *rel_n, double *rel,
                     size_t *over, size_t *tot, double *sig, double *err)
{
    double d = fabs(g - r);
    double den = fabs(r) > 1e-30 ? fabs(r) : 1e-30;

    if (d > 2e-3 * den) (*over)++;
    (*tot)++;
    if (*rel_n < REL_CAP) rel[(*rel_n)++] = d / den;
    *sig += r * r;
    *err += d * d;
}

int main(int argc, char **argv)
{
    const char *dname = "double";
    nt_kind kind;
    long n = 200000;
    double snr_one = 0.0;
    int have_snr = 0;
    double snrs[2] = { 10.0, 20.0 };
    int nsnr = 2, si;
    double *rel = NULL;
    size_t rel_n = 0, pooled_over = 0, pooled_tot = 0;
    double worst_frac = 0.0;
    long sat = 0;
    double sig_pow = 0.0, err_pow = 0.0;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dtype") == 0 && i + 1 < argc) {
            dname = argv[++i];
        } else if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
            n = atol(argv[++i]);
        } else if (strcmp(argv[i], "--snr") == 0 && i + 1 < argc) {
            snr_one = atof(argv[++i]);
            have_snr = 1;
        } else {
            fprintf(stderr, "usage: %s --dtype <NT_NAME> --n <SAMPLES> [--snr <DB>]\n",
                    argv[0]);
            return 2;
        }
    }
    if (parse_dtype(dname, &kind) != 0) {
        fprintf(stderr, "unknown dtype: %s\n", dname);
        return 2;
    }
    if (n <= 0) {
        fprintf(stderr, "bad --n: %ld\n", n);
        return 2;
    }
    if (have_snr) {
        snrs[0] = snr_one;
        nsnr = 1;
    }

    rel = malloc((size_t)REL_CAP * sizeof(*rel));
    if (!rel) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }

    for (si = 0; si < nsnr; si++) {
        long ns = (nsnr == 1) ? n : (long)(n / nsnr + (si < (n % nsnr) ? 1 : 0));
        rng_t rng;
        long t;
        size_t g_over = 0, g_tot = 0;

        rng_init(&rng, 12345u + (uint64_t)si);
        for (t = 0; t < ns; t++) {
            nc y[NC][NP], p[NC][NP], he_ref[NC], he_got[NC];
            nc rho_ref[NLAG], rho_got[NLAG];
            int sc, lag;

            gen_sample(&rng, snrs[si], y, p);
            est_run(NT_DOUBLE, y, p, he_ref, rho_ref, NULL);
            est_run(kind, y, p, he_got, rho_got, &sat);
            for (sc = 0; sc < NC; sc++) {
                push_val(he_ref[sc].re, he_got[sc].re, &rel_n, rel,
                         &g_over, &g_tot, &sig_pow, &err_pow);
                push_val(he_ref[sc].im, he_got[sc].im, &rel_n, rel,
                         &g_over, &g_tot, &sig_pow, &err_pow);
            }
            for (lag = 0; lag < NLAG; lag++) {
                push_val(rho_ref[lag].re, rho_got[lag].re, &rel_n, rel,
                         &g_over, &g_tot, &sig_pow, &err_pow);
                push_val(rho_ref[lag].im, rho_got[lag].im, &rel_n, rel,
                         &g_over, &g_tot, &sig_pow, &err_pow);
            }
        }
        {
            double g = g_tot ? (double)g_over / (double)g_tot : 0.0;

            printf("metric over2e3_frac_snr%.0f %.6f\n", snrs[si], g);
            if (g > worst_frac) worst_frac = g;
            pooled_over += g_over;
            pooled_tot += g_tot;
        }
    }

    qsort(rel, rel_n, sizeof(*rel), cmp_double);
    printf("metric over2e3_frac %.6f\n",
           nsnr > 1 ? worst_frac
                    : (pooled_tot ? (double)pooled_over / (double)pooled_tot : 0.0));
    printf("metric over2e3_frac_pooled %.6f\n",
           pooled_tot ? (double)pooled_over / (double)pooled_tot : 0.0);
    printf("metric median_rel %.10g\n", rel_n ? rel[rel_n / 2] : 0.0);
    printf("metric p99_rel %.10g\n",
           rel_n ? rel[(size_t)(0.99 * (double)(rel_n - 1))] : 0.0);
    printf("metric snr_db %.6f\n",
           err_pow > 0.0 ? 10.0 * log10(sig_pow / err_pow) : 300.0);
    printf("metric sat_cnt %ld\n", sat);
    printf("RESULT op=channel dtype=%s\n", nt_name(kind));
    free(rel);
    return 0;
}