/* -----------------------------------------------------------------------------
 * LTE PDSCH 的「阶段实现」（36.212 / 36.211）——阶段 3「跨制式」。
 *
 * 这个文件是**实现库**的一部分：HLL 场景（proto/scenarios/lte_pdsch.py）只
 * 描述协议，不出现这里任何常量；本文件与 proto/models/lte_pdsch.py 逐值对拍。
 *
 * 口径（与模型一致，报告里会写明简化）：
 *   K=104（80 bit TB + CRC24A），Turbo 1/3，QPP (f1,f2)=(7,26)；
 *   尾比特零终止（3 拍冲洗 + 1 个 0），两个编码器共用同一组尾比特；
 *   2 符号 × 240 RE，CRS 每 6 个 RE 一个（40 导频/符号），数据 200 RE/符号，
 *   E = 800 bit；加扰 c_init = n_RNTI<<14；CRS c_init 按 36.211 6.10.1.1。
 *
 * 激励：2 符号时域样本（各 CP+NFFT 复数），尾部追加 4 个字：
 *   [2*SYM_WORDS+0..2] TB 80 bit（3 字）  [3] rv
 * -------------------------------------------------------------------------- */

#define CGRA_BASE     0x50000000ul
#define EXIT_ADDR     0x40010000ul
#define RESULT_BASE   ((uint32_t *)0x80070000ul)
#define PARAM_BASE    0x80600000ul

#define NPES          16
#define RING_DEPTH    1024
/* 描述符/环区跟着 .bss 走（link.ld 的 _ring_base）：Turbo 粗粒度微码加入后
 * .bss 变大，旧的硬编码 0x80020000 曾与 e_bits/e_sc 重叠（FFT 状态字
 * 0xC0DE_xxxx 写坏加扰码字）。 */
#include "../../include/gpcp_ring.h"
#define DESC_BASE     GPCP_DESC_BASE
#define TD_RAM        0x80400000ul

#define NSYM          2
#define NRE           240
#define CRS_STEP      6
#define NPILOT        (NRE / CRS_STEP)     /* 40 */
#define NDATA         (NRE - NPILOT)       /* 200 */
#define NFFT          4096
#define CP_LEN        288
#define BIN0          (NFFT / 2 + 1)
#define SYM_WORDS     (2 * (CP_LEN + NFFT))
#define QPSK          2000
#define TD_SCALE      256
#define H_SCALE       16
#define LLR_SHIFT     8
#define N_RNTI        0x1234u
#define N_ID          1

#define A_TB          80
#define CRC_LEN       24
#define K_INFO        (A_TB + CRC_LEN)     /* 104 */
#define TAIL          4
#define NPOL          (K_INFO + TAIL)      /* 108 */
#define F1            7
#define F2            26
#define E_BITS        800
#define ITERS         8

#define GOLD_BASE     0x80380000ul
#define GOLD_NC       1600
#define GOLD_LEN      (E_BITS + GOLD_NC + 31)

#define LLR_BASE      0x80390000ul
#define SCR_BASE      0x803A0000ul

static inline uint32_t mtime(void) { return mmio_r(0x0200BFF8ul); }

static uint32_t errs, runs, dmas, busy;
static uint32_t (*desc)[8] = (uint32_t (*)[8])_ring_base;
static uint32_t n_desc, done;

static void wait_desc(uint32_t want)
{
    uint32_t spins = 0, got;
    while ((got = mmio_r(CGRA_BASE + GPCP_CGRA_RING_DONE)) != want) {
        if (++spins > 4000000u) { (void)got; errs++; break; }
    }
}

#include "ssb_fft.inc"          /* fft4096() + rev4() */
#ifdef PROTO_CPU_ONLY
#include "fft_cpu.inc"
#else
#include "turbo_seq_map.h"
#include "turbo_fwd32_prog.h"
#include "turbo_fwd11_prog.h"
#include "turbo_bwd32_prog.h"
#include "turbo_bwd11_prog.h"
#endif
#ifdef LTE_FFT_CGRA
#include "wl_tiled_fft4096.h"
#endif

/* --------------------------------------------------------------- 小工具 */
static int32_t *llr_buf = (int32_t *)LLR_BASE;        /* E_BITS */
static int32_t *scr_buf = (int32_t *)SCR_BASE;

static uint8_t tb_bits[A_TB];
static uint8_t info_bits[K_INFO];
static uint8_t d0_bits[NPOL], p1_bits[NPOL], p2_bits[NPOL];
static uint8_t e_bits[E_BITS];
static int32_t sym[2 * (E_BITS / 2)];
/* P4.19：N_ID=1 固定场景的 CRS QPSK 参考（c_init=27/30），原运行时 Gold
 * 生成占 dmrs 阶段 ~8.6k 拍；改为编译期常量表（主机按原 C 实现校验和核对）。 */
