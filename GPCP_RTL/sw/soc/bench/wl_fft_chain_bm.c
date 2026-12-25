/* wl_fft_chain_bm —— R2.1 FFT64 全流水硬件串链（一笔 0x0540 描述符/批）
 *
 * 8 步序列由 0x0540 微任务序列器执行 13 条 uop，主机每批只写一笔描述符：
 *
 *   ROW fft8(row0,172) → WAIT → AGU copy(0..15 → bank1 64..79)
 *   → AGU shuffle.re(64→0) → AGU shuffle.im(72→8)
 *   → ROW cmul16x8_w64m(row383,129) → WAIT → BFP(硬件动态移位)
 *   → ROW fft8 → WAIT → END
 *
 * SPAD 布局（每 tile）：
 *   0..15    数据（stage1/中间/stage2 原地）
 *   16..21   fft8 常驻区（16..19=0、20=11585、21=0）
 *   22..37   W64（22..29 实、30..37 虚；每 tile k1=t&7）
 *   38       舍入常量 0x4000
 *   39..54   fft8 的 16 字 spill 区（内核自己写，不影响 22..38）
 *   64..79   stage1 输出副本（bank1），shuffle 源
 *
 * 阶段表 0x0560..0x05DF（8B 步进）：
 *   0 ROW {172,row0}  1 AGU copy  2 AGU shuf.re {64→0}  3 AGU shuf.im {72→8}
 *   4 ROW {129,row383}  7 BFP（占位）
 * uop：op[1:0], lane_base[9:4], bit12=扩展, bit3=1→BFP / 0→shuffle/copy,
 *      stage[15:13]。
 *
 * 结果区 14 字 @0x81E00000：
 *   [0] MAGIC 0x46434831  [1] schema=1
 *   [2] diff_total  [3] first_bad_idx  [4] batches  [5] symbols
 *   [6] perf_cycles_total  [7] cycles_per_batch
 *   [8] stub_err  [9] 0x600D
 *   [10] chain_core_total  [11] chain_core_per_batch
 *   [12] last_seq_status  [13] self-check diff 合计（stage1/copy/shuffle/cmul）
 */
#include <stdint.h>
#include "cgracc_target.h"
#include "kernels.h"

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u

extern int cgracc_spad_only;
extern uint32_t cgracc_stub_err;
extern void wl_tslice_fft8_spad(void);

#define CH_MAGIC 0x46434831u
#define CH_EPI   0x600Du
#define CH_WORDS 16u
#define CH_BATCHES 4u
#define CH_SYMBOLS (CH_BATCHES * 2u)

#define SEQ_BASE  0x0540u
#define SEQ_STGEN 0x055Cu
#define SEQ_STG   0x0560u
#define SEQ_UOP   0x0600u
#define AGU_LANE  0x0420u
#define REG32(a) (*(volatile uint32_t *)(0x50000000u + (a)))
#define REG64(a) (*(volatile uint64_t *)(0x50000000u + (a)))

#define UOP_END  0u
#define UOP_AGU  1u
#define UOP_ROW  2u
#define UOP_WAIT 3u
static uint16_t uop_row(uint32_t stage)
{
    return (uint16_t)(UOP_ROW | ((stage & 7u) << 13));
}
static uint16_t uop_agu(uint32_t stage, uint32_t lane_base)
{
    return (uint16_t)(UOP_AGU | ((lane_base & 0x3Fu) << 4) |
                      (1u << 12) | ((stage & 7u) << 13));
}
static uint16_t uop_bfp(uint32_t stage)
{
    return (uint16_t)(UOP_AGU | (1u << 3) | (1u << 12) | ((stage & 7u) << 13));
}
static uint16_t uop_wait(void) { return (uint16_t)UOP_WAIT; }

static int32_t lshift_ref(int32_t v, int sh)
{
    if (sh >= 0) return v << sh;
    { int k = -sh; return (v + (1 << (k - 1))) >> k; }
}

static uint32_t stg_row(uint32_t cycles, uint32_t row)
{
    return (cycles & 0xFFFFu) | ((row & 0x1FFu) << 16);
}
static uint32_t stg_agu(uint32_t src, uint32_t dst, uint32_t tiles_m1,
                        uint32_t lanes_m1, uint32_t dual, uint32_t t128)
{
    return (src & 0x7FFu) | ((dst & 0x7FFu) << 11) |
           ((tiles_m1 & 0xFu) << 22) | ((lanes_m1 & 0xFu) << 26) |
           ((dual & 1u) << 30) | ((t128 & 1u) << 31);
}

