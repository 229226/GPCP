/* exp2_common.c —— S1 参数化精度实验公共实现（C-EXP2@1） */
#include "exp2.h"

#include <string.h>

/* ---------------- RNG ---------------- */

void exp2_rng_init(exp2_rng *r, uint64_t seed)
{
    r->state = 0u;
    r->inc = (seed << 1) | 1u;
    exp2_rng_u32(r);
    r->state += seed;
    exp2_rng_u32(r);
}

uint32_t exp2_rng_u32(exp2_rng *r)
{
    uint64_t old = r->state;
    uint32_t x, rot;

    r->state = old * 6364136223846793005ULL + r->inc;
    x = (uint32_t)(((old >> 18) ^ old) >> 27);
    rot = (uint32_t)(old >> 59);
    return (x >> rot) | (x << ((-rot) & 31));
}

double exp2_rng_u01(exp2_rng *r)
{
    return (double)(exp2_rng_u32(r) >> 8) * (1.0 / 16777216.0);
}

double exp2_rng_gauss(exp2_rng *r)
{
    double u1 = exp2_rng_u01(r);
    double u2 = exp2_rng_u01(r);

    if (u1 <= 1e-12) u1 = 1e-12;
    return sqrt(-2.0 * log(u1)) * cos(2.0 * NT_PI * u2);
}

/* ---------------- relstat ---------------- */

static int cmp_double(const void *pa, const void *pb)
{
    double a = *(const double *)pa, b = *(const double *)pb;

    return (a > b) - (a < b);
}

void exp2_relstat_init(exp2_relstat *s)
{
    memset(s, 0, sizeof(*s));
}

void exp2_relstat_free(exp2_relstat *s)
{
    free(s->refabs);
    free(s->err);
    memset(s, 0, sizeof(*s));
}

void exp2_relstat_push(exp2_relstat *s, double ref, double got)
{
    double e = got - ref, ae = fabs(e), ar = fabs(ref);

    if (s->n == s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 65536;
        float *nr = (float *)realloc(s->refabs, nc * sizeof(float));
        float *ne = (float *)realloc(s->err, nc * sizeof(float));

        if (!nr || !ne) {
            fprintf(stderr, "relstat: out of memory\n");
            exit(2);
        }
        s->refabs = nr;
        s->err = ne;
        s->cap = nc;
    }
    s->refabs[s->n] = (float)ar;
    s->err[s->n] = (float)ae;
    s->sig_pow += ref * ref;
    s->err_pow += e * e;
    if (ae > 2e-3 * (ar > 1e-30 ? ar : 1e-30)) s->over_strict++;
    s->n++;
}

void exp2_relstat_finish(exp2_relstat *s, exp2_res *r)
{
    size_t i, over = 0, n = s->n;
    double rms = n ? sqrt(s->sig_pow / (double)n) : 0.0;
    double floor = 1e-3 * rms;
    double *rel = n ? (double *)malloc(n * sizeof(double)) : NULL;
    double mx = 0.0;

    if (n && !rel) {
        fprintf(stderr, "relstat: out of memory\n");
        exit(2);
    }
    for (i = 0; i < n; i++) {
        double den = s->refabs[i] > floor ? s->refabs[i] : floor;
        double v = s->err[i] / den;

        rel[i] = v;
        if (s->err[i] > 2e-3 * den) over++;
        if (v > mx) mx = v;
    }
    if (n) qsort(rel, n, sizeof(double), cmp_double);
    r->over2e3_frac = n ? (double)over / (double)n : 0.0;
    r->over2e3_strict = n ? (double)s->over_strict / (double)n : 0.0;
    r->median_rel = n ? rel[n / 2] : 0.0;
    r->p99_rel = n ? rel[(size_t)(0.99 * (double)(n - 1))] : 0.0;
    r->max_rel = mx;
    r->snr_db = s->err_pow > 0.0
                    ? 10.0 * log10(s->sig_pow / s->err_pow)
                    : 300.0;
    r->evm_rms = s->sig_pow > 0.0 ? sqrt(s->err_pow / s->sig_pow) : 0.0;
    r->nsamp += (long)n;
    free(rel);
}

/* ---------------- double 复线性代数 ---------------- */

static cx cx_divv(cx a, cx b)
{
    double d = b.re * b.re + b.im * b.im;

    if (d < 1e-300) d = 1e-300;
    return cx_make((a.re * b.re + a.im * b.im) / d,
                   (a.im * b.re - a.re * b.im) / d);
}

/* 原地 Gauss-Jordan：A·x=b，A 被破坏（变为单位阵），b 返回解。
 * 返回 0 成功；-1 奇异（|pivot|² < 1e-28）。 */