static const int16_t crs_re[NSYM][NPILOT] = {
    {
         2000,  2000,  2000, -2000, -2000,  2000,  2000, -2000,  2000,  2000,
        -2000, -2000, -2000, -2000,  2000, -2000, -2000,  2000, -2000,  2000,
         2000, -2000, -2000,  2000, -2000, -2000, -2000,  2000,  2000,  2000,
         2000, -2000, -2000, -2000,  2000, -2000, -2000,  2000,  2000,  2000,
    },
    {
        -2000,  2000,  2000, -2000, -2000, -2000, -2000,  2000, -2000,  2000,
         2000, -2000,  2000, -2000,  2000, -2000,  2000,  2000, -2000,  2000,
        -2000, -2000, -2000,  2000, -2000, -2000, -2000,  2000, -2000, -2000,
         2000,  2000, -2000,  2000,  2000,  2000, -2000, -2000, -2000,  2000,
    },
};
static const int16_t crs_im[NSYM][NPILOT] = {
    {
         2000, -2000,  2000,  2000, -2000,  2000, -2000,  2000,  2000, -2000,
         2000,  2000, -2000,  2000,  2000, -2000, -2000,  2000, -2000,  2000,
        -2000, -2000, -2000, -2000, -2000, -2000, -2000, -2000, -2000, -2000,
         2000, -2000,  2000, -2000, -2000, -2000, -2000,  2000,  2000,  2000,
    },
    {
        -2000, -2000,  2000,  2000,  2000,  2000, -2000,  2000, -2000, -2000,
        -2000,  2000,  2000,  2000, -2000, -2000, -2000,  2000,  2000,  2000,
        -2000, -2000,  2000, -2000, -2000, -2000, -2000, -2000,  2000,  2000,
        -2000,  2000, -2000,  2000,  2000,  2000,  2000, -2000,  2000,  2000,
    },
};
static int32_t llr_d0[NPOL], llr_p1[NPOL], llr_p2[NPOL];
static uint32_t lte_crc_ok, lte_rv;
static uint8_t rx_info[K_INFO];

/* 38.212 7.1 gCRC24A */
/* P4.8：CRC24A 原逐 bit 内层 24 次移位（80×24=1920 次分支移位，transport
 * 阶段 28k）。24 步移位是 GF(2) 线性变换 f(reg)，按 6 个 4-bit 半字节查表异或
 * 实现（f(reg ^ bit<<23) = xor_k tab[k][nibble_k]）；表由主机按原算法生成并
 * 对随机向量逐位验证等价。 */
static const uint32_t crc24a_f_tab[6][16] = {
    {0x000000u, 0x864CFBu, 0x8AD50Du, 0x0C99F6u, 0x93E6E1u, 0x15AA1Au, 0x1933ECu, 0x9F7F17u,
     0xA18139u, 0x27CDC2u, 0x2B5434u, 0xAD18CFu, 0x3267D8u, 0xB42B23u, 0xB8B2D5u, 0x3EFE2Eu},
    {0x000000u, 0xC54E89u, 0x0CD1E9u, 0xC99F60u, 0x19A3D2u, 0xDCED5Bu, 0x15723Bu, 0xD03CB2u,
     0x3347A4u, 0xF6092Du, 0x3F964Du, 0xFAD8C4u, 0x2AE476u, 0xEFAAFFu, 0x26359Fu, 0xE37B16u},
    {0x000000u, 0x668F48u, 0xCD1E90u, 0xAB91D8u, 0x1C71DBu, 0x7AFE93u, 0xD16F4Bu, 0xB7E003u,
     0x38E3B6u, 0x5E6CFEu, 0xF5FD26u, 0x93726Eu, 0x24926Du, 0x421D25u, 0xE98CFDu, 0x8F03B5u},
    {0x000000u, 0x71C76Cu, 0xE38ED8u, 0x9249B4u, 0x41514Bu, 0x309627u, 0xA2DF93u, 0xD318FFu,
     0x82A296u, 0xF365FAu, 0x612C4Eu, 0x10EB22u, 0xC3F3DDu, 0xB234B1u, 0x207D05u, 0x51BA69u},
    {0x000000u, 0x8309D7u, 0x805F55u, 0x035682u, 0x86F251u, 0x05FB86u, 0x06AD04u, 0x85A4D3u,
     0x8BA859u, 0x08A18Eu, 0x0BF70Cu, 0x88FEDBu, 0x0D5A08u, 0x8E53DFu, 0x8D055Du, 0x0E0C8Au},
    {0x000000u, 0x911C49u, 0xA47469u, 0x356820u, 0xCEA429u, 0x5FB860u, 0x6AD040u, 0xFBCC09u,
     0x1B04A9u, 0x8A18E0u, 0xBF70C0u, 0x2E6C89u, 0xD5A080u, 0x44BCC9u, 0x71D4E9u, 0xE0C8A0u},
};

static void crc24a_bits(const uint8_t *bits, int n, uint8_t *out)
{
    uint32_t reg = 0;
    for (int i = 0; i < n; i++) {
        uint32_t r = reg ^ ((uint32_t)(bits[i] & 1u) << 23);
        reg = crc24a_f_tab[0][r & 15u] ^ crc24a_f_tab[1][(r >> 4) & 15u]
            ^ crc24a_f_tab[2][(r >> 8) & 15u] ^ crc24a_f_tab[3][(r >> 12) & 15u]
            ^ crc24a_f_tab[4][(r >> 16) & 15u] ^ crc24a_f_tab[5][(r >> 20) & 15u];
    }
    for (int i = 0; i < 24; i++)
        out[i] = (uint8_t)((reg >> (23 - i)) & 1u);
}

/* P4.7：Gold 序列改为 31-bit 窗口递推（一次推进 31 位），直接快进到
 * GOLD_NC=1600 后按需生成；取代原 2×2431 元素数组全表填充（循环内只取
 * 连续/成对 bit，顺序递增）。语义与原逐位递推逐位一致（主机穷举验证）。 */
static uint32_t gold_s1, gold_s2, gold_w0;

