/* -----------------------------------------------------------------------------
 * IEEE 802.11be EHT SU 20 MHz（MCS 0）接收链的阶段实现。
 *
 * 帧：HE-STF(1) + HE-LTF(2) + EHT-SIG(1) + DATA(3)，共 7 个 256 点 OFDM 符号，
 * CP=16。数据子载波 234 个（-117..-1, 1..117）。
 *
 *   EHT-SIG：36 信息位 + 6 零尾，K=7 BCC（0o133/0o171），BPSK 1/2；
 *   DATA   ：324 信息位，LDPC(648, 1/2, Z=27)，BPSK；
 *   HE-STF/HE-LTF：固定 Gold QPSK（c_init=0x57F/0x11BE）——本仓库的确定性
 *   参考，不是 IEEE 表（报告里标注为简化）。
 *
 * 所有运算在 CVA6 上标量执行：256 点 DFT（O(N^2)，Q15 cos 表）、LS、
 * BPSK 软解调、K=7 Viterbi、802.11 N648 R1/2 min-sum LDPC。
 * -------------------------------------------------------------------------- */
#ifndef WIFI_STAGES_INC
#define WIFI_STAGES_INC

#include "wifi_cos256_tab.h"
#include "wifi_ldpc_648_r12.h"
#ifdef WIFI_FFT_CGRA
#include "wl_tiled_fft256.h"
#endif
#ifdef WIFI_VIT_CGRA
#include "wl_tiled_viterbi.h"
#endif

#define EXIT_ADDR       0x40010000ul
#define RESULT_BASE     ((uint32_t *)0x80070000ul)
#define PARAM_BASE      0x80600000ul
#define WIFI_NFFT       256
#define WIFI_CP         16
#define WIFI_NSYM       7
#define WIFI_NDATA      234
#define WIFI_SYM_WORDS  (2 * (WIFI_CP + WIFI_NFFT))
#define WIFI_TD         0x80400000ul
/* C3：stimulus 在原 7 符号 TD 后追加 6 符号 stage1 全 spair 布局副本 */
#define WIFI_TD_WORDS   (WIFI_NSYM * WIFI_SYM_WORDS)
#define WIFI_TD_S1      (WIFI_TD + 4u * WIFI_TD_WORDS)
#define WIFI_QPSK       2000
#define WIFI_H_SCALE    16
#define WIFI_COS_SCALE  32768
#define WIFI_MUL        ((int64_t)WIFI_NFFT * WIFI_COS_SCALE)

#define WIFI_STF_SYM    0
#define WIFI_LTF0       1
#define WIFI_LTF1       2
#define WIFI_SIG_SYM    3
#define WIFI_DATA0      4
#define WIFI_SIG_INFO   36
#define WIFI_SIG_TRELLIS 42
#define WIFI_DATA_INFO  324
#define WIFI_DATA_CODED 648

static uint32_t errs, runs, dmas, busy;

static inline uint32_t mtime(void) { return mmio_r(0x0200BFF8ul); }

#ifndef PROTO_CPU_ONLY
/* 256 点 FFT 复用 ssb_fft.inc 的 radix-4 引擎（stage + tail 两张镜像）。 */
#define CGRA_BASE   0x50000000ul
#define NPES        16
#define RING_DEPTH  1024
#include "../../include/gpcp_ring.h"   /* 描述符环基址跟着 .bss 走（不再硬编码） */
#define DESC_BASE   GPCP_DESC_BASE
static uint32_t (*desc)[8] = (uint32_t (*)[8])_ring_base;
static void wait_desc(uint32_t want)
{
    uint32_t spins = 0, got;
    while ((got = mmio_r(CGRA_BASE + GPCP_CGRA_RING_DONE)) != want) {
        if (++spins > 4000000u) { (void)got; errs++; break; }
    }
}
#include "ssb_fft.inc"
#endif

static int32_t wifi_y[WIFI_NSYM][WIFI_NDATA][2];
#ifdef WIFI_FFT_CGRA
/* P4.6：tiled FFT 引擎输出常驻缓冲；下游经 WIFI_Y 直接按 (symbol, RE) 读取
 * （查 yoff 表 + <<4），不再先写回 wifi_y 再读。 */
