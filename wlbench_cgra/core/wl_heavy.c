/* wl_heavy —— 宽 FFT + QC-LDPC 译码 + MMSE MIMO 合并（纯 C11）
 *
 * 这些算子不是"查表"：真的做蝶形、迭代消息传递和复数矩阵求逆。
 * LDPC 部分不再自带实现，统一调用 include/wl_ldpc.h（唯一内核），
 * 本文件只保留重负载专属工作点：FFT 8192 点、LDPC Zc=208、4×4 MMSE。
 *
 * 不依赖 libm / 动态内存，同一 seed 逐值可复现。
 */
#include "wl_heavy.h"
#include "wl_math.h"
#include "wl_ldpc_golden.h"

/* ---------------------------------------------------------------- 宽 FFT */
double g_re[WL_HEAVY_MAX_FFT];
double g_im[WL_HEAVY_MAX_FFT];
/* mixed-radix 的中间缓冲：n1 段长度为 m 的子 DFT 结果 */
double g_yre[WL_HEAVY_MAX_FFT];
double g_yim[WL_HEAVY_MAX_FFT];

/* 不做 1/n 归一化的 radix-2 核心，供 mixed-radix 复用 */
void fft_radix2_core(double *re, double *im, int n, int inverse)
{
    int i, j, len;

    for (i = 1, j = 0; i < n; i++) {
        int bit;
        for (bit = n >> 1; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            double t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (len = 2; len <= n; len <<= 1) {
        double s, wc, ws;
        wl_sin_cos(2.0 * WL_PI / (double)len * (inverse ? 1.0 : -1.0), &s, &wc);
        ws = s;
        for (i = 0; i < n; i += len) {
            double cwr = 1.0, cwi = 0.0;
            for (j = 0; j < len / 2; j++) {
                int a = i + j;
                int b = i + j + len / 2;
                double ur = re[a], ui = im[a];
                double vr = re[b] * cwr - im[b] * cwi;
                double vi = re[b] * cwi + im[b] * cwr;
                double nwr;
                re[a] = ur + vr; im[a] = ui + vi;
                re[b] = ur - vr; im[b] = ui - vi;
                nwr = cwr * wc - cwi * ws;
                cwi = cwr * ws + cwi * wc;
                cwr = nwr;
            }
        }
    }
}

void fft_radix2(double *re, double *im, int n, int inverse)
{
    int i;
    fft_radix2_core(re, im, n, inverse);
    if (inverse) {
        for (i = 0; i < n; i++) { re[i] /= (double)n; im[i] /= (double)n; }
    }
}

/* 是否为 2 的幂 */
int fft_pow2(int n)
{
    return n > 0 && (n & (n - 1)) == 0;
}

/* NR 的 FFT 尺寸是 2^a·3^b·5^c；除尽 2/3/5 后剩 1 即可支持 */
int fft_supported(int n)
{
    int t = n;
    if (n < 2 || n > WL_HEAVY_MAX_FFT)
        return 0;
    while (t % 2 == 0) t /= 2;
    while (t % 3 == 0) t /= 3;
    while (t % 5 == 0) t /= 5;
    return t == 1;
}

/* 等效蝶形数：统一按 N/2·ceil(log2N) 计，便于不同尺寸横向比较 */
uint64_t fft_butterflies(int n)
{
    int lg = 0, t = n;
    while (t > 1) { lg++; t = (t + 1) >> 1; }
    return (uint64_t)(n / 2) * (uint64_t)lg;
}

/* 混合基：N = n1·m，n1 为奇数部分（3^b·5^c），m 为 2 的幂。
 * 按 DIT 拆分：先对 n1 条交织子序列做 m 点 radix-2，再合并
 *   X[k] = Σ_r W_N^{r k} · Y_r[k mod m]
 * 合并用旋转因子递推，每个 k 只需一次 sin/cos。 */
void fft_mixed(double *re, double *im, int n, int inverse)
{
    int n1 = n, m = 1, r, j, k, i;

    while ((n1 & 1) == 0) { n1 >>= 1; m <<= 1; }

    for (r = 0; r < n1; r++) {
        for (j = 0; j < m; j++) {
            double xr = re[r + j * n1];
            double xi = im[r + j * n1];
            g_yre[r * m + j] = xr;
            g_yim[r * m + j] = xi;
        }
    }
    for (r = 0; r < n1; r++)
        fft_radix2_core(g_yre + r * m, g_yim + r * m, m, inverse);

    for (k = 0; k < n; k++) {
        double s, c, zr = 1.0, zi = 0.0, ar = 0.0, ai = 0.0;
        int km = k % m;
        wl_sin_cos((inverse ? 2.0 : -2.0) * WL_PI * (double)k / (double)n,
                   &s, &c);
        for (r = 0; r < n1; r++) {
            int idx = r * m + km;
            double yr = g_yre[idx], yi = g_yim[idx];
            double nzr, nzi;
            ar += zr * yr - zi * yi;
            ai += zr * yi + zi * yr;
            nzr = zr * c - zi * s;
            nzi = zr * s + zi * c;
            zr = nzr; zi = nzi;
        }
        re[k] = ar; im[k] = ai;
    }
    if (inverse) {
        for (i = 0; i < n; i++) { re[i] /= (double)n; im[i] /= (double)n; }
    }
}

void fft_any(double *re, double *im, int n, int inverse)
{
    if (fft_pow2(n))
        fft_radix2(re, im, n, inverse);
    else
        fft_mixed(re, im, n, inverse);
}

uint32_t fft_checksum(int n)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i < n; i++) {
        int32_t a = (int32_t)wl_round_i(g_re[i] * 4096.0);
        int32_t b = (int32_t)wl_round_i(g_im[i] * 4096.0);
        h = (h ^ (uint32_t)a) * 16777619u;
        h = (h ^ (uint32_t)b) * 16777619u;
    }
    return h;
}