static inline void gold_adv31(uint32_t *p1, uint32_t *p2)
{
    uint32_t s = *p1;
    uint32_t m = ((s >> 3) ^ s) & 0x0FFFFFFFu;
    uint32_t b28 = (s >> 28) & 1u, b29 = (s >> 29) & 1u, b30 = (s >> 30) & 1u;
    *p1 = m | (((m & 1u) ^ b28) << 28)
             | ((((m >> 1) & 1u) ^ b29) << 29)
             | ((((m >> 2) & 1u) ^ b30) << 30);

    s = *p2;
    m = ((s >> 3) ^ (s >> 2) ^ (s >> 1) ^ s) & 0x0FFFFFFFu;
    {
        uint32_t c0 = m & 1u, c1 = (m >> 1) & 1u, c2 = (m >> 2) & 1u;
        b28 = (s >> 28) & 1u; b29 = (s >> 29) & 1u; b30 = (s >> 30) & 1u;
        *p2 = m | ((c0 ^ b30 ^ b29 ^ b28) << 28)
                 | ((c1 ^ c0 ^ b30 ^ b29) << 29)
                 | ((c2 ^ c1 ^ c0 ^ b30) << 30);
    }
}

static void gold_init(uint32_t c_init)
{
    uint32_t s1 = 1u, s2 = c_init & 0x7FFFFFFFu;
    uint32_t w0 = 0;
    while (w0 + 31u <= (uint32_t)GOLD_NC) {
        gold_adv31(&s1, &s2);
        w0 += 31u;
    }
    gold_s1 = s1;
    gold_s2 = s2;
    gold_w0 = w0;
}

static uint32_t gold_bit(uint32_t n)
{
    uint32_t idx = (uint32_t)GOLD_NC + n;
    while (idx >= gold_w0 + 31u) {
        gold_adv31(&gold_s1, &gold_s2);
        gold_w0 += 31u;
    }
    return ((gold_s1 ^ gold_s2) >> (idx - gold_w0)) & 1u;
}

/* ------------------------------------------------------------ RSC / QPP */
/* 状态位：bit2 = a_{k-1}, bit1 = a_{k-2}, bit0 = a_{k-3} */
static uint32_t rsc_step(uint32_t st, uint32_t u, uint32_t *par)
{
    uint32_t a1 = (st >> 2) & 1u, a2 = (st >> 1) & 1u, a3 = st & 1u;
    uint32_t ak = u ^ a2 ^ a3;
    *par = ak ^ a1 ^ a3;
    return (ak << 2) | (a1 << 1) | a2;
}

static uint32_t qpp(uint32_t i) { return (F1 * i + F2 * i * i) % K_INFO; }

/* 零终止的 3 个冲洗输入（第一个编码器的状态决定，两个编码器共用） */
static void lte_tails(const uint8_t *bits, uint8_t *tails)
{
    uint32_t st = 0, par;
    for (int i = 0; i < K_INFO; i++)
        st = rsc_step(st, bits[i], &par);
    for (int t = 0; t < 3; t++) {
        uint32_t a2 = (st >> 1) & 1u, a3 = st & 1u;
        uint32_t u = a2 ^ a3;
        tails[t] = (uint8_t)u;
        st = rsc_step(st, u, &par);
    }
}

static void rsc_encode(const uint8_t *bits, const uint8_t *tails,
                       uint8_t *d, uint8_t *p)
{
    uint32_t st = 0, par;
    int i;
    for (i = 0; i < K_INFO; i++) {
        st = rsc_step(st, bits[i], &par);
        d[i] = bits[i];
        p[i] = (uint8_t)par;
    }
    for (int t = 0; t < 3; t++) {
        st = rsc_step(st, tails[t], &par);
        d[K_INFO + t] = tails[t];
        p[K_INFO + t] = (uint8_t)par;
    }
    d[NPOL - 1] = 0;
    p[NPOL - 1] = 0;
}

/* ------------------------------------------ 36.212 5.1.4.1 子块交织 + 圆缓冲 */
static const uint8_t SUB_P[32] = {
    0, 16, 8, 24, 4, 20, 12, 28, 2, 18, 10, 26, 6, 22, 14, 30,
    1, 17, 9, 25, 5, 21, 13, 29, 3, 19, 11, 27, 7, 23, 15, 31
};

/* pos[i] = 原下标 i 在子块交织输出里的位置；返回有效位个数（= NPOL） */
static void subblock_pos(uint32_t *pos)
{
    const int rows = (NPOL + 31) / 32;
    int out_i = 0;
    for (int c = 0; c < 32; c++) {
        int col = SUB_P[c];
        for (int r = 0; r < rows; r++) {
            int idx = r * 32 + col;
            if (idx < NPOL)
                pos[idx] = (uint32_t)out_i++;
        }
    }
}

static void subblock_perm(const uint8_t *in, uint8_t *out)
{
    const int rows = (NPOL + 31) / 32;
    int k = 0;
    for (int c = 0; c < 32; c++) {
        int col = SUB_P[c];
        for (int r = 0; r < rows; r++) {
            int idx = r * 32 + col;
            if (idx < NPOL)
                out[k++] = in[idx];
        }
    }
}

static void rate_match(const uint8_t *d, const uint8_t *p1, const uint8_t *p2,
                       uint8_t rv)
{
    static uint8_t v0[NPOL], v1[NPOL], v2[NPOL], w[3 * NPOL];
    uint32_t kw = 3 * NPOL, k0 = (uint32_t)rv * (kw / 4);
    subblock_perm(d, v0);
    subblock_perm(p1, v1);
    subblock_perm(p2, v2);
    for (uint32_t i = 0; i < (uint32_t)NPOL; i++) {
        w[i] = v0[i];
        w[NPOL + 2 * i] = v1[i];
        w[NPOL + 2 * i + 1] = v2[i];
    }
    {
        uint32_t wi = k0;
        for (int j = 0; j < E_BITS; j++) {
            e_bits[j] = w[wi];
            if (++wi == kw)
                wi = 0;
        }
    }
}

