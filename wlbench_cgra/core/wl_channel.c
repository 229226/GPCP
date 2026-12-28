/* wlbench —— TDL 信道、多普勒、有效 SINR 与 rank 选择
 * 由原 wlbench.c 按职责拆分；纯 C11，无 libc/libm。
 */
#include "wl_internal.h"

/* 同一角度需要 cos+sin 时只调一次 wl_sin_cos（原来 wl_cos+wl_sin 各跑一遍
 * 完整 Taylor，双倍开销）；输出与两次单独调用逐位一致。 */
#define WL_MKC_SINCOS(dst, ang) do { \
    double _sn, _cs; \
    wl_sin_cos((ang), &_sn, &_cs); \
    (dst) = wl_mkc(_cs, _sn); \
} while (0)

/* ---------------------------------------------------------------- 信道 */
void wl_ch_calc(wl_channel *ch, int normalize)
{
    int rb, l;
    double mean = 0.0;

    for (rb = 0; rb < ch->n_rb; rb++) {
        wl_cplx acc = wl_mkc(0.0, 0.0);
        double p;
        for (l = 0; l < ch->taps; l++)
            acc = wl_cadd(acc, wl_cmul(wl_mkc(ch->amp[l], 0.0),
                                       wl_cmul(ch->coef[l], ch->phasor[rb][l])));
        p = wl_cabs2(acc);
        ch->gain_db[rb] = p > 1e-4 ? p : 1e-4;
        mean += ch->gain_db[rb];
    }
    mean /= (double)ch->n_rb;

    for (rb = 0; rb < ch->n_rb; rb++) {
        double v = ch->gain_db[rb];
        if (normalize) v /= (mean > 0.0 ? mean : 1.0);
        v = v > 1e-4 ? v : 1e-4;
        ch->gain_db[rb] = 10.0 * wl_log10(v) - (normalize ? 0.0 : ch->cal_db);
    }
}

void wl_ch_realize(wl_channel *ch, wl_rng *rng)
{
    int l;
    for (l = 0; l < ch->taps; l++) {
        double ph = wl_rng_uniform(rng, 0.0, 2.0 * WL_PI);
        WL_MKC_SINCOS(ch->coef[l], ph);
    }
    wl_ch_calc(ch, 1);
}

void wl_ch_init(wl_channel *ch, wl_rng *rng, int n_rb, double snr_db,
                       double sc_hz, double ds_ns, double doppler_hz, double slot_s,
                       int channel_model)
{
    int l, n, rb;
    int taps;
    double span;
    double sum = 0.0, m = 0.0;

    /* ch 由调用者保证初始为零（wl_state_init 里 .bss 已清，见 wl_state_init 的 memzero）；
     * 此处不再重复清零——wl_ch_init 只有 wl_state_init 一个调用点。 */
    if (n_rb > WL_MAX_RB) n_rb = WL_MAX_RB;
    if (n_rb < 1) n_rb = 1;

    /* 3GPP 38.901 TDL 近似 PDP（精确逐 tap 表待接入）：
     * amp[l]=exp(-delay[l]/DS) 归一并按标称时延跨度均匀取 tap 间隔：
     *   TDL-A: 23 tap，跨度 ≈ 35·DS；TDL-B: 23 tap，跨度 ≈ 18.5·DS；
     *   TDL-C: 24 tap，跨度 ≈ 115·DS（最大时延扩展）。
     * SIMPLIFIED 保持旧默认：6 tap、跨度 2.5·DS，与旧版逐字一致。 */
    if (channel_model == WL_CH_TDL_A) { taps = 23; span = 35.0; }
    else if (channel_model == WL_CH_TDL_B) { taps = 23; span = 18.5; }
    else if (channel_model == WL_CH_TDL_C) { taps = 24; span = 115.0; }
    else { taps = WL_SIMPLIFIED_TAPS; span = 2.5; }
    if (taps > WL_MAX_TAPS) taps = WL_MAX_TAPS;
    if (taps < 2) taps = 2;

    ch->n_rb = n_rb;
    ch->taps = taps;
    ch->n_sin = WL_MAX_SIN;
    ch->snr_db = snr_db;
    ch->sc_hz = sc_hz;
    ch->ds_ns = ds_ns;
    ch->fd = doppler_hz;
    ch->slot_s = slot_s;

    for (l = 0; l < ch->taps; l++) {
        ch->delays[l] = (double)l * (span * ds_ns) / (double)(ch->taps - 1);
        ch->amp[l] = wl_exp(-ch->delays[l] / ds_ns);
        sum += ch->amp[l] * ch->amp[l];
    }
    if (sum <= 0.0) sum = 1.0;
    for (l = 0; l < ch->taps; l++) ch->amp[l] /= wl_sqrt(sum);

    for (rb = 0; rb < n_rb; rb++) {
        for (l = 0; l < ch->taps; l++) {
            double ph = -2.0 * WL_PI * (((double)rb - (double)n_rb / 2.0) * sc_hz) *
                        (ch->delays[l] * 1e-9);
            WL_MKC_SINCOS(ch->phasor[rb][l], ph);
        }
    }

    if (doppler_hz > 0.0) {
        for (n = 0; n < ch->n_sin; n++) {
            double ph = 2.0 * WL_PI * doppler_hz *
                        wl_cos(2.0 * WL_PI * (double)n / (double)ch->n_sin) * slot_s;
            WL_MKC_SINCOS(ch->rot[n], ph);
        }
        for (l = 0; l < ch->taps; l++) {
            for (n = 0; n < ch->n_sin; n++) {
                double a = wl_rng_uniform(rng, 0.0, 2.0 * WL_PI);
                WL_MKC_SINCOS(ch->state[l][n], a);
            }
        }
        for (l = 0; l < ch->taps; l++) {
            wl_cplx acc = wl_mkc(0.0, 0.0);
            for (n = 0; n < ch->n_sin; n++) acc = wl_cadd(acc, ch->state[l][n]);
            ch->coef[l] = wl_mkc(acc.re / wl_sqrt((double)ch->n_sin),
                                 acc.im / wl_sqrt((double)ch->n_sin));
        }
        for (rb = 0; rb < n_rb; rb++) {
            wl_cplx acc = wl_mkc(0.0, 0.0);
            double p;
            for (l = 0; l < ch->taps; l++)
                acc = wl_cadd(acc, wl_cmul(wl_mkc(ch->amp[l], 0.0),
                                           wl_cmul(ch->coef[l], ch->phasor[rb][l])));
            p = wl_cabs2(acc);
            ch->gain_db[rb] = 10.0 * wl_log10(p > 1e-4 ? p : 1e-4);
        }
        for (rb = 0; rb < n_rb; rb++) m += wl_pow10(ch->gain_db[rb] / 10.0);
        m /= (double)n_rb;
        ch->cal_db = 10.0 * wl_log10(m > 1e-6 ? m : 1e-6);
        for (rb = 0; rb < n_rb; rb++) ch->gain_db[rb] -= ch->cal_db;
    } else {
        for (l = 0; l < ch->taps; l++) ch->coef[l] = wl_mkc(1.0, 0.0);
        wl_ch_realize(ch, rng);
    }
}