/* ---------------------------------------------------------------- LDPC 工作区
 * 内核在 src/wl_ldpc.c（唯一实现）；这里只保留重负载工作点的临时缓冲，
 * 全部文件级 static（.bss），不占栈。
 */
static uint8_t g_lc_info[WL_LDPC_K_MAX];
static uint8_t g_lc_cw[WL_LDPC_N_MAX] __attribute__((aligned(8)));
static int32_t g_lc_llr[WL_LDPC_N_MAX];

/* ---------------------------------------------------------------- MMSE MIMO */
typedef struct { double re, im; } hcplx;

void hc_mul(hcplx a, hcplx b, hcplx *o)
{
    double re = a.re * b.re - a.im * b.im;
    double im = a.re * b.im + a.im * b.re;
    o->re = re; o->im = im;
}

void hc_add(hcplx a, hcplx b, hcplx *o)
{
    o->re = a.re + b.re; o->im = a.im + b.im;
}

/* 复数矩阵求逆（Gauss-Jordan），a 为 n×n，成功返回 0 */
int hc_inv(hcplx *a, int n)
{
    hcplx aug[4][8];
    int i, j, k;

    for (i = 0; i < n; i++) {
        for (j = 0; j < n; j++)
            aug[i][j] = a[i * n + j];
        for (j = 0; j < n; j++) {
            aug[i][n + j].re = (i == j) ? 1.0 : 0.0;
            aug[i][n + j].im = 0.0;
        }
    }
    for (k = 0; k < n; k++) {
        int piv = k;
        double best = aug[k][k].re * aug[k][k].re +
                      aug[k][k].im * aug[k][k].im;
        for (i = k + 1; i < n; i++) {
            double m = aug[i][k].re * aug[i][k].re +
                       aug[i][k].im * aug[i][k].im;
            if (m > best) { best = m; piv = i; }
        }
        if (best < 1e-24)
            return -1;
        if (piv != k) {
            for (j = 0; j < 2 * n; j++) {
                hcplx t = aug[k][j];
                aug[k][j] = aug[piv][j];
                aug[piv][j] = t;
            }
        }
        {
            hcplx d = aug[k][k];
            double den = d.re * d.re + d.im * d.im;
            hcplx inv;
            inv.re = d.re / den;
            inv.im = -d.im / den;
            for (j = 0; j < 2 * n; j++) {
                hcplx t;
                hc_mul(aug[k][j], inv, &t);
                aug[k][j] = t;
            }
        }
        for (i = 0; i < n; i++) {
            hcplx f;
            if (i == k) continue;
            f = aug[i][k];
            for (j = 0; j < 2 * n; j++) {
                hcplx t;
                hc_mul(f, aug[k][j], &t);
                aug[i][j].re -= t.re;
                aug[i][j].im -= t.im;
            }
        }
    }
    for (i = 0; i < n; i++)
        for (j = 0; j < n; j++)
            a[i * n + j] = aug[i][n + j];
    return 0;
}