static int32_t s_fft_out[WIFI_NSYM][2 * WIFI_NFFT] __attribute__((aligned(8)));
#define WIFI_Y(s, k, c) \
    ((int32_t)s_fft_out[(s)][wl_fft256_yoff[(k)] + (c)] << 5)
#else
#define WIFI_Y(s, k, c) (wifi_y[(s)][(k)][(c)])
#endif
static int32_t wifi_h[WIFI_NDATA][2] __attribute__((aligned(8)));
static int32_t wifi_llr[WIFI_NSYM][WIFI_NDATA];
static uint8_t wifi_sig[WIFI_SIG_TRELLIS], wifi_data[WIFI_DATA_INFO];
static uint32_t wifi_sig_ok, wifi_data_ok, wifi_iters, wifi_syn;

/* ------------------------------------------------- P4.19 Gold QPSK LTF 常表 */
/* 原实现运行时用 31-bit Gold LFSR 生成 2×234 个 ±2000 QPSK（c_init=0x11BE），
 * 占 dmrs 阶段 ~10.4k 拍。该序列固定，改为编译期常量表（值与旧实现逐位一致，
 * 主机已用原 C 实现校验和核对），dmrs 阶段不再计算。 */
static const int16_t wifi_ltf_re[WIFI_NDATA] = {
    -2000, -2000, -2000, -2000, -2000, -2000, -2000,  2000, -2000,  2000,  2000,  2000, -2000, -2000,  2000, -2000,
    -2000,  2000,  2000,  2000,  2000, -2000,  2000,  2000,  2000, -2000, -2000,  2000, -2000,  2000,  2000,  2000,
    -2000, -2000,  2000,  2000, -2000, -2000, -2000, -2000,  2000, -2000, -2000, -2000, -2000, -2000, -2000,  2000,
     2000,  2000,  2000, -2000, -2000, -2000,  2000,  2000,  2000, -2000, -2000, -2000,  2000, -2000,  2000,  2000,
    -2000, -2000,  2000,  2000, -2000,  2000,  2000,  2000, -2000,  2000, -2000,  2000, -2000, -2000,  2000, -2000,
    -2000,  2000, -2000,  2000,  2000,  2000,  2000,  2000, -2000,  2000,  2000,  2000,  2000, -2000, -2000, -2000,
    -2000, -2000,  2000,  2000, -2000,  2000,  2000,  2000, -2000,  2000, -2000,  2000,  2000, -2000, -2000, -2000,
    -2000,  2000,  2000,  2000,  2000,  2000,  2000,  2000, -2000,  2000,  2000,  2000,  2000, -2000, -2000,  2000,
     2000, -2000,  2000, -2000, -2000,  2000, -2000,  2000, -2000,  2000, -2000, -2000, -2000,  2000, -2000, -2000,
     2000, -2000, -2000,  2000, -2000, -2000,  2000, -2000, -2000,  2000, -2000,  2000, -2000,  2000,  2000,  2000,
    -2000,  2000,  2000,  2000, -2000, -2000, -2000, -2000,  2000, -2000,  2000,  2000, -2000, -2000,  2000,  2000,
     2000,  2000, -2000, -2000,  2000,  2000,  2000, -2000,  2000, -2000,  2000,  2000, -2000,  2000,  2000, -2000,
     2000,  2000,  2000, -2000, -2000,  2000, -2000, -2000, -2000, -2000,  2000, -2000,  2000,  2000,  2000, -2000,
     2000, -2000,  2000, -2000, -2000,  2000,  2000,  2000, -2000, -2000, -2000,  2000, -2000,  2000,  2000, -2000,
     2000,  2000, -2000, -2000, -2000,  2000, -2000, -2000,  2000, -2000,
};
static const int16_t wifi_ltf_im[WIFI_NDATA] = {
    -2000,  2000,  2000, -2000, -2000,  2000, -2000, -2000,  2000, -2000,  2000, -2000,  2000,  2000,  2000, -2000,
     2000,  2000,  2000, -2000, -2000,  2000,  2000,  2000,  2000,  2000,  2000,  2000, -2000, -2000, -2000,  2000,
     2000,  2000,  2000,  2000,  2000, -2000, -2000, -2000,  2000,  2000, -2000,  2000, -2000, -2000, -2000,  2000,
     2000, -2000, -2000, -2000,  2000, -2000,  2000,  2000,  2000,  2000, -2000, -2000, -2000, -2000, -2000, -2000,
     2000,  2000,  2000,  2000, -2000,  2000, -2000,  2000, -2000, -2000,  2000,  2000,  2000, -2000,  2000, -2000,
     2000, -2000,  2000, -2000, -2000,  2000, -2000, -2000,  2000,  2000, -2000,  2000, -2000,  2000,  2000, -2000,
     2000, -2000,  2000, -2000, -2000,  2000,  2000,  2000, -2000, -2000,  2000,  2000,  2000,  2000,  2000, -2000,
    -2000,  2000, -2000,  2000, -2000,  2000,  2000,  2000,  2000, -2000,  2000, -2000,  2000, -2000, -2000,  2000,
     2000, -2000, -2000,  2000,  2000,  2000, -2000,  2000, -2000, -2000,  2000,  2000,  2000,  2000,  2000, -2000,
    -2000,  2000,  2000, -2000,  2000,  2000, -2000, -2000,  2000,  2000, -2000, -2000,  2000,  2000, -2000,  2000,
     2000,  2000, -2000,  2000,  2000, -2000,  2000, -2000,  2000,  2000,  2000,  2000, -2000, -2000,  2000, -2000,
    -2000, -2000,  2000, -2000, -2000,  2000, -2000, -2000,  2000,  2000,  2000, -2000, -2000, -2000, -2000,  2000,
     2000,  2000,  2000, -2000, -2000, -2000,  2000,  2000,  2000, -2000, -2000, -2000,  2000, -2000,  2000,  2000,
     2000,  2000, -2000, -2000,  2000, -2000,  2000, -2000,  2000, -2000,  2000,  2000, -2000, -2000,  2000, -2000,
    -2000,  2000, -2000, -2000,  2000, -2000, -2000,  2000, -2000,  2000,
};