static const int32_t w64r[64] = {
    32767,32610,32138,31357,30274,28899,27246,25330,23170,20788,18205,15447,12540,9512,6393,3212,
    0,-3212,-6393,-9512,-12540,-15447,-18205,-20788,-23170,-25330,-27246,-28899,-30274,-31357,-32138,-32610,
    -32767,-32610,-32138,-31357,-30274,-28899,-27246,-25330,-23170,-20788,-18205,-15447,-12540,-9512,-6393,-3212,
    0,3212,6393,9512,12540,15447,18205,20788,23170,25330,27246,28899,30274,31357,32138,32610
};
static const int32_t w64i[64] = {
    0,-3212,-6393,-9512,-12540,-15447,-18205,-20788,-23170,-25330,-27246,-28899,-30274,-31357,-32138,-32610,
    -32767,-32610,-32138,-31357,-30274,-28899,-27246,-25330,-23170,-20788,-18205,-15447,-12540,-9512,-6393,-3212,
    0,3212,6393,9512,12540,15447,18205,20788,23170,25330,27246,28899,30274,31357,32138,32610,
    32767,32610,32138,31357,30274,28899,27246,25330,23170,20788,18205,15447,12540,9512,6393,3212
};

static void ref_fft8(int32_t *d)
{
    int32_t re[8], im[8], ur, ui, vr, vi, dr, di, tr, ti;
    int n, g, m;
    static const int rev[8] = {0, 4, 2, 6, 1, 5, 3, 7};
    for (n = 0; n < 8; n++) { re[n] = d[n]; im[n] = d[8 + n]; }
    for (n = 0; n < 4; n++) {
        ur = re[n]; ui = im[n]; vr = re[n + 4]; vi = im[n + 4];
        re[n] = (ur + vr) >> 1; im[n] = (ui + vi) >> 1;
        dr = ur - vr; di = ui - vi;
        if (n == 0) { tr = dr >> 1; ti = di >> 1; }
        else if (n == 1) {
            tr = (dr * 11585 + di * 11585) >> 15;
            ti = (di * 11585 - dr * 11585) >> 15;
        } else if (n == 2) { tr = di >> 1; ti = (-dr) >> 1; }
        else {
            tr = (di * 11585 - dr * 11585) >> 15;
            ti = (-(dr * 11585 + di * 11585)) >> 15;
        }
        re[n + 4] = tr; im[n + 4] = ti;
    }
    for (g = 0; g < 8; g += 4) {
        ur = re[g]; ui = im[g]; vr = re[g + 2]; vi = im[g + 2];
        re[g] = (ur + vr) >> 1; im[g] = (ui + vi) >> 1;
        re[g + 2] = (ur - vr) >> 1; im[g + 2] = (ui - vi) >> 1;
        ur = re[g + 1]; ui = im[g + 1]; vr = re[g + 3]; vi = im[g + 3];
        re[g + 1] = (ur + vr) >> 1; im[g + 1] = (ui + vi) >> 1;
        dr = ur - vr; di = ui - vi;
        re[g + 3] = di >> 1; im[g + 3] = (-dr) >> 1;
    }
    for (m = 0; m < 8; m += 2) {
        ur = re[m]; ui = im[m]; vr = re[m + 1]; vi = im[m + 1];
        re[m] = (ur + vr) >> 1; im[m] = (ui + vi) >> 1;
        re[m + 1] = (ur - vr) >> 1; im[m + 1] = (ui - vi) >> 1;
    }
    for (n = 0; n < 8; n++) { d[n] = re[rev[n]]; d[8 + n] = im[rev[n]]; }
}

