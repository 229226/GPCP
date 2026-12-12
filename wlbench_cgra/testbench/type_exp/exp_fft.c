/* exp_fft.c —— FFT 的元素级精度实验（契约 C-EXPIO@1）
 *
 * 迭代 radix-2 DIT FFT（N=64），与 core/wl_phy_fft 的前向 DFT 同一定义
 * （e^{-j2πnk/N}）。double 为参考基线；其余类型在每步运算后按 nt_* 舍入。
 *
 * NT_BFP16 走块浮点：每个蝶形组先按组内幅度最大值归一化（exp=frexp 指数），
 * 组内蝶形输出各乘 0.5（分级缩放，防止 16 位尾数溢出），组结束后乘回
 * 2^(exp+1)；尾数按 qtypes.h 的 NT_BFP16（16-bit Q14）逐级舍入，
 * 即 core/wl_fft_blk.c 的 BFP + 分级缩放同族做法。
 *
 * 用法：exp_fft --dtype <NT_NAME> --n <SAMPLES> [--snr <DB>]
 *   FFT 是无噪声的纯变换，--snr 仅接受以统一接口（精度指标与 SNR 无关）；
 *   默认仍按 10/20 dB 两组各取半数样本。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qtypes.h"

#define FFT_N      64
#define FFT_LOG2N  6
#define FFT_HALF   (FFT_N / 2)
#define REL_CAP    (1u << 21)      /* 分位数统计的子样上限（内存约 16 MB） */

static double s_twr[FFT_HALF], s_twi[FFT_HALF];
static int    s_br[FFT_N];
static int    s_ready = 0;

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

static void rng_init(rng_t *r, uint64_t seed)
{
    r->state = 0u;
    r->inc = (seed << 1) | 1u;
    rng_u32(r);
    r->state += seed;
    rng_u32(r);
}