/* ------------------------------------------------------- 256 点 DFT（CVA6） */
static void wifi_dft256(const int32_t *ar, const int32_t *ai, int32_t *out)
{
    for (int k = 0; k < WIFI_NFFT; k++) {
        int64_t sr = 0, si = 0;
        for (int n = 0; n < WIFI_NFFT; n++) {
            int idx = (k * n) & (WIFI_NFFT - 1);
            int64_t c = wifi_cos256[idx];
            int64_t s = wifi_cos256[(idx + 192) & (WIFI_NFFT - 1)];
            sr += (int64_t)ar[n] * c + (int64_t)ai[n] * s;
            si += (int64_t)ai[n] * c - (int64_t)ar[n] * s;
        }
        out[2 * k] = (int32_t)(sr / WIFI_MUL);
        out[2 * k + 1] = (int32_t)(si / WIFI_MUL);
    }
}

static int wifi_bin(int k) { return (k + WIFI_NFFT) & (WIFI_NFFT - 1); }

/* --------------------------------------------------------------- stages */
static int wifi_setup(const uint32_t *par)
{
    (void)par;
    wifi_sig_ok = wifi_data_ok = 0;
    wifi_iters = wifi_syn = 0;
    for (int s = 0; s < WIFI_NSYM; s++)
        for (int k = 0; k < WIFI_NDATA; k++) {
            wifi_y[s][k][0] = wifi_y[s][k][1] = 0;
            wifi_llr[s][k] = 0;
        }
    for (int k = 0; k < WIFI_NDATA; k++)
        wifi_h[k][0] = wifi_h[k][1] = 0;
    for (int i = 0; i < WIFI_SIG_TRELLIS; i++) wifi_sig[i] = 0;
    for (int i = 0; i < WIFI_DATA_INFO; i++) wifi_data[i] = 0;
    return 0;
}

static int wifi_received(void) { return 0; }

static int wifi_dmrs(void)
{
    /* LTF 常量表编译期给定（见上），无需运行时生成。 */
    return 0;
}

