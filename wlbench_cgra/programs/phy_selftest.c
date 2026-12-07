/* wl_phy 自检：证明物理层运算在数值上是对的，不是"跑起来就算过"
 *
 *   1. FFT 与朴素 DFT 对拍（复数，正/反变换）
 *   2. 四个星座的平均符号功率归一化
 *   3. 无编码 QPSK 在 AWGN 下的 BER 与理论 Q 函数对照
 *   4. CRC24A / CRC24B 与 CB 分割算式（含超限拒绝）
 *   5. LDPC 编解码回环（主链路 Zc=80，经真实 CB 分割 + CRC24B）
 *   6. 完整链路 BLER 随 SNR 单调下降（11 个 SNR 点，平台区容差明写）
 *   7. NR 满带宽工作点（273 PRB / 4096 FFT / LDPC）单链路跑通
 */
#include "wl_emitf.h"
#include <string.h>

#include "wl_phy.h"
#include "wl_ldpc.h"
#include "wl_math.h"

int g_fail;

void check(const char *name, int ok, const char *fmt, double a, double b)
{
    wl_emitf("[%s] %-34s", ok ? " OK " : "FAIL", name);
    if (fmt) wl_emitf(fmt, a, b);
    wl_emitf("\n");
    if (!ok) g_fail++;
}

/* Abramowitz-Stegun 7.1.26，误差 < 1.5e-7 */
double erfc_approx(double x)
{
    double t, p, e;
    if (x < 0.0) return 2.0 - erfc_approx(-x);
    t = 1.0 / (1.0 + 0.3275911 * x);
    p = t * (0.254829592 + t * (-0.284496736 + t * (1.421413741 +
        t * (-1.453152027 + t * 1.061405429))));
    e = wl_exp(-x * x) * p;
    return e;
}

/* ---------------------------------------------------------------- 1. FFT */
void test_fft(void)
{
    enum { N = 32 };
    wl_ph_c x[N], ref[N];
    double maxerr = 0.0;
    int i, k;

    for (i = 0; i < N; i++) {
        x[i].re = wl_sin(0.37 * (double)i) + 0.3 * wl_cos(0.11 * (double)i);
        x[i].im = wl_cos(0.23 * (double)i) - 0.2 * wl_sin(0.07 * (double)i);
        ref[i] = x[i];
    }
    wl_phy_fft(x, N, 0);
    for (k = 0; k < N; k++) {
        double re = 0.0, im = 0.0;
        for (i = 0; i < N; i++) {
            double a = -2.0 * WL_PI * (double)((i * k) % N) / (double)N;
            double c = wl_cos(a), s = wl_sin(a);
            re += ref[i].re * c - ref[i].im * s;
            im += ref[i].re * s + ref[i].im * c;
        }
        {
            double dr = x[k].re - re, di = x[k].im - im;
            double e = wl_sqrt(dr * dr + di * di);
            if (e > maxerr) maxerr = e;
        }
    }
    check("FFT 32 点 vs 朴素 DFT", maxerr < 1e-9, "max|d| = %.3e (阈值 %.0e)",
          maxerr, 1e-9);

    wl_phy_fft(x, N, 1);
    maxerr = 0.0;
    for (i = 0; i < N; i++) {
        double dr = x[i].re - ref[i].re, di = x[i].im - ref[i].im;
        double e = wl_sqrt(dr * dr + di * di);
        if (e > maxerr) maxerr = e;
    }
    check("IFFT 往返", maxerr < 1e-9, "max|d| = %.3e (阈值 %.0e)", maxerr, 1e-9);
}

/* 满带宽工作点的 4096 点变换：与朴素 DFT 对拍 + 正反变换往返。
 * 朴素 DFT 用一次算好的旋转因子表查表（w^{i·k} = tw[(i·k) mod N]），
 * 因此是 O(N²) 乘加而不是 O(N²) 三角函数，4096 点约 0.1 s，可放进自检。 */