int cx_solve(cx *A, cx *b, int n)
{
    int c, i, j, p;

    for (c = 0; c < n; c++) {
        double best = cx_abs2(A[c * n + c]);

        p = c;
        for (i = c + 1; i < n; i++) {
            double a = cx_abs2(A[i * n + c]);
            if (a > best) {
                best = a;
                p = i;
            }
        }
        if (best < 1e-28) return -1;
        if (p != c) {
            for (j = 0; j < n; j++) {
                cx t = A[c * n + j];
                A[c * n + j] = A[p * n + j];
                A[p * n + j] = t;
            }
            {
                cx t = b[c];
                b[c] = b[p];
                b[p] = t;
            }
        }
        {
            cx piv = A[c * n + c];

            for (j = c; j < n; j++)
                A[c * n + j] = cx_divv(A[c * n + j], piv);
            b[c] = cx_divv(b[c], piv);
        }
        for (i = 0; i < n; i++) {
            cx fac;

            if (i == c) continue;
            fac = A[i * n + c];
            if (fac.re == 0.0 && fac.im == 0.0) continue;
            for (j = c; j < n; j++)
                A[i * n + j] = cx_sub(A[i * n + j],
                                      cx_mul(fac, A[c * n + j]));
            b[i] = cx_sub(b[i], cx_mul(fac, b[c]));
        }
    }
    return 0;
}

/* inv = A^{-1}（Gauss-Jordan，A 不变）。 */
int cx_inv(const cx *A, cx *inv, int n)
{
    cx *M = (cx *)malloc((size_t)n * n * sizeof(cx));
    int c, i, j, p, ret = 0;

    if (!M) return -1;
    memcpy(M, A, (size_t)n * n * sizeof(cx));
    for (i = 0; i < n; i++)
        for (j = 0; j < n; j++)
            inv[i * n + j] = cx_make(i == j ? 1.0 : 0.0, 0.0);

    for (c = 0; c < n; c++) {
        double best = cx_abs2(M[c * n + c]);

        p = c;
        for (i = c + 1; i < n; i++) {
            double a = cx_abs2(M[i * n + c]);
            if (a > best) {
                best = a;
                p = i;
            }
        }
        if (best < 1e-28) {
            ret = -1;
            break;
        }
        if (p != c) {
            for (j = 0; j < n; j++) {
                cx t = M[c * n + j];
                M[c * n + j] = M[p * n + j];
                M[p * n + j] = t;
                t = inv[c * n + j];
                inv[c * n + j] = inv[p * n + j];
                inv[p * n + j] = t;
            }
        }
        {
            cx piv = M[c * n + c];

            for (j = 0; j < n; j++) {
                M[c * n + j] = cx_divv(M[c * n + j], piv);
                inv[c * n + j] = cx_divv(inv[c * n + j], piv);
            }
        }
        for (i = 0; i < n; i++) {
            cx fac;

            if (i == c) continue;
            fac = M[i * n + c];
            if (fac.re == 0.0 && fac.im == 0.0) continue;
            for (j = 0; j < n; j++) {
                M[i * n + j] = cx_sub(M[i * n + j],
                                      cx_mul(fac, M[c * n + j]));
                inv[i * n + j] = cx_sub(inv[i * n + j],
                                        cx_mul(fac, inv[c * n + j]));
            }
        }
    }
    free(M);
    return ret;
}

void cx_matmul(const cx *A, const cx *B, cx *C, int n)
{
    int i, j, k;

    for (i = 0; i < n; i++) {
        for (j = 0; j < n; j++) {
            cx acc = cx_make(0.0, 0.0);
            for (k = 0; k < n; k++)
                acc = cx_add(acc, cx_mul(A[i * n + k], B[k * n + j]));
            C[i * n + j] = acc;
        }
    }
}

/* ---------------- 名称 ---------------- */

const char *exp2_corr_name(int corr)
{
    switch (corr) {
    case 0: return "low";
    case 1: return "mid";
    case 2: return "high";
    default: return "na";
    }
}

const char *exp2_arith_name(int a)
{
    switch (a) {
    case 0: return "unscaled";
    case 1: return "scaled";
    default: return "bfp";
    }
}

const char *exp2_est_name(int e) { return e ? "lmmse" : "ls"; }
const char *exp2_chan_name(int c)
{
    switch (c) {
    case 0: return "epa";
    case 1: return "eva";
    default: return "etu";
    }
}
const char *exp2_doppler_name(int d) { return d ? "high" : "low"; }

static const char *ldpc_mode_name(int m)
{
    switch (m) {
    case LDPC_MODE_PREC: return "prec";
    case LDPC_MODE_CALIB: return "calib";
    case LDPC_MODE_BLER: return "bler";
    default: return "iter";
    }
}

static const char *ldpc_chan_name(int ch)
{
    return ch ? "tdlc" : "awgn";
}

/* ---------------- 参数解析 ---------------- */