static void fft_init(void)
{
    int i, k;

    if (s_ready) return;
    for (k = 0; k < FFT_HALF; k++) {
        double ph = -2.0 * NT_PI * (double)k / (double)FFT_N;

        s_twr[k] = cos(ph);
        s_twi[k] = sin(ph);
    }
    for (i = 0; i < FFT_N; i++) {
        int x = i, rev = 0, b;

        for (b = 0; b < FFT_LOG2N; b++) {
            rev = (rev << 1) | (x & 1);
            x >>= 1;
        }
        s_br[i] = rev;
    }
    s_ready = 1;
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

/* 一次 64 点前向 FFT；double 与任意 nt_kind 共用同一结构。 */
static void fft_run(nt_kind k, const double *xr, const double *xi,
                    double *orr, double *oi, long *sat)
{
    const int isbfp = (k == NT_BFP16);
    double re[FFT_N], im[FFT_N];
    int i, len, g, kk;

    for (i = 0; i < FFT_N; i++) {
        int p = s_br[i];

        re[i] = cst(k, xr[p], sat);
        im[i] = cst(k, xi[p], sat);
    }

    for (len = 2; len <= FFT_N; len <<= 1) {
        int half = len >> 1;

        for (g = 0; g < FFT_N; g += len) {
            double gain = 1.0;

            if (isbfp) {
                double m = 0.0, sc;
                int e = 0;

                for (i = 0; i < len; i++) {
                    double a = fabs(re[g + i]), b = fabs(im[g + i]);

                    if (a > m) m = a;
                    if (b > m) m = b;
                }
                if (m > 0.0) (void)frexp(m, &e);   /* m·2^-e ∈ [0.5,1) */
                sc = ldexp(1.0, -e);
                for (i = 0; i < len; i++) {
                    re[g + i] = cst(k, re[g + i] * sc, sat);
                    im[g + i] = cst(k, im[g + i] * sc, sat);
                }
                gain = ldexp(1.0, e + 1);          /* 还原归一化 × 蝶形 0.5 */
            }

            for (kk = 0; kk < half; kk++) {
                int a = g + kk, b = g + kk + half;
                double wr = nt_cast(k, s_twr[kk * (FFT_N / len)]);
                double wi = nt_cast(k, s_twi[kk * (FFT_N / len)]);
                double ur = re[a], ui = im[a];
                double vr = re[b], vi = im[b];

                if (isbfp) {
                    /* 与非 BFP 路径同一个 DIT 蝶形：tr=v·w，a=u+tr，b=u−tr。
                     * 尾数按 Q14 逐级舍入；输出各乘 0.5 分级缩放，组末乘回 2^(exp+1)。 */
                    double tr = cst(k, vr * wr - vi * wi, sat);
                    double ti = cst(k, vr * wi + vi * wr, sat);

                    re[a] = cst(k, 0.5 * (ur + tr), sat);
                    im[a] = cst(k, 0.5 * (ui + ti), sat);
                    re[b] = cst(k, 0.5 * (ur - tr), sat);
                    im[b] = cst(k, 0.5 * (ui - ti), sat);
                } else {
                    double tr = nt_sub(k, nt_mul(k, vr, wr), nt_mul(k, vi, wi));
                    double ti = nt_add(k, nt_mul(k, vr, wi), nt_mul(k, vi, wr));

                    re[a] = nt_add(k, ur, tr);
                    im[a] = nt_add(k, ui, ti);
                    re[b] = nt_sub(k, ur, tr);
                    im[b] = nt_sub(k, ui, ti);
                }
            }

            if (isbfp) {
                for (i = 0; i < len; i++) {
                    re[g + i] *= gain;
                    im[g + i] *= gain;
                }
            }
        }
    }

    for (i = 0; i < FFT_N; i++) {
        orr[i] = re[i];
        oi[i] = im[i];
    }
}

/* 生成 64 点复基带输入（QPSK 恒模，纯变换、无噪声源）。 */
static void gen_input(rng_t *r, double *xr, double *xi)
{
    const double sh = 0.7071067811865476;
    int i;

    for (i = 0; i < FFT_N; i++) {
        xr[i] = (rng_u32(r) & 1u ? 1.0 : -1.0) * sh;
        xi[i] = (rng_u32(r) & 1u ? 1.0 : -1.0) * sh;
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
    size_t rel_n = 0, pooled_over = 0, pooled_tot = 0, i;
    double worst_frac = 0.0;
    long sat = 0;
    double sig_pow = 0.0, err_pow = 0.0;

    for (i = 1; (int)i < argc; i++) {
        if (strcmp(argv[i], "--dtype") == 0 && (int)i + 1 < argc) {
            dname = argv[++i];
        } else if (strcmp(argv[i], "--n") == 0 && (int)i + 1 < argc) {
            n = atol(argv[++i]);
        } else if (strcmp(argv[i], "--snr") == 0 && (int)i + 1 < argc) {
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

    fft_init();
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
            double xr[FFT_N], xi[FFT_N], rr[FFT_N], ri[FFT_N];
            double gr[FFT_N], gi[FFT_N];
            int b;

            gen_input(&rng, xr, xi);
            fft_run(NT_DOUBLE, xr, xi, rr, ri, NULL);
            fft_run(kind, xr, xi, gr, gi, &sat);
            for (b = 0; b < FFT_N; b++) {
                double rv[2] = { rr[b], ri[b] };
                double gv[2] = { gr[b], gi[b] };
                int c;

                for (c = 0; c < 2; c++) {
                    double r = rv[c], g = gv[c];
                    double d = fabs(g - r);
                    double den = fabs(r) > 1e-30 ? fabs(r) : 1e-30;

                    if (d > 2e-3 * den) g_over++;
                    g_tot++;
                    if (rel_n < REL_CAP) rel[rel_n++] = d / den;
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
    printf("RESULT op=fft dtype=%s\n", nt_name(kind));
    free(rel);
    return 0;
}