void test_fft_4096(void)
{
    enum { N = 4096 };
    static wl_ph_c x[N], ref[N];
    static wl_ph_c tw[N];
    double maxerr = 0.0;
    int i, k, n_sym, lg;
    const int n_fft = N;

    for (i = 0; i < N; i++) {
        double a = -2.0 * WL_PI * (double)i / (double)N;
        tw[i].re = wl_cos(a);                     /* 表内复用：wl_sin_cos 只调 N 次 */
        tw[i].im = wl_sin(a);
    }
    for (i = 0; i < N; i++) {
        x[i].re = wl_sin(0.013 * (double)i) + 0.2 * wl_cos(0.004 * (double)i);
        x[i].im = wl_cos(0.009 * (double)i) - 0.1 * wl_sin(0.002 * (double)i);
        ref[i] = x[i];
    }
    wl_phy_fft(x, N, 0);
    for (k = 0; k < N; k++) {
        double sr = 0.0, si = 0.0;
        for (i = 0; i < N; i++) {
            wl_ph_c w = tw[(int)(((long)i * (long)k) % N)];
            /* 正向 DFT：X[k] += ref[i] · w，w = exp(-j2π·i·k/N)（注意不是共轭） */
            sr += ref[i].re * w.re - ref[i].im * w.im;
            si += ref[i].re * w.im + ref[i].im * w.re;
        }
        {
            double dr = x[k].re - sr, di = x[k].im - si;
            double e = wl_sqrt(dr * dr + di * di);
            if (e > maxerr) maxerr = e;
        }
    }
    check("FFT 4096 点 vs 朴素 DFT", maxerr < 1e-9,
          "max|d| = %.3e (阈值 %.0e)", maxerr, 1e-9);

    wl_phy_fft(x, N, 1);
    maxerr = 0.0;
    for (i = 0; i < N; i++) {
        double dr = x[i].re - ref[i].re, di = x[i].im - ref[i].im;
        double e = wl_sqrt(dr * dr + di * di);
        if (e > maxerr) maxerr = e;
    }
    check("IFFT 4096 点往返", maxerr < 1e-9, "max|d| = %.3e (阈值 %.0e)",
          maxerr, 1e-9);

    /* 蝶形计数口径：一次 4096 点变换 = (N/2)·log2(N)；一个 slot 14 符号 ×
     * (IFFT+FFT) = 28 次变换，合计 688128 个蝶形（A2 的计数断言）。 */
    lg = 0;
    for (k = 1; k < n_fft; k <<= 1) lg++;
    n_sym = 14;
    check("4096 点蝶形口径（N/2·log2N×28）",
          (int64_t)(n_fft / 2) * lg * n_sym * 2 == 688128,
          "单次 %.0f × 28", (double)((int64_t)(n_fft / 2) * lg), 0.0);
}

/* ---------------------------------------------------------------- 2. 星座 */
void test_constellation(void)
{
    static const int qms[4] = {2, 4, 6, 8};
    int qi;
    for (qi = 0; qi < 4; qi++) {
        int qm = qms[qi];
        static wl_ph_c sym[256];
        static uint8_t bits[256 * 8];
        double p = 0.0;
        int i, nb;
        for (i = 0; i < 256; i++) {
            int j;
            for (j = 0; j < qm; j++) bits[i * qm + j] = (uint8_t)((i >> j) & 1);
        }
        nb = 256 * qm;
        wl_phy_map(bits, nb, qm, sym);
        for (i = 0; i < nb / qm; i++)
            p += sym[i].re * sym[i].re + sym[i].im * sym[i].im;
        p /= (double)(nb / qm);
        check(qm == 2 ? "星座功率 QPSK" : qm == 4 ? "星座功率 16QAM" :
              qm == 6 ? "星座功率 64QAM" : "星座功率 256QAM",
              p > 0.98 && p < 1.02, "E|s|^2 = %.4f (期望 1.000)", p, 1.0);
    }
}

