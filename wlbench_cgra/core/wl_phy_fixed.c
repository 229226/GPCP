/* 定点版 PHY 链路（Q16 数据面）。
 *
 * 设计取舍：
 *   - 数据面（tx/rx/grid/信道估计/均衡）全部 Q16 定点
 *   - 控制量（SNR、噪声标准差、方差、LLR 缩放）保持 double：
 *     每个符号只算一次，是标量，换来定标正确性和实现简洁
 *   - 编解码（CRC/卷积/Viterbi/速率匹配/Gold）本来就是整数，原样复用
 */
/* 裸机无 string.h：只用到这两个，由主机桩/bench 提供 */
extern void *memcpy(void *dst, const void *src, unsigned long n);
extern void *memset(void *dst, int c, unsigned long n);

#include "wl_math.h"
#include "wl_phy_fixed.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---------------- Q16 基本运算 ---------------- */
inline fx_t fx_mul(fx_t a, fx_t b)
{
    return (fx_t)(((int64_t)a * b) >> FX_SHIFT);
}
inline fx_t fx_div(fx_t a, fx_t b)
{
    if (b == 0) return 0;
    return (fx_t)(((int64_t)a << FX_SHIFT) / b);
}
/* 四舍五入到整数（替代 lrint，裸机无 libm） */
#define FX_RINT(x) ((long)((x) >= 0.0 ? (x) + 0.5 : (x) - 0.5))

inline fx_t fx_from(double v)
{
    double s = v * FX_ONE;
    if (s > 2147483647.0) s = 2147483647.0;
    if (s < -2147483648.0) s = -2147483648.0;
    return (fx_t)FX_RINT(s);
}
inline double fx_to(fx_t v) { return (double)v / FX_ONE; }

inline fxc_t fxc_mul(fxc_t a, fxc_t b)
{
    fxc_t r;
    r.re = fx_mul(a.re, b.re) - fx_mul(a.im, b.im);
    r.im = fx_mul(a.re, b.im) + fx_mul(a.im, b.re);
    return r;
}
inline fxc_t fxc_add(fxc_t a, fxc_t b)
{
    fxc_t r; r.re = a.re + b.re; r.im = a.im + b.im; return r;
}
inline fxc_t fxc_sub(fxc_t a, fxc_t b)
{
    fxc_t r; r.re = a.re - b.re; r.im = a.im - b.im; return r;
}
inline fxc_t fxc_scale(fxc_t a, fx_t s)
{
    fxc_t r; r.re = fx_mul(a.re, s); r.im = fx_mul(a.im, s); return r;
}
inline fxc_t fxc_conj(fxc_t a)
{
    fxc_t r; r.re = a.re; r.im = -a.im; return r;
}
inline fx_t fxc_abs2(fxc_t a)
{
    return fx_mul(a.re, a.re) + fx_mul(a.im, a.im);
}
inline fxc_t fxc_mk(double re, double im)
{
    fxc_t r; r.re = fx_from(re); r.im = fx_from(im); return r;
}

/* ---------------- 定点 FFT（Q16，块浮点） ---------------- */
void tw_fx(fxc_t *t, int n)
{
    int k;
    int half = n / 2;
    for (k = 0; k < half; k++) {
        double a = -2.0 * M_PI * (double)k / (double)n;
        t[k].re = fx_from(wl_cos(a));
        t[k].im = fx_from(wl_sin(a));
    }
}

int wl_phy_fft_fx_q16(fxc_t *x, int n, int inverse)
{
    static fxc_t tw[WL_FX_MAX_FFT / 2];
    static int tw_n;
    int i, j, len, half, k, shift_total = 0;

    if (n < 2 || n > WL_FX_MAX_FFT) return 0;
    if (tw_n != n) { tw_fx(tw, n); tw_n = n; }

    for (i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { fxc_t t = x[i]; x[i] = x[j]; x[j] = t; }
    }
    for (len = 2; len <= n; len <<= 1) {
        int step = n / len;
        half = len >> 1;
        for (i = 0; i < n; i += len) {
            for (k = 0; k < half; k++) {
                fxc_t w = tw[k * step];
                fxc_t v, u;
                if (inverse) w.im = -w.im;
                v = fxc_mul(x[i + k + half], w);
                u = x[i + k];
                x[i + k] = fxc_add(u, v);
                x[i + k + half] = fxc_sub(u, v);
            }
        }
        /* 不做块浮点缩放：Q16 用 int32 存储，输入幅度 ~1、n=256 时
         * 最大增益 256，Q16 值 1.6e7 仍远小于 int32 上限 2.1e9。
         * 一旦缩放就必须在链路各处补偿 2^shift，极易出错（实测导致
         * 收端频域幅度只有浮点版的 1/20）。保持与浮点版同增益最稳。 */
    }
    if (inverse) {
        int s = 0;
        while ((1 << s) < n) s++;
        for (i = 0; i < n; i++) { x[i].re >>= s; x[i].im >>= s; }
        shift_total += s;
    }
    return shift_total;
}