/* --------------------------------------------------------- 阶段状态与激励 */
static uint32_t lte_tb_ok, lte_hard_bad;

static int lte_setup(const uint32_t *par)
{
    const uint32_t *tail = (const uint32_t *)(TD_RAM + (uint32_t)NSYM * SYM_WORDS * 4u);
    if (par[0] == 0x4C544530u) {          /* 可选的 magic（模型不写，保留） */
        lte_rv = par[1];
    } else {
        lte_rv = tail[3];
    }
    errs = runs = dmas = busy = 0;
    lte_crc_ok = 0;
    lte_hard_bad = 0;
    for (int i = 0; i < A_TB; i++)
        tb_bits[i] = (uint8_t)((tail[i >> 5] >> (i & 31u)) & 1u);
    return 0;
}

/* ------------------------------------------- 阶段 0：接收（TD 已由宿主放入） */
static int lte_received(void) { return 0; }

/* ------------------------------ 阶段 1：传输块（TB + CRC24A + 80 bit 打包） */
static int lte_transport_block(void)
{
    for (int i = 0; i < A_TB; i++)
        info_bits[i] = tb_bits[i];
    crc24a_bits(tb_bits, A_TB, info_bits + A_TB);
    return 0;
}

/* ------------------- 阶段 2：Turbo 编码 + 速率匹配（标量，CVA6） */
static int lte_encode(void)
{
    static uint8_t d0b[NPOL];
    uint8_t tails[3], c_int[K_INFO];
    for (int i = 0; i < K_INFO; i++)
        c_int[i] = info_bits[qpp((uint32_t)i)];
    lte_tails(info_bits, tails);
    rsc_encode(info_bits, tails, d0_bits, p1_bits);
    rsc_encode(c_int, tails, d0b, p2_bits);
    rate_match(d0_bits, p1_bits, p2_bits, (uint8_t)lte_rv);
    return 0;
}

/* ---------------------------- 阶段 3：加扰 + QPSK（c_init = n_RNTI<<14） */
static int lte_modulate(void)
{
    uint32_t s1 = 1u, s2 = (N_RNTI << 14) & 0x7FFFFFFFu, w0 = 0;
    int n = 0;
    while (w0 + 31u <= (uint32_t)GOLD_NC) {
        gold_adv31(&s1, &s2);
        w0 += 31u;
    }
    /* 与 gold_bit 同序，但按 31-bit 窗口本地流式异或并直接写 sym（免 e_sc）。 */
    while (n < E_BITS) {
        uint32_t idx = (uint32_t)GOLD_NC + (uint32_t)n;
        int off;
        uint32_t x;
        while (idx >= w0 + 31u) {
            gold_adv31(&s1, &s2);
            w0 += 31u;
        }
        off = (int)(idx - w0);
        x = s1 ^ s2;
        while (off < 31 && n < E_BITS) {
            int b = (int)((x >> off) & 1u) ^ (int)(e_bits[n] & 1u);
            sym[n] = (1 - 2 * b) * QPSK;
            n++;
            off++;
        }
    }
    return 0;
}

/* ------------------------------- 阶段 4：CRS（36.211 6.10.1.1，单端口） */
static int lte_dmrs(void)
{
    /* CRS 常量表编译期给定（见上），无需运行时生成。 */
    return 0;
}

/* ------------------------- 阶段 5：资源映射（CRS 每 6 个 RE 一个） */
static int lte_map_to_grid(void)
{
    int m = 0;
    /* 两个符号各占一块频域工作区（与 NR 自环同一块高区 RAM） */
    for (int s = 0; s < NSYM; s++) {
        int32_t *f = (int32_t *)(uintptr_t)(0x803A0000ul + (uint32_t)s * 0x8000u);
        /* P4.7：64-bit 展开清零（8192 word/符号 → 4096×64b 写）。 */
        {
            uint64_t *f64 = (uint64_t *)f;
            int i = 0;
            for (; i + 7 < NFFT; i += 8) {
                f64[i] = 0; f64[i + 1] = 0; f64[i + 2] = 0; f64[i + 3] = 0;
                f64[i + 4] = 0; f64[i + 5] = 0; f64[i + 6] = 0; f64[i + 7] = 0;
            }
            for (; i < NFFT; i++)
                f64[i] = 0;
        }
        {
            int p = 0;
            for (int r = 0; r < NRE; r += CRS_STEP) {
                f[2 * (BIN0 + r)] = crs_re[s][p];
                f[2 * (BIN0 + r) + 1] = -crs_im[s][p];     /* 共轭输入 */
                p++;
                for (int j = 1; j < CRS_STEP; j++) {
                    f[2 * (BIN0 + r + j)] = sym[2 * m];
                    f[2 * (BIN0 + r + j) + 1] = -sym[2 * m + 1];
                    m++;
                }
            }
        }
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        (void)f[2 * (BIN0 + NRE) - 1];
    }
    if (m != E_BITS / 2)
        errs++;
    return 0;
}

/* P4.5：FFT4096 下沉（tiled CGRA）后的频点索引：tiled 输出为基-8 位反序，
 * CPU 参考（fft4096_cpu）为基-4 位反序。 */
#ifdef LTE_FFT_CGRA
#define LTE_FFT_REV(k) wl_fft4096_rev8((uint32_t)(k))
#else
#define LTE_FFT_REV(k) rev4((uint32_t)(k))
#endif

