/* exp2_channel.c —— 参数化信道估计精度实验（LS / LMMSE）
 *
 * 信道：32 子载波、15 kHz 间隔，3GPP EPA/EVA/ETU 时延谱（归一化到单位
 * 功率）。一个 slot 内两个导频符号 t0=0、t1=0.5 ms，数据在 t2=1.0 ms；
 * 多普勒用公共相位 e^{j2π f_d t}（low=5 Hz / high=70 Hz），因此高多普勒
 * 下"最近导频"LS 有明显相位误差，而 LMMSE 可时间外推 + 频域平滑。
 *
 * 估计器：
 *   LS   —— 直接取最近导频 y1（无时间/频率平滑）；
 *   LMMSE—— 时间 2 抽头最优合并 + 频域 32×32 Wiener 平滑
 *           W = R_hh (R_hh + σ_z² I)^{-1}；滤波器设计在 double 完成
 *           （离线系数），**数据通路**（观测、系数、MAC）按目标格式。
 *
 * 定点：观测与时间合并结果（z）各用 per-slot 2 的幂块定标（按 RMS
 * 定标到 Q15 满量程的 1/4，双格式共用同一定标，避免 i16q15 的 ±1
 * 量程被 4σ 峰值打饱和，也保证格式间比较公平）；时间/频率系数各用
 * 2 的幂块定标以保 32-bit 累加器不溢出；输出按 per-sample 2 的幂块
 * 定标后存一次。定标均为 2 的幂，不损失相对精度。指标 = vs 同一
 * 观测上的 double 估计器（只反映数值精度）。
 */
#include "exp2.h"

#include <string.h>
#include <time.h>

#define CH_NSC 32
#define CH_NTAP_MAX 9

static const double epa_tau_ns[7] = { 0, 30, 70, 90, 110, 190, 410 };
static const double epa_pdb[7] = { 0, -1, -2, -3, -8, -17.2, -20.8 };
static int epa_n = 7;
static const double eva_tau_ns[9] = { 0, 30, 150, 310, 370, 710, 1090,
                                      1730, 2510 };
static const double eva_pdb[9] = { 0, -1.5, -1.4, -3.6, -0.6, -9.1, -7,
                                   -12, -16.9 };
static int eva_n = 9;
static const double etu_tau_ns[9] = { 0, 50, 120, 200, 230, 500, 1600,
                                      2300, 5000 };
static const double etu_pdb[9] = { -1, -1, -1, 0, 0, 0, -3, -5, -7 };
static int etu_n = 9;

static double pow2_floor(double x, int emin, int emax)
{
    int e;

    if (!(x > 0.0) || !isfinite(x)) return 1.0;
    e = (int)floor(log2(x));
    if (e < emin) e = emin;
    if (e > emax) e = emax;
    return ldexp(1.0, e);
}

static void get_profile(int which, const double **tau_s, const double **pw,
                        int *ntap)
{
    static double p[CH_NTAP_MAX];
    const double *taun, *pdb;
    int n, i;
    double sum = 0.0;

    if (which == 0) {
        taun = epa_tau_ns;
        pdb = epa_pdb;
        n = epa_n;
    } else if (which == 1) {
        taun = eva_tau_ns;
        pdb = eva_pdb;
        n = eva_n;
    } else {
        taun = etu_tau_ns;
        pdb = etu_pdb;
        n = etu_n;
    }
    for (i = 0; i < n; i++) {
        p[i] = pow(10.0, pdb[i] / 10.0);
        sum += p[i];
    }
    for (i = 0; i < n; i++) p[i] /= sum;
    *tau_s = taun;
    *pw = p;
    *ntap = n;
}