int wl_phy_fft_fx(fxc_t *x, int n, int inverse)
{
    return wl_phy_fft_fx_q16(x, n, inverse);
}

/* ---------------- 整数部分（与原版逐位一致） ---------------- */
/* PCG32（与原版 ph_rng 完全相同，保证信道样本逐位一致） */
typedef struct {
    uint64_t state, inc;
    int      has_spare;
    double   spare;
} fx_rng;

void fx_seed(fx_rng *r, uint64_t seed)
{
    r->state = 0;
    r->inc = (seed << 1u) | 1u;
    r->has_spare = 0;
    r->spare = 0.0;
    r->state = r->state * 6364136223846793005ULL + r->inc;
    r->state += seed;
    r->state = r->state * 6364136223846793005ULL + r->inc;
}

uint32_t fx_u32(fx_rng *r)
{
    uint64_t old = r->state;
    uint32_t xs, rot;
    r->state = old * 6364136223846793005ULL + r->inc;
    xs = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    rot = (uint32_t)(old >> 59u);
    return (xs >> rot) | (xs << ((-rot) & 31u));
}

double fx_uni(fx_rng *r)
{
    return (double)fx_u32(r) * (1.0 / 4294967296.0);
}

double fx_gauss(fx_rng *r)
{
    double u, v, ss, f;
    int guard = 0;
    if (r->has_spare) {
        r->has_spare = 0;
        return r->spare;
    }
    do {
        u = 2.0 * fx_uni(r) - 1.0;
        v = 2.0 * fx_uni(r) - 1.0;
        ss = u * u + v * v;
        /* 迭代上限：裸机 picolibc 下浮点异常时避免死循环 */
        if (++guard > 64) { ss = 0.5; u = 0.0; v = 0.0; break; }
    } while (ss >= 1.0 || ss < 1e-12);
    f = wl_sqrt(-2.0 * wl_log(ss) / ss);
    r->spare = v * f;
    r->has_spare = 1;
    return u * f;
}

/* Gold 序列（38.211 5.2.1，与原版逐位一致） */
typedef struct { uint32_t x1, x2; } fx_gold;

void fx_gold_init(fx_gold *g, uint32_t c_init)
{
    int i;
    g->x1 = 1u;
    g->x2 = c_init & 0x7FFFFFFFu;
    for (i = 0; i < 1600; i++) {
        uint32_t b1 = (g->x1 ^ (g->x1 >> 3)) & 1u;
        uint32_t b2 = (g->x2 ^ (g->x2 >> 1) ^ (g->x2 >> 2) ^ (g->x2 >> 3)) & 1u;
        g->x1 = (g->x1 >> 1) | (b1 << 30);
        g->x2 = (g->x2 >> 1) | (b2 << 30);
    }
}

uint32_t fx_gold_next(fx_gold *g)
{
    uint32_t b1 = (g->x1 ^ (g->x1 >> 3)) & 1u;
    uint32_t b2 = (g->x2 ^ (g->x2 >> 1) ^ (g->x2 >> 2) ^ (g->x2 >> 3)) & 1u;
    uint32_t out = (g->x1 ^ g->x2) & 1u;
    g->x1 = (g->x1 >> 1) | (b1 << 30);
    g->x2 = (g->x2 >> 1) | (b2 << 30);
    return out;
}

/* CRC24A 拆步内核定义在 src/wl_crc.c，与浮点版逐位一致。 */
extern uint32_t crc24_step(uint32_t crc, uint32_t word);
extern uint32_t crc24_tail(uint32_t crc);