/* ---------------------------------------------------------------- 3. 未编码 BER */
void test_awgn_ber(void)
{
    enum { NSYM = 20000 };
    static wl_ph_c sym[NSYM];
    static uint8_t bits[NSYM * 2];
    static int16_t llr[NSYM * 2];
    static const double snrs[3] = {0.0, 4.0, 8.0};
    uint32_t st = 12345u;
    int t;

    for (t = 0; t < 3; t++) {
        double snr = snrs[t];
        double sigma2 = 1.0 / wl_pow10(snr / 10.0);
        double var = sigma2 * 0.5;
        double err = 0.0, the;
        int i;

        for (i = 0; i < NSYM * 2; i++) {
            st = st * 1664525u + 1013904223u;
            bits[i] = (uint8_t)((st >> 16) & 1u);
        }
        wl_phy_map(bits, NSYM * 2, 2, sym);
        for (i = 0; i < NSYM; i++) {
            /* Box-Muller 用同一 LCG，够用且确定 */
            double u1, u2, r, a, n1, n2;
            st = st * 1664525u + 1013904223u; u1 = (double)(st >> 8) / 16777216.0;
            st = st * 1664525u + 1013904223u; u2 = (double)(st >> 8) / 16777216.0;
            if (u1 < 1e-9) u1 = 1e-9;
            r = wl_sqrt(-2.0 * wl_log(u1));
            a = 2.0 * WL_PI * u2;
            n1 = r * wl_cos(a) * wl_sqrt(var);
            n2 = r * wl_sin(a) * wl_sqrt(var);
            sym[i].re += n1;
            sym[i].im += n2;
        }
        wl_phy_demap(sym, NSYM, 2, sigma2, llr);
        for (i = 0; i < NSYM * 2; i++) {
            int hard = llr[i] < 0 ? 1 : 0;
            if (hard != bits[i]) err += 1.0;
        }
        err /= (double)(NSYM * 2);
        the = 0.5 * erfc_approx(wl_sqrt(1.0 / (2.0 * sigma2)));
        check(t == 0 ? "QPSK BER @ 0 dB" : t == 1 ? "QPSK BER @ 4 dB"
                                                  : "QPSK BER @ 8 dB",
              err < the * 1.25 + 2e-4 && err > the * 0.6 - 2e-4,
              "实测 %.4f / 理论 %.4f", err, the);
    }
}

/* ---------------------------------------------------------------- 4. CRC / CB */
void test_crc_and_cb(void)
{
    static uint8_t a[800], b[800];
    uint32_t ca, cb2;
    int i, ok;

    for (i = 0; i < 800; i++) {
        a[i] = (uint8_t)((i * 7 + 3) & 1);
        b[i] = a[i];
    }
    ca = ph_crc24(a, 776);
    cb2 = ph_crc24b(a, 776);
    check("CRC24A != CRC24B（不同多项式）", ca != cb2,
          "A=%.0f B=%.0f", (double)ca, (double)cb2);

    /* 确定性：同输入同输出（TX/RX 两级校验自洽的前提） */
    ok = (ph_crc24(a, 776) == ca) && (ph_crc24b(a, 776) == cb2);
    check("CRC 计算确定性", ok, 0, 0.0, 0.0);

    /* 单比特错误必须改变两个 CRC */
    b[100] ^= 1u;
    check("CRC24A 单比特检错", ph_crc24(b, 776) != ca, 0, 0.0, 0.0);
    check("CRC24B 单比特检错", ph_crc24b(b, 776) != cb2, 0, 0.0, 0.0);

    /* 说明：本仓的 ACK 判定用「重算 CRC 与收到值比较」（见 src/wl_crc.c 注释），
     * 不是「码字余数为 0」的 syndrome 口径，因此这里不做余数断言；
     * TX/RX 端到端的 CRC 判决由第 5 节的 CB 回环与 273 PRB 链路共同覆盖。 */
    b[100] ^= 1u;                    /* 复原，供后续用例使用 */

    /* CB 分割算式：776 位恰好 1 块；80×776 位（满带宽极限）恰好 80 块；
     * 再多 1 位就必须返回 0（调用方拒绝，不得截断） */
    ok = wl_phy_cb_count(WL_LDPC_CB_INFO_MAX) == 1 &&
         wl_phy_cb_count(WL_MAX_CB * WL_LDPC_CB_INFO_MAX) == WL_MAX_CB &&
         wl_phy_cb_count(WL_MAX_CB * WL_LDPC_CB_INFO_MAX + 1) == 0;
    check("CB 分割算式与 80 块上限", ok, "C(776)=%.0f",
          (double)wl_phy_cb_count(WL_LDPC_CB_INFO_MAX), 0.0);
}

