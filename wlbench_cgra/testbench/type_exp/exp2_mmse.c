/* exp2_mmse.c —— 参数化 MMSE 精度实验（1x1 / 2x2 / 4x4）
 *
 * 模型：y = H s + n，H 行间相关 rho^|i-j|（low/mid/high=0.1/0.5/0.9），
 * s 为 QPSK 单位功率，n ~ CN(0, sigma²)。**完美 CSI**（H 直接量化），
 * 与信道估计解耦；MMSE 解 w = (H^H H + sigma² I)^{-1} H^H y。
 *
 * double 参考与目标类型实现在同一组 (H,y,sigma²) 上运行：
 * - 目标类型：H/y/sigma² 先按 fmt 量化；A/b 用 i32 累加器 MAC；
 *   增广 Gauss-Jordan（每步 itc_div/itc_mul/itc_sub 舍入/饱和）；
 * - norm=on：输入与输出使用**公共 2 次幂块定标**（Q15 量程 + 32-bit
 *   累加器余量一起决定），两种格式共享同一 scale，保证 Q15 的 1 位
 *   精度优势不被"各自定标"吃掉；norm=off 时 scale=1。
 * - 指标 = 目标类型输出 vs double 输出（同输入），只反映数值精度。
 */
#include "exp2.h"

#include <string.h>
#include <time.h>

#define MMSE_NMAX 4

static double pow2_floor(double x, int emin, int emax)
{
    int e;

    if (!(x > 0.0) || !isfinite(x)) return 1.0;
    e = (int)floor(log2(x));
    if (e < emin) e = emin;
    if (e > emax) e = emax;
    return ldexp(1.0, e);
}

static void corr_chol(double rho, int n, double L[MMSE_NMAX][MMSE_NMAX])
{
    double R[MMSE_NMAX][MMSE_NMAX];
    int i, j, k;

    for (i = 0; i < n; i++)
        for (j = 0; j < n; j++)
            R[i][j] = pow(rho, abs(i - j));
    for (i = 0; i < n; i++) {
        for (j = 0; j <= i; j++) {
            double sum = R[i][j];

            for (k = 0; k < j; k++) sum -= L[i][k] * L[j][k];
            if (i == j) L[i][j] = sqrt(sum > 1e-12 ? sum : 1e-12);
            else L[i][j] = sum / L[j][j];
        }
        for (j = i + 1; j < n; j++) L[i][j] = 0.0;
    }
}

/* 对 a[k*sa], b[k*sb]（k=0..n-1）做 conj(a)·b：
 * - 定点：输入按 fin（i16 存储）量化，i32 累加 Q2f，结果按 fout
 *   （i32 工作格式）舍入；再反量化回物理值；
 * - 浮点：每项乘、每步加都按 fmt 舍入。 */
static cx dot_fixed(const it_fmt *fin, const it_fmt *fout,
                    const cx *a, int sa, const cx *b, int sb,
                    int n, uint64_t *sat)
{
    int k;

    if (it_is_fixed(fin->kind)) {
        it_acc ar, ai;

        it_acc_init(&ar, fin->acc_bits, sat);
        it_acc_init(&ai, fin->acc_bits, sat);
        for (k = 0; k < n; k++) {
            int64_t qar = it_quant_q(fin, a[k * sa].re, sat, NULL);
            int64_t qai = it_quant_q(fin, a[k * sa].im, sat, NULL);
            int64_t qbr = it_quant_q(fin, b[k * sb].re, sat, NULL);
            int64_t qbi = it_quant_q(fin, b[k * sb].im, sat, NULL);

            it_acc_addq(&ar, qar * qbr + qai * qbi);
            it_acc_addq(&ai, qar * qbi - qai * qbr);
        }
        return cx_make(
            it_dequant_q(fout,
                         it_satq(it_rshift(ar.q, it_frac(fin->kind), fin->rnd),
                                 it_bits(fout->kind), sat)),
            it_dequant_q(fout,
                         it_satq(it_rshift(ai.q, it_frac(fin->kind), fin->rnd),
                                 it_bits(fout->kind), sat)));
    } else {
        cx acc = cx_make(0.0, 0.0);

        for (k = 0; k < n; k++) {
            cx t = itc_mul(fin, cx_conj(a[k * sa]), b[k * sb], sat);
            acc = itc_add(fin, acc, t, sat);
        }
        return acc;
    }
}