/* -------------------------------- 阶段 6：OFDM 调制 [array]（IFFT + CP） */
static int lte_ofdm_modulate(void)
{
    int32_t *td = (int32_t *)TD_RAM;
    for (int s = 0; s < NSYM; s++) {
        int32_t *f = (int32_t *)(uintptr_t)(0x803A0000ul + (uint32_t)s * 0x8000u);
#if defined(LTE_FFT_CGRA)
        wl_tiled_fft4096(f);
#elif defined(PROTO_CPU_ONLY)
        fft4096_cpu(f);
#else
        fft4096(f);
        rt_dcache_flush();
#endif
        {
            int32_t *t = td + s * SYM_WORDS;
            const uint64_t *f64 = (const uint64_t *)f;
            uint64_t *t64 = (uint64_t *)t;
            int k;
#if defined(LTE_FFT_CGRA)
            /* P4.8：rev8 是 4 个 3-bit 八进制数字的反序：k 的 bit9..11→
             * j 的 bit0..2，故 j 偶且同 16B D$ 行 (j,j+1) 对应 natural
             * (k,k+512)（k bit9=0）。成对读一行，f 读 miss 减半；写 t 的
             * k/k+512 两个顺序流；最后一块 hi=3 的上流 3808..4095 同时写
             * CP 前缀。 */
            {
                int hi, tt;
                for (hi = 0; hi < 4; hi++) {
                    for (tt = 0; tt < 512; tt += 2) {
                        uint32_t k0 = (uint32_t)(hi * 1024 + tt);
                        uint32_t k1 = k0 + 1u;
                        uint32_t rr0 = LTE_FFT_REV(k0);
                        /* P4.16：tt 步进 2 且 k0 偶，最低八进制位 0/2/4/6 加 1 不进位
                         * → rev8(k0+1)=rev8(k0)+512（省一次 rev8 位运算）。 */
                        uint32_t rr1 = rr0 + 512u;
                        uint64_t a0 = f64[rr0], b0 = f64[rr0 + 1];
                        uint64_t a1 = f64[rr1], b1 = f64[rr1 + 1];
                        int32_t re00 = (int32_t)(uint32_t)a0 * TD_SCALE;
                        int32_t im00 = -((int32_t)(uint32_t)(a0 >> 32)) * TD_SCALE;
                        int32_t re01 = (int32_t)(uint32_t)b0 * TD_SCALE;
                        int32_t im01 = -((int32_t)(uint32_t)(b0 >> 32)) * TD_SCALE;
                        int32_t re10 = (int32_t)(uint32_t)a1 * TD_SCALE;
                        int32_t im10 = -((int32_t)(uint32_t)(a1 >> 32)) * TD_SCALE;
                        int32_t re11 = (int32_t)(uint32_t)b1 * TD_SCALE;
                        int32_t im11 = -((int32_t)(uint32_t)(b1 >> 32)) * TD_SCALE;
                        uint64_t o00 = ((uint64_t)(uint32_t)im00 << 32)
                                     | (uint64_t)(uint32_t)re00;
                        uint64_t o01 = ((uint64_t)(uint32_t)im01 << 32)
                                     | (uint64_t)(uint32_t)re01;
                        uint64_t o10 = ((uint64_t)(uint32_t)im10 << 32)
                                     | (uint64_t)(uint32_t)re10;
                        uint64_t o11 = ((uint64_t)(uint32_t)im11 << 32)
                                     | (uint64_t)(uint32_t)re11;
                        t64[CP_LEN + k0] = o00;
                        t64[CP_LEN + k0 + 512] = o01;
                        t64[CP_LEN + k1] = o10;
                        t64[CP_LEN + k1 + 512] = o11;
                        if (hi == 3 && tt >= 224) {
                            t64[tt - 224] = o01;
                            t64[tt + 1 - 224] = o11;
                        }
                    }
                }
            }
#else
            /* P4.7：每复点 1 次 64-bit 读 + 1 次 64-bit 写；尾部 CP_LEN 点复用。 */
            for (k = 0; k < NFFT - CP_LEN; k++) {
                uint32_t rr = LTE_FFT_REV((uint32_t)k);
                uint64_t v = f64[rr];
                int32_t re = (int32_t)(uint32_t)v * TD_SCALE;
                int32_t im = -((int32_t)(uint32_t)(v >> 32)) * TD_SCALE;
                t64[CP_LEN + k] = ((uint64_t)(uint32_t)im << 32)
                                | (uint64_t)(uint32_t)re;
            }
            for (; k < NFFT; k++) {
                uint32_t rr = LTE_FFT_REV((uint32_t)k);
                uint64_t v = f64[rr];
                int32_t re = (int32_t)(uint32_t)v * TD_SCALE;
                int32_t im = -((int32_t)(uint32_t)(v >> 32)) * TD_SCALE;
                uint64_t out = ((uint64_t)(uint32_t)im << 32)
                             | (uint64_t)(uint32_t)re;
                t64[CP_LEN + k] = out;
                t64[k - (NFFT - CP_LEN)] = out;
            }
#endif
        }
    }
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    (void)td[2 * NSYM * SYM_WORDS - 1];
    return 0;
}

/* --------------------------------------------- 阶段 7：信道（自环 = 理想） */
static int lte_channel(void) { return 0; }

/* ---------------- 阶段 8：OFDM 解调 [array]（两个符号各一次 FFT + RE 抽取） */
static int32_t yre[NSYM][NRE], yim[NSYM][NRE];

static int lte_ofdm_demodulate(void)
{
    int32_t *td = (int32_t *)TD_RAM;
    for (int s = 0; s < NSYM; s++) {
        int32_t *sp = td + s * SYM_WORDS + 2 * CP_LEN;
#if defined(LTE_FFT_CGRA)
        wl_tiled_fft4096(sp);
#elif defined(PROTO_CPU_ONLY)
        fft4096_cpu(sp);
#else
        fft4096(sp);
        rt_dcache_flush();
#endif
        {
            const uint64_t *sp64 = (const uint64_t *)(const void *)sp;
            for (int r = 0; r < NRE; r++) {
                uint32_t idx = LTE_FFT_REV(BIN0 + r);
                uint64_t v = sp64[idx];
                yre[s][r] = (int32_t)(uint32_t)v;
                yim[s][r] = (int32_t)(uint32_t)(v >> 32);
            }
        }
    }
    return 0;
}