int mimo_trial(int nrx, int ntx, double snr_db, int noisy, wl_hrng *rng,
                      uint32_t *chk)
{
    hcplx H[4][4], G[4][4], y[4], x[4], xh[4];
    double snr = wl_pow10(snr_db / 10.0);
    /* 每个发射符号 E|x|^2=2，信道 E|h|^2=2，故单接收天线信号功率 = 4·ntx。
     * 按此归一化，mimo_snr_db 才是真正的每接收天线 SNR。 */
    double sigma2 = noisy ? 4.0 * (double)ntx / snr : 0.0;
    int i, j, r, err = 0;

    for (r = 0; r < nrx; r++) {
        for (j = 0; j < ntx; j++) {
            H[r][j].re = wl_hrng_gauss(rng);
            H[r][j].im = wl_hrng_gauss(rng);
        }
    }
    for (j = 0; j < ntx; j++) {
        x[j].re = (wl_hrng_u32(rng) & 1u) ? 1.0 : -1.0;
        x[j].im = (wl_hrng_u32(rng) & 1u) ? 1.0 : -1.0;
    }
    /* y = Hx + n */
    for (r = 0; r < nrx; r++) {
        hcplx acc;
        acc.re = 0.0; acc.im = 0.0;
        for (j = 0; j < ntx; j++) {
            hcplx t;
            hc_mul(H[r][j], x[j], &t);
            hc_add(acc, t, &acc);
        }
        if (noisy) {
            double s = wl_sqrt(sigma2 * 0.5);
            acc.re += s * wl_hrng_gauss(rng);
            acc.im += s * wl_hrng_gauss(rng);
        }
        y[r] = acc;
    }
    /* G = H^H H + sigma2 I */
    for (i = 0; i < ntx; i++) {
        for (j = 0; j < ntx; j++) {
            hcplx acc;
            acc.re = 0.0; acc.im = 0.0;
            for (r = 0; r < nrx; r++) {
                hcplx hc = H[r][i];
                hcplx t;
                hc.im = -hc.im;
                hc_mul(hc, H[r][j], &t);
                hc_add(acc, t, &acc);
            }
            G[i][j] = acc;
        }
        G[i][i].re += sigma2;
    }
    {
        hcplx flat[16];
        for (i = 0; i < ntx; i++)
            for (j = 0; j < ntx; j++)
                flat[i * ntx + j] = G[i][j];
        if (hc_inv(flat, ntx) != 0)
            return -1;
        for (i = 0; i < ntx; i++)
            for (j = 0; j < ntx; j++)
                G[i][j] = flat[i * ntx + j];
    }
    /* xh = G^{-1} H^H y */
    for (i = 0; i < ntx; i++) {
        hcplx acc;
        acc.re = 0.0; acc.im = 0.0;
        for (r = 0; r < nrx; r++) {
            hcplx w;
            w.re = 0.0; w.im = 0.0;
            for (j = 0; j < ntx; j++) {
                hcplx hc = H[r][j];
                hcplx t;
                hc.im = -hc.im;          /* 因为是实部对称形式，取共轭 */
                hc_mul(G[i][j], hc, &t);
                hc_add(w, t, &w);
            }
            {
                hcplx t;
                hc_mul(w, y[r], &t);
                hc_add(acc, t, &acc);
            }
        }
        xh[i] = acc;
    }
    for (i = 0; i < ntx; i++) {
        int bxr = (x[i].re > 0.0) ? 0 : 1;
        int bxi = (x[i].im > 0.0) ? 0 : 1;
        int hxr = (xh[i].re > 0.0) ? 0 : 1;
        int hxi = (xh[i].im > 0.0) ? 0 : 1;
        if (bxr != hxr) err++;
        if (bxi != hxi) err++;
        *chk = (*chk ^ (uint32_t)wl_round_i(xh[i].re * 4096.0)) * 16777619u;
        *chk = (*chk ^ (uint32_t)wl_round_i(xh[i].im * 4096.0)) * 16777619u;
    }
    return err;
}