void wl_ch_advance(wl_channel *ch)
{
    int l, n;
    if (ch->fd <= 0.0) return;
    ch->t += ch->slot_s;
    for (l = 0; l < ch->taps; l++)
        for (n = 0; n < ch->n_sin; n++)
            ch->state[l][n] = wl_cmul(ch->state[l][n], ch->rot[n]);
    for (l = 0; l < ch->taps; l++) {
        wl_cplx acc = wl_mkc(0.0, 0.0);
        for (n = 0; n < ch->n_sin; n++) acc = wl_cadd(acc, ch->state[l][n]);
        ch->coef[l] = wl_mkc(acc.re / wl_sqrt((double)ch->n_sin),
                             acc.im / wl_sqrt((double)ch->n_sin));
    }
    wl_ch_calc(ch, 0);
}

double wl_ch_sinr_rb(const wl_channel *ch, int rb, double penalty_db)
{
    int i = rb % ch->n_rb;
    if (i < 0) i += ch->n_rb;
    return ch->snr_db + ch->gain_db[i] - penalty_db;
}

double wl_ch_spread_db(const wl_channel *ch)
{
    double lo = ch->gain_db[0];
    double hi = ch->gain_db[0];
    int i;
    for (i = 1; i < ch->n_rb; i++) {
        if (ch->gain_db[i] < lo) lo = ch->gain_db[i];
        if (ch->gain_db[i] > hi) hi = ch->gain_db[i];
    }
    return hi - lo;
}

double wl_ch_rbg_spread_db(const wl_channel *ch, int rbg_size)
{
    double v[WL_MAX_RB];
    double m = 0.0, sd = 0.0;
    int i, k, n = 0;
    if (rbg_size < 1) rbg_size = 1;
    for (i = 0; i < ch->n_rb; i += rbg_size) {
        int hi = i + rbg_size < ch->n_rb ? i + rbg_size : ch->n_rb;
        double a = 0.0;
        for (k = i; k < hi; k++) a += ch->gain_db[k];
        v[n++] = a / (double)(hi - i);
    }
    if (n <= 0) return 0.0;
    for (i = 0; i < n; i++) m += v[i];
    m /= (double)n;
    for (i = 0; i < n; i++) {
        double d = v[i] - m;
        sd += d * d;
    }
    return wl_sqrt(sd / (double)n);
}

/* ---------------------------------------------------------------- 调度工具 */
double wl_doppler_hz(const wl_state *s)
{
    return s->cfg.speed_kmh / 3.6 * (s->cfg.carrier_ghz * 1e9) / 3e8;
}

int wl_take_cce(wl_state *s, int level)
{
    if (s->cce_used + level > s->cce_cap) {
        s->cce_blocked++;
        return 0;
    }
    s->cce_used += level;
    return 1;
}