uint32_t fx_crc24(const uint8_t *bits, int n)
{
    uint32_t crc = 0;
    int i = 0;
    while (i + 32 <= n) {
        uint32_t w = 0;
        int k;
        for (k = 0; k < 32; k++)
            w |= (uint32_t)(bits[i + k] & 1u) << k;
        crc = crc24_step(crc, w);
        i += 32;
    }
    if (i < n) {
        uint32_t w = 0;
        int k;
        for (k = i; k < n; k++)
            w |= (uint32_t)(bits[k] & 1u) << (k - i);
        crc = crc24_step(crc, w);
    }
    return crc24_tail(crc) & 0xFFFFFFu;
}

uint8_t FX_O0[64][2], FX_O1[64][2], FX_NX[64][2];
int FX_TRELLIS_READY;

void fx_trellis(void)
{
    int st, b;
    if (FX_TRELLIS_READY) return;
    for (st = 0; st < 64; st++) {
        for (b = 0; b < 2; b++) {
            uint32_t reg = ((uint32_t)b << 6) | (uint32_t)st;
            uint32_t p0 = reg & 0x5Bu;
            uint32_t p1 = reg & 0x79u;
            uint32_t v0 = 0, v1 = 0;
            int i;
            for (i = 0; i < 7; i++) {
                v0 ^= (p0 >> i) & 1u;
                v1 ^= (p1 >> i) & 1u;
            }
            FX_O0[st][b] = (uint8_t)v0;
            FX_O1[st][b] = (uint8_t)v1;
            FX_NX[st][b] = (uint8_t)(((b << 5) | (st >> 1)) & 63);
        }
    }
    FX_TRELLIS_READY = 1;
}

int fx_conv_encode(const uint8_t *in, int n, uint8_t *out)
{
    int st = 0, i, m = 0;
    fx_trellis();
    for (i = 0; i < n + 6; i++) {
        int b = i < n ? (in[i] & 1) : 0;
        out[m++] = FX_O0[st][b];
        out[m++] = FX_O1[st][b];
        st = FX_NX[st][b];
    }
    return m;
}

void fx_rate_match(const uint8_t *in, int nin, uint8_t *out, int nout)
{
    /* 环形缓冲均匀抽取/重复（与原版一致）：j = i·nin/nout */
    int i;
    for (i = 0; i < nout; i++) {
        int j = (int)(((int64_t)i * (int64_t)nin) / (int64_t)nout);
        if (j >= nin) j = nin - 1;
        out[i] = in[j];
    }
}

/* 软判决 Viterbi（与浮点版逐位一致，纯整数） */
/* 软判决 Viterbi（与浮点版逐位一致，纯整数） */
void fx_viterbi(const int16_t *llr, int n, uint8_t *out, uint64_t *dec)
{
    static int32_t pm[64], npm[64];
    int t, st;

    fx_trellis();
    for (st = 0; st < 64; st++) pm[st] = (st == 0) ? 0 : -1000000000;

    for (t = 0; t < n; t++) {
        int32_t l0 = llr[2 * t];
        int32_t l1 = llr[2 * t + 1];
        uint64_t d = 0;
        for (st = 0; st < 64; st++) {
            int b = (st >> 5) & 1;
            int p0 = (st & 31) << 1;
            int p1 = p0 | 1;
            int32_t m0 = pm[p0] + (FX_O0[p0][b] ? -l0 : l0) + (FX_O1[p0][b] ? -l1 : l1);
            int32_t m1 = pm[p1] + (FX_O0[p1][b] ? -l0 : l0) + (FX_O1[p1][b] ? -l1 : l1);
            if (m1 > m0) { npm[st] = m1; d |= (uint64_t)1 << st; }
            else         { npm[st] = m0; }
        }
        for (st = 0; st < 64; st++) pm[st] = npm[st];
        dec[t] = d;
    }
    {
        int cur = 0;
        for (t = n - 1; t >= 0; t--) {
            int bit = (cur >> 5) & 1;
            int prev = ((cur & 31) << 1) | (int)((dec[t] >> cur) & 1u);
            out[t] = (uint8_t)bit;
            cur = prev;
        }
    }
}