static int solve_fixed(const it_fmt *f, cx *A, cx *b, int n, uint64_t *sat)
{
    int c, i, j, p;

    for (c = 0; c < n; c++) {
        double best = cx_abs(A[c * n + c]);

        p = c;
        for (i = c + 1; i < n; i++) {
            double a = cx_abs(A[i * n + c]);
            if (a > best) {
                best = a;
                p = i;
            }
        }
        if (best < 1e-12) return -1;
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
                A[c * n + j] = itc_div(f, A[c * n + j], piv, sat);
            b[c] = itc_div(f, b[c], piv, sat);
        }
        for (i = 0; i < n; i++) {
            cx fac, t;

            if (i == c) continue;
            fac = A[i * n + c];
            if (fac.re == 0.0 && fac.im == 0.0) continue;
            for (j = c; j < n; j++) {
                t = itc_mul(f, fac, A[c * n + j], sat);
                A[i * n + j] = itc_sub(f, A[i * n + j], t, sat);
            }
            t = itc_mul(f, fac, b[c], sat);
            b[i] = itc_sub(f, b[i], t, sat);
        }
    }
    return 0;
}

int exp2_run_mmse(const exp2_cfg *c, exp2_res *r)
{
    clock_t t0 = clock();
    exp2_rng rng;
    exp2_relstat st;
    uint64_t sat = 0;
    int na = c->nant, nl = c->nlay, s, i, j, k;
    double sigma2 = pow(10.0, -c->snr_db / 10.0);
    double rho = c->corr == 0 ? 0.1 : (c->corr == 1 ? 0.5 : 0.9);
    double L[MMSE_NMAX][MMSE_NMAX];
    const double qpsk = 0.70710678118654752440;

    memset(r, 0, sizeof(*r));
    exp2_relstat_init(&st);
    exp2_rng_init(&rng, c->seed);
    corr_chol(rho, na, L);

    for (s = 0; s < c->n; s++) {
        cx Hi[MMSE_NMAX * MMSE_NMAX], H[MMSE_NMAX * MMSE_NMAX];
        cx y[MMSE_NMAX], sym[MMSE_NMAX];
        cx A[MMSE_NMAX * MMSE_NMAX], bref[MMSE_NMAX], Href[MMSE_NMAX];
        cx Af[MMSE_NMAX * MMSE_NMAX], bf[MMSE_NMAX];
        double maxH = 0.0, maxY = 0.0, s_in = 1.0, sig2, maxw = 0.0, s_out;
        const it_fmt df = { IT_DOUBLE, IT_RNE, 32, 1.0, 0.0 };
        it_fmt wf = it_work_fmt(&c->fmt);

        for (i = 0; i < na; i++)
            for (j = 0; j < nl; j++)
                Hi[i * MMSE_NMAX + j] = cx_make(exp2_rng_gauss(&rng),
                                                exp2_rng_gauss(&rng));
        for (i = 0; i < na; i++) {
            for (j = 0; j < nl; j++) {
                cx acc = cx_make(0.0, 0.0);

                for (k = 0; k < na; k++)
                    acc = cx_add(acc,
                                 cx_scale(Hi[k * MMSE_NMAX + j], L[i][k]));
                H[i * MMSE_NMAX + j] = acc;
            }
        }
        for (j = 0; j < nl; j++)
            sym[j] = cx_make((exp2_rng_u32(&rng) & 1u) ? -qpsk : qpsk,
                             (exp2_rng_u32(&rng) & 1u) ? -qpsk : qpsk);
        for (i = 0; i < na; i++) {
            cx acc = cx_make(0.0, 0.0);

            for (j = 0; j < nl; j++)
                acc = cx_add(acc, cx_mul(H[i * MMSE_NMAX + j], sym[j]));
            acc = cx_add(acc, cx_make(exp2_rng_gauss(&rng) *
                                          sqrt(sigma2 / 2.0),
                                      exp2_rng_gauss(&rng) *
                                          sqrt(sigma2 / 2.0)));
            y[i] = acc;
        }

        if (c->norm) {
            double b_ct, b_ac;

            for (i = 0; i < na; i++) {
                for (j = 0; j < nl; j++)
                    if (cx_abs(H[i * MMSE_NMAX + j]) > maxH)
                        maxH = cx_abs(H[i * MMSE_NMAX + j]);
                if (cx_abs(y[i]) > maxY) maxY = cx_abs(y[i]);
            }
            b_ct = 0.9 / (maxH > maxY ? maxH : maxY);
            b_ac = 1.0 / (sqrt((double)na) * maxH);
            s_in = pow2_floor(b_ct < b_ac ? b_ct : b_ac, -10, 0);
        }
        sig2 = sigma2 * s_in * s_in;
        for (i = 0; i < na; i++) {
            for (j = 0; j < nl; j++)
                H[i * MMSE_NMAX + j] = cx_scale(H[i * MMSE_NMAX + j], s_in);
            y[i] = cx_scale(y[i], s_in);
        }

        /* double 参考 */
        for (i = 0; i < nl; i++) {
            for (j = 0; j < nl; j++)
                A[i * nl + j] = dot_fixed(&df, &df, &H[i], MMSE_NMAX,
                                          &H[j], MMSE_NMAX, na, NULL);
            A[i * nl + i].re += sig2;
            A[i * nl + i].im = 0.0;
            Href[i] = dot_fixed(&df, &df, &H[i], MMSE_NMAX, y, 1, na, NULL);
        }
        {
            cx Ac[MMSE_NMAX * MMSE_NMAX];
            memcpy(Ac, A, (size_t)(nl * nl) * sizeof(cx));
            memcpy(bref, Href, (size_t)nl * sizeof(cx));
            if (cx_solve(Ac, bref, nl) != 0)
                continue;
        }
        for (i = 0; i < nl; i++)
            if (cx_abs(bref[i]) > maxw) maxw = cx_abs(bref[i]);
        s_out = c->norm ? pow2_floor(0.9 / maxw, -10, 10) : 1.0;

        /* 目标类型：i16 输入 -> i32 工作格式（消元）-> i16 存储输出 */
        for (i = 0; i < nl; i++)
            for (j = 0; j < nl; j++)
                Af[i * nl + j] = dot_fixed(&c->fmt, &wf, &H[i], MMSE_NMAX,
                                           &H[j], MMSE_NMAX, na, &sat);
        for (i = 0; i < nl; i++) {
            bf[i] = dot_fixed(&c->fmt, &wf, &H[i], MMSE_NMAX, y, 1, na,
                              &sat);
            Af[i * nl + i].re = it_add(&wf, Af[i * nl + i].re, sig2, &sat);
            Af[i * nl + i].im = it_cast(&wf, 0.0, &sat);
        }
        if (solve_fixed(&wf, Af, bf, nl, &sat) != 0) {
            sat++;
            continue;
        }
        for (i = 0; i < nl; i++) {
            exp2_relstat_push(&st, bref[i].re,
                              it_store_scaled(&c->fmt, bf[i].re, s_out, &sat));
            exp2_relstat_push(&st, bref[i].im,
                              it_store_scaled(&c->fmt, bf[i].im, s_out, &sat));
        }
    }

    exp2_relstat_finish(&st, r);
    r->sat_cnt = (long)sat;
    r->sat_frac = r->nsamp ? (double)sat / (double)r->nsamp : 0.0;
    r->elapsed_s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    exp2_relstat_free(&st);
    return 0;
}