/* ---------------------------------------------------------------- 5. LDPC 回环 */
void test_ldpc_loopback(void)
{
    static uint8_t info[WL_LDPC_K_HOST];
    static uint8_t cw[WL_LDPC_N_HOST];
    static int32_t llr[WL_LDPC_N_HOST];
    const int zc = WL_LDPC_Z_HOST;
    const int k = WL_LDPC_K_HOST;
    const int n = WL_LDPC_N_HOST;
    const int punct = WL_LDPC_PUNCT_HOST;
    wl_hrng rng;
    int i, iters, bad = 0;

    wl_hrng_seed(&rng, 20240501u);
    for (i = 0; i < k; i++) info[i] = (uint8_t)(wl_hrng_u32(&rng) & 1u);
    wl_ldpc_encode(zc, info, cw);

    check("LDPC BG2/Zc=80 编码满足 H·c=0",
          wl_ldpc_syndrome_ok(zc, cw), 0, 0.0, 0.0);

    /* 干净信道（无噪 LLR）：译码必须逐比特还原系统位 */
    for (i = 0; i < n; i++) llr[i] = cw[i] ? -30000 : 30000;
    for (i = 0; i < punct; i++) llr[i] = 0;
    iters = wl_ldpc_decode(zc, llr, 8, 1, cw);
    for (i = 0; i < k; i++) if (cw[i] != info[i]) bad++;
    check("LDPC 无噪译码逐比特还原", bad == 0 && iters >= 1,
          "误比特 %.0f / 迭代 %.0f", (double)bad, (double)iters);

    /* 主链路口径：776 信息位 + CRC24B 组成 800 系统位，经打孔/速率匹配后
     * 在中等 SNR 下必须靠译码 + CRC24B 校验正确恢复 */
    {
        uint8_t cb[WL_LDPC_K_HOST];
        uint32_t r, rx = 0;
        int j, ok;
        for (i = 0; i < WL_LDPC_CB_INFO_MAX; i++)
            cb[i] = (uint8_t)((i * 13 + 5) & 1);
        r = ph_crc24b(cb, WL_LDPC_CB_INFO_MAX);
        for (i = 0; i < 24; i++)
            cb[WL_LDPC_CB_INFO_MAX + i] = (uint8_t)((r >> (23 - i)) & 1u);
        wl_ldpc_encode(zc, cb, cw);
        /* E = 4000：全部可用比特，码率接近母码 */
        wl_ldpc_channel(zc, cw, 2.0, 4242u, llr);
        iters = wl_ldpc_decode(zc, llr, 12, 1, cw);
        for (i = 0; i < 24; i++)
            rx = (rx << 1) | (uint32_t)(cw[WL_LDPC_CB_INFO_MAX + i] & 1u);
        ok = (rx == ph_crc24b(cw, WL_LDPC_CB_INFO_MAX));
        for (j = 0; j < WL_LDPC_CB_INFO_MAX; j++)
            if (cw[j] != cb[j]) ok = 0;
        check("CB 级 LDPC + CRC24B 回环 @2dB", ok,
              "迭代 %.0f / 误码 %d", (double)iters, ok ? 0 : 1);
    }
}