static uint32_t wifi_rev8(uint32_t x)
{
    x = ((x & 0x55u) << 1) | ((x & 0xAAu) >> 1);
    x = ((x & 0x33u) << 2) | ((x & 0xCCu) >> 2);
    x = ((x & 0x0Fu) << 4) | ((x & 0xF0u) >> 4);
    return x & 0xFFu;
}

/* 256 点 radix-2 DIT FFT（Q15 twiddle），就地运算；输出与直接 DFT 同序。 */
static void wifi_fft256(int32_t *ar, int32_t *ai)
{
    for (int i = 0; i < WIFI_NFFT; i++) {
        int j = (int)wifi_rev8((uint32_t)i);
        if (i < j) {
            int32_t t = ar[i]; ar[i] = ar[j]; ar[j] = t;
            t = ai[i]; ai[i] = ai[j]; ai[j] = t;
        }
    }
    for (int len = 2; len <= WIFI_NFFT; len <<= 1) {
        int half = len >> 1;
        int step = WIFI_NFFT / len;
        for (int i = 0; i < WIFI_NFFT; i += len) {
            for (int j = 0; j < half; j++) {
                int idx = j * step;
                int64_t c = wifi_cos256[idx];
                int64_t s = wifi_cos256[(idx + 192) & (WIFI_NFFT - 1)];
                int64_t br = ar[i + j + half], bi = ai[i + j + half];
                int64_t tr = (br * c + bi * s) / WIFI_COS_SCALE;
                int64_t ti = (bi * c - br * s) / WIFI_COS_SCALE;
                int64_t ur = ar[i + j], ui = ai[i + j];
                ar[i + j] = (int32_t)(ur + tr);
                ai[i + j] = (int32_t)(ui + ti);
                ar[i + j + half] = (int32_t)(ur - tr);
                ai[i + j + half] = (int32_t)(ui - ti);
            }
        }
    }
    for (int i = 0; i < WIFI_NFFT; i++) {
        ar[i] /= WIFI_NFFT;
        ai[i] /= WIFI_NFFT;
    }
}

static int wifi_ofdm_demodulate_impl(int use_fft)
{
    static int32_t ar[WIFI_NFFT], ai[WIFI_NFFT], dft[2 * WIFI_NFFT];
    const int32_t *td = (const int32_t *)WIFI_TD;
    /* P4.23：STF 符号 0 不参与信道估计/解调（estimate 用 LTF 1/2，解码用 SIG 3 + DATA 4..6），
     * 跳过其 FFT 计算（s_fft_out[0]/wifi_y[0] 保持清零且无消费者）。 */
    for (int s = WIFI_LTF0; s < WIFI_NSYM; s++) {
        const int32_t *sp = td + s * WIFI_SYM_WORDS + 2 * WIFI_CP;
        for (int n = 0; n < WIFI_NFFT; n++) {
            ar[n] = sp[2 * n];
            ai[n] = sp[2 * n + 1];
        }
        if (use_fft == 2) {
#ifdef PROTO_CPU_ONLY
            wifi_fft256(ar, ai);
            for (int n = 0; n < WIFI_NFFT; n++) {
                dft[2 * n] = ar[n];
                dft[2 * n + 1] = ai[n];
            }
#else
            static int32_t fbuf[2 * WIFI_NFFT];
            for (int n = 0; n < WIFI_NFFT; n++) {
                fbuf[2 * n] = ar[n];
                fbuf[2 * n + 1] = ai[n];
            }
            fft_n(fbuf, WIFI_NFFT, FFT_LUT_256);
            rt_dcache_flush();
            for (int n = 0; n < WIFI_NFFT; n++) {
                uint32_t r = rev4n((uint32_t)n, 4);
                dft[2 * n] = fbuf[2 * r];
                dft[2 * n + 1] = fbuf[2 * r + 1];
            }
#endif
        } else if (use_fft) {
            wifi_fft256(ar, ai);
            for (int n = 0; n < WIFI_NFFT; n++) {
                dft[2 * n] = ar[n];
                dft[2 * n + 1] = ai[n];
            }
        } else {
            wifi_dft256(ar, ai, dft);
        }
        {
            int idx = 0;
            for (int k = -117; k <= 117; k++) {
                int b;
                if (k == 0)
                    continue;
                b = wifi_bin(k);
                /* dft 已经是 DFT/NFFT 归一化（wifi_fft256 / wifi_dft256 内部已除
                 * 256）；旧代码再 >>8 把 y 压到 ±8 → h 全 0 → LLR 全 0（退化解码）。
                 * P4.6 修正：直接用归一化 dft（≈ 子载波符号 ±2000），h≈16。 */
                wifi_y[s][idx][0] = dft[2 * b];
                wifi_y[s][idx][1] = dft[2 * b + 1];
                idx++;
            }
        }
    }
    return 0;
}