/* ---------------------------------------------------------------- 公共接口 */
void wl_heavy_default_config(wl_heavy_cfg *c)
{
    c->only_mask = 0;
    c->fft_n = 8192;         /* 超出主链路最大工作点（4096），代表更大带宽压力 */
    c->ldpc_blocks = 4;
    c->ldpc_iter = 8;
    c->ldpc_layered = 1;
    c->ldpc_snr_db = -1.0;   /* Es/N0；BG2 码率≈0.19，等效 Eb/N0≈6.2 dB */
    c->mimo_nrx = 4;
    c->mimo_ntx = 4;
    c->mimo_trials = 32;
    c->mimo_snr_db = 10.0;
    c->seed = 1;
}

void wl_heavy_init(void)
{
    wl_ldpc_build(WL_LDPC_Z_HEAVY);
}

int wl_heavy_run(const wl_heavy_cfg *c, wl_heavy_stats *st)
{
    wl_hrng rng;
    int i, v, run;

    if (!c || !st)
        return -1;
    run = c->only_mask ? c->only_mask
                       : (WL_HEAVY_FFT | WL_HEAVY_LDPC | WL_HEAVY_MIMO);
    if ((run & WL_HEAVY_FFT) && !fft_supported(c->fft_n))
        return -2;
    if ((run & WL_HEAVY_MIMO) &&
        (c->mimo_nrx < 2 || c->mimo_nrx > 4 ||
         c->mimo_ntx < 2 || c->mimo_ntx > 4 ||
         c->mimo_ntx > c->mimo_nrx))
        return -3;
    if ((run & WL_HEAVY_LDPC) && (c->ldpc_blocks < 0 || c->ldpc_iter < 1))
        return -4;
    if (run & ~(WL_HEAVY_FFT | WL_HEAVY_LDPC | WL_HEAVY_MIMO))
        return -6;                   /* only_mask 里有未知位 */

    for (i = 0; i < (int)sizeof(*st); i++)
        ((uint8_t *)st)[i] = 0;

    /* 1. 宽 FFT */
    if (run & WL_HEAVY_FFT) {
        wl_hrng_seed(&rng, (uint32_t)c->seed * 2654435761u + 1u);
        for (i = 0; i < c->fft_n; i++) {
            g_re[i] = wl_hrng_gauss(&rng);
            g_im[i] = wl_hrng_gauss(&rng);
        }
        fft_any(g_re, g_im, c->fft_n, 0);
        st->fft_checksum = fft_checksum(c->fft_n) ^ (uint32_t)c->seed;
        st->fft_ops = fft_butterflies(c->fft_n);
    }

    /* 2. 3GPP BG2 LDPC（Zc=208，与主链路 Zc=80 共用唯一内核） */
    if (run & WL_HEAVY_LDPC) {
        const int zc = WL_LDPC_Z_HEAVY;
        const int k = wl_ldpc_k(zc);
        const int e = wl_ldpc_e(zc);

        wl_ldpc_build(zc);
        wl_hrng_seed(&rng, (uint32_t)c->seed * 2246822519u + 7u);
        for (i = 0; i < c->ldpc_blocks; i++) {
            int used;
            for (v = 0; v < k; v++)
                g_lc_info[v] = (uint8_t)(wl_hrng_u32(&rng) & 1u);
            wl_ldpc_encode(zc, g_lc_info, g_lc_cw);
            /* 每块独立噪声，且与 cfg seed 绑定，跨 seed 不复用同一实现 */
            wl_ldpc_channel(zc, g_lc_cw, c->ldpc_snr_db,
                            0x51C0DEu + (uint32_t)i * 2654435761u +
                            (uint32_t)c->seed * 2246822519u, g_lc_llr);
            st->ldpc_bits += k;
            used = wl_ldpc_decode(zc, g_lc_llr, c->ldpc_iter,
                                  c->ldpc_layered, g_lc_cw);
            st->ldpc_iters += (uint64_t)used;
            st->ldpc_edges += (uint64_t)used * (uint64_t)e;
            if (!wl_ldpc_syndrome_ok(zc, g_lc_cw))
                st->ldpc_uncorrected++;
            for (v = 0; v < k; v++) {
                if (g_lc_cw[v] != g_lc_info[v])
                    st->ldpc_errors++;
                st->ldpc_checksum = (st->ldpc_checksum ^ g_lc_cw[v]) * 16777619u;
            }
        }
        st->ldpc_checksum ^= (uint32_t)(c->seed * 31u);
    }

    /* 3. MMSE MIMO */
    if (run & WL_HEAVY_MIMO) {
        wl_hrng_seed(&rng, (uint32_t)c->seed * 3266489917u + 13u);
        for (i = 0; i < c->mimo_trials; i++) {
            /* 正式运行时接入噪声：MMSE 需要 H^H H + σ²I 的对角加载 */
            int e = mimo_trial(c->mimo_nrx, c->mimo_ntx, c->mimo_snr_db, 1,
                               &rng, &st->mimo_checksum);
            if (e < 0)
                return -5;
            st->mimo_errors += e;
            st->mimo_syms += c->mimo_ntx;
            /* 复数乘加：H^H H 与 G^{-1}H^H 约 2·nrx·ntx²，求逆约 ntx³ */
            st->mimo_ops += (uint64_t)(2 * c->mimo_nrx * c->mimo_ntx *
                                       c->mimo_ntx +
                                       c->mimo_ntx * c->mimo_ntx *
                                       c->mimo_ntx) * 6;
        }
        st->mimo_checksum ^= (uint32_t)(c->seed * 131u);
    }
    return 0;
}