static int32_t g_gold_sh[8];
static void golden_symbol(const int32_t *xr, const int32_t *xi,
                          int32_t *or_, int32_t *oi)
{
    int32_t s1r[8][8], s1i[8][8], d[16];
    int n0, n1, k0, k1, w;
    for (n0 = 0; n0 < 8; n0++) {
        for (n1 = 0; n1 < 8; n1++) { d[n1] = xr[8 * n1 + n0]; d[8 + n1] = xi[8 * n1 + n0]; }
        ref_fft8(d);
        for (k1 = 0; k1 < 8; k1++) { s1r[n0][k1] = d[k1]; s1i[n0][k1] = d[8 + k1]; }
    }
    for (k1 = 0; k1 < 8; k1++) {
        for (n0 = 0; n0 < 8; n0++) {
            int32_t zr = s1r[n0][k1], zi = s1i[n0][k1];
            w = (k1 * n0) & 63;
            d[n0] = (zr * w64r[w] - zi * w64i[w] + 16384) >> 15;
            d[8 + n0] = (zr * w64i[w] + zi * w64r[w] + 16384) >> 15;
        }
        {
            int32_t mb = 0, tt;
            int bl = 0, sh;
            for (n0 = 0; n0 < 8; n0++) {
                int32_t ar = d[n0] < 0 ? -d[n0] : d[n0];
                int32_t ai = d[8 + n0] < 0 ? -d[8 + n0] : d[8 + n0];
                if (ar > mb) mb = ar;
                if (ai > mb) mb = ai;
            }
            tt = mb;
            while (tt > 0) { tt >>= 1; bl++; }
            sh = (bl > 0) ? (13 - bl) : 0;
            g_gold_sh[k1] = sh;
            for (n0 = 0; n0 < 8; n0++) {
                d[n0] = lshift_ref(d[n0], sh);
                d[8 + n0] = lshift_ref(d[8 + n0], sh);
            }
        }
        ref_fft8(d);
        for (k0 = 0; k0 < 8; k0++) {
            or_[8 * k1 + k0] = d[k0];
            oi[8 * k1 + k0] = d[8 + k0];
        }
    }
}

static uint32_t s_rng = 0x12345678u;
static uint32_t fp_prbs(void)
{
    uint32_t x = s_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s_rng = x;
    return x;
}
static int32_t fp_rand(void) { return (int32_t)(fp_prbs() & 0x3FFFu) - 8192; }

static uint32_t g_got[16][16] __attribute__((aligned(8)));

/* W64 + 舍入常量：每 tile 17 字（22..29 实、30..37 虚、38=0x4000）。 */
static void upload_w64(void)
{
    uint32_t buf[17];
    uint32_t t, n0;
    for (t = 0; t < 16u; t++) {
        uint32_t k1 = t & 7u;
        for (n0 = 0; n0 < 8u; n0++) {
            uint32_t ix = (k1 * n0) & 63u;
            buf[n0] = (uint32_t)w64r[ix];
            buf[8u + n0] = (uint32_t)w64i[ix];
        }
        buf[16] = 0x4000u;
        if (cgracc_target_upload(CGRA_TARGET_BASE, t * 128u + 22u, buf, 17u))
            cgracc_stub_err++;
    }
}

static void chain_program(void)
{
    uint32_t l;
    for (l = 0; l < 16u; l++)
        REG64(AGU_LANE + 8u * l) = (uint64_t)l | ((uint64_t)(64u + l) << 48);
    for (l = 0; l < 8u; l++)
        REG64(AGU_LANE + 8u * (16u + l)) =
            (uint64_t)(l * 128u) | ((uint64_t)l << 48);

    REG64(SEQ_STG + 0u)  = stg_row(172u, 0u);                   /* fft8 */
    REG64(SEQ_STG + 8u)  = stg_agu(0u, 0u, 15u, 15u, 0u, 1u);   /* copy 0..15 → 64..79 */
    REG64(SEQ_STG + 16u) = stg_agu(64u, 0u, 7u, 7u, 0u, 0u);    /* shuf re */
    REG64(SEQ_STG + 24u) = stg_agu(72u, 8u, 7u, 7u, 0u, 0u);    /* shuf im */
    REG64(SEQ_STG + 32u) = stg_row(129u, 383u);                 /* cmul_w64m @row383 */
    REG64(SEQ_STG + 40u) = stg_agu(1088u, 1024u, 7u, 7u, 0u, 0u); /* shuf re 符号1 */
    REG64(SEQ_STG + 48u) = stg_agu(1096u, 1032u, 7u, 7u, 0u, 0u); /* shuf im 符号1 */
    REG64(SEQ_STG + 56u) = 0ull;                                /* 阶段 7：BFP */

    /* 13 条 uop：fft8 → copy → shuffle×4 → cmul → BFP → fft8 */
    REG64(SEQ_UOP + 0u)  = (uint64_t)uop_row(0u);
    REG64(SEQ_UOP + 8u)  = (uint64_t)uop_wait();
    REG64(SEQ_UOP + 16u) = (uint64_t)uop_agu(1u, 0u);
    REG64(SEQ_UOP + 24u) = (uint64_t)uop_agu(2u, 16u);
    REG64(SEQ_UOP + 32u) = (uint64_t)uop_agu(3u, 16u);
    REG64(SEQ_UOP + 40u) = (uint64_t)uop_agu(5u, 16u);
    REG64(SEQ_UOP + 48u) = (uint64_t)uop_agu(6u, 16u);
    REG64(SEQ_UOP + 56u) = (uint64_t)uop_row(4u);
    REG64(SEQ_UOP + 64u) = (uint64_t)uop_wait();
    REG64(SEQ_UOP + 72u) = (uint64_t)uop_bfp(7u);
    REG64(SEQ_UOP + 80u) = (uint64_t)uop_row(0u);
    REG64(SEQ_UOP + 88u) = (uint64_t)uop_wait();
    REG64(SEQ_UOP + 96u) = (uint64_t)UOP_END;

    REG32(SEQ_STGEN) = 1u;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
}