static int wifi_ofdm_demodulate_cgra(void)
{
    return wifi_ofdm_demodulate_impl(2);
}

static int wifi_ofdm_demodulate(void) { return wifi_ofdm_demodulate_impl(0); }
#ifdef WIFI_FFT_CGRA
/* P4.6：7 符号 FFT256 批量走 tiled CGRA 8x8x4 DIF 引擎；输出 X = out << 5。 */
static int wifi_ofdm_demodulate_fft(void)
{
#ifdef WL_FFT256_S1SPAIR
    /* C3：读 stage1 全 spair 布局副本（每符号 512 words，batch-major block 序） */
    const int32_t *td1 = (const int32_t *)WIFI_TD_S1;
    wl_tiled_fft256_chain(td1, 512, 0, WIFI_NSYM - 1, &s_fft_out[1][0]);
#else
    const int32_t *td = (const int32_t *)WIFI_TD;
    /* 跳过 STF 符号 0：处理 1..6（6 符号）直接写入 s_fft_out[1..6]。 */
    wl_tiled_fft256_chain(td + WIFI_SYM_WORDS, WIFI_SYM_WORDS, 2 * WIFI_CP,
                          WIFI_NSYM - 1, &s_fft_out[1][0]);
#endif
    return 0;
}
#else
static int wifi_ofdm_demodulate_fft(void) { return wifi_ofdm_demodulate_impl(1); }
#endif

/* 精确除 1,000,000 的定点倒数（den = 4*QPSK^2/H_SCALE = 1e6）：
 * 避免 CVA6 迭代除法器（约 30+ 拍/次 × 468 次）；mag*281474977>>48
 * 与无符号 floor(mag/1e6) 在 |acc| <= 2^30 内逐值一致（主机验证）。 */
static inline int32_t wifi_est_div(int32_t acc)
{
    uint32_t neg = (acc < 0);
    uint32_t mag = (uint32_t)(neg ? -(int64_t)acc : (int64_t)acc)
                 + 500000u;
    uint32_t q = (uint32_t)(((int64_t)mag * 281474977LL) >> 48);
    return neg ? -(int32_t)q : (int32_t)q;
}

static int wifi_estimate(void)
{
    const int64_t den = (int64_t)2 * 2 * WIFI_QPSK * WIFI_QPSK / WIFI_H_SCALE;
#if defined(WIFI_FFT_CGRA)
    {
        const uint16_t *yo = wl_fft256_yoff;
        const int32_t *o1 = s_fft_out[WIFI_LTF0];
        const int32_t *o2 = s_fft_out[WIFI_LTF1];
        /* P4.16：LTF 序列恒为 ±2000（QPSK），把 ±2000 与 *32 合并为常数
         * 64000；乘符号 (y1+y2)*sr ± (…)*si 只需加减与 ±1 符号，2 个点积
         * 由 8 次乘法降为 2 次乘常数（64000）且保持逐位等价：
         *   y1*32*lr + y2*32*lr = (o1+o2)*32*(±2000) = (o1+o2)*sr*64000。 */
        for (int k = 0; k < WIFI_NDATA; k++) {
            uint32_t w = yo[k];
            int32_t syr = o1[w] + o2[w];
            int32_t syi = o1[w + 1] + o2[w + 1];
            int32_t sr = (wifi_ltf_re[k] >> 31) | 1;   /* ±1 */
            int32_t si = (wifi_ltf_im[k] >> 31) | 1;   /* ±1 */
            int32_t cr = syr * sr + syi * si;
            int32_t ci = syi * sr - syr * si;
            wifi_h[k][0] = wifi_est_div(cr * 64000);
            wifi_h[k][1] = wifi_est_div(ci * 64000);
        }
    }
#else
    for (int k = 0; k < WIFI_NDATA; k++) {
        int64_t accr = 0, acci = 0;
        for (int s = WIFI_LTF0; s <= WIFI_LTF1; s++) {
            int64_t yr = WIFI_Y(s, k, 0);
            int64_t yi = WIFI_Y(s, k, 1);
            accr += yr * wifi_ltf_re[k] + yi * wifi_ltf_im[k];
            acci += yi * wifi_ltf_re[k] - yr * wifi_ltf_im[k];
        }
        wifi_h[k][0] = (int32_t)((accr >= 0 ? accr + den / 2 : accr - den / 2) / den);
        wifi_h[k][1] = (int32_t)((acci >= 0 ? acci + den / 2 : acci - den / 2) / den);
    }
#endif
    return 0;
}