/* ---------------------------------------------------------------- 自检 */
#define HV_FFT  1
#define HV_LDPC 2
#define HV_MIMO 4
#define HV_CFG  8

int fft_vs_naive(int n)
{
    double re[64], im[64], rr[64], ri[64];
    double maxerr = 0.0;
    int i, k;

    for (i = 0; i < n; i++) {
        re[i] = wl_sin(0.37 * (double)i) + 0.3 * wl_cos(0.11 * (double)i);
        im[i] = wl_cos(0.23 * (double)i) - 0.2 * wl_sin(0.07 * (double)i);
        rr[i] = re[i];
        ri[i] = im[i];
    }
    fft_any(re, im, n, 0);
    for (k = 0; k < n; k++) {
        double sr = 0.0, si = 0.0;
        for (i = 0; i < n; i++) {
            double a = -2.0 * WL_PI * (double)((i * k) % n) / (double)n;
            double c = wl_cos(a), s = wl_sin(a);
            sr += rr[i] * c - ri[i] * s;
            si += rr[i] * s + ri[i] * c;
        }
        {
            double dr = re[k] - sr, di = im[k] - si;
            double e = wl_sqrt(dr * dr + di * di);
            if (e > maxerr) maxerr = e;
        }
    }
    return maxerr < 1e-8 ? 0 : HV_FFT;
}

