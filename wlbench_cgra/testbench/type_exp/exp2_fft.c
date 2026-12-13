/* exp2_fft.c —— 参数化 FFT 精度实验（N=64..4096）
 *
 * 算法：radix-2 DIT，bit-reversal 输入。三种算术：
 *   unscaled —— 每级蝴蝶不缩放；i16q14 会因 FFT 增益饱和（有意暴露）；
 *   scaled   —— 每级输出 ×1/2，末级比较时 ×2^log2N 还原（块定标）；
 *   bfp      —— 16-bit Q14 尾数 + 每级共享块指数（真正的 BFP16）。
 * 格式：f32 / i16q14 / f16 / bf16 / bfp16。输入 backoff {0,-6,-12} dB。
 * 指标：vs 同一输入上的 double FFT 的 SNR/EVM/相对误差；不做 over2e3
 * （近零频点病态，按任务约定）。
 */
#include "exp2.h"

#include <string.h>
#include <time.h>

static unsigned bitrev(unsigned x, int logn)
{
    unsigned r = 0;
    int i;

    for (i = 0; i < logn; i++) {
        r = (r << 1) | (x & 1u);
        x >>= 1;
    }
    return r;
}

static void fft_double(cx *x, int n)
{
    int logn = 0, len, i, k;

    while ((1 << logn) < n) logn++;
    for (i = 0; i < n; i++) {
        unsigned jr = bitrev((unsigned)i, logn);
        if ((unsigned)i < jr) {
            cx t = x[i];
            x[i] = x[jr];
            x[jr] = t;
        }
    }
    for (len = 2; len <= n; len <<= 1) {
        int half = len >> 1;

        for (i = 0; i < n; i += len) {
            for (k = 0; k < half; k++) {
                double ang = -2.0 * NT_PI * (double)k / (double)len;
                cx w = cx_make(cos(ang), sin(ang));
                cx u = x[i + k];
                cx t = cx_mul(x[i + k + half], w);

                x[i + k] = cx_add(u, t);
                x[i + k + half] = cx_sub(u, t);
            }
        }
    }
}

/* 按 fmt 逐步舍入的 FFT；scaled=1 时每级 ×1/2。 */
static void fft_it(const it_fmt *f, cx *x, int n, int scaled, uint64_t *sat)
{
    int logn = 0, len, i, k;

    while ((1 << logn) < n) logn++;
    for (i = 0; i < n; i++) {
        unsigned jr = bitrev((unsigned)i, logn);
        if ((unsigned)i < jr) {
            cx t = x[i];
            x[i] = x[jr];
            x[jr] = t;
        }
    }
    for (len = 2; len <= n; len <<= 1) {
        int half = len >> 1;

        for (i = 0; i < n; i += len) {
            for (k = 0; k < half; k++) {
                double ang = -2.0 * NT_PI * (double)k / (double)len;
                cx w = itc_cast(f, cx_make(cos(ang), sin(ang)), sat);
                cx u = x[i + k];
                cx t = itc_mul(f, x[i + k + half], w, sat);

                x[i + k] = itc_add(f, u, t, sat);
                x[i + k + half] = itc_sub(f, u, t, sat);
            }
        }
        if (scaled) {
            cx half_c = cx_make(0.5, 0.0);

            for (i = 0; i < n; i++)
                x[i] = itc_mul(f, x[i], half_c, sat);
        }
    }
}

/* 共享指数的实/虚两路 Q14 量化。 */
static int bfp_quant_pair(const double *re, const double *im, int n,
                          int16_t *mr, int16_t *mi, uint64_t *sat)
{
    double mx = 0.0, sc;
    int i, e = 0, e0 = 0;

    for (i = 0; i < n; i++) {
        if (fabs(re[i]) > mx) mx = fabs(re[i]);
        if (fabs(im[i]) > mx) mx = fabs(im[i]);
    }
    if (mx > 0.0) {
        frexp(mx, &e0);
        e = e0 - 1;
    }
    sc = ldexp(1.0, 14 - e);
    for (i = 0; i < n; i++) {
        int64_t qr = it_round_to_int(re[i] * sc, IT_RNE);
        int64_t qi = it_round_to_int(im[i] * sc, IT_RNE);

        if (qr > 32767) { qr = 32767; if (sat) (*sat)++; }
        else if (qr < -32768) { qr = -32768; if (sat) (*sat)++; }
        if (qi > 32767) { qi = 32767; if (sat) (*sat)++; }
        else if (qi < -32768) { qi = -32768; if (sat) (*sat)++; }
        mr[i] = (int16_t)qr;
        mi[i] = (int16_t)qi;
    }
    return e;
}

