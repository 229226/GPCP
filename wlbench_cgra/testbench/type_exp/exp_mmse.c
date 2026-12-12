/* exp_mmse.c —— MMSE 均衡的元素级精度实验（契约 C-EXPIO@1）
 *
 * 算法：2 收 × 2 层的复数 MMSE，信道由 2 个 QPSK 导频的 LS 估计（取平均）
 * 得到，均衡权重 W = (HᴴH + σ²I)⁻¹Hᴴ 后乘接收矢量。
 * 每一步实数运算都经 nt_* 按目标类型舍入（double 即参考基线）。
 *
 * 用法：exp_mmse --dtype <NT_NAME> --n <SAMPLES> [--snr <DB>]
 *   默认覆盖 10 与 20 dB 两组（各取半数样本），metric 为两组汇总。
 *
 * 校准：NT_F32 的 over2e3_frac ≈ 0；NT_Q32_14 ≈ 4.6~4.8%（见 design §2.4）。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qtypes.h"

#define NANT  2   /* 接收天线数 */
#define NLAY  2   /* 空间层数 */
#define NPIL  2   /* 每系数导频数 */

typedef struct { double re, im; } nc;

typedef struct { uint64_t state, inc; } rng_t;

/* ---- 确定性 PCG32 + Box-Muller（固定种子，跨平台可复现） ---- */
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

/* ---- 类型上限（用于统计饱和次数；纯信息量，不影响数值路径） ---- */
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

    if (m > 0.0 && fabs(v) > m) (*sat)++;
    return nt_cast(k, v);
}

/* ---- 复数运算，每个实数运算都按类型舍入 ---- */
static nc c_add(nt_kind k, nc a, nc b)
{
    nc z;

    z.re = nt_add(k, a.re, b.re);
    z.im = nt_add(k, a.im, b.im);
    return z;
}

static nc c_mul(nt_kind k, nc a, nc b)
{
    nc z;

    z.re = nt_sub(k, nt_mul(k, a.re, b.re), nt_mul(k, a.im, b.im));
    z.im = nt_add(k, nt_mul(k, a.re, b.im), nt_mul(k, a.im, b.re));
    return z;
}

static nc c_conj(nt_kind k, nc a)
{
    nc z;

    z.re = a.re;
    z.im = nt_cast(k, -a.im);
    return z;
}

static nc c_scale(nt_kind k, nc a, double s)
{
    nc z;

    z.re = nt_mul(k, a.re, s);
    z.im = nt_mul(k, a.im, s);
    return z;
}

/* ---- 单样本产生：h_true、导频观测、数据观测、σ² ---- */
static void gen_sample(rng_t *r, double snr_db,
                       nc h[NANT][NLAY], nc yp[NANT][NLAY][NPIL],
                       nc yd[NANT],
                       nc s[NLAY], nc pil[NPIL], double *sig2)
{
    const double sh = 0.7071067811865476;  /* sqrt(1/2) */
    double sl;
    int i, j, p;

    *sig2 = pow(10.0, -snr_db / 10.0);
    sl = sqrt(*sig2);
    for (j = 0; j < NLAY; j++) {
        s[j].re = (rng_u32(r) & 1u ? 1.0 : -1.0) * sh;
        s[j].im = (rng_u32(r) & 1u ? 1.0 : -1.0) * sh;
    }
    for (p = 0; p < NPIL; p++) {
        pil[p].re = (rng_u32(r) & 1u ? 1.0 : -1.0) * sh;
        pil[p].im = (rng_u32(r) & 1u ? 1.0 : -1.0) * sh;
    }
    for (i = 0; i < NANT; i++) {
        for (j = 0; j < NLAY; j++) {
            nc hh;

            hh.re = rng_gauss(r) * sh;
            hh.im = rng_gauss(r) * sh;
            /* 真值侧不量化，量化只发生在等化路径里 */
            h[i][j] = hh;
            for (p = 0; p < NPIL; p++) {
                nc t = c_mul(NT_DOUBLE, hh, pil[p]);
                yp[i][j][p].re = t.re + rng_gauss(r) * sl;
                yp[i][j][p].im = t.im + rng_gauss(r) * sl;
            }
        }
        {
            nc y = { 0.0, 0.0 };
            for (j = 0; j < NLAY; j++)
                y = c_add(NT_DOUBLE, y, c_mul(NT_DOUBLE, h[i][j], s[j]));
            yd[i].re = y.re + rng_gauss(r) * sl;
            yd[i].im = y.im + rng_gauss(r) * sl;
        }
    }
}