/* |y|,|h| 均为数百量级（QPSK 2000 定标），乘积和 <= ~2e5，int32 足够且与
 * int64 版本逐位相同；类型收窄后 equalise/demap 循环不再做 64 位运算。 */
static int32_t wifi_eq[WIFI_NSYM][WIFI_NDATA];

static int wifi_equalise(void)
{
#ifdef WIFI_FFT_CGRA
    /* 与 demap 融合：直接写 LLR（CGRA 路径无消费者读 wifi_eq）；
     * 输出缓冲/h 均 8 字节对齐，每复点 1 次 64-bit 载入。
     * P4.13：k 外层、s 内层 —— yoff/h 每对 k 只载入一次（原每符号重复 7 次）。 */
    const uint16_t *yo = wl_fft256_yoff;
    const uint64_t *h64 = (const uint64_t *)(const void *)wifi_h;
    for (int k = 0; k < WIFI_NDATA; k += 2) {
        uint32_t w0 = yo[k], w1 = yo[k + 1];
        uint64_t hv0 = h64[k], hv1 = h64[k + 1];
        int32_t hr0 = (int32_t)(uint32_t)hv0;
        int32_t hi0 = (int32_t)(uint32_t)(hv0 >> 32);
        int32_t hr1 = (int32_t)(uint32_t)hv1;
        int32_t hi1 = (int32_t)(uint32_t)(hv1 >> 32);
        /* P4.22：SIG/DATA 解码只需符号 3..6 的 LLR；STF/LTF(0..2) 的均衡无消费者 */
        for (int s = WIFI_SIG_SYM; s < WIFI_NSYM; s++) {
            const uint64_t *o64 = (const uint64_t *)(const void *)s_fft_out[s];
            uint64_t v0 = o64[w0 >> 1], v1 = o64[w1 >> 1];
            int32_t yr0 = (int32_t)(uint32_t)v0 * 32;
            int32_t yi0 = (int32_t)(uint32_t)(v0 >> 32) * 32;
            int32_t yr1 = (int32_t)(uint32_t)v1 * 32;
            int32_t yi1 = (int32_t)(uint32_t)(v1 >> 32) * 32;
            int32_t eq0 = yr0 * hr0 + yi0 * hi0;
            int32_t eq1 = yr1 * hr1 + yi1 * hi1;
            wifi_llr[s][k] = eq0 >> 4;   /* H_SCALE=16 */
            wifi_llr[s][k + 1] = eq1 >> 4;
        }
    }
    (void)wifi_eq;
    return 0;
#else
    for (int s = WIFI_SIG_SYM; s < WIFI_NSYM; s++)
        for (int k = 0; k < WIFI_NDATA; k++)
            wifi_eq[s][k] = WIFI_Y(s, k, 0) * wifi_h[k][0]
                          + WIFI_Y(s, k, 1) * wifi_h[k][1];
    return 0;
#endif
}

