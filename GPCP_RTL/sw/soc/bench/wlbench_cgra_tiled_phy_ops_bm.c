/* wlbench_cgra_tiled_phy_ops_bm —— FFT8/FIR8 接入真实 PHY 链数据的算子门禁
 *
 * 目的：把新下沉的两个 tiled 块核放回 `wlbench_cgra` 的 CP-OFDM PHY 链路
 * （1 PRB / 1 UE / 1 slot / simplified，与整链 smoke 同配置）产生的真实数据上，
 * 用 host 侧 FP64 参考做数值比对，补齐"块核只在合成随机数上逐字一致，但没有
 * 真实 PHY 业务路径"的缺口。**默认整链 golden/296 字口径不动**：本 bench
 * 不替换 PHY 的参考算术，只消费 wl_bench_prepare/rx 产出的真实数据。
 *
 * 覆盖的两条 PHY 算子路径：
 *   1) FFT：对每个 OFDM 符号的频域 grid（wl_stim.phy.grid，实际 TX→信道→RX
 *      FFT+AWGN 的输出）做 FP64 IFFT 得到时域，再走"两级 8 点 FFT8 块核"
 *      的 64 点固定点 FFT（16 tile，每次调用 16 个 8 块；每 64 点 FFT 2 次
 *      调用），与频域参考逐 bin 比 RMS 相对误差；门限 2e-3。
 *   2) FIR：取 RX 信道估计的 LS 结果（wl_phy_ctx.h_ls），按 PHY 的一阶频域
 *      平滑 [1/4 1/2 1/4]（Q12 系数 1024/2048/1024）经 wl_tslice_fir8 计算，
 *      与 FP64 参考逐子载波比 RMS 相对误差；门限 2e-3。
 *
 * 结果区 24 字（32-bit）：
 *   [0] MAGIC 0x57545048 ("WTPH") [1] schema=1 [2] nwords=24
 *   [3] prepare_rc [4] rx_ok [5] n_fft [6] n_sc [7] n_sym
 *   [8] fft_rel_ppm [9] fft_sym_checked [10] fir_rel_ppm [11] fir_sc_checked
 *   [12] stub_err [13] stub_sat
 *   [14..22] 保留 0
 *   [23] 0x600D
 */
#include <stdint.h>
#include <stddef.h>

#include "wlbench.h"
#include "wl_math.h"

#ifndef WL_CGRA_TILED
#error "wlbench_cgra_tiled_phy_ops_bm 只用于 tiled 构建（WCC_TILED=1）"
#endif

extern void wl_tslice_fft8(int32_t *data);
extern void wl_tslice_fir8(int32_t *data);

#ifdef WL_TOPS_STUBS
extern uint32_t cgracc_stub_err;
extern uint32_t cgracc_stub_sat;
#endif

/* 裸机 freestanding 下 core 可能发射 memcpy/memset（与 wlbench_cgra_bm 同款） */
void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    size_t i;
    for (i = 0; i < n; i++) d[i] = (unsigned char)c;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;
    if (d <= s || d >= s + n) {
        for (i = 0; i < n; i++) d[i] = s[i];
    } else {
        for (i = n; i > 0; i--) d[i - 1] = s[i - 1];
    }
    return dst;
}

#define WTPH_MAGIC 0x57545048u
#define WTPH_EPI   0x600Du
#define WTPH_WORDS 24u
#define WTPH_FFT_REL_MAX_PPM 2000u
#define WTPH_FIR_REL_MAX_PPM 2000u

static wl_state g_state;
static wl_bench_link_stim g_stim;

/* 16 tile × 16 字 FFT8 缓冲；384 字 FIR8 缓冲（16 tile × 24 字） */
static int32_t s_blk[256] __attribute__((aligned(8)));
static int32_t s_blk2[256] __attribute__((aligned(8)));
static int32_t s_fir[384] __attribute__((aligned(8)));

static wl_ph_c s_f[64];
static wl_ph_c s_t[64];
static wl_ph_c s_out[64];
static wl_ph_c s_w64[64];
static wl_ph_c s_blk1_c[8][8];   /* K1[n0][k0] 读回值（double 复） */
static double s_sc2[8];
static double s_fir_re[WL_PHY_MAX_SC];
static double s_fir_im[WL_PHY_MAX_SC];