/* ---- 等化：double 与任意 nt_kind 走同一结构（每步 nt_*） ---- */
static void equalize(nt_kind k, const nc h_true[NANT][NLAY],
                     const nc yp[NANT][NLAY][NPIL], const nc yd[NANT],
                     const nc pil[NPIL], double sig2, nc out[NLAY], long *sat)
{
    nc he[NANT][NLAY];
    nc a01 = { 0.0, 0.0 }, b[NANT];
    double a00 = 0.0, a11 = 0.0, det, inv00, inv11, inv01r, inv01i;
    int i, j, p, l;

    (void)h_true;
    /* LS 信道估计：he = (Σ yp·conj(pil)) / NPIL */
    for (i = 0; i < NANT; i++) {
        for (j = 0; j < NLAY; j++) {
            nc acc = { 0.0, 0.0 };
            for (p = 0; p < NPIL; p++) {
                nc zp, pp;

                zp.re = cst(k, yp[i][j][p].re, sat);
                zp.im = cst(k, yp[i][j][p].im, sat);
                pp.re = cst(k, pil[p].re, sat);
                pp.im = cst(k, pil[p].im, sat);
                acc = c_add(k, acc, c_mul(k, zp, c_conj(k, pp)));
            }
            he[i][j] = c_scale(k, acc, 1.0 / NPIL);
        }
    }

    /* Gram 矩阵 A = He^H He + σ²I */
    for (i = 0; i < NANT; i++) {
        nc d0 = c_mul(k, c_conj(k, he[i][0]), he[i][0]);
        nc d1 = c_mul(k, c_conj(k, he[i][1]), he[i][1]);

        a00 = nt_add(k, a00, d0.re);
        a11 = nt_add(k, a11, d1.re);
        a01 = c_add(k, a01, c_mul(k, c_conj(k, he[i][0]), he[i][1]));
    }
    a00 = nt_add(k, a00, cst(k, sig2, sat));
    a11 = nt_add(k, a11, cst(k, sig2, sat));

    /* b = He^H y */
    for (l = 0; l < NLAY; l++) {
        nc acc = { 0.0, 0.0 };

        for (i = 0; i < NANT; i++) {
            nc yr;

            yr.re = cst(k, yd[i].re, sat);
            yr.im = cst(k, yd[i].im, sat);
            acc = c_add(k, acc, c_mul(k, c_conj(k, he[i][l]), yr));
        }
        b[l] = acc;
    }

    /* det = a00·a11 - |a01|² */
    det = nt_sub(k, nt_mul(k, a00, a11),
                 nt_add(k, nt_mul(k, a01.re, a01.re), nt_mul(k, a01.im, a01.im)));
    if (fabs(det) < 1e-12) det = 1e-12;

    inv00 = nt_div(k, a11, det);
    inv11 = nt_div(k, a00, det);
    inv01r = nt_div(k, -a01.re, det);
    inv01i = nt_div(k, -a01.im, det);

    for (l = 0; l < NLAY; l++) {
        nc w0, w1, acc;

        if (l == 0) {              /* Ainv 第 0 行 = (a11, -a01)/det */
            w0.re = inv00;
            w0.im = 0.0;
            w1.re = inv01r;
            w1.im = inv01i;
        } else {                   /* Ainv 第 1 行 = (-conj(a01), a00)/det */
            w0.re = inv01r;
            w0.im = nt_cast(k, -inv01i);
            w1.re = inv11;
            w1.im = 0.0;
        }
        acc = c_add(k, c_mul(k, w0, b[0]), c_mul(k, w1, b[1]));
        out[l].re = cst(k, acc.re, sat);
        out[l].im = cst(k, acc.im, sat);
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
    size_t rel_cap, rel_n = 0, pooled_over = 0, pooled_tot = 0;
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
    rel_cap = (size_t)n * NLAY * 2u + 16u;
    rel = malloc(rel_cap * sizeof(*rel));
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
            nc h[NANT][NLAY], yp[NANT][NLAY][NPIL], yd[NANT], pil[NPIL], sym[NLAY];
            nc ref[NLAY], got[NLAY];
            double sig2;
            int l, c;

            gen_sample(&rng, snrs[si], h, yp, yd, sym, pil, &sig2);
            equalize(NT_DOUBLE, h, yp, yd, pil, sig2, ref, &sat);
            equalize(kind, h, yp, yd, pil, sig2, got, &sat);
            for (l = 0; l < NLAY; l++) {
                const double rv[2] = { ref[l].re, ref[l].im };
                const double gv[2] = { got[l].re, got[l].im };

                for (c = 0; c < 2; c++) {
                    double r = rv[c], g = gv[c];
                    double d = fabs(g - r);
                    double den = fabs(r) > 1e-30 ? fabs(r) : 1e-30;

                    if (d > 2e-3 * den) g_over++;
                    g_tot++;
                    if (rel_n < rel_cap) rel[rel_n++] = d / den;
                    sig_pow += r * r;
                    err_pow += d * d;
                }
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
    /* 门禁口径：工作 SNR 范围内最坏一组的超容差比例（保守取值） */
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
    printf("RESULT op=mmse dtype=%s\n", nt_name(kind));
    free(rel);
    return 0;
}