static int wifi_demap(void)
{
#ifdef WIFI_FFT_CGRA
    return 0;   /* 已在 wifi_equalise 中融合完成 */
#else
    for (int s = WIFI_SIG_SYM; s < WIFI_NSYM; s++)
        for (int k = 0; k < WIFI_NDATA; k++)
            wifi_llr[s][k] = wifi_eq[s][k] >> 4;   /* H_SCALE=16 */
    return 0;
#endif
}

/* 兼容入口：老的单片调用路径（bm 程序 / 逐阶段调试）仍可用。 */
static int wifi_equalise_demap(void)
{
    wifi_equalise();
    wifi_demap();
    return 0;
}

/* ------------------------------------------------------ K=7 Viterbi (BCC) */
static int wifi_parity(uint32_t x)
{
    x ^= x >> 4;
    x ^= x >> 2;
    x ^= x >> 1;
    return (int)(x & 1u);
}

/* CPU 参考 K=7 Viterbi（同时供 CGRA 路径逐位对拍） */
static void wifi_viterbi_cpu(const int32_t *llr, int nsteps, uint8_t *out)
{
    int32_t metric[64], next[64];
    uint8_t prev[WIFI_SIG_TRELLIS][64];
    const int32_t NEG = -(1 << 29);

    for (int s = 0; s < 64; s++) metric[s] = NEG;
    metric[0] = 0;
    for (int t = 0; t < nsteps; t++) {
        for (int s = 0; s < 64; s++) next[s] = NEG;
        for (int s = 0; s < 64; s++) {
            if (metric[s] == NEG)
                continue;
            for (int u = 0; u < 2; u++) {
                uint32_t reg = ((uint32_t)s << 1) | (uint32_t)u;
                int c0 = wifi_parity(reg & 0x5Bu);    /* 0o133 */
                int c1 = wifi_parity(reg & 0x79u);    /* 0o171 */
                int32_t m = metric[s]
                          + (c0 ? -llr[2 * t] : llr[2 * t])
                          + (c1 ? -llr[2 * t + 1] : llr[2 * t + 1]);
                int ns = (int)(reg & 0x3Fu);
                if (m > next[ns]) {
                    next[ns] = m;
                    prev[t][ns] = (uint8_t)s;
                }
            }
        }
        for (int s = 0; s < 64; s++) metric[s] = next[s];
    }
    {
        int s = 0;                       /* 零尾：终点状态 0 */
        for (int t = nsteps - 1; t >= 0; t--) {
            out[t] = (uint8_t)(s & 1);
            s = prev[t][s];
        }
    }
}

#ifdef WIFI_VIT_CGRA
/* P4.6：K=7 Viterbi 走 tiled CGRA 切片核（wl_tslice_viterbi_acs，42 步）。 */
static void wifi_viterbi(const int32_t *llr, int nsteps, uint8_t *out)
{
    (void)wl_tiled_viterbi_k7(llr, nsteps, out);
}
#else
static void wifi_viterbi(const int32_t *llr, int nsteps, uint8_t *out)
{
    wifi_viterbi_cpu(llr, nsteps, out);
}
#endif

/* ------------------------------------------ 802.11 N648 R1/2 min-sum LDPC */
static uint16_t wifi_edge_var[324][24];
static uint8_t wifi_edge_deg[324];
static int16_t wifi_c2v[324][24];
static int32_t wifi_var[648], wifi_chan[648];
static uint8_t wifi_hard[648];

static void wifi_ldpc_init(void)
{
    for (int r = 0; r < WIFI_LDPC_MB; r++)
        for (int i = 0; i < WIFI_LDPC_Z; i++) {
            int check = r * WIFI_LDPC_Z + i;
            int e = 0;
            for (int c = 0; c < WIFI_LDPC_NB; c++) {
                int sh = wifi_ldpc_base[r][c];
                if (sh < 0)
                    continue;
                wifi_edge_var[check][e] =
                    (uint16_t)(c * WIFI_LDPC_Z + ((i + sh) % WIFI_LDPC_Z));
                e++;
            }
            wifi_edge_deg[check] = (uint8_t)e;
        }
}