static int wtph_w64_ready;
static void wtph_init_w64(void)
{
    int k;
    if (wtph_w64_ready) return;
    for (k = 0; k < 64; k++) {
        double si, co;
        wl_sin_cos(-2.0 * WL_PI * (double)k / 64.0, &si, &co);
        s_w64[k].re = co;
        s_w64[k].im = si;
    }
    wtph_w64_ready = 1;
}

static int32_t wtph_rd(double v)
{
    return (int32_t)(v >= 0.0 ? v + 0.5 : v - 0.5);
}

/* 两级 FFT8 的 64 点固定点前向 FFT（输入时域 x，输出自然序 X）。
 * 与 wl_tslice_fft8 的约定：每级 8 点块内部 /8，两级合成整体未归一化；
 * 输入/中间分别自适应缩放到 ±8192（与 FFT8 --outline-bound 一致），
 * 输出按 64/(sc*sc2) 还原。 */
static void cgra_fft64(const wl_ph_c *x, wl_ph_c *out)
{
    int i, n0, n1, k0, k1;
    double maxabs = 0.0, sc;

    wtph_init_w64();
    for (i = 0; i < 64; i++) {
        double a = x[i].re >= 0.0 ? x[i].re : -x[i].re;
        double b = x[i].im >= 0.0 ? x[i].im : -x[i].im;
        if (a > maxabs) maxabs = a;
        if (b > maxabs) maxabs = b;
    }
    if (maxabs <= 0.0) {
        for (i = 0; i < 64; i++) out[i] = x[i];
        return;
    }
    sc = 8192.0 / maxabs;

    for (i = 0; i < 256; i++) s_blk[i] = 0;
    for (n0 = 0; n0 < 8; n0++)
        for (n1 = 0; n1 < 8; n1++) {
            wl_ph_c v = x[n0 + 8 * n1];
            s_blk[n0 * 16 + n1] = wtph_rd(v.re * sc);
            s_blk[n0 * 16 + 8 + n1] = wtph_rd(v.im * sc);
        }
    wl_tslice_fft8(s_blk);
    for (n0 = 0; n0 < 8; n0++)
        for (k0 = 0; k0 < 8; k0++) {
            s_blk1_c[n0][k0].re = (double)s_blk[n0 * 16 + k0];
            s_blk1_c[n0][k0].im = (double)s_blk[n0 * 16 + 8 + k0];
        }

    for (i = 0; i < 256; i++) s_blk2[i] = 0;
    for (k0 = 0; k0 < 8; k0++) {
        double br[8], bi[8], mb = 0.0, sc2;
        for (n0 = 0; n0 < 8; n0++) {
            wl_ph_c z = s_blk1_c[n0][k0];
            wl_ph_c w = s_w64[(n0 * k0) & 63];
            double re = z.re * w.re - z.im * w.im;
            double im = z.re * w.im + z.im * w.re;
            double a = re >= 0.0 ? re : -re;
            double b = im >= 0.0 ? im : -im;
            br[n0] = re; bi[n0] = im;
            if (a > mb) mb = a;
            if (b > mb) mb = b;
        }
        sc2 = (mb > 0.0) ? (8192.0 / mb) : 1.0;
        s_sc2[k0] = sc2;
        for (n0 = 0; n0 < 8; n0++) {
            s_blk2[k0 * 16 + n0] = wtph_rd(br[n0] * sc2);
            s_blk2[k0 * 16 + 8 + n0] = wtph_rd(bi[n0] * sc2);
        }
    }
    wl_tslice_fft8(s_blk2);

    for (k0 = 0; k0 < 8; k0++) {
        double g = 64.0 / (sc * s_sc2[k0]);
        for (k1 = 0; k1 < 8; k1++) {
            wl_ph_c z;
            z.re = (double)s_blk2[k0 * 16 + k1] * g;
            z.im = (double)s_blk2[k0 * 16 + 8 + k1] * g;
            out[k0 + 8 * k1] = z;
        }
    }
}