/* 32 抽头频域滤波（i32 累加）。W/z 已按块定标；返回物理值。 */
static cx filter_acc(const it_fmt *f, const cx *W, const cx *z, int n,
                     uint64_t *sat)
{
    int l;

    if (it_is_fixed(f->kind)) {
        it_acc ar, ai;

        it_acc_init(&ar, f->acc_bits, sat);
        it_acc_init(&ai, f->acc_bits, sat);
        for (l = 0; l < n; l++) {
            int64_t qwr = it_quant_q(f, W[l].re, sat, NULL);
            int64_t qwi = it_quant_q(f, W[l].im, sat, NULL);
            int64_t qzr = it_quant_q(f, z[l].re, sat, NULL);
            int64_t qzi = it_quant_q(f, z[l].im, sat, NULL);

            it_acc_addq(&ar, qwr * qzr - qwi * qzi);
            it_acc_addq(&ai, qwr * qzi + qwi * qzr);
        }
        return cx_make(it_dequant_q(f, it_acc_result(f, &ar)),
                       it_dequant_q(f, it_acc_result(f, &ai)));
    } else {
        cx acc = cx_make(0.0, 0.0);

        for (l = 0; l < n; l++)
            acc = itc_add(f, acc, itc_mul(f, W[l], z[l], sat), sat);
        return acc;
    }
}