static int parse_fmt_name(const char *s, it_kind *k)
{
    static const struct { const char *n; it_kind k; } tab[] = {
        { "double", IT_DOUBLE }, { "f32", IT_F32 }, { "f16", IT_F16 },
        { "bf16", IT_BF16 }, { "bfp16", IT_BFP16 },
        { "i16q14", IT_I16Q14 }, { "i16q15", IT_I16Q15 },
        { "i8llr", IT_I8LLR }, { "i6llr", IT_I6LLR },
        { "i4llr", IT_I4LLR },
        { "i8", IT_I8LLR }, { "i6", IT_I6LLR }, { "i4", IT_I4LLR },
    };
    size_t i;

    for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(s, tab[i].n) == 0) {
            *k = tab[i].k;
            return 0;
        }
    }
    return -1;
}

static int parse_rnd(const char *s, it_round *r)
{
    if (strcmp(s, "rne") == 0) {
        *r = IT_RNE;
        return 0;
    }
    if (strcmp(s, "half") == 0 || strcmp(s, "half_away") == 0) {
        *r = IT_HALF_AWAY;
        return 0;
    }
    return -1;
}

int exp2_parse_args(int argc, char **argv, exp2_cfg *c, const char **out_path)
{
    it_kind kind = IT_DOUBLE;
    it_round rnd = IT_RNE;
    int have_op = 0, have_fmt = 0, have_n = 0, have_out = 0;
    int have_scale = 0, have_clip = 0, have_ref = 0;
    int acc_bits = 32;
    int i;

    memset(c, 0, sizeof(*c));
    c->n = 0;
    c->seed = 12345;
    c->nant = 2;
    c->nlay = 2;
    c->snr_db = 20.0;
    c->corr = 1;
    c->norm = 1;
    c->qam = 16;
    c->llr_scale = 1.0;
    c->llr_clip = 0.0;
    c->fft_n = 64;
    c->arith = 0;
    c->backoff_db = 0.0;
    c->est = 0;
    c->chan = 0;
    c->doppler = 0;
    c->ldpc_bg = 2;
    c->ldpc_zc = 64;
    c->ldpc_rate = 0.5;
    c->ldpc_chan = 0;
    c->ldpc_alpha = 0.8125;
    c->ldpc_alpha_num = 13;
    c->ldpc_alpha_shift = 4;
    c->ldpc_mode = LDPC_MODE_PREC;
    c->ldpc_max_iter = 30;
    c->ldpc_early_stop = 0;
    c->ldpc_min_errors = 100;
    c->ldpc_min_bits = 1000000L;
    c->ldpc_max_bits = 100000000L;
    c->ldpc_agree_blocks = 100;
    c->ldpc_offset_db = 0.0;
    c->ldpc_ref_snr_db = 0.0;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;

#define NEEDV() do { if (!v) { fprintf(stderr, "missing value for %s\n", a); return 2; } i++; } while (0)
        if (strcmp(a, "--op") == 0) {
            NEEDV();
            c->op = v;
            have_op = 1;
        } else if (strcmp(a, "--fmt") == 0) {
            NEEDV();
            if (parse_fmt_name(v, &kind) != 0) {
                fprintf(stderr, "bad --fmt %s\n", v);
                return 2;
            }
            have_fmt = 1;
        } else if (strcmp(a, "--rnd") == 0) {
            NEEDV();
            if (parse_rnd(v, &rnd) != 0) {
                fprintf(stderr, "bad --rnd %s\n", v);
                return 2;
            }
        } else if (strcmp(a, "--acc-bits") == 0) {
            NEEDV();
            acc_bits = atoi(v);
        } else if (strcmp(a, "--n") == 0) {
            NEEDV();
            c->n = atoi(v);
            have_n = 1;
        } else if (strcmp(a, "--seed") == 0) {
            NEEDV();
            c->seed = strtoull(v, NULL, 0);
        } else if (strcmp(a, "--out") == 0) {
            NEEDV();
            *out_path = v;
            have_out = 1;
        } else if (strcmp(a, "--nant") == 0) {
            NEEDV();
            c->nant = atoi(v);
        } else if (strcmp(a, "--nlay") == 0) {
            NEEDV();
            c->nlay = atoi(v);
        } else if (strcmp(a, "--snr") == 0) {
            NEEDV();
            c->snr_db = atof(v);
        } else if (strcmp(a, "--corr") == 0) {
            NEEDV();
            if (strcmp(v, "na") == 0 || strcmp(v, "none") == 0) c->corr = -1;
            else if (strcmp(v, "low") == 0) c->corr = 0;
            else if (strcmp(v, "mid") == 0) c->corr = 1;
            else if (strcmp(v, "high") == 0) c->corr = 2;
            else {
                fprintf(stderr, "bad --corr %s\n", v);
                return 2;
            }
        } else if (strcmp(a, "--norm") == 0) {
            NEEDV();
            c->norm = atoi(v);
        } else if (strcmp(a, "--qam") == 0) {
            NEEDV();
            c->qam = atoi(v);
        } else if (strcmp(a, "--llr-scale") == 0) {
            NEEDV();
            c->llr_scale = atof(v);
            have_scale = 1;
        } else if (strcmp(a, "--llr-clip") == 0) {
            NEEDV();
            c->llr_clip = atof(v);
            have_clip = 1;
        } else if (strcmp(a, "--bg") == 0) {
            NEEDV();
            c->ldpc_bg = atoi(v);
        } else if (strcmp(a, "--zc") == 0) {
            NEEDV();
            c->ldpc_zc = atoi(v);
        } else if (strcmp(a, "--rate") == 0) {
            NEEDV();
            c->ldpc_rate = atof(v);
        } else if (strcmp(a, "--fading") == 0) {
            NEEDV();
            if (strcmp(v, "awgn") == 0) c->ldpc_chan = 0;
            else if (strcmp(v, "tdlc") == 0 || strcmp(v, "tdl-c") == 0)
                c->ldpc_chan = 1;
            else {
                fprintf(stderr, "bad --fading %s\n", v);
                return 2;
            }
        } else if (strcmp(a, "--alpha") == 0) {
            NEEDV();
            c->ldpc_alpha = atof(v);
        } else if (strcmp(a, "--ldpc-mode") == 0) {
            NEEDV();
            if (strcmp(v, "prec") == 0) c->ldpc_mode = LDPC_MODE_PREC;
            else if (strcmp(v, "calib") == 0) c->ldpc_mode = LDPC_MODE_CALIB;
            else if (strcmp(v, "bler") == 0) c->ldpc_mode = LDPC_MODE_BLER;
            else if (strcmp(v, "iter") == 0) c->ldpc_mode = LDPC_MODE_ITER;
            else {
                fprintf(stderr, "bad --ldpc-mode %s\n", v);
                return 2;
            }
        } else if (strcmp(a, "--max-iter") == 0) {
            NEEDV();
            c->ldpc_max_iter = atoi(v);
        } else if (strcmp(a, "--early-stop") == 0) {
            NEEDV();
            c->ldpc_early_stop = atoi(v) != 0;
        } else if (strcmp(a, "--min-errors") == 0) {
            NEEDV();
            c->ldpc_min_errors = atol(v);
        } else if (strcmp(a, "--min-bits") == 0) {
            NEEDV();
            c->ldpc_min_bits = atol(v);
        } else if (strcmp(a, "--max-bits") == 0) {
            NEEDV();
            c->ldpc_max_bits = atol(v);
        } else if (strcmp(a, "--agree-blocks") == 0) {
            NEEDV();
            c->ldpc_agree_blocks = atol(v);
        } else if (strcmp(a, "--offset") == 0) {
            NEEDV();
            c->ldpc_offset_db = atof(v);
        } else if (strcmp(a, "--ref-snr") == 0) {
            NEEDV();
            c->ldpc_ref_snr_db = atof(v);
            have_ref = 1;
        } else if (strcmp(a, "--nfft") == 0) {
            NEEDV();
            c->fft_n = atoi(v);
        } else if (strcmp(a, "--arith") == 0) {
            NEEDV();
            if (strcmp(v, "unscaled") == 0) c->arith = 0;
            else if (strcmp(v, "scaled") == 0) c->arith = 1;
            else if (strcmp(v, "bfp") == 0) c->arith = 2;
            else {
                fprintf(stderr, "bad --arith %s\n", v);
                return 2;
            }
        } else if (strcmp(a, "--backoff") == 0) {
            NEEDV();
            c->backoff_db = atof(v);
        } else if (strcmp(a, "--est") == 0) {
            NEEDV();
            if (strcmp(v, "ls") == 0) c->est = 0;
            else if (strcmp(v, "lmmse") == 0) c->est = 1;
            else {
                fprintf(stderr, "bad --est %s\n", v);
                return 2;
            }
        } else if (strcmp(a, "--chan") == 0) {
            NEEDV();
            if (strcmp(v, "epa") == 0) c->chan = 0;
            else if (strcmp(v, "eva") == 0) c->chan = 1;
            else if (strcmp(v, "etu") == 0) c->chan = 2;
            else {
                fprintf(stderr, "bad --chan %s\n", v);
                return 2;
            }
        } else if (strcmp(a, "--doppler") == 0) {
            NEEDV();
            if (strcmp(v, "low") == 0) c->doppler = 0;
            else if (strcmp(v, "high") == 0) c->doppler = 1;
            else {
                fprintf(stderr, "bad --doppler %s\n", v);
                return 2;
            }
        } else {
            fprintf(stderr, "unknown option %s\n", a);
            return 2;
        }
#undef NEEDV
    }
    if (!have_op || !have_fmt || !have_n || !have_out) {
        fprintf(stderr, "required: --op --fmt --n --out\n");
        return 2;
    }
    if (c->n <= 0 || c->n > 20000000L) {
        fprintf(stderr, "bad --n %d\n", c->n);
        return 2;
    }
    if (strcmp(c->op, "ldpc") == 0 && !have_scale) {
        /* 物理 LLR -> 存储整数；默认值使各格式量程覆盖瀑布区 LLR。 */
        if (kind == IT_I16Q14) c->llr_scale = 1.0 / 128.0;
        else if (kind == IT_I8LLR) c->llr_scale = 2.0;
        else if (kind == IT_I6LLR) c->llr_scale = 1.0;
        else if (kind == IT_I4LLR) c->llr_scale = 0.5;
        else c->llr_scale = 1.0;
    }
    if (!have_clip) c->llr_clip = 0.0;
    c->fmt = it_make_fmt(kind, rnd, acc_bits);
    c->fmt.llr_scale = c->llr_scale;
    c->fmt.llr_clip = c->llr_clip;

    if (strcmp(c->op, "mmse") == 0) {
        if (c->nant != c->nlay || c->nant < 1 || c->nant > 4) {
            fprintf(stderr, "mmse: need nant==nlay in 1/2/4\n");
            return 2;
        }
        if (c->nant == 1) c->corr = -1;
    } else if (strcmp(c->op, "demap") == 0) {
        if (c->qam != 4 && c->qam != 16 && c->qam != 64 && c->qam != 256) {
            fprintf(stderr, "demap: --qam must be 4/16/64/256\n");
            return 2;
        }
        if (!it_is_llr(kind) && kind != IT_I16Q14) {
            fprintf(stderr, "demap: --fmt must be i4llr/i6llr/i8llr/i16q14\n");
            return 2;
        }
        if (c->llr_scale <= 0.0) {
            fprintf(stderr, "demap: --llr-scale must be > 0\n");
            return 2;
        }
    } else if (strcmp(c->op, "fft") == 0) {
        if (c->fft_n < 16 || c->fft_n > 16384 ||
            (c->fft_n & (c->fft_n - 1)) != 0) {
            fprintf(stderr, "fft: --nfft must be power of 2 in [16,16384]\n");
            return 2;
        }
        if (kind != IT_F32 && kind != IT_F16 && kind != IT_BF16 &&
            kind != IT_BFP16 && kind != IT_I16Q14) {
            fprintf(stderr, "fft: unsupported --fmt\n");
            return 2;
        }
        if (kind == IT_BFP16 && c->arith != 2) {
            fprintf(stderr, "fft: bfp16 requires --arith bfp\n");
            return 2;
        }
        if (kind != IT_BFP16 && c->arith == 2) {
            fprintf(stderr, "fft: --arith bfp only for bfp16\n");
            return 2;
        }
    } else if (strcmp(c->op, "channel") == 0) {
        if (kind != IT_F32 && kind != IT_I16Q14 && kind != IT_I16Q15) {
            fprintf(stderr, "channel: --fmt f32/i16q14/i16q15\n");
            return 2;
        }
    } else if (strcmp(c->op, "ldpc") == 0) {
        int zc_ok = c->ldpc_zc == 2 || c->ldpc_zc == 20 ||
                    c->ldpc_zc == 64 || c->ldpc_zc == 128 ||
                    c->ldpc_zc == 384;

        if (c->ldpc_bg != 1 && c->ldpc_bg != 2) {
            fprintf(stderr, "ldpc: --bg must be 1/2\n");
            return 2;
        }
        if (!zc_ok) {
            fprintf(stderr, "ldpc: --zc must be 2/20/64/128/384\n");
            return 2;
        }
        if (fabs(c->ldpc_rate - 1.0 / 3.0) > 1e-6 &&
            fabs(c->ldpc_rate - 0.5) > 1e-6 &&
            fabs(c->ldpc_rate - 2.0 / 3.0) > 1e-6 &&
            fabs(c->ldpc_rate - 0.75) > 1e-6 &&
            fabs(c->ldpc_rate - 0.92) > 1e-6) {
            fprintf(stderr, "ldpc: --rate must be 1/3,1/2,2/3,3/4,0.92\n");
            return 2;
        }
        if (kind != IT_DOUBLE && kind != IT_F32 && kind != IT_I4LLR &&
            kind != IT_I6LLR && kind != IT_I8LLR && kind != IT_I16Q14) {
            fprintf(stderr, "ldpc: --fmt double/f32/i4llr/i6llr/i8llr/i16q14\n");
            return 2;
        }
        if (c->ldpc_mode == LDPC_MODE_CALIB && kind != IT_DOUBLE) {
            fprintf(stderr, "ldpc: calib 模式只允许 --fmt double\n");
            return 2;
        }
        if (c->ldpc_mode == LDPC_MODE_BLER && !have_ref) {
            fprintf(stderr, "ldpc: bler 模式需要 --ref-snr\n");
            return 2;
        }
        if (fabs(c->ldpc_alpha - 0.75) < 1e-9) {
            c->ldpc_alpha_num = 3;
            c->ldpc_alpha_shift = 2;
        } else if (fabs(c->ldpc_alpha - 0.8125) < 1e-9) {
            c->ldpc_alpha_num = 13;
            c->ldpc_alpha_shift = 4;
        } else {
            fprintf(stderr, "ldpc: --alpha must be 0.75/0.8125\n");
            return 2;
        }
        if (c->ldpc_max_iter < 1 || c->ldpc_max_iter > 200) {
            fprintf(stderr, "ldpc: --max-iter in [1,200]\n");
            return 2;
        }
        if (c->ldpc_min_errors <= 0 || c->ldpc_min_bits <= 0 ||
            c->ldpc_max_bits < c->ldpc_min_bits) {
            fprintf(stderr, "ldpc: bad Monte Carlo limits\n");
            return 2;
        }
        if (c->ldpc_agree_blocks < 0 || c->ldpc_agree_blocks > 100000) {
            fprintf(stderr, "ldpc: bad --agree-blocks\n");
            return 2;
        }
        if (c->llr_scale <= 0.0) {
            fprintf(stderr, "ldpc: --llr-scale must be > 0\n");
            return 2;
        }
    } else {
        fprintf(stderr, "unknown --op %s\n", c->op);
        return 2;
    }
    return 0;
}