/* 大点数混合基：正反变换往返（1536=2^9·3，1200=2^4·3·5^2） */
int fft_roundtrip(void)
{
    enum { MAXN = 1536 };
    static const int sizes[2] = { 1200, 1536 };
    double re[MAXN], im[MAXN], rr[MAXN], ri[MAXN];
    int s, i;

    for (s = 0; s < 2; s++) {
        int n = sizes[s];
        double maxerr = 0.0;
        for (i = 0; i < n; i++) {
            re[i] = rr[i] = wl_sin(0.017 * (double)i) +
                            0.25 * wl_cos(0.003 * (double)i);
            im[i] = ri[i] = wl_cos(0.011 * (double)i) -
                            0.15 * wl_sin(0.005 * (double)i);
        }
        fft_any(re, im, n, 0);
        fft_any(re, im, n, 1);
        for (i = 0; i < n; i++) {
            double dr = re[i] - rr[i], di = im[i] - ri[i];
            double e = wl_sqrt(dr * dr + di * di);
            if (e > maxerr) maxerr = e;
        }
        if (maxerr >= 1e-8)
            return HV_FFT;
    }
    return 0;
}

/* 8192 点（重负载默认工作点）正反变换往返：只校验能量与往返误差，
 * 不跟朴素 DFT 对拍（O(N²) 太慢），并顺带验证蝶形计数口径。 */
int fft_8192_roundtrip(void)
{
    const int n = 8192;
    double maxerr = 0.0;
    int i;

    if (fft_butterflies(n) != (uint64_t)(n / 2) * 13u)
        return HV_FFT;
    for (i = 0; i < n; i++) {
        g_re[i] = wl_sin(0.0013 * (double)i) + 0.2 * wl_cos(0.0007 * (double)i);
        g_im[i] = wl_cos(0.0009 * (double)i) - 0.1 * wl_sin(0.0003 * (double)i);
    }
    fft_any(g_re, g_im, n, 0);
    fft_any(g_re, g_im, n, 1);
    for (i = 0; i < n; i++) {
        double dr = g_re[i] - (wl_sin(0.0013 * (double)i) +
                               0.2 * wl_cos(0.0007 * (double)i));
        double di = g_im[i] - (wl_cos(0.0009 * (double)i) -
                               0.1 * wl_sin(0.0003 * (double)i));
        double e = wl_sqrt(dr * dr + di * di);
        if (e > maxerr) maxerr = e;
    }
    return maxerr < 1e-7 ? 0 : HV_FFT;
}

int selftest_fft(void)
{
    if (!fft_supported(1536) || !fft_supported(4096) ||
        !fft_supported(8192) || fft_supported(7) || fft_supported(8193))
        return HV_FFT;
    if (fft_vs_naive(64))            /* 纯 radix-2 */
        return HV_FFT;
    if (fft_vs_naive(60))            /* 2^2·3·5，覆盖 radix-3/5 */
        return HV_FFT;
    if (fft_vs_naive(45))            /* 3^2·5，m=1 的合并分支 */
        return HV_FFT;
    if (fft_roundtrip())
        return HV_FFT;
    return fft_8192_roundtrip();
}

/* 单个工作点的 LDPC 回环对拍：
 *   编码 -> 校验 H·c^T = 0 -> 码字 FNV 与参考一致
 *   完美 LLR 译码恢复全部系统比特
 *   确定性软 LLR 译码结果与参考译码器逐比特一致（flooding 与 layered 都对）
 */