/* ---------------------------------------------------------------- 6. 链路 BLER */
void test_link(void)
{
    static wl_phy_ctx ctx;
    wl_phy_cfg c;
    static const double snrs[11] = {0.0, 2.0, 4.0, 6.0, 8.0, 10.0,
                                    12.0, 14.0, 16.0, 18.0, 20.0};
    /* 平台区容差：有限样本（每点 40 次）+ LDPC 错误平台，允许相邻点抬升 0.08。
     * 这是明写的容差，不是"看起来单调"的口头结论。 */
    const double mono_tol = 0.08;
    double bler[11];
    int i, t, mono = 1;

    memset(&c, 0, sizeof(c));
    c.enable = 1;
    c.max_prb = 8;
    c.target_coded = 2048;
    c.n_sym = 14;
    c.ce_mode = 1;
    c.ds_ns = 500.0;
    c.speed_kmh = 3.0;
    c.fc_ghz = 3.5;
    c.scs_khz = 15.0;

    wl_phy_init(&ctx, &c);

    wl_emitf("\n  SNR(dB)  BLER      raw-BER      decoded-BER   EVM(dB)   CE-NMSE(dB)\n");
    for (i = 0; i < 11; i++) {
        int n = 40, ok = 0;
        int64_t e0 = ctx.st.dec_err, b0 = ctx.st.dec_bits;
        int64_t r0 = ctx.st.raw_err, rb0 = ctx.st.raw_bits;
        double ev0 = ctx.st.evm_acc, nm0 = ctx.st.nmse_acc;
        int64_t evn0 = ctx.st.evm_n, nmn0 = ctx.st.nmse_n;
        for (t = 0; t < n; t++)
            ok += wl_phy_link(&ctx, &c, snrs[i], 2, 0.5, 1000u + (uint32_t)t);
        bler[i] = 1.0 - (double)ok / (double)n;
        {
            int64_t de = ctx.st.dec_err - e0, db = ctx.st.dec_bits - b0;
            int64_t re = ctx.st.raw_err - r0, rbb = ctx.st.raw_bits - rb0;
            int64_t evn = ctx.st.evm_n - evn0, nmn = ctx.st.nmse_n - nmn0;
            double ber = db > 0 ? (double)de / (double)db : 0.0;
            double rber = rbb > 0 ? (double)re / (double)rbb : 0.0;
            double evm = evn > 0 ? 20.0 * wl_log10((ctx.st.evm_acc - ev0) / (double)evn) : -99.0;
            double nmse = nmn > 0 ? 10.0 * wl_log10((ctx.st.nmse_acc - nm0) / (double)nmn) : -99.0;
            wl_emitf("  %6.1f   %6.3f   %9.2e   %9.2e     %7.2f   %8.2f\n",
                   snrs[i], bler[i], rber, ber, evm, nmse);
        }
        if (i > 0 && bler[i] > bler[i - 1] + mono_tol) mono = 0;
    }

    check("BLER 随 SNR 非增（容差 0.08）", mono, "（11 个点 / tol %.2f）",
          mono_tol, 0.0);
    check("低 SNR 基本全失败", bler[0] > 0.90, "BLER(0dB) = %.3f", bler[0], 0.0);
    check("高 SNR 全部通过", bler[10] < 0.02, "BLER(20dB) = %.3f", bler[10], 0.0);
    /* CB 级 CRC24B 统计必须自洽：低 SNR 有失败、且失败数不超过总码块数 */
    check("CB CRC24B 统计自洽",
          ctx.st.cb_fail > 0 && ctx.st.cb_fail <= ctx.st.cb_cnt,
          "失败 %.0f / 总码块 %.0f", (double)ctx.st.cb_fail,
          (double)ctx.st.cb_cnt);

    /* 编码增益：高 SNR 下编码链路应全对 */
    {
        int n = 100, ok = 0;
        for (t = 0; t < n; t++)
            ok += wl_phy_link(&ctx, &c, 20.0, 2, 0.5, 7000u + (uint32_t)t);
        check("编码增益 @20dB", ok == n, "ACK %.0f/%.0f",
              (double)ok, (double)n);
    }
}