/* ---------------- 判定 ---------------- */

int exp2_judge(const exp2_cfg *c, const exp2_res *r, char *why, size_t whysz)
{
    int pass = 1;

    why[0] = '\0';
    if (strcmp(c->op, "ldpc") == 0) {
        if (c->ldpc_mode == LDPC_MODE_CALIB) {
            if (!r->pass_ok || !isfinite(r->snr30_db) ||
                !isfinite(r->snr10_db) || !isfinite(r->snr03_db)) {
                pass = 0;
                snprintf(why, whysz, "snr30/10/03 not found");
            }
        } else if (c->ldpc_mode == LDPC_MODE_BLER) {
            if (!r->pass_ok || !isfinite(r->bler) ||
                !isfinite(r->delta_snr_db) || !isfinite(r->bit_agree_ref)) {
                pass = 0;
                snprintf(why, whysz, "snr10/delta not found");
            }
        } else {
            if (!isfinite(r->bler) || !isfinite(r->ber_info) ||
                !isfinite(r->bit_agree_ref)) {
                pass = 0;
                snprintf(why, whysz, "non-finite metric");
            } else if (c->ldpc_mode == LDPC_MODE_PREC &&
                       c->fmt.kind != IT_DOUBLE &&
                       c->fmt.kind != IT_F32 &&
                       r->bit_agree_ref < 0.95) {
                pass = 0;
                snprintf(why, whysz, "bit_agree_ref=%.6f<0.95",
                         r->bit_agree_ref);
            }
        }
        return pass;
    }
    if (!isfinite(r->over2e3_frac) || !isfinite(r->snr_db) ||
        !isfinite(r->evm_rms)) {
        snprintf(why, whysz, "non-finite metric");
        return 0;
    }
    if (strcmp(c->op, "mmse") == 0 || strcmp(c->op, "channel") == 0) {
        if (r->over2e3_frac > 1e-3) {
            pass = 0;
            snprintf(why + strlen(why), whysz - strlen(why),
                     "over2e3_frac=%.3g>1e-3;", r->over2e3_frac);
        }
        if (r->evm_rms > 1e-3) {
            pass = 0;
            snprintf(why + strlen(why), whysz - strlen(why),
                     "evm_rms=%.3g>1e-3;", r->evm_rms);
        }
    } else if (strcmp(c->op, "fft") == 0) {
        if (r->snr_db < 60.0) {
            pass = 0;
            snprintf(why, whysz, "snr_db=%.2f<60;", r->snr_db);
        }
    } else if (strcmp(c->op, "demap") == 0) {
        if (r->bit_agree_ref < 0.999) {
            pass = 0;
            snprintf(why + strlen(why), whysz - strlen(why),
                     "bit_agree_ref=%.6f<0.999;", r->bit_agree_ref);
        }
        if (r->sat_frac > 1e-3) {
            pass = 0;
            snprintf(why + strlen(why), whysz - strlen(why),
                     "sat_frac=%.3g>1e-3;", r->sat_frac);
        }
    } else {
        pass = 0;
        snprintf(why, whysz, "unknown op");
    }
    return pass;
}