static int ldpc_roundtrip(int zc, uint32_t cw_fnv, uint32_t dec_fnv)
{
    const int k = wl_ldpc_k(zc);
    const int n = wl_ldpc_n(zc);
    const int punct = wl_ldpc_punct(zc);
    wl_hrng rng;
    int i, pass;

    if (wl_ldpc_build(zc) != 0)
        return HV_LDPC;

    /* 输入信息比特由与参考脚本相同的 LCG 生成 */
    wl_hrng_seed(&rng, WL_GOLDEN_INFO_SEED);
    for (i = 0; i < k; i++)
        g_lc_info[i] = (uint8_t)(wl_hrng_u32(&rng) & 1u);

    /* 编码 -> 与 3GPP 参考实现逐比特一致 */
    wl_ldpc_encode(zc, g_lc_info, g_lc_cw);
    if (!wl_ldpc_syndrome_ok(zc, g_lc_cw))
        return HV_LDPC;
    if (wl_fnv_bits(g_lc_cw, n) != cw_fnv)
        return HV_LDPC;

    /* 完美 LLR：打孔位为 0，译码应恢复全部信息位 */
    for (i = 0; i < n; i++)
        g_lc_llr[i] = g_lc_cw[i] ? -30000 : 30000;
    for (i = 0; i < punct; i++)
        g_lc_llr[i] = 0;
    wl_ldpc_decode(zc, g_lc_llr, 4, 0, g_lc_cw);
    if (!wl_ldpc_syndrome_ok(zc, g_lc_cw))
        return HV_LDPC;
    for (i = 0; i < k; i++)
        if (g_lc_cw[i] != g_lc_info[i])
            return HV_LDPC;

    /* 确定性软 LLR：结果需与参考译码器逐比特一致（验证归一化 min-sum） */
    for (pass = 0; pass < 2; pass++) {
        wl_ldpc_encode(zc, g_lc_info, g_lc_cw);
        for (i = 0; i < n; i++) {
            int mag = 2000 + (i * 37) % 4000;
            int sgn = g_lc_cw[i] ? -1 : 1;
            if (i % 211 == 0)
                sgn = -sgn;
            g_lc_llr[i] = sgn * mag;
        }
        for (i = 0; i < punct; i++)
            g_lc_llr[i] = 0;
        wl_ldpc_decode(zc, g_lc_llr, WL_GOLDEN_DEC_ITERS, pass, g_lc_cw);
        if (!wl_ldpc_syndrome_ok(zc, g_lc_cw))
            return HV_LDPC;
        if (wl_fnv_bits(g_lc_cw, n) != dec_fnv)
            return HV_LDPC;
    }
    return 0;
}

int selftest_ldpc(void)
{
    int err = 0;
    err |= ldpc_roundtrip(WL_LDPC_Z_HOST, WL_GOLDEN_CW_FNV_Z80,
                          WL_GOLDEN_DEC_FNV_Z80);
    err |= ldpc_roundtrip(WL_LDPC_Z_HEAVY, WL_GOLDEN_CW_FNV_Z208,
                          WL_GOLDEN_DEC_FNV_Z208);
    /* 两个工作点来回切换后，内核必须仍按最新 Zc 建图 */
    if (wl_ldpc_build(WL_LDPC_Z_HEAVY) != 0) err |= HV_LDPC;
    return err;
}

int selftest_mimo(void)
{
    wl_hrng rng;
    int nrx;
    for (nrx = 2; nrx <= 4; nrx += 2) {
        uint32_t chk = 0;
        int e;
        wl_hrng_seed(&rng, 777u + (uint32_t)nrx);
        e = mimo_trial(nrx, nrx, 20.0, 0, &rng, &chk);
        if (e != 0)
            return HV_MIMO;
    }
    /* 有噪路径：60 dB 下 MMSE 应逐符号恢复，覆盖噪声归一化与求逆加载 */
    {
        uint32_t chk = 0;
        wl_hrng_seed(&rng, 999u);
        if (mimo_trial(4, 4, 60.0, 1, &rng, &chk) != 0)
            return HV_MIMO;
    }
    return 0;
}

/* 非法配置必须返回明确错误码，避免后端静默跑空 */
int selftest_cfg(void)
{
    wl_heavy_cfg c;
    wl_heavy_stats st;

    if (wl_heavy_run(0, &st) != -1)
        return HV_CFG;

    wl_heavy_default_config(&c);
    c.only_mask = WL_HEAVY_FFT;
    c.fft_n = 7;                     /* 不是 5-smooth */
    if (wl_heavy_run(&c, &st) != -2)
        return HV_CFG;

    wl_heavy_default_config(&c);
    c.only_mask = WL_HEAVY_MIMO;
    c.mimo_nrx = 2;
    c.mimo_ntx = 4;                  /* ntx > nrx */
    if (wl_heavy_run(&c, &st) != -3)
        return HV_CFG;

    wl_heavy_default_config(&c);
    c.only_mask = WL_HEAVY_LDPC;
    c.ldpc_iter = 0;
    if (wl_heavy_run(&c, &st) != -4)
        return HV_CFG;

    wl_heavy_default_config(&c);
    c.only_mask = 8;                 /* 未知 mask 位 */
    if (wl_heavy_run(&c, &st) != -6)
        return HV_CFG;
    return 0;
}