/* ---------------------- 阶段 9：CRS 信道估计（36.211 6.10.1.1，单端口） */
static int32_t hre[NSYM], him[NSYM];

static int lte_estimate(void)
{
    const int64_t den = (int64_t)NPILOT * 2 * QPSK * QPSK / H_SCALE;
    for (int s = 0; s < NSYM; s++) {
        int64_t accr = 0, acci = 0;
        for (int p = 0; p < NPILOT; p++) {
            int r = p * CRS_STEP;
            int64_t yr = (int64_t)yre[s][r] << 4;
            int64_t yi = (int64_t)yim[s][r] << 4;
            int64_t dr = crs_re[s][p], di = crs_im[s][p];
            accr += yr * dr + yi * di;
            acci += yi * dr - yr * di;
        }
        hre[s] = (int32_t)((accr >= 0 ? accr + den / 2 : accr - den / 2) / den);
        him[s] = (int32_t)((acci >= 0 ? acci + den / 2 : acci - den / 2) / den);
    }
    return 0;
}

/* ---- 阶段 10：均衡 + QPSK 软解调（E 顺序，负 = 1 的仓库口径） */
static int lte_equalise_demap_main(void)
{
    int m = 0;
    for (int s = 0; s < NSYM; s++) {
        const int32_t *yrp = yre[s], *yip = yim[s];
        int32_t hr = hre[s], hi = him[s];
        for (int r = 0; r < NRE; r += CRS_STEP) {
            for (int j = 1; j < CRS_STEP; j++) {
                int r2 = r + j;
                int32_t yr = yrp[r2] * 16;
                int32_t yi = yip[r2] * 16;
                int32_t er = yr * hr + yi * hi;
                int32_t ei = yi * hr - yr * hi;
                llr_buf[2 * m] = er >> LLR_SHIFT;
                llr_buf[2 * m + 1] = ei >> LLR_SHIFT;
                m++;
            }
        }
    }
    if (m != E_BITS / 2)
        errs++;
    return 0;
}

/* ---- 阶段 11：解扰 + 解速率匹配（E -> d0/p1/p2 的 LLR） */
static int lte_descramble_dematch(void)
{
    uint32_t s1 = 1u, s2 = (N_RNTI << 14) & 0x7FFFFFFFu, w0 = 0;
    int n = 0;
    while (w0 + 31u <= (uint32_t)GOLD_NC) {
        gold_adv31(&s1, &s2);
        w0 += 31u;
    }
    while (n < E_BITS) {
        uint32_t idx = (uint32_t)GOLD_NC + (uint32_t)n;
        int off;
        uint32_t x;
        while (idx >= w0 + 31u) {
            gold_adv31(&s1, &s2);
            w0 += 31u;
        }
        off = (int)(idx - w0);
        x = s1 ^ s2;
        while (off < 31 && n < E_BITS) {
            uint32_t m = 0u - ((x >> off) & 1u);
            int32_t v = llr_buf[n];
            llr_buf[n] = (int32_t)(((uint32_t)v ^ m) - m);
            n++;
            off++;
        }
    }

    {
        static int32_t acc[3 * NPOL];
        static uint32_t pos[NPOL];
        uint32_t kw = 3 * NPOL, k0 = lte_rv * (kw / 4);
        uint32_t idx;
        for (uint32_t i = 0; i < kw; i++)
            acc[i] = 0;
        idx = k0;
        for (int k = 0; k < E_BITS; k++) {
            acc[idx] += llr_buf[k];
            if (++idx == kw)
                idx = 0;
        }
        subblock_pos(pos);
        for (int i = 0; i < NPOL; i++) {
            llr_d0[i] = acc[pos[i]];
            llr_p1[i] = acc[NPOL + 2 * pos[i]];
            llr_p2[i] = acc[NPOL + 2 * pos[i] + 1];
        }
    }
    return 0;
}

/* 阶段 10 的组合入口：均衡/LLR -> 解扰 -> 解速率匹配。 */
static int lte_equalise_demap(void)
{
    lte_equalise_demap_main();
    return lte_descramble_dematch();
}

/* 节点粒度：均衡与解调拆成两个节点，各自落点唯一（docs/performance/README.md）。 */
static int lte_equalise(void) { return lte_equalise_demap_main(); }
static int lte_demap(void) { return lte_descramble_dematch(); }

/* ---------------- 阶段 10：Turbo 译码 [标量]（max-log-MAP × 8 次）+ CRC24A */
#define TURBO_NEG (-(1 << 28))
static int32_t t_alpha[NPOL][8], t_beta[NPOL][8];