/* ---------------------------------------------------------------- 7. 满带宽 */
void test_nr_full(void)
{
    static wl_phy_ctx ctx;
    wl_phy_cfg c;
    int ok, ok_hi, clamp0;
    int64_t fft0, fft_d;

    memset(&c, 0, sizeof(c));
    c.enable = 1;
    c.max_prb = WL_PHY_MAX_PRB;
    c.fixed_prb = WL_PHY_MAX_PRB;      /* 固定 273 PRB 工作点 */
    c.target_coded = 0;
    c.rate_cap = 0.19;
    c.n_sym = 14;
    c.ce_mode = 1;
    c.ds_ns = 500.0;
    c.speed_kmh = 3.0;
    c.fc_ghz = 3.5;
    c.scs_khz = 15.0;

    wl_phy_init(&ctx, &c);
    clamp0 = (int)ctx.st.cb_clamp_cnt;

    fft0 = ctx.st.fft_ops;
    ok = wl_phy_link(&ctx, &c, 30.0, 2, 0.19, 424242u);
    /* 运行期累加器：14 符号 × (IFFT+FFT) × (N/2·log2N) = 28 × 24576 = 688128。
     * 这条读的是 phy_run 里 st.fft_ops 的真实累加，能抓到计数被改坏（上面的
     * 常量算式抓不到）。 */
    fft_d = ctx.st.fft_ops - fft0;
    ok_hi = wl_phy_link(&ctx, &c, 30.0, 8, 0.95, 424243u);   /* qm=8 + 码率上限 */

    check("满带宽 273 PRB / 4096 FFT 单链路 ACK",
          ok == 1 && ctx.st.prb_sum >= WL_PHY_MAX_PRB,
          "ACK %.0f · PRB 累计 %.0f", (double)ok, (double)ctx.st.prb_sum);
    check("满带宽 qm=8 在码率上限下仍合法", ok_hi == 1, 0, 0.0, 0.0);
    check("满带宽单链路 fft_ops = 688128（运行期累加）",
          fft_d == 688128, "实测蝶形 %.0f / 期望 688128", (double)fft_d, 0.0);
    check("满带宽未触发 CB 超限拒绝",
          (int)ctx.st.cb_clamp_cnt == clamp0, 0, 0.0, 0.0);
    check("满带宽产生 LDPC 迭代计数", ctx.st.ldpc_iters > 0,
          "累计迭代 %.0f · 码块 %.0f", (double)ctx.st.ldpc_iters,
          (double)ctx.st.cb_cnt);

    /* 超限必须显式拒绝（返回 NACK 并计数），而不是截断后假装跑通 */
    memset(&c, 0, sizeof(c));
    c.enable = 1;
    c.max_prb = WL_PHY_MAX_PRB;
    c.target_coded = 320000;           /* 大比特预算 → 推到 273 PRB */
    c.n_sym = 14;
    c.scs_khz = 15.0;
    c.fc_ghz = 3.5;
    wl_phy_init(&ctx, &c);
    ok = wl_phy_link(&ctx, &c, 40.0, 8, 0.95, 909090u);
    check("TB 超 80 个码块时显式拒绝", ok == 0 && ctx.st.cb_clamp_cnt == 1,
          "ACK %.0f · clamp %.0f", (double)ok, (double)ctx.st.cb_clamp_cnt);
}

int main(void)
{
    wl_emitf("wl_phy selftest（NR 满带宽 / LDPC BG2）\n");
    wl_emitf("------------ 1. 变换 ------------\n");
    test_fft();
    test_fft_4096();
    wl_emitf("------------ 2. 星座 ------------\n");
    test_constellation();
    wl_emitf("------------ 3. AWGN BER --------\n");
    test_awgn_ber();
    wl_emitf("------------ 4. CRC / CB 分割 --\n");
    test_crc_and_cb();
    wl_emitf("------------ 5. LDPC 回环 ------\n");
    test_ldpc_loopback();
    wl_emitf("------------ 6. 完整链路 --------\n");
    test_link();
    wl_emitf("------------ 7. 满带宽工作点 ----\n");
    test_nr_full();
    wl_emitf("--------------------------------\n");
    wl_emitf("%s\n", g_fail ? "SELFTEST FAIL" : "SELFTEST PASS");
    return g_fail ? 1 : 0;
}