static void phy_ops_run(uint32_t *out)
{
    wl_config cfg;
    int i, k, sym, t;
    int prepare_rc, rx_ok = 0;
    int n_fft = 0, n_sc = 0, n_sym = 0;
    uint32_t fft_rel_ppm = 0xFFFFFFFFu, fir_rel_ppm = 0xFFFFFFFFu;
    uint32_t fft_sym_checked = 0, fir_sc_checked = 0;
    uint32_t stub_err = 0, stub_sat = 0;
    double fft_err2 = 0.0, fft_ref2 = 0.0;
    double fir_err2 = 0.0, fir_ref2 = 0.0;

    for (i = 0; i < (int)WTPH_WORDS; i++) out[i] = 0;

    /* ---- 与整链 smoke 完全同参的配置 ---- */
    wl_config_default(&cfg);
    cfg.nr_prb = 1;
    cfg.phy.fixed_prb = 1;
    cfg.phy.max_prb = 1;
    cfg.coreset_rb = 1;
    cfg.n_ue = 1;
    cfg.slots = 1;
    cfg.carrier_count = 1;
    cfg.n_cells = 1;
    cfg.channel_model = WL_CH_SIMPLIFIED;
    cfg.phy.ldpc_iter = 1;
    cfg.seed = 1;
    cfg.rbg_size = 1;
    cfg.phy.n_cells = cfg.n_cells;
    cfg.phy.cell_isolation_db = cfg.cell_isolation_db;
    cfg.phy.neighbor_load_pct = cfg.neighbor_load_pct;
    cfg.phy.neighbor_load_var = cfg.neighbor_load_var;
    cfg.phy.slot = 0;

    wl_state_init(&g_state, &cfg);

    g_stim.qm = 2;
    g_stim.snr_db = 20.0;
    g_stim.rate = 0.5;
    g_stim.seed = 1;
    prepare_rc = wl_bench_prepare(&g_state, &cfg, &g_stim);
    n_fft = g_stim.phy.n_fft;
    n_sc = g_stim.phy.n_sc;
    n_sym = g_stim.phy.n_sym;

    /* ---- 路径 1：OFDM 64 点 FFT（FFT8 块核两级分解） ---- */
    for (sym = 0; sym < n_sym && n_fft == 64; sym++) {
        int off = g_stim.phy.off;
        for (k = 0; k < 64; k++) {
            s_f[k].re = 0.0;
            s_f[k].im = 0.0;
        }
        for (i = 0; i < n_sc; i++) s_f[off + i] = g_stim.phy.grid[sym][i];
        for (k = 0; k < 64; k++) s_t[k] = s_f[k];
        wl_phy_fft(s_t, 64, 1);          /* FP64 参考时域 */
        cgra_fft64(s_t, s_out);          /* CGRA 两级 FFT8 */
        for (k = 0; k < 64; k++) {
            double dr = s_out[k].re - s_f[k].re;
            double di = s_out[k].im - s_f[k].im;
            fft_err2 += dr * dr + di * di;
            fft_ref2 += s_f[k].re * s_f[k].re + s_f[k].im * s_f[k].im;
        }
        fft_sym_checked++;
    }
    if (fft_ref2 > 0.0) {
        double rel = wl_sqrt(fft_err2 / fft_ref2);
        fft_rel_ppm = (uint32_t)(rel * 1.0e6 + 0.5);
    }

    /* ---- 完整 RX（真实链路口径）：ACK + 得到 LS 信道估计 h_ls ---- */
    rx_ok = wl_bench_run(&g_state, &cfg, &g_stim) == 1 ? 1 : 0;

    /* ---- 路径 2：信道估计 3 抽头 [1/4 1/2 1/4] 频域平滑（FIR8 核） ---- */
    if (n_sc > 0) {
        double maxabs = 0.0, sc;
        int n_tiles = (n_sc + 7) / 8;
        for (i = 0; i < n_sc; i++) {
            double a = g_state.phy_ctx.h_ls[i].re;
            double b = g_state.phy_ctx.h_ls[i].im;
            if (a < 0.0) a = -a;
            if (b < 0.0) b = -b;
            if (a > maxabs) maxabs = a;
            if (b > maxabs) maxabs = b;
        }
        if (maxabs > 0.0) {
            sc = 8192.0 / maxabs;
            if (n_tiles > 16) n_tiles = 16;
            for (i = 0; i < 384; i++) s_fir[i] = 0;

            /* 实部：每个 tile 8 个输出，窗口 x[j]=h[t*8+j-1]（边界复制） */
            for (t = 0; t < 16; t++)
                for (k = 0; k < 15; k++) {
                    int idx = t * 8 + k - 1;
                    if (idx < 0) idx = 0;
                    if (idx >= n_sc) idx = n_sc - 1;
                    s_fir[t * 24 + k] = wtph_rd(g_state.phy_ctx.h_ls[idx].re * sc);
                }
            for (t = 0; t < 16; t++) {
                s_fir[t * 24 + 15] = 0;
                s_fir[t * 24 + 16] = 1024;
                s_fir[t * 24 + 17] = 2048;
                s_fir[t * 24 + 18] = 1024;
                for (k = 4; k < 8; k++) s_fir[t * 24 + 16 + k] = 0;
            }
            wl_tslice_fir8(s_fir);
            for (i = 0; i < n_sc; i++)
                s_fir_re[i] = (double)s_fir[(i / 8) * 24 + (i % 8)] / sc;

            /* 虚部 */
            for (i = 0; i < 384; i++) s_fir[i] = 0;
            for (t = 0; t < 16; t++)
                for (k = 0; k < 15; k++) {
                    int idx = t * 8 + k - 1;
                    if (idx < 0) idx = 0;
                    if (idx >= n_sc) idx = n_sc - 1;
                    s_fir[t * 24 + k] = wtph_rd(g_state.phy_ctx.h_ls[idx].im * sc);
                }
            for (t = 0; t < 16; t++) {
                s_fir[t * 24 + 15] = 0;
                s_fir[t * 24 + 16] = 1024;
                s_fir[t * 24 + 17] = 2048;
                s_fir[t * 24 + 18] = 1024;
                for (k = 4; k < 8; k++) s_fir[t * 24 + 16 + k] = 0;
            }
            wl_tslice_fir8(s_fir);
            for (i = 0; i < n_sc; i++)
                s_fir_im[i] = (double)s_fir[(i / 8) * 24 + (i % 8)] / sc;

            for (i = 0; i < n_sc; i++) {
                int im1 = i > 0 ? i - 1 : 0;
                int ip1 = i + 1 < n_sc ? i + 1 : n_sc - 1;
                double rr = 0.25 * g_state.phy_ctx.h_ls[im1].re
                          + 0.50 * g_state.phy_ctx.h_ls[i].re
                          + 0.25 * g_state.phy_ctx.h_ls[ip1].re;
                double ri = 0.25 * g_state.phy_ctx.h_ls[im1].im
                          + 0.50 * g_state.phy_ctx.h_ls[i].im
                          + 0.25 * g_state.phy_ctx.h_ls[ip1].im;
                double dr = s_fir_re[i] - rr;
                double di = s_fir_im[i] - ri;
                fir_err2 += dr * dr + di * di;
                fir_ref2 += rr * rr + ri * ri;
            }
            fir_sc_checked = (uint32_t)n_sc;
        }
        if (fir_ref2 > 0.0) {
            double rel = wl_sqrt(fir_err2 / fir_ref2);
            fir_rel_ppm = (uint32_t)(rel * 1.0e6 + 0.5);
        }
    }

#ifdef WL_TOPS_STUBS
    stub_err = cgracc_stub_err;
    stub_sat = cgracc_stub_sat;
#endif

    out[0] = WTPH_MAGIC;
    out[1] = 1u;
    out[2] = WTPH_WORDS;
    out[3] = (uint32_t)prepare_rc;
    out[4] = (uint32_t)rx_ok;
    out[5] = (uint32_t)n_fft;
    out[6] = (uint32_t)n_sc;
    out[7] = (uint32_t)n_sym;
    out[8] = fft_rel_ppm;
    out[9] = fft_sym_checked;
    out[10] = fir_rel_ppm;
    out[11] = fir_sc_checked;
    out[12] = stub_err;
    out[13] = stub_sat;
    out[23] = WTPH_EPI;
}

#define WTPH_RESULT_BASE 0x81E00000u
#define WTPH_EXIT_ADDR   0x40010000u

int main(void)
{
    uint32_t *out = (uint32_t *)WTPH_RESULT_BASE;

    phy_ops_run(out);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)WTPH_EXIT_ADDR = WTPH_EPI;
    return 0;
}