/* ---------------- QAM 映射 / LLR 解映射（与浮点版同一套 Gray 表） ---------- */
const double FX_NORM[5] = {
    0.0, 1.4142135623730951, 3.1622776601683795,
    6.480740698407860, 13.038404810405298
};
uint8_t FX_GINV[5][16];
int FX_QAM_READY;

void fx_qam_tables(void)
{
    int m, k, v;
    if (FX_QAM_READY) return;
    for (m = 1; m <= 4; m++) {
        for (k = 0; k < (1 << m); k++) {
            FX_GINV[m][k] = 0;
            for (v = 0; v < (1 << m); v++)
                if ((v ^ (v >> 1)) == k) FX_GINV[m][k] = (uint8_t)v;
        }
    }
    FX_QAM_READY = 1;
}

double fx_axis(int m, int k)
{
    return (2.0 * (double)k - (double)((1 << m) - 1)) / FX_NORM[m];
}

void fx_map(const uint8_t *bits, int nbits, int qm, fxc_t *out)
{
    int m = qm / 2, ns = nbits / qm, i, j;
    fx_qam_tables();
    for (i = 0; i < ns; i++) {
        int vi = 0, vq = 0;
        for (j = 0; j < m; j++) vi = (vi << 1) | (bits[i * qm + j] & 1);
        for (j = 0; j < m; j++) vq = (vq << 1) | (bits[i * qm + m + j] & 1);
        out[i] = fxc_mk(fx_axis(m, vi ^ (vi >> 1)),
                        fx_axis(m, vq ^ (vq >> 1)));
    }
}

/* max-log LLR，输出 ±64 定标到 int16（与浮点版一致） */
void fx_demap(const fxc_t *sym, int nsym, int qm, double sigma2,
                     int16_t *llr, double *evm_err, double *evm_ref)
{
    int m = qm / 2, M = 1 << m, i, j, k;
    double inv = sigma2 > 1e-12 ? 1.0 / sigma2 : 1e12;
    fx_qam_tables();
    for (i = 0; i < nsym; i++) {
        double yv[2];
        yv[0] = fx_to(sym[i].re);
        yv[1] = fx_to(sym[i].im);
        for (k = 0; k < 2; k++) {
            for (j = 0; j < m; j++) {
                double best0 = 1e30, best1 = 1e30;
                int lv;
                for (lv = 0; lv < M; lv++) {
                    double d = yv[k] - fx_axis(m, lv);
                    int bit;
                    d = d * d;
                    bit = (FX_GINV[m][lv] >> (m - 1 - j)) & 1;
                    if (bit == 0) { if (d < best0) best0 = d; }
                    else          { if (d < best1) best1 = d; }
                }
                {
                    double vv = (best1 - best0) * inv;
                    if (vv > 64.0) vv = 64.0;
                    if (vv < -64.0) vv = -64.0;
                    llr[i * qm + k * m + j] = (int16_t)FX_RINT(vv * 64.0);
                }
            }
        }
        {
            /* 判决导向 EVM：QAM 方形可分离，每轴取最近 PAM 电平作参考。 */
            int lv, br = 0, bi = 0;
            double dr = 1e30, di = 1e30, rr, ri;
            for (lv = 0; lv < M; lv++) {
                double a = fx_axis(m, lv), e;
                e = yv[0] - a; if (e * e < dr) { dr = e * e; br = lv; }
                e = yv[1] - a; if (e * e < di) { di = e * e; bi = lv; }
            }
            rr = fx_axis(m, br); ri = fx_axis(m, bi);
            *evm_err += (yv[0] - rr) * (yv[0] - rr) + (yv[1] - ri) * (yv[1] - ri);
            *evm_ref += rr * rr + ri * ri;
        }
    }
}