static int wifi_ldpc_decode(const int32_t *llr)
{
    for (int v = 0; v < WIFI_LDPC_N; v++) {
        int32_t x = llr[v];
        if (x > 30000) x = 30000;
        if (x < -30000) x = -30000;
        wifi_chan[v] = x;
    }
    for (int r = 0; r < 324; r++)
        for (int e = 0; e < 24; e++)
            wifi_c2v[r][e] = 0;

    for (int it = 0; it < 10; it++) {
        for (int v = 0; v < WIFI_LDPC_N; v++)
            wifi_var[v] = wifi_chan[v];
        for (int r = 0; r < 324; r++)
            for (int e = 0; e < wifi_edge_deg[r]; e++)
                wifi_var[wifi_edge_var[r][e]] += wifi_c2v[r][e];

        for (int r = 0; r < 324; r++) {
            int deg = wifi_edge_deg[r];
            int32_t min1 = 1 << 29, min2 = 1 << 29;
            int idx = 0, sign = 1;
            for (int e = 0; e < deg; e++) {
                int32_t x = wifi_var[wifi_edge_var[r][e]] - wifi_c2v[r][e];
                if (x < 0) { sign = -sign; x = -x; }
                if (x < min1) { min2 = min1; min1 = x; idx = e; }
                else if (x < min2) { min2 = x; }
            }
            for (int e = 0; e < deg; e++) {
                int32_t x = wifi_var[wifi_edge_var[r][e]] - wifi_c2v[r][e];
                int32_t val = (e == idx) ? min2 : min1;
                int s_e = sign * (x < 0 ? -1 : 1);   /* 去掉本边自己的符号 */
                if (val > 32767) val = 32767;
                wifi_c2v[r][e] = (int16_t)((s_e < 0) ? -val : val);
            }
        }

        for (int v = 0; v < WIFI_LDPC_N; v++)
            wifi_var[v] = wifi_chan[v];
        for (int r = 0; r < 324; r++)
            for (int e = 0; e < wifi_edge_deg[r]; e++)
                wifi_var[wifi_edge_var[r][e]] += wifi_c2v[r][e];

        for (int v = 0; v < WIFI_LDPC_N; v++)
            wifi_hard[v] = (wifi_var[v] < 0) ? 1u : 0u;

        {
            int bad = 0;
            for (int r = 0; r < 324; r++) {
                int p = 0;
                for (int e = 0; e < wifi_edge_deg[r]; e++)
                    p ^= wifi_hard[wifi_edge_var[r][e]];
                bad |= p;
            }
            wifi_syn = (uint32_t)bad;
            wifi_iters = (uint32_t)(it + 1);
            if (!bad)
                break;
        }
    }
    return (int)wifi_syn;
}

static int wifi_decode(void)
{
    int32_t sig_llr[2 * WIFI_SIG_TRELLIS];
    int32_t data_llr[WIFI_DATA_CODED];

    for (int i = 0; i < WIFI_SIG_TRELLIS; i++) {
        sig_llr[2 * i] = wifi_llr[WIFI_SIG_SYM][2 * i];
        sig_llr[2 * i + 1] = wifi_llr[WIFI_SIG_SYM][2 * i + 1];
    }
    wifi_viterbi(sig_llr, WIFI_SIG_TRELLIS, wifi_sig);
    wifi_sig_ok = 1;
    for (int i = WIFI_SIG_INFO; i < WIFI_SIG_TRELLIS; i++)
        if (wifi_sig[i] != 0)
            wifi_sig_ok = 0;

    {
        int m = 0;
        for (int s = WIFI_DATA0; s < WIFI_NSYM; s++)
            for (int k = 0; k < WIFI_NDATA && m < WIFI_DATA_CODED; k++)
                data_llr[m++] = wifi_llr[s][k];
        while (m < WIFI_DATA_CODED)
            data_llr[m++] = 0;
    }
    wifi_ldpc_init();
    wifi_ldpc_decode(data_llr);
    for (int i = 0; i < WIFI_DATA_INFO; i++)
        wifi_data[i] = wifi_hard[i];
    wifi_data_ok = (wifi_syn == 0) ? 1u : 0u;
    return 0;
}

#endif /* WIFI_STAGES_INC */