/* BFP16 FFT：每级把 int32 结果按共享块指数右移回 int16 Q14。 */
static void fft_bfp(const double *in_re, const double *in_im, int n,
                    double *out_re, double *out_im, uint64_t *sat)
{
    int16_t *mr = (int16_t *)malloc((size_t)n * sizeof(int16_t));
    int16_t *mi = (int16_t *)malloc((size_t)n * sizeof(int16_t));
    int16_t *wr = (int16_t *)malloc((size_t)(n / 2) * sizeof(int16_t));
    int16_t *wi = (int16_t *)malloc((size_t)(n / 2) * sizeof(int16_t));
    int32_t *or_ = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    int32_t *oi = (int32_t *)malloc((size_t)n * sizeof(int32_t));
    int logn = 0, len, i, k, e_acc;
    int shift_total = 0;

    if (!mr || !mi || !wr || !wi || !or_ || !oi) {
        fprintf(stderr, "fft_bfp: oom\n");
        exit(2);
    }
    while ((1 << logn) < n) logn++;
    e_acc = bfp_quant_pair(in_re, in_im, n, mr, mi, sat);
    for (i = 0; i < n / 2; i++) {
        double ang = -2.0 * NT_PI * (double)i / (double)n;
        int64_t qr = it_round_to_int(cos(ang) * 16384.0, IT_RNE);
        int64_t qi = it_round_to_int(sin(ang) * 16384.0, IT_RNE);

        wr[i] = (int16_t)(qr > 32767 ? 32767 : (qr < -32768 ? -32768 : qr));
        wi[i] = (int16_t)(qi > 32767 ? 32767 : (qi < -32768 ? -32768 : qi));
    }
    for (i = 0; i < n; i++) {
        unsigned jr = bitrev((unsigned)i, logn);
        if ((unsigned)i < jr) {
            int16_t t = mr[i];
            mr[i] = mr[jr];
            mr[jr] = t;
            t = mi[i];
            mi[i] = mi[jr];
            mi[jr] = t;
        }
    }
    for (len = 2; len <= n; len <<= 1) {
        int half = len >> 1;
        int64_t mx = 0;

        for (i = 0; i < n; i += len) {
            for (k = 0; k < half; k++) {
                int wi_idx = k * n / len;
                int64_t xr = mr[i + k], xi = mi[i + k];
                int64_t yr = mr[i + k + half], yi = mi[i + k + half];
                int64_t tr = it_rshift(yr * wr[wi_idx] - yi * wi[wi_idx],
                                       14, IT_RNE);
                int64_t ti = it_rshift(yr * wi[wi_idx] + yi * wr[wi_idx],
                                       14, IT_RNE);
                int64_t ar = xr + tr, ai = xi + ti;
                int64_t br = xr - tr, bi = xi - ti;

                or_[i + k] = (int32_t)ar;
                oi[i + k] = (int32_t)ai;
                or_[i + k + half] = (int32_t)br;
                oi[i + k + half] = (int32_t)bi;
                if (llabs(ar) > mx) mx = llabs(ar);
                if (llabs(ai) > mx) mx = llabs(ai);
                if (llabs(br) > mx) mx = llabs(br);
                if (llabs(bi) > mx) mx = llabs(bi);
            }
        }
        {
            int sh = 0;

            while ((mx >> sh) > 32767) sh++;
            for (i = 0; i < n; i++) {
                mr[i] = (int16_t)it_satq(it_rshift(or_[i], sh, IT_RNE),
                                         16, sat);
                mi[i] = (int16_t)it_satq(it_rshift(oi[i], sh, IT_RNE),
                                         16, sat);
            }
            e_acc += sh;
            shift_total += sh;
        }
    }
    (void)shift_total;
    for (i = 0; i < n; i++) {
        out_re[i] = it_bfp_value(mr[i], e_acc);
        out_im[i] = it_bfp_value(mi[i], e_acc);
    }
    free(mr);
    free(mi);
    free(wr);
    free(wi);
    free(or_);
    free(oi);
}

int exp2_run_fft(const exp2_cfg *c, exp2_res *r)
{
    clock_t t0 = clock();
    exp2_rng rng;
    exp2_relstat st;
    uint64_t sat = 0;
    int n = c->fft_n, f, i;
    int logn = 0;
    double amp = pow(10.0, c->backoff_db / 20.0);
    double *ir = NULL, *ii = NULL;
    cx *ref = NULL, *work = NULL;

    memset(r, 0, sizeof(*r));
    exp2_relstat_init(&st);
    exp2_rng_init(&rng, c->seed);
    while ((1 << logn) < n) logn++;

    ir = (double *)malloc((size_t)n * sizeof(double));
    ii = (double *)malloc((size_t)n * sizeof(double));
    ref = (cx *)malloc((size_t)n * sizeof(cx));
    work = (cx *)malloc((size_t)n * sizeof(cx));
    if (!ir || !ii || !ref || !work) {
        fprintf(stderr, "fft: oom\n");
        return 2;
    }

    for (f = 0; f < c->n; f++) {
        for (i = 0; i < n; i++) {
            ir[i] = exp2_rng_gauss(&rng) * sqrt(0.5) * amp;
            ii[i] = exp2_rng_gauss(&rng) * sqrt(0.5) * amp;
            ref[i] = cx_make(ir[i], ii[i]);
        }
        fft_double(ref, n);

        if (c->fmt.kind == IT_BFP16) {
            double *gr = (double *)malloc((size_t)n * sizeof(double));
            double *gi = (double *)malloc((size_t)n * sizeof(double));

            if (!gr || !gi) {
                fprintf(stderr, "fft: oom\n");
                return 2;
            }
            fft_bfp(ir, ii, n, gr, gi, &sat);
            for (i = 0; i < n; i++) {
                exp2_relstat_push(&st, ref[i].re, gr[i]);
                exp2_relstat_push(&st, ref[i].im, gi[i]);
            }
            free(gr);
            free(gi);
        } else {
            double gain = c->arith == 1 ? ldexp(1.0, logn) : 1.0;

            for (i = 0; i < n; i++)
                work[i] = itc_cast(&c->fmt, cx_make(ir[i], ii[i]), &sat);
            fft_it(&c->fmt, work, n, c->arith == 1, &sat);
            for (i = 0; i < n; i++) {
                exp2_relstat_push(&st, ref[i].re, work[i].re * gain);
                exp2_relstat_push(&st, ref[i].im, work[i].im * gain);
            }
        }
    }

    exp2_relstat_finish(&st, r);
    r->sat_cnt = (long)sat;
    r->sat_frac = r->nsamp ? (double)sat / (double)r->nsamp : 0.0;
    r->elapsed_s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    exp2_relstat_free(&st);
    free(ir);
    free(ii);
    free(ref);
    free(work);
    return 0;
}