int exp2_run_channel(const exp2_cfg *c, exp2_res *r)
{
    clock_t t0 = clock();
    exp2_rng rng;
    exp2_relstat st;
    uint64_t sat = 0;
    const double *tau_ns, *p;
    int ntap, k, l, s;
    double tau_s[CH_NTAP_MAX];
    double sigma2 = pow(10.0, -c->snr_db / 10.0);
    double fd = c->doppler ? 70.0 : 5.0;
    double dt = 0.5e-3, th1 = 2.0 * NT_PI * fd * dt;
    double th2 = 2.0 * th1;
    cx w0 = cx_make(0.0, 0.0), w1 = cx_make(0.0, 0.0);
    double sigz2 = 0.0, s_wt = 1.0, s_wf = 1.0, maxw = 0.0, maxW = 0.0;
    cx *Rf = NULL, *M = NULL, *Minv = NULL, *W = NULL;
    cx *Wq = NULL, *Wref = NULL;
    cx ph[CH_NSC * CH_NTAP_MAX];
    cx w0q, w1q;
    double s_obs, s_z = 1.0;

    memset(r, 0, sizeof(*r));
    exp2_relstat_init(&st);
    exp2_rng_init(&rng, c->seed);
    get_profile(c->chan, &tau_ns, &p, &ntap);
    for (k = 0; k < ntap; k++) tau_s[k] = tau_ns[k] * 1e-9;

    Rf = (cx *)calloc((size_t)CH_NSC * CH_NSC, sizeof(cx));
    M = (cx *)calloc((size_t)CH_NSC * CH_NSC, sizeof(cx));
    Minv = (cx *)calloc((size_t)CH_NSC * CH_NSC, sizeof(cx));
    W = (cx *)calloc((size_t)CH_NSC * CH_NSC, sizeof(cx));
    Wq = (cx *)calloc((size_t)CH_NSC * CH_NSC, sizeof(cx));
    Wref = (cx *)calloc((size_t)CH_NSC * CH_NSC, sizeof(cx));
    if (!Rf || !M || !Minv || !W || !Wq || !Wref) {
        fprintf(stderr, "channel: oom\n");
        return 2;
    }

    /* 频域相关 + LMMSE 滤波器设计（double，离线系数） */
    for (k = 0; k < CH_NSC; k++) {
        for (l = 0; l < CH_NSC; l++) {
            double arg = 0.0;
            cx acc = cx_make(0.0, 0.0);
            int t;

            for (t = 0; t < ntap; t++) {
                arg = -2.0 * NT_PI * (double)(k - l) * 15e3 * tau_s[t];
                acc = cx_add(acc, cx_make(p[t] * cos(arg), p[t] * sin(arg)));
            }
            Rf[k * CH_NSC + l] = acc;
        }
    }
    if (c->est == 1) {
        cx R2[4], Rinv2[4];
        cx rr0 = cx_make(cos(th2), sin(th2));
        cx rr1 = cx_make(cos(th1), sin(th1));

        R2[0] = cx_make(1.0 + sigma2, 0.0);
        R2[1] = cx_make(cos(th1), sin(th1));
        R2[2] = cx_make(cos(th1), -sin(th1));
        R2[3] = cx_make(1.0 + sigma2, 0.0);
        if (cx_inv(R2, Rinv2, 2) != 0) {
            fprintf(stderr, "channel: time cov singular\n");
            return 2;
        }
        w0 = cx_add(cx_mul(cx_conj(rr0), Rinv2[0]),
                    cx_mul(cx_conj(rr1), Rinv2[2]));
        w1 = cx_add(cx_mul(cx_conj(rr0), Rinv2[1]),
                    cx_mul(cx_conj(rr1), Rinv2[3]));
        sigz2 = (cx_abs2(w0) + cx_abs2(w1)) * sigma2;
        for (k = 0; k < CH_NSC * CH_NSC; k++) M[k] = Rf[k];
        for (k = 0; k < CH_NSC; k++)
            M[k * CH_NSC + k].re += sigz2;
        if (cx_inv(M, Minv, CH_NSC) != 0) {
            fprintf(stderr, "channel: freq cov singular\n");
            return 2;
        }
        cx_matmul(Rf, Minv, W, CH_NSC);
        for (k = 0; k < CH_NSC * CH_NSC; k++)
            if (cx_abs(W[k]) > maxW) maxW = cx_abs(W[k]);
        maxw = cx_abs(w0) > cx_abs(w1) ? cx_abs(w0) : cx_abs(w1);
        s_wt = pow2_floor(0.25 / (2.0 * maxw * 4.0), -20, 10);
        s_wf = pow2_floor(1.0 / ((double)CH_NSC * maxW * 4.0), -20, 10);
        w0q = itc_cast(&c->fmt, cx_scale(w0, s_wt), &sat);
        w1q = itc_cast(&c->fmt, cx_scale(w1, s_wt), &sat);
        for (k = 0; k < CH_NSC; k++)
            for (l = 0; l < CH_NSC; l++)
                Wq[k * CH_NSC + l] =
                    itc_cast(&c->fmt, cx_scale(W[k * CH_NSC + l], s_wf),
                             &sat);
        memcpy(Wref, W, (size_t)CH_NSC * CH_NSC * sizeof(cx));
    }

    /* 预计算子载波相位 e^{-j2π k Δf τ_t} */
    for (k = 0; k < CH_NSC; k++) {
        for (l = 0; l < ntap; l++) {
            double arg = -2.0 * NT_PI * (double)k * 15e3 * tau_s[l];
            ph[k * CH_NTAP_MAX + l] = cx_make(cos(arg), sin(arg));
        }
    }

    for (s = 0; s < c->n; s++) {
        cx g[CH_NTAP_MAX], h0[CH_NSC], h1[CH_NSC];
        cx y0[CH_NSC], y1[CH_NSC], zr[CH_NSC], est_ref[CH_NSC];
        cx y0q[CH_NSC], y1q[CH_NSC], zq[CH_NSC], est_f[CH_NSC];
        double maxe = 0.0, s_out;
        int t;
        cx ph1 = cx_make(cos(th1), sin(th1));

        for (t = 0; t < ntap; t++)
            g[t] = cx_make(exp2_rng_gauss(&rng) * sqrt(p[t] / 2.0),
                           exp2_rng_gauss(&rng) * sqrt(p[t] / 2.0));
        for (k = 0; k < CH_NSC; k++) {
            cx acc = cx_make(0.0, 0.0);
            cx nn0, nn1;

            for (t = 0; t < ntap; t++)
                acc = cx_add(acc, cx_mul(g[t], ph[k * CH_NTAP_MAX + t]));
            h0[k] = acc;
            h1[k] = cx_mul(acc, ph1);
            nn0 = cx_make(exp2_rng_gauss(&rng) * sqrt(sigma2 / 2.0),
                          exp2_rng_gauss(&rng) * sqrt(sigma2 / 2.0));
            nn1 = cx_make(exp2_rng_gauss(&rng) * sqrt(sigma2 / 2.0),
                          exp2_rng_gauss(&rng) * sqrt(sigma2 / 2.0));
            y0[k] = cx_add(h0[k], nn0);
            y1[k] = cx_add(h1[k], nn1);
        }

        /* per-slot 观测定标：按 RMS 对准 Q15 满量程 1/4（双格式共用） */
        {
            double e = 0.0;

            for (k = 0; k < CH_NSC; k++)
                e += cx_abs2(y0[k]) + cx_abs2(y1[k]);
            s_obs = pow2_floor(0.25 / sqrt(e / (2.0 * CH_NSC)), -20, 0);
        }

        /* double 参考估计 */
        for (k = 0; k < CH_NSC; k++) {
            if (c->est == 0) {
                est_ref[k] = y1[k];
            } else {
                zr[k] = cx_add(cx_mul(w0, y0[k]), cx_mul(w1, y1[k]));
            }
        }
        if (c->est == 1) {
            double e = 0.0;

            for (k = 0; k < CH_NSC; k++)
                e += cx_abs2(zr[k]);
            s_z = pow2_floor(0.25 / sqrt(e / CH_NSC), -20, 0);
            for (k = 0; k < CH_NSC; k++) {
                cx acc = cx_make(0.0, 0.0);

                for (l = 0; l < CH_NSC; l++)
                    acc = cx_add(acc,
                                 cx_mul(Wref[k * CH_NSC + l], zr[l]));
                est_ref[k] = acc;
            }
        }
        for (k = 0; k < CH_NSC; k++)
            if (cx_abs(est_ref[k]) > maxe) maxe = cx_abs(est_ref[k]);
        s_out = pow2_floor(0.9 / maxe, -10, 10);

        /* 目标类型：观测与 z 各按 2 的幂块定标后量化 */
        for (k = 0; k < CH_NSC; k++) {
            y0q[k] = itc_cast(&c->fmt, cx_scale(y0[k], s_obs), &sat);
            y1q[k] = itc_cast(&c->fmt, cx_scale(y1[k], s_obs), &sat);
        }
        if (c->est == 0) {
            for (k = 0; k < CH_NSC; k++)
                est_f[k] = cx_scale(y1q[k], 1.0 / s_obs);
        } else {
            for (k = 0; k < CH_NSC; k++) {
                cx z = cx_add(itc_mul(&c->fmt, w0q, y0q[k], &sat),
                              itc_mul(&c->fmt, w1q, y1q[k], &sat));

                z = cx_scale(z, 1.0 / (s_wt * s_obs));
                zq[k] = itc_cast(&c->fmt, cx_scale(z, s_z), &sat);
            }
            for (k = 0; k < CH_NSC; k++)
                est_f[k] = cx_scale(
                    filter_acc(&c->fmt, Wq + k * CH_NSC, zq, CH_NSC, &sat),
                    1.0 / (s_wf * s_z));
        }
        for (k = 0; k < CH_NSC; k++) {
            exp2_relstat_push(&st, est_ref[k].re,
                              it_store_scaled(&c->fmt, est_f[k].re, s_out,
                                              &sat));
            exp2_relstat_push(&st, est_ref[k].im,
                              it_store_scaled(&c->fmt, est_f[k].im, s_out,
                                              &sat));
        }
    }

    exp2_relstat_finish(&st, r);
    r->sat_cnt = (long)sat;
    r->sat_frac = r->nsamp ? (double)sat / (double)r->nsamp : 0.0;
    r->elapsed_s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    exp2_relstat_free(&st);
    free(Rf);
    free(M);
    free(Minv);
    free(W);
    free(Wq);
    free(Wref);
    return 0;
}