static void siso(const int32_t *sys, const int32_t *par, const int32_t *apr,
                 int n, int end_zero, int32_t *ext, uint8_t *hard)
{
    for (int k = 0; k < n; k++)
        for (int s = 0; s < 8; s++) { t_alpha[k][s] = TURBO_NEG; t_beta[k][s] = TURBO_NEG; }
    for (int s = 0; s < 8; s++) t_alpha[n][s] = TURBO_NEG;
    t_alpha[0][0] = 0;
    for (int k = 0; k < n; k++) {
        for (int s = 0; s < 8; s++) {
            if (t_alpha[k][s] == TURBO_NEG) continue;
            for (uint32_t u = 0; u < 2; u++) {
                uint32_t pk, ns = rsc_step((uint32_t)s, u, &pk);
                int32_t v = t_alpha[k][s]
                          + (u ? 1 : -1) * (sys[k] + apr[k])
                          + (int32_t)(pk ? 1 : -1) * par[k];
                if (v > t_alpha[k + 1][ns]) t_alpha[k + 1][ns] = v;
            }
        }
    }
    for (int s = 0; s < 8; s++) t_beta[n][s] = end_zero ? TURBO_NEG : 0;
    if (end_zero) t_beta[n][0] = 0;
    for (int k = n - 1; k >= 0; k--) {
        for (int s = 0; s < 8; s++) {
            int32_t best = TURBO_NEG;
            for (uint32_t u = 0; u < 2; u++) {
                uint32_t pk, ns = rsc_step((uint32_t)s, u, &pk);
                int32_t v = t_beta[k + 1][ns]
                          + (u ? 1 : -1) * (sys[k] + apr[k])
                          + (int32_t)(pk ? 1 : -1) * par[k];
                if (v > best) best = v;
            }
            t_beta[k][s] = best;
        }
    }
    for (int k = 0; k < n; k++) {
        int32_t b[2] = { TURBO_NEG, TURBO_NEG };
        for (int s = 0; s < 8; s++) {
            if (t_alpha[k][s] == TURBO_NEG) continue;
            for (uint32_t u = 0; u < 2; u++) {
                uint32_t pk, ns = rsc_step((uint32_t)s, u, &pk);
                int32_t v = t_alpha[k][s] + t_beta[k + 1][ns]
                          + (u ? 1 : -1) * (sys[k] + apr[k])
                          + (int32_t)(pk ? 1 : -1) * par[k];
                if (v > b[u]) b[u] = v;
            }
        }
        int32_t post = b[1] - b[0];
        hard[k] = post > 0 ? 1 : 0;
        ext[k] = post - (sys[k] + apr[k]);
        if (ext[k] > 2000000) ext[k] = 2000000;
        if (ext[k] < -2000000) ext[k] = -2000000;
    }
}

#ifndef PROTO_CPU_ONLY
/* ---- 粗粒度 Turbo：32 步/11 步一块，alpha/beta 递推整块跑阵列 ---------- */
static int32_t t_alpha_h[NPOL + 1][8], t_beta_h[NPOL + 1][8];

static inline void tspad_w(uint32_t flat, int32_t v)
{
    mmio_w(CGRA_BASE + GPCP_SPAD_FLAT_ADDR(flat), (uint32_t)v);
}
static inline int32_t tspad_r(uint32_t flat)
{
    return (int32_t)mmio_r(CGRA_BASE + GPCP_SPAD_FLAT_ADDR(flat));
}

static int32_t t_pack[96];

static void turbo_pack_metrics(const int32_t *sys, const int32_t *apr,
                               const int32_t *par, int t0, int len)
{
    for (int i = 0; i < len; i++) {
        t_pack[i] = sys[t0 + i];
        t_pack[32 + i] = apr[t0 + i];
        t_pack[64 + i] = par[t0 + i];
    }
    rt_dma_run(CGRA_BASE, (uintptr_t)t_pack, TURBO_SEQ_SYS(0),
               (uint32_t)len, 0, 0, 0, 0);
    rt_dma_run(CGRA_BASE, (uintptr_t)(t_pack + 32), TURBO_SEQ_APR(0),
               (uint32_t)len, 0, 0, 0, 0);
    rt_dma_run(CGRA_BASE, (uintptr_t)(t_pack + 64), TURBO_SEQ_PAR(0),
               (uint32_t)len, 0, 0, 0, 0);
}

static void turbo_load(const uint32_t *prog, uint32_t cycles)
{
    if (gpcp_cgra_imem_load(CGRA_BASE, prog, cycles * NPES))
        errs++;
}

static void turbo_run(uint32_t cycles)
{
    if (rt_array_run(CGRA_BASE, 0, cycles))
        errs++;
    runs++;
}

static void turbo_fwd(const int32_t *sys, const int32_t *apr,
                      const int32_t *par, int n)
{
    int t0 = 0, loaded = -1;

    tspad_w(TURBO_SEQ_ZERO, 0);
    for (int s = 0; s < 8; s++)
        tspad_w(TURBO_SEQ_ALPHA(0, s), s == 0 ? 0 : TURBO_NEG);

    while (t0 < n) {
        int len = n - t0;
        if (len > TURBO_SEQ_MAX_STEPS)
            len = TURBO_SEQ_MAX_STEPS;
        int need = (len == TURBO_SEQ_MAX_STEPS) ? 0 : 1;
        if (loaded != need) {
            if (need)
                turbo_load(turbo_fwd11_prog, TURBO_FWD11_PROG_CYCLES);
            else
                turbo_load(turbo_fwd32_prog, TURBO_FWD32_PROG_CYCLES);
            loaded = need;
        }
        turbo_pack_metrics(sys, apr, par, t0, len);
        turbo_run(need ? TURBO_FWD11_PROG_CYCLES : TURBO_FWD32_PROG_CYCLES);
        rt_dma_run(CGRA_BASE, (uintptr_t)&t_alpha_h[t0][0], 0u,
                   8u * (uint32_t)(len + 1), 0, 1, 0, 0);
        if (t0 + len < n)
            for (int s = 0; s < 8; s++)
                tspad_w(TURBO_SEQ_ALPHA(0, s),
                        tspad_r(TURBO_SEQ_ALPHA(len, s)));
        t0 += len;
    }
}

