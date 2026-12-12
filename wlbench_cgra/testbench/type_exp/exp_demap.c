/* exp_demap.c —— QAM16 max-log LLR 的元素级精度实验（契约 C-EXPIO@1）
 *
 * 算法与 core/wl_phy.c 的 wl_phy_demap(/QAM16) 一致：逐符号、逐轴、
 * 逐 bit 求两类最近星座点的平方距离差，乘 1/σ² 后限幅 ±64，
 * 再按 ×64 定标舍入到 int16（与 core/wl_demap_cgra.c 的 LLR 输出口径一致）。
 *
 * 每一步实数运算都经 nt_* 按目标类型舍入；double 即参考基线。
 *
 * 用法：exp_demap --dtype <NT_NAME> --n <SAMPLES> [--snr <DB>]
 *   默认覆盖 10 与 20 dB 两组（各取半数样本），metric 为两组汇总。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qtypes.h"

#define QAM_M    2                 /* 每轴 2 bit */
#define QAM_MSZ  4                 /* 每轴 4 个电平 */
#define QAM_QM   4                 /* 16QAM: 4 bit/符号 */
#define LLR_MAX  64.0              /* 限幅 ±64（wl_demap_cgra.c） */

/* 归一化 16QAM 轴电平：amp[k] = (2k-(M-1))/sqrt(10)。 */
static const double s_axis[QAM_MSZ] = {
    -3.0 / 3.1622776601683795, -1.0 / 3.1622776601683795,
     1.0 / 3.1622776601683795,  3.0 / 3.1622776601683795
};

/* Gray 反查（与 wl_phy.c 的 s_ginv[2] 同源）：v^(v>>1)==k。 */
static const int s_ginv[QAM_MSZ] = { 0, 1, 3, 2 };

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

/* ---- 类型上限（统计饱和次数；只影响 sat_cnt，不改变数值路径） ---- */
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

/* 限幅 ±64 后 ×64 定标到 int16（wl_demap_cgra.c 的 (v±512)>>10 等价式）。 */
static int16_t llr_i16(double v)
{
    double q = v * 64.0;
    long r = (long)(q >= 0.0 ? floor(q + 0.5) : ceil(q - 0.5));

    if (r > 32767) r = 32767;
    else if (r < -32768) r = -32768;
    return (int16_t)r;
}

/* 一次逐符号 demap；double 与任意 nt_kind 走同一结构（每步 nt_*）。 */
static void demap_run(nt_kind k, double yr_in, double yi_in, double sigma2,
                      int16_t llr[QAM_QM], long *sat)
{
    const double inv = nt_div(k, 1.0, cst(k, sigma2, sat));
    const double yv[2] = { cst(k, yr_in, sat), cst(k, yi_in, sat) };
    int ax, j, lv;

    for (ax = 0; ax < 2; ax++) {
        for (j = 0; j < QAM_M; j++) {
            double best0 = 1e30, best1 = 1e30;
            double diff, v;

            for (lv = 0; lv < QAM_MSZ; lv++) {
                double d = nt_sub(k, yv[ax], nt_cast(k, s_axis[lv]));
                double d2 = nt_mul(k, d, d);
                int bit = (s_ginv[lv] >> (QAM_M - 1 - j)) & 1;

                if (bit) {
                    if (d2 < best1) best1 = d2;
                } else {
                    if (d2 < best0) best0 = d2;
                }
            }
            diff = nt_sub(k, best1, best0);
            v = nt_mul(k, diff, inv);
            if (v > LLR_MAX) {
                v = LLR_MAX;
                if (sat) (*sat)++;
            } else if (v < -LLR_MAX) {
                v = -LLR_MAX;
                if (sat) (*sat)++;
            }
            llr[ax * QAM_M + j] = llr_i16(v);
        }
    }
}

/* 生成一个 16QAM 符号并加复高斯噪声（每维方差 σ²/2）。 */
static void gen_symbol(rng_t *r, double snr_db, double *yr, double *yi)
{

    int b[QAM_QM], vi = 0, vq = 0, i;
    double sig2 = pow(10.0, -snr_db / 10.0);
    double sl = sqrt(sig2 * 0.5);
    double sre, sim;

    for (i = 0; i < QAM_QM; i++) b[i] = (int)(rng_u32(r) & 1u);
    for (i = 0; i < QAM_M; i++) {
        vi = (vi << 1) | b[i];
        vq = (vq << 1) | b[QAM_M + i];
    }
    sre = s_axis[vi ^ (vi >> 1)];
    sim = s_axis[vq ^ (vq >> 1)];
    *yr = sre + rng_gauss(r) * sl;
    *yi = sim + rng_gauss(r) * sl;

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
    rel_cap = (size_t)n * QAM_QM + 16u;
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
            double yr, yi;
            int16_t ref[QAM_QM], got[QAM_QM];
            int j;

            gen_symbol(&rng, snrs[si], &yr, &yi);
            demap_run(NT_DOUBLE, yr, yi, pow(10.0, -snrs[si] / 10.0), ref, NULL);
            demap_run(kind, yr, yi, pow(10.0, -snrs[si] / 10.0), got, &sat);
            for (j = 0; j < QAM_QM; j++) {
                double r = (double)ref[j], g = (double)got[j];
                double d = fabs(g - r);
                double den = fabs(r) > 1e-30 ? fabs(r) : 1e-30;

                if (d > 2e-3 * den) g_over++;
                g_tot++;
                if (rel_n < rel_cap) rel[rel_n++] = d / den;
                sig_pow += r * r;
                err_pow += d * d;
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
    printf("RESULT op=demap dtype=%s\n", nt_name(kind));
    free(rel);
    return 0;
}