/* ---------------- JSON ---------------- */

static double finite_or(double v, double alt)
{
    return isfinite(v) ? v : alt;
}

int exp2_write_json(const char *path, const exp2_cfg *c, const exp2_res *r,
                    int pass, const char *why)
{
    FILE *f = fopen(path, "w");

    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return -1;
    }
    fprintf(f, "{\n  \"op\": \"%s\",\n  \"params\": {", c->op);
    fprintf(f, "\"fmt\": \"%s\", \"n\": %d, \"seed\": %llu, ",
            it_name(c->fmt.kind), c->n, (unsigned long long)c->seed);
    if (strcmp(c->op, "mmse") == 0) {
        fprintf(f, "\"nant\": %d, \"nlay\": %d, \"snr_db\": %.17g, "
                   "\"corr\": \"%s\", \"norm\": %d, \"rnd\": \"%s\", "
                   "\"acc_bits\": %d",
                c->nant, c->nlay, c->snr_db, exp2_corr_name(c->corr),
                c->norm, c->fmt.rnd == IT_RNE ? "rne" : "half_away",
                c->fmt.acc_bits);
    } else if (strcmp(c->op, "demap") == 0) {
        fprintf(f, "\"qam\": %d, \"snr_db\": %.17g, "
                   "\"llr_scale\": %.17g, \"llr_clip\": %.17g",
                c->qam, c->snr_db, c->llr_scale, c->llr_clip);
    } else if (strcmp(c->op, "fft") == 0) {
        fprintf(f, "\"nfft\": %d, \"arith\": \"%s\", \"backoff_db\": %.17g",
                c->fft_n, exp2_arith_name(c->arith), c->backoff_db);
    } else if (strcmp(c->op, "ldpc") == 0) {
        fprintf(f, "\"bg\": %d, \"zc\": %d, \"rate\": %.17g, "
                   "\"fading\": \"%s\", \"alpha\": %.17g, "
                   "\"ldpc_mode\": \"%s\", \"max_iter\": %d, "
                   "\"early_stop\": %d, \"offset_db\": %.17g, "
                   "\"ref_snr_db\": %.17g, \"rnd\": \"%s\", "
                   "\"llr_scale\": %.17g, \"llr_clip\": %.17g, "
                   "\"min_errors\": %ld, \"min_bits\": %ld, "
                   "\"max_bits\": %ld, \"agree_blocks\": %ld",
                c->ldpc_bg, c->ldpc_zc, c->ldpc_rate,
                ldpc_chan_name(c->ldpc_chan), c->ldpc_alpha,
                ldpc_mode_name(c->ldpc_mode), c->ldpc_max_iter,
                c->ldpc_early_stop, c->ldpc_offset_db, c->ldpc_ref_snr_db,
                c->fmt.rnd == IT_RNE ? "rne" : "half_away",
                c->llr_scale, c->llr_clip, c->ldpc_min_errors,
                c->ldpc_min_bits, c->ldpc_max_bits, c->ldpc_agree_blocks);
    } else {
        fprintf(f, "\"snr_db\": %.17g, \"est\": \"%s\", \"chan\": \"%s\", "
                   "\"doppler\": \"%s\"",
                c->snr_db, exp2_est_name(c->est), exp2_chan_name(c->chan),
                exp2_doppler_name(c->doppler));
    }
    fprintf(f, "},\n  \"metrics\": {\n");
    if (strcmp(c->op, "ldpc") == 0) {
        fprintf(f, "    \"snr_db\": %.17g,\n", finite_or(r->snr_db, 300.0));
        fprintf(f, "    \"snr10_db\": %.17g,\n", finite_or(r->snr10_db, -999.0));
        fprintf(f, "    \"snr10_found\": %s,\n",
                isfinite(r->snr10_db) ? "true" : "false");
        fprintf(f, "    \"snr30_db\": %.17g,\n", finite_or(r->snr30_db, -999.0));
        fprintf(f, "    \"snr03_db\": %.17g,\n", finite_or(r->snr03_db, -999.0));
        fprintf(f, "    \"delta_snr_db\": %.17g,\n",
                finite_or(r->delta_snr_db, -999.0));
        fprintf(f, "    \"ref_snr_db\": %.17g,\n",
                finite_or(r->ref_snr_db, -999.0));
        fprintf(f, "    \"bler\": %.17g,\n", finite_or(r->bler, 1.0));
        fprintf(f, "    \"bler_ci95\": %.17g,\n", finite_or(r->bler_ci95, 0.0));
        fprintf(f, "    \"ber_info\": %.17g,\n", finite_or(r->ber_info, 1.0));
        fprintf(f, "    \"ber_code\": %.17g,\n", finite_or(r->ber_code, 1.0));
        fprintf(f, "    \"blocks\": %ld,\n    \"block_errors\": %ld,\n",
                r->blocks, r->block_errors);
        fprintf(f, "    \"info_bits\": %ld,\n    \"code_bits\": %ld,\n",
                r->info_bits, r->code_bits);
        fprintf(f, "    \"info_errors\": %ld,\n    \"code_errors\": %ld,\n",
                r->info_errors, r->code_errors);
        fprintf(f, "    \"iters_mean\": %.17g,\n",
                finite_or(r->iters_mean, 0.0));
        fprintf(f, "    \"bit_agree_ref\": %.17g,\n",
                finite_or(r->bit_agree_ref, 0.0));
        fprintf(f, "    \"bit_agree_true\": %.17g,\n",
                finite_or(r->bit_agree_true, 0.0));
        fprintf(f, "    \"agree_bits\": %ld,\n    \"agree_samples\": %ld,\n",
                r->agree_bits, r->agree_samples);
        fprintf(f, "    \"ref_bler\": %.17g,\n",
                finite_or(r->ref_bler, -1.0));
        fprintf(f, "    \"ref_blocks\": %ld,\n    \"ref_errors\": %ld,\n",
                r->ref_blocks, r->ref_errors);
        fprintf(f, "    \"msg_sat_cnt\": %ld,\n    \"msg_samples\": %ld,\n",
                r->msg_sat_cnt, r->msg_samples);
        fprintf(f, "    \"llr_sat_cnt\": %ld,\n    \"llr_clip_cnt\": %ld,\n",
                r->llr_sat_cnt, r->llr_clip_cnt);
        fprintf(f, "    \"llr_samples\": %ld,\n", r->llr_samples);
        fprintf(f, "    \"nsamp\": %ld,\n    \"nbits\": %ld,\n",
                r->nsamp, r->nbits);
        fprintf(f, "    \"pass_ok\": %s\n", r->pass_ok ? "true" : "false");
    } else {
        fprintf(f, "    \"snr_db\": %.17g,\n", finite_or(r->snr_db, 300.0));
        fprintf(f, "    \"evm_rms\": %.17g,\n", finite_or(r->evm_rms, 0.0));
        fprintf(f, "    \"over2e3_frac\": %.17g,\n",
                finite_or(r->over2e3_frac, 1.0));
        fprintf(f, "    \"over2e3_strict\": %.17g,\n",
                finite_or(r->over2e3_strict, 1.0));
        fprintf(f, "    \"median_rel\": %.17g,\n",
                finite_or(r->median_rel, 0.0));
        fprintf(f, "    \"p99_rel\": %.17g,\n", finite_or(r->p99_rel, 0.0));
        fprintf(f, "    \"max_rel\": %.17g,\n", finite_or(r->max_rel, 0.0));
        fprintf(f, "    \"nmse\": %.17g,\n", finite_or(r->nmse, 0.0));
        fprintf(f, "    \"bit_agree_ref\": %.17g,\n",
                finite_or(r->bit_agree_ref, 0.0));
        fprintf(f, "    \"bit_agree_true\": %.17g,\n",
                finite_or(r->bit_agree_true, 0.0));
        fprintf(f, "    \"sat_frac\": %.17g,\n", finite_or(r->sat_frac, 0.0));
        fprintf(f, "    \"clip_frac\": %.17g,\n", finite_or(r->clip_frac, 0.0));
        fprintf(f, "    \"sat_cnt\": %ld,\n    \"clip_cnt\": %ld,\n",
                r->sat_cnt, r->clip_cnt);
        fprintf(f, "    \"nsamp\": %ld,\n    \"nbits\": %ld\n",
                r->nsamp, r->nbits);
    }
    fprintf(f, "  },\n  \"thresholds\": {");
    if (strcmp(c->op, "ldpc") == 0) {
        if (c->ldpc_mode == LDPC_MODE_CALIB ||
            c->ldpc_mode == LDPC_MODE_BLER)
            fprintf(f, "\"bler\": 0.1, \"delta_snr_db_abs\": 0.3");
        else if (c->ldpc_mode == LDPC_MODE_PREC)
            fprintf(f, "\"bit_agree_ref\": 0.95");
        else
            fprintf(f, "\"max_iter\": %d", c->ldpc_max_iter);
    } else if (strcmp(c->op, "mmse") == 0 ||
               strcmp(c->op, "channel") == 0) {
        fprintf(f, "\"over2e3_frac\": 0.001, \"evm_rms\": 0.001");
    } else if (strcmp(c->op, "fft") == 0) {
        fprintf(f, "\"snr_db\": 60.0");
    } else {
        fprintf(f, "\"bit_agree_ref\": 0.999, \"sat_frac\": 0.001");
    }
    fprintf(f, "},\n  \"pass\": %s,\n  \"fail_reasons\": \"%s\",\n",
            pass ? "true" : "false", why);
    fprintf(f, "  \"elapsed_s\": %.6f\n}\n", r->elapsed_s);
    fclose(f);
    return 0;
}