static void turbo_bwd(const int32_t *sys, const int32_t *apr,
                      const int32_t *par, int n, int end_zero)
{
    int t0 = n, loaded = -1;
    int len0 = n < TURBO_SEQ_MAX_STEPS ? n : TURBO_SEQ_MAX_STEPS;

    tspad_w(TURBO_SEQ_ZERO, 0);
    for (int s = 0; s < 8; s++)
        tspad_w(TURBO_SEQ_ALPHA(len0, s),
                (!end_zero || s == 0) ? 0 : TURBO_NEG);

    while (t0 > 0) {
        int len = t0 < TURBO_SEQ_MAX_STEPS ? t0 : TURBO_SEQ_MAX_STEPS;
        t0 -= len;
        int need = (len == TURBO_SEQ_MAX_STEPS) ? 0 : 1;
        if (loaded != need) {
            if (need)
                turbo_load(turbo_bwd11_prog, TURBO_BWD11_PROG_CYCLES);
            else
                turbo_load(turbo_bwd32_prog, TURBO_BWD32_PROG_CYCLES);
            loaded = need;
        }
        turbo_pack_metrics(sys, apr, par, t0, len);
        turbo_run(need ? TURBO_BWD11_PROG_CYCLES : TURBO_BWD32_PROG_CYCLES);
        rt_dma_run(CGRA_BASE, (uintptr_t)&t_beta_h[t0][0], 0u,
                   8u * (uint32_t)(len + 1), 0, 1, 0, 0);
        if (t0 > 0) {
            int len_next = t0 < TURBO_SEQ_MAX_STEPS ? t0 : TURBO_SEQ_MAX_STEPS;
            for (int s = 0; s < 8; s++)
                tspad_w(TURBO_SEQ_ALPHA(len_next, s),
                        tspad_r(TURBO_SEQ_ALPHA(0, s)));
        }
    }
}

static void siso_hw(const int32_t *sys, const int32_t *par, const int32_t *apr,
                    int n, int end_zero, int32_t *ext, uint8_t *hard)
{
    turbo_fwd(sys, apr, par, n);
    turbo_bwd(sys, apr, par, n, end_zero);
    rt_dcache_flush();          /* 引擎写 RAM，CPU 读 alpha/beta 前必须失效 D$ */
    for (int k = 0; k < n; k++) {
        int32_t b[2] = { TURBO_NEG, TURBO_NEG };
        for (int s = 0; s < 8; s++) {
            if (t_alpha_h[k][s] == TURBO_NEG)
                continue;
            for (uint32_t u = 0; u < 2; u++) {
                uint32_t pk, ns = rsc_step((uint32_t)s, u, &pk);
                int32_t v = t_alpha_h[k][s] + t_beta_h[k + 1][ns]
                          + (u ? 1 : -1) * (sys[k] + apr[k])
                          + (int32_t)(pk ? 1 : -1) * par[k];
                if (v > b[u]) b[u] = v;
            }
        }
        int32_t post = b[1] - b[0];
        hard[k] = post > 0 ? 1 : 0;
        ext[k] = post - (sys[k] + apr[k]);
        if (ext[k] > 2000000) ext[k] = 2000000;
        if (ext[k] < -2000000) ext[k] = -2000000;
    }
}
#define SISO_FN siso_hw
#elif defined(LTE_TURBO_CGRA_SISO)
/* P4.2b：tiled CGRA 8 状态递推（签名与标量 siso 一致） */
extern void siso_cgra(const int32_t *sys, const int32_t *par,
                      const int32_t *apr, int n, int end_zero,
                      int32_t *ext, uint8_t *hard);
#define SISO_FN siso_cgra
#else
#define SISO_FN siso
#endif

static int lte_decode(void)
{
    static int32_t L[NPOL], par1[NPOL], par2[NPOL], e1[NPOL], e2[NPOL];
    static uint8_t hard[NPOL];
    int n = K_INFO + 3;

    /* 仓库口径（负 = 1）→ 译码器内部（正 = 1） */
    for (int i = 0; i < NPOL; i++) {
        L[i] = -llr_d0[i];
        par1[i] = -llr_p1[i];
        par2[i] = -llr_p2[i];
    }
    for (int it = 0; it < ITERS; it++) {
        static int32_t apr2[NPOL], sys2[NPOL], ext_d[NPOL], zero[NPOL];
        for (int i = 0; i < NPOL; i++) zero[i] = 0;
        SISO_FN(L, par1, zero, n, 1, e1, hard);
        for (int i = 0; i < K_INFO; i++) {
            apr2[i] = e1[qpp((uint32_t)i)];
            sys2[i] = L[qpp((uint32_t)i)];
        }
        for (int i = K_INFO; i < n; i++) { apr2[i] = 0; sys2[i] = L[i]; }
        SISO_FN(sys2, par2, apr2, n, 0, e2, hard);
        for (int i = 0; i < K_INFO; i++)
            ext_d[qpp((uint32_t)i)] = e2[i];
        for (int i = 0; i < K_INFO; i++)
            L[i] = L[i] + e1[i] + ext_d[i];
    }
    for (int i = 0; i < K_INFO; i++)
        rx_info[i] = L[i] > 0 ? 1 : 0;

    /* CRC24A */
    {
        uint8_t crc[CRC_LEN];
        crc24a_bits(rx_info, A_TB, crc);
        lte_crc_ok = 1;
        for (int i = 0; i < CRC_LEN; i++)
            if (crc[i] != rx_info[A_TB + i]) lte_crc_ok = 0;
        lte_tb_ok = 1;
        for (int i = 0; i < A_TB; i++)
            if (rx_info[i] != tb_bits[i]) lte_tb_ok = 0;
    }
    return 0;
}