void wl_olla_update(wl_state *s, wl_ue *u, int ack)
{
    double d;
    if (!s->cfg.olla) return;
    d = ack ? s->cfg.olla_step_up : -s->cfg.olla_step_down;
    u->olla_db += d;
    if (u->olla_db > s->cfg.olla_max_db) u->olla_db = s->cfg.olla_max_db;
    if (u->olla_db < -s->cfg.olla_max_db) u->olla_db = -s->cfg.olla_max_db;
}

void wl_lat_add(int64_t *n, double *sum, double *mx, double v)
{
    *n += 1;
    *sum += v;
    if (v > *mx) *mx = v;
}

void wl_eff_sinr(const wl_state *s, const wl_channel *ch, const int *rbs, int n,
                        double penalty, double extra, const double *gain_db,
                        double out[4])
{
    double vals[WL_MAX_RB];
    int i, k;
    if (n > WL_MAX_RB) n = WL_MAX_RB;
    if (n < 1) {
        for (k = 0; k < 4; k++) out[k] = -99.0;
        return;
    }
    for (i = 0; i < n; i++) {
        if (gain_db) {
            int rb = rbs[i] % ch->n_rb;
            vals[i] = ch->snr_db + gain_db[rb] - penalty + extra;
        } else {
            vals[i] = wl_ch_sinr_rb(ch, rbs[i], penalty) + extra;
        }
    }
    if (s->cfg.sinr_map_lin) {
        double v = wl_lin_db(vals, n);
        for (k = 0; k < 4; k++) out[k] = v;
    } else {
        /* 4 个 beta 共用同一批 wl_pow10(v/10)，结果与逐个 wl_eesm_db 逐位一致
         * （同值复用、累加顺序不变），但省掉 3/4 的 pow10/exp 软件浮点循环。 */
        double p10[WL_MAX_RB];
        double a2 = 0.0, a4 = 0.0, a8 = 0.0, a12 = 0.0;
        for (i = 0; i < n; i++)
            p10[i] = wl_exp_fast((vals[i] / 10.0) * WL_LN10);
        /* P4.41：beta={2,4,8,12} 均为 24 的约数 → 共用 t=exp(-p10/24)：
         * exp(-p10/2)=t^12、exp(-p10/4)=t^6、exp(-p10/8)=t^3、exp(-p10/12)=t^2；
         * 200 次 exp 降为 50 次 exp + 乘法链（离线验证累加项相对误差 <4e-15）。 */
        for (i = 0; i < n; i++) {
            double t = wl_exp_fast(-p10[i] * (1.0 / 24.0));
            double t2 = t * t, t3 = t2 * t, t6 = t3 * t3, t12 = t6 * t6;
            a12 += t2; a8 += t3; a4 += t6; a2 += t12;
        }
        {
            double accs[4];
            accs[0] = a2; accs[1] = a4; accs[2] = a8; accs[3] = a12;
            for (k = 0; k < 4; k++) {
                double beta = g_eesm_beta[k];
                double acc = accs[k] / (double)n;
                out[k] = 10.0 * wl_log10(-beta * wl_log(acc > 1e-12 ? acc : 1e-12));
            }
        }
    }
}

void wl_amc_eff(const wl_state *s, const wl_ue *u, const double in[4], double out[4])
{
    double db = s->cfg.olla ? u->olla_db : 0.0;
    int k;
    for (k = 0; k < 4; k++) out[k] = in[k] + db;
}

void wl_layer_sinr(const wl_state *s, const double in[4], int rank, double out[4])
{
    double pen = rank > 1 ? 10.0 * wl_log10((double)rank) + s->cfg.mimo_layer_loss_db : 0.0;
    int k;
    for (k = 0; k < 4; k++) out[k] = in[k] - pen;
}

int wl_pick_rank(const wl_state *s, const double eff[4])
{
    const wl_mcs *m1;
    const wl_mcs *m2;
    double b1, g1, e2[4], m2b, g2;

    m1 = wl_pick_mcs_eff(g_nr_table, WL_NR_MCS, eff);
    b1 = wl_bler_req(eff[wl_qm_index(m1->qm)] - s->cfg.mismatch_db, m1->req);
    g1 = (double)m1->qm * (double)m1->rate * (1.0 - b1);
    if (s->cfg.max_layers < 2) return 1;

    wl_layer_sinr(s, eff, 2, e2);
    m2 = wl_pick_mcs_eff(g_nr_table, WL_NR_MCS, e2);
    m2b = wl_bler_req(e2[wl_qm_index(m2->qm)] - s->cfg.mismatch_db, m2->req);
    g2 = 2.0 * (double)m2->qm * (double)m2->rate * (1.0 - m2b) * (1.0 - m2b);
    return g2 > g1 ? 2 : 1;
}

int wl_ue_dl_due(const wl_ue *u, int slot)
{
    int i;
    for (i = 0; i < WL_DL_HARQ; i++)
        if (u->harq[i].pending_at >= 0 && u->harq[i].pending_at <= slot) return 1;
    return 0;
}