/* ---------------- 信道：TDL 三径（与浮点版同一物理模型） ---------------- */
int fx_ch_build(fxc_t *h, int n_fft, const wl_phy_cfg_fx *c, fx_rng *r)
{
    double fs = (double)n_fft * (c->scs_khz > 0.0 ? c->scs_khz : 15.0) * 1e3;
    double ds = c->ds_ns > 0.0 ? c->ds_ns : 500.0;
    double fd = c->speed_kmh / 3.6 * (c->fc_ghz * 1e9) / 3e8;
    double amp[WL_FX_TAPS], dly[WL_FX_TAPS];
    double sum = 0.0;
    int l, i, L = 1;

    for (i = 0; i < n_fft; i++) h[i] = fxc_mk(0.0, 0.0);

    for (l = 0; l < WL_FX_TAPS; l++) {
        dly[l] = (double)l * 1.5 * ds;
        amp[l] = wl_exp(-dly[l] / ds);
        sum += amp[l] * amp[l];
    }
    if (sum <= 0.0) sum = 1.0;
    for (l = 0; l < WL_FX_TAPS; l++) amp[l] /= wl_sqrt(sum);

    for (l = 0; l < WL_FX_TAPS; l++) {
        double pos = dly[l] * 1e-9 * fs;
        int i0 = (int)pos;
        double frac = pos - (double)i0;
        double ph = 2.0 * M_PI * fx_uni(r);
        double gain = amp[l] * (0.75 + 0.5 * fx_uni(r));
        double gr = gain * wl_cos(ph), gi = gain * wl_sin(ph);
        if (i0 >= WL_FX_MAX_FFT - 4) i0 = WL_FX_MAX_FFT - 4;
        h[i0].re += fx_from(gr * (1.0 - frac));
        h[i0].im += fx_from(gi * (1.0 - frac));
        h[i0 + 1].re += fx_from(gr * frac);
        h[i0 + 1].im += fx_from(gi * frac);
        if (i0 + 2 > L) L = i0 + 2;
    }
    if (fd > 0.0) {
        double rot = 2.0 * M_PI * fd * 1e-3;
        fxc_t w = fxc_mk(wl_cos(rot), wl_sin(rot));
        for (l = 0; l < L; l++) h[l] = fxc_mul(h[l], w);
    }
    return L;
}

/* 线性卷积（因果）：y[i] = Σ_l h[l]·x[i-l]，与浮点版同序 */
void fx_conv_channel(fxc_t *x, int n, const fxc_t *h, int L)
{
    static fxc_t y[WL_FX_MAX_FFT + 64];
    int i, k;
    for (i = 0; i < n; i++) y[i] = fxc_mk(0.0, 0.0);
    for (i = 0; i < n; i++) {
        for (k = 0; k < L && k < 8; k++) {
            if (i + k < n) y[i + k] = fxc_add(y[i + k], fxc_mul(x[i], h[k]));
        }
    }
    for (i = 0; i < n; i++) x[i] = y[i];
}

int fx_next_pow2(int n)
{
    int p = 1;
    while (p < n) p <<= 1;
    return p;
}
int fx_log2i(int n)
{
    int l = 0;
    while ((1 << l) < n) l++;
    return l;
}

void wl_phy_init_fx(wl_phy_ctx_fx *p, const wl_phy_cfg_fx *c)
{
    (void)c;
    memset(p, 0, sizeof(*p));
}