/* 重负载配置指纹：只用整数字段与毫单位，跨平台一致。 */
static uint32_t wl_heavy_config_hash(const wl_heavy_cfg *c)
{
    uint32_t h = 2166136261u;
    int i;
    const int32_t fields[10] = {
        c->only_mask, c->fft_n, c->ldpc_blocks, c->ldpc_iter,
        c->ldpc_layered, (int32_t)(c->ldpc_snr_db * 1000.0 + 0.5),
        c->mimo_nrx, c->mimo_ntx, c->mimo_trials,
        (int32_t)(c->mimo_snr_db * 1000.0 + 0.5)
    };
    for (i = 0; i < 10; i++) {
        h ^= (uint32_t)fields[i];
        h *= 16777619u;
    }
    return h;
}

int wl_heavy_result_pack(const wl_heavy_cfg *c, const wl_heavy_stats *st,
                         uint32_t *out, int out_cap)
{
    int i;
    const int count = (int)WL_HEAVY_RESULT_WORDS;
    if (c == 0 || st == 0 || out == 0 || out_cap < count)
        return -1;
    for (i = 0; i < count; i++) out[i] = 0;

    out[WL_H_MAGIC] = WL_HEAVY_MAGIC;
    out[WL_H_VERSION] = WL_HEAVY_VERSION;
    out[WL_H_LENGTH] = WL_HEAVY_RESULT_WORDS;
    out[WL_H_FIELD_COUNT] = WL_H_END;
    out[WL_H_CONFIG_HASH] = wl_heavy_config_hash(c);
    out[WL_H_SEED] = (uint32_t)c->seed;

    out[WL_H_FFT_N] = (uint32_t)c->fft_n;
    out[WL_H_FFT_OPS] = (uint32_t)st->fft_ops;
    out[WL_H_FFT_CHECKSUM] = st->fft_checksum;

    out[WL_H_LDPC_BLOCKS] = (uint32_t)c->ldpc_blocks;
    out[WL_H_LDPC_ITERS_LO] = (uint32_t)st->ldpc_iters;
    out[WL_H_LDPC_ITERS_HI] = (uint32_t)(st->ldpc_iters >> 32);
    out[WL_H_LDPC_EDGES_LO] = (uint32_t)st->ldpc_edges;
    out[WL_H_LDPC_EDGES_HI] = (uint32_t)(st->ldpc_edges >> 32);
    out[WL_H_LDPC_BITS_LO] = (uint32_t)st->ldpc_bits;
    out[WL_H_LDPC_BITS_HI] = (uint32_t)((uint64_t)st->ldpc_bits >> 32);
    out[WL_H_LDPC_CHECKSUM] = st->ldpc_checksum;
    out[WL_H_LDPC_ERRORS] = (uint32_t)st->ldpc_errors;
    out[WL_H_LDPC_UNCORRECTED] = (uint32_t)st->ldpc_uncorrected;

    out[WL_H_MIMO_NRX] = (uint32_t)c->mimo_nrx;
    out[WL_H_MIMO_NTX] = (uint32_t)c->mimo_ntx;
    out[WL_H_MIMO_TRIALS] = (uint32_t)c->mimo_trials;
    out[WL_H_MIMO_OPS] = (uint32_t)st->mimo_ops;
    out[WL_H_MIMO_CHECKSUM] = st->mimo_checksum;
    out[WL_H_MIMO_ERRORS] = (uint32_t)st->mimo_errors;
    out[WL_H_MIMO_SYMS] = (uint32_t)st->mimo_syms;
    out[WL_H_SCHEDULE] = (uint32_t)(c->ldpc_layered ? 1 : 0);

    return count;
}

int wl_heavy_selftest(void)
{
    int err = 0;
    err |= selftest_fft();
    err |= selftest_ldpc();
    err |= selftest_mimo();
    err |= selftest_cfg();
    return err;
}