static void chain_run(void)
{
    REG64(SEQ_BASE) = (1ull << 62);
    for (uint32_t i = 0; i < 400000u; i++) {
        uint32_t st = REG32(SEQ_BASE);
        if ((st & 2u) && !(st & 1u)) return;
    }
    cgracc_stub_err++;
}

int main(void)
{
    uint32_t *out = (uint32_t *)RESULT_BASE;
    int32_t xr[64], xi[64], goldr[2][64], goldi[2][64], er[64], ei[64];
    int32_t gold_sh[2][8];
    uint32_t inbuf[17];
    uint32_t b, s, t, w, diff = 0, first_bad = 0xFFFFFFFFu;
    uint32_t c0, c1, k0c = 0, last_st = 0, selfdiff = 0;
    uint32_t sh_diff = 0, sh_first_bad = 0xFFFFFFFFu;

    for (w = 0; w < CH_WORDS; w++) out[w] = 0;
    out[0] = CH_MAGIC;
    out[1] = 1u;
    cgracc_spad_only = 1;

    /* fft8 IMEM+常驻区（row0..171、const 16..21）。 */
    wl_tslice_fft8_spad();
    /* w64m 装在 IMEM row383（129 行到 511），避开 fft8 的 0..171 与 NR 用核。 */
    if (cgracc_target_load_segment_bcast(CGRA_TARGET_BASE,
            wl_tslice_cmul16x8_w64m_prog_b, 129u, 383u * 16u))
        cgracc_stub_err++;

    upload_w64();
    chain_program();

    /* ---- 分段自检（tile0..7）---- */
    {
        int32_t p[16], e[16], st1[8][16];
        uint32_t dA = 0, dB = 0, dC = 0, l, dd;
        for (w = 0; w < 16u; w++) p[w] = (int32_t)(1000u + w);
        for (t = 0; t < 16u; t++)
            (void)cgracc_target_upload(CGRA_TARGET_BASE, t * 128u,
                                       (uint32_t *)p, 16u);
        REG64(SEQ_UOP + 0u) = (uint64_t)uop_row(0u);
        REG64(SEQ_UOP + 8u) = (uint64_t)uop_wait();
        REG64(SEQ_UOP + 16u) = (uint64_t)UOP_END;
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        chain_run();
        for (t = 0; t < 8u; t++)
            (void)cgracc_target_download(CGRA_TARGET_BASE, t * 128u, g_got[t], 16u);
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
        for (t = 0; t < 8u; t++)
            for (w = 0; w < 16u; w++) st1[t][w] = (int32_t)g_got[t][w];
        for (w = 0; w < 16u; w++) e[w] = p[w];
        ref_fft8(e);
        for (w = 0; w < 16u; w++) if ((int32_t)g_got[0][w] != e[w]) dA++;

        REG64(SEQ_UOP + 0u) = (uint64_t)uop_agu(1u, 0u);
        REG64(SEQ_UOP + 8u) = (uint64_t)UOP_END;
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        chain_run();
        (void)cgracc_target_download(CGRA_TARGET_BASE, 64u, g_got[0], 16u);
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
        for (w = 0; w < 16u; w++) if ((int32_t)g_got[0][w] != st1[0][w]) dB++;

        REG64(SEQ_UOP + 0u) = (uint64_t)uop_agu(2u, 16u);
        REG64(SEQ_UOP + 8u) = (uint64_t)uop_agu(3u, 16u);
        REG64(SEQ_UOP + 16u) = (uint64_t)UOP_END;
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        chain_run();
        for (t = 0; t < 8u; t++)
            (void)cgracc_target_download(CGRA_TARGET_BASE, t * 128u, g_got[t], 16u);
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
        for (l = 0; l < 8u; l++)
            for (dd = 0; dd < 8u; dd++) {
                if ((int32_t)g_got[dd][l] != st1[l][dd]) dC++;
                if ((int32_t)g_got[dd][8u + l] != st1[l][8u + dd]) dC++;
            }

        {
            uint32_t dD = 0;
            int32_t p2[16], ez[16];
            for (w = 0; w < 16u; w++) p2[w] = (int32_t)(100u + w);
            (void)cgracc_target_upload(CGRA_TARGET_BASE, 128u, (uint32_t *)p2, 16u);
            REG64(SEQ_UOP + 0u) = (uint64_t)uop_row(4u);
            REG64(SEQ_UOP + 8u) = (uint64_t)uop_wait();
            REG64(SEQ_UOP + 16u) = (uint64_t)UOP_END;
            __asm__ __volatile__("fence iorw, iorw" ::: "memory");
            chain_run();
            (void)cgracc_target_download(CGRA_TARGET_BASE, 128u, g_got[1], 16u);
            (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);
            for (l = 0; l < 8u; l++) {
                int32_t zr = p2[l], zi = p2[8u + l];
                int32_t wr = w64r[l], wi = w64i[l];
                ez[l] = (zr * wr - zi * wi + 0x4000) >> 15;
                ez[8u + l] = (zr * wi + zi * wr + 0x4000) >> 15;
                if ((int32_t)g_got[1][l] != ez[l]) dD++;
                if ((int32_t)g_got[1][8u + l] != ez[8u + l]) dD++;
            }
            selfdiff = dA + dB + dC + dD;
        }
    }

    chain_program();

    c0 = REG32(0x0100);
    for (b = 0; b < CH_BATCHES; b++) {
        for (s = 0; s < 2u; s++) {
            for (w = 0; w < 64u; w++) { xr[w] = fp_rand(); xi[w] = fp_rand(); }
            golden_symbol(xr, xi, er, ei);
            for (w = 0; w < 64u; w++) { goldr[s][w] = er[w]; goldi[s][w] = ei[w]; }
            for (w = 0; w < 8u; w++) gold_sh[s][w] = g_gold_sh[w];
            for (t = 0; t < 8u; t++) {
                for (w = 0; w < 8u; w++) {
                    inbuf[w] = (uint32_t)xr[8u * w + t];
                    inbuf[8u + w] = (uint32_t)xi[8u * w + t];
                }
                if (cgracc_target_upload(CGRA_TARGET_BASE,
                        (s * 8u + t) * 128u, inbuf, 16u)) cgracc_stub_err++;
            }
        }

        {
            uint32_t q0 = REG32(0x0100);
            chain_run();
            k0c += REG32(0x0100) - q0;
            last_st = REG32(SEQ_BASE);
        }

        {
            uint32_t sw0 = REG32(0x05E0u), sw1 = REG32(0x05E4u);
            uint32_t sw2 = REG32(0x05E8u), sw3 = REG32(0x05ECu);
            uint32_t swv[4];
            swv[0] = sw0; swv[1] = sw1; swv[2] = sw2; swv[3] = sw3;
            for (s = 0; s < 2u; s++)
                for (t = 0; t < 8u; t++) {
                    int8_t got = (int8_t)((swv[s * 2u + t / 4u] >> (8u * (t % 4u))) & 0xFFu);
                    if ((int)got != gold_sh[s][t]) {
                        if (sh_diff == 0) sh_first_bad = s * 8u + t;
                        sh_diff++;
                    }
                }
        }
        for (t = 0; t < 16u; t++)
            if (cgracc_target_download(CGRA_TARGET_BASE, t * 128u, g_got[t], 16u))
                cgracc_stub_err++;
        (void)cgracc_target_dcache_sync(CGRA_TARGET_BASE);

        for (s = 0; s < 2u; s++) {
            for (t = 0; t < 8u; t++) {
                for (w = 0; w < 8u; w++) {
                    uint32_t idx = s * 64u + t * 8u + w;
                    if (g_got[s * 8u + t][w] != (uint32_t)goldr[s][8u * t + w] ||
                        g_got[s * 8u + t][8u + w] != (uint32_t)goldi[s][8u * t + w]) {
                        if (diff == 0) first_bad = idx;
                        diff++;
                    }
                }
            }
        }
    }
    c1 = REG32(0x0100);

    out[2] = diff;
    out[3] = first_bad;
    out[4] = CH_BATCHES;
    out[5] = CH_SYMBOLS;
    out[6] = c1 - c0;
    out[7] = (c1 - c0) / CH_BATCHES;
    out[8] = cgracc_stub_err;
    out[9] = CH_EPI;
    out[10] = k0c;
    out[11] = k0c / CH_BATCHES;
    out[12] = last_st;
    out[13] = selfdiff;
    out[14] = sh_diff;
    out[15] = sh_first_bad;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = CH_EPI;
    return 0;
}