int wl_q16_link(wl_phy_ctx_fx *p, const wl_phy_cfg_fx *c, double snr_db,
                   int qm, double rate, uint64_t seed)
{
    fx_rng rng;
    fx_gold gold;
    int n_sym, n_data_sym, prb, n_sc, n_fft, off, cp, L, i, sym;
    int coded_cap, info_len, enc_len, ns, bitpos, llr_pos;
    int target = c->target_coded > 0 ? c->target_coded : 2048;
    int dmrs_sym[2];
    double snr_lin, nstd, hpow = 0.0, nmse;
    uint32_t crc_tx, crc_rx;
    int ok, dec_err = 0, raw_err = 0, raw_bits = 0;

    if (qm != 2 && qm != 4 && qm != 6 && qm != 8) qm = 2;
    n_sym = c->n_sym > 0 ? c->n_sym : 14;
    if (n_sym > WL_FX_MAX_SYM) n_sym = WL_FX_MAX_SYM;
    if (n_sym < 4) n_sym = 4;
    n_data_sym = n_sym - 2;

    prb = (target + 12 * n_data_sym * qm - 1) / (12 * n_data_sym * qm);
    if (prb < 1) prb = 1;
    if (c->max_prb > 0 && prb > c->max_prb) prb = c->max_prb;
    if (prb > WL_FX_MAX_SC / 12) prb = WL_FX_MAX_SC / 12;

    n_sc = prb * 12;
    n_fft = fx_next_pow2(2 * n_sc);
    if (n_fft > WL_FX_MAX_FFT) n_fft = WL_FX_MAX_FFT;
    off = (n_fft - n_sc) / 2;
    cp = n_fft / 8;

    coded_cap = n_sc * n_data_sym * qm;
    if (coded_cap > WL_FX_MAX_CODED) coded_cap = WL_FX_MAX_CODED;
    info_len = (int)((double)coded_cap * rate);
    if (info_len > WL_FX_MAX_INFO - 32) info_len = WL_FX_MAX_INFO - 32;
    if (info_len < 64) info_len = 64;
    enc_len = 2 * (info_len + 6);
    if (enc_len > WL_FX_MAX_ENC) enc_len = WL_FX_MAX_ENC;

    /* 发端 */
    fx_seed(&rng, seed);
    for (i = 0; i < info_len - 24; i++) p->info[i] = (uint8_t)(fx_u32(&rng) & 1u);
    crc_tx = fx_crc24(p->info, info_len - 24);
    for (i = 0; i < 24; i++)
        p->info[info_len - 24 + i] = (uint8_t)((crc_tx >> (23 - i)) & 1u);
    fx_conv_encode(p->info, info_len, p->enc);
    fx_rate_match(p->enc, enc_len, p->coded, coded_cap);
    fx_gold_init(&gold, (uint32_t)(seed ^ 0x5A5Au));
    for (i = 0; i < coded_cap; i++) p->coded[i] ^= (uint8_t)fx_gold_next(&gold);

    /* 信道 */
    snr_lin = wl_pow10((snr_db - c->noise_fig_db) / 10.0);
    if (snr_lin < 1e-9) snr_lin = 1e-9;
    L = fx_ch_build(p->h_ir, n_fft, c, &rng);
    {
        fxc_t hh[WL_FX_MAX_FFT];
        for (i = 0; i < n_fft; i++) hh[i] = (i < L) ? p->h_ir[i] : fxc_mk(0, 0);
        wl_phy_fft_fx(hh, n_fft, 0);
        for (i = 0; i < n_fft; i++) p->h_true[i] = hh[i];
    }
    for (i = 0; i < n_sc; i++) hpow += fx_to(fxc_abs2(p->h_true[off + i]));
    hpow /= (double)n_sc;
    if (hpow < 1e-12) hpow = 1e-12;
    nstd = wl_sqrt(hpow / (2.0 * snr_lin));

    dmrs_sym[0] = 2;
    dmrs_sym[1] = n_sym >= 12 ? 11 : n_sym - 2;

    /* 逐符号：映射 -> IFFT -> CP -> 多径 -> 噪声 -> 去 CP -> FFT */
    bitpos = 0;
    for (sym = 0; sym < n_sym; sym++) {
        int is_dmrs = (sym == dmrs_sym[0] || sym == dmrs_sym[1]);
        fxc_t row[WL_FX_MAX_SC];
        for (i = 0; i < n_sc; i++) row[i] = fxc_mk(0, 0);
        if (is_dmrs) {
            fx_gold_init(&gold, (uint32_t)(seed + (uint32_t)sym * 7919u));
            for (i = 0; i < n_sc; i += 2) {
                double re = 1.0 - 2.0 * (double)fx_gold_next(&gold);
                double im = 1.0 - 2.0 * (double)fx_gold_next(&gold);
                row[i] = fxc_mk(re * 0.70710678118654752,
                                im * 0.70710678118654752);
            }
        } else {
            int nb = n_sc * qm;
            if (bitpos + nb > coded_cap) nb = coded_cap - bitpos;
            if (nb > 0) {
                fxc_t tmp[WL_FX_MAX_SC];
                fx_map(&p->coded[bitpos], nb, qm, tmp);
                ns = nb / qm;
                for (i = 0; i < ns && i < n_sc; i++) row[i] = tmp[i];
            }
            bitpos += n_sc * qm;
        }
        for (i = 0; i < n_fft; i++) p->tx[i] = fxc_mk(0, 0);
        for (i = 0; i < n_sc; i++) p->tx[off + i] = row[i];
        wl_phy_fft_fx(p->tx, n_fft, 1);
        p->st.fft_ops += (int64_t)(n_fft / 2) * fx_log2i(n_fft);

        for (i = 0; i < cp; i++) p->td[i] = p->tx[n_fft - cp + i];
        for (i = 0; i < n_fft; i++) p->td[cp + i] = p->tx[i];
        fx_conv_channel(p->td, n_fft + cp, p->h_ir, L);

        for (i = 0; i < n_fft; i++) p->rx[i] = p->td[cp + i];
        wl_phy_fft_fx(p->rx, n_fft, 0);
        p->st.fft_ops += (int64_t)(n_fft / 2) * fx_log2i(n_fft);

        for (i = 0; i < n_sc; i++) {
            double zr = nstd * fx_gauss(&rng);
            double zi = nstd * fx_gauss(&rng);
            p->rx[off + i].re += fx_from(zr);
            p->rx[off + i].im += fx_from(zi);
            p->grid[sym][i] = p->rx[off + i];
        }
    }

    /* 收端：DMRS LS + 插值 + 平滑 + 噪声估计 */
    {
        fxc_t acc[WL_FX_MAX_SC];
        int have = 0;
        int k;
        for (i = 0; i < n_sc; i++) acc[i] = fxc_mk(0, 0);
        for (k = 0; k < 2; k++) {
            int sy = dmrs_sym[k];
            fx_gold_init(&gold, (uint32_t)(seed + (uint32_t)sy * 7919u));
            for (i = 0; i < n_sc; i++) {
                if ((i & 1) == 0) {
                    double re = 1.0 - 2.0 * (double)fx_gold_next(&gold);
                    double im = 1.0 - 2.0 * (double)fx_gold_next(&gold);
                    acc[i] = fxc_add(acc[i], fxc_mul(p->grid[sy][i],
                                     fxc_mk(re * 0.70710678118654752,
                                            -im * 0.70710678118654752)));
                }
            }
            have++;
        }
        if (have > 1)
            for (i = 0; i < n_sc; i += 2)
                acc[i] = fxc_scale(acc[i], fx_from(1.0 / (double)have));
        for (i = 0; i < n_sc; i++) p->h_ls[i] = acc[i];
        for (i = 1; i < n_sc; i += 2) {
            fxc_t a = p->h_ls[i - 1];
            fxc_t bb = (i + 1 < n_sc) ? p->h_ls[i + 1] : p->h_ls[i - 1];
            p->h_ls[i] = fxc_scale(fxc_add(a, bb), fx_from(0.5));
        }
        for (i = 0; i < n_sc; i++) p->h_est[i] = p->h_ls[i];
        if (c->ce_mode > 0) {
            fxc_t sm[WL_FX_MAX_SC];
            fx_t q1 = fx_from(0.25), q2 = fx_from(0.5);
            for (i = 0; i < n_sc; i++) {
                fxc_t a = p->h_est[i > 0 ? i - 1 : 0];
                fxc_t b = p->h_est[i];
                fxc_t d = p->h_est[i + 1 < n_sc ? i + 1 : n_sc - 1];
                sm[i].re = fx_mul(a.re, q1) + fx_mul(b.re, q2) + fx_mul(d.re, q1);
                sm[i].im = fx_mul(a.im, q1) + fx_mul(b.im, q2) + fx_mul(d.im, q1);
            }
            for (i = 0; i < n_sc; i++) p->h_est[i] = sm[i];
        }
        {
            double s2 = 0.0;
            int cnt = 0;
            for (i = 2; i + 2 < n_sc; i += 2) {
                fxc_t d = fxc_add(p->h_ls[i],
                                  fxc_scale(fxc_add(p->h_ls[i - 2], p->h_ls[i + 2]),
                                            fx_from(-0.5)));
                s2 += fx_to(fxc_abs2(d));
                cnt++;
            }
            if (cnt > 0) s2 /= (double)cnt;
            p->st.sigma2 = s2 * 0.6666666666666666;
            if (p->st.sigma2 < 1e-9) p->st.sigma2 = 1e-9;
        }
        nmse = 0.0;
        for (i = 0; i < n_sc; i++) {
            fxc_t e = fxc_sub(p->h_est[i], p->h_true[off + i]);
            nmse += fx_to(fxc_abs2(e));
        }
        nmse /= (hpow * (double)n_sc > 0.0 ? hpow * (double)n_sc : 1.0);
        p->st.nmse_acc += nmse;
        p->st.nmse_n++;
        p->st.snr_acc += 10.0 * wl_log10(hpow / p->st.sigma2);
        p->st.snr_n++;
    }

    /* 均衡 + 解调 */
    bitpos = 0;
    llr_pos = 0;
    for (sym = 0; sym < n_sym; sym++) {
        int is_dmrs = (sym == dmrs_sym[0] || sym == dmrs_sym[1]);
        double s2sum = 0.0;
        int nb, nleft, si;
        if (is_dmrs) continue;
        nb = n_sc * qm;
        nleft = coded_cap - bitpos;
        if (nb > nleft) nb = nleft;
        if (nb <= 0) break;

        for (i = 0; i < n_sc; i++) {
            fxc_t hh = p->h_est[i];
            double p2 = fx_to(fxc_abs2(hh));
            double den = p2 + p->st.sigma2;
            double mu;
            fxc_t w;
            if (den < 1e-12) den = 1e-12;
            mu = p2 / den;
            w = fxc_scale(fxc_conj(hh), fx_from(1.0 / den));
            p->eq[i] = fxc_mul(w, p->grid[sym][i]);
            if (mu > 1e-6) p->eq[i] = fxc_scale(p->eq[i], fx_from(1.0 / mu));
            s2sum += p->st.sigma2 / (p2 > 1e-9 ? p2 : 1e-9);
        }

        {
            double evm_err = 0.0, evm_ref = 0.0;
            fx_demap(p->eq, nb / qm, qm, s2sum / (double)n_sc, &p->llr[llr_pos],
                     &evm_err, &evm_ref);
            if (evm_ref > 1e-12) {
                p->st.evm_acc += wl_sqrt(evm_err / evm_ref);
                p->st.evm_n++;
            }
        }

        for (si = 0; si < nb; si++) {
            int hard = p->llr[llr_pos + si] < 0 ? 1 : 0;
            if (hard != (p->coded[bitpos + si] & 1)) raw_err++;
            raw_bits++;
        }
        llr_pos += nb;
        bitpos += nb;
    }

    /* 解扰 */
    fx_gold_init(&gold, (uint32_t)(seed ^ 0x5A5Au));
    for (i = 0; i < llr_pos; i++)
        if (fx_gold_next(&gold)) p->llr[i] = (int16_t)(-p->llr[i]);

    /* 解速率匹配 */
    memset(p->llr_dec, 0, sizeof(int16_t) * (size_t)enc_len);
    for (i = 0; i < llr_pos; i++) {
        int j = (int)(((int64_t)i * (int64_t)enc_len) / (int64_t)coded_cap);
        int32_t v;
        if (j >= enc_len) j = enc_len - 1;
        v = (int32_t)p->llr_dec[j] + (int32_t)p->llr[i];
        if (v > 8191) v = 8191;
        if (v < -8191) v = -8191;
        p->llr_dec[j] = (int16_t)v;
    }

    fx_viterbi(p->llr_dec, info_len + 6, p->rx_info, p->dec);
    p->st.viterbi_ops += (int64_t)(info_len + 6) * 64;

    for (i = 0; i < info_len; i++)
        if ((p->rx_info[i] & 1) != (p->info[i] & 1)) dec_err++;
    p->st.dec_err += dec_err;
    p->st.dec_bits += info_len;
    p->st.raw_err += raw_err;
    p->st.raw_bits += raw_bits;

    crc_rx = fx_crc24(p->rx_info, info_len - 24);
    {
        uint32_t rx = 0;
        for (i = 0; i < 24; i++) rx = (rx << 1) | (p->rx_info[info_len - 24 + i] & 1);
        ok = (rx == crc_rx);
    }
    p->st.rate_acc += rate;
    p->st.rate_n++;
    p->st.prb_sum += prb;
    if (ok) {
        p->st.tb_ok++;
        p->st.bits_ok += (uint64_t)(info_len - 24);
    } else {
        p->st.tb_fail++;
    }
    return ok;
}
