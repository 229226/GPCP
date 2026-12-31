/* P4.5: tiled CGRA FFT4096 engine (8^4 radix-8 DIF, 16 tiles).
 *
 * Algorithm: 4 radix-8 DIF levels (4096 = 8^4):
 *   level l: L = 4096 >> 3l, M = L/8, groups = 4096/L
 *   group (g, t) = 8 points at complex index g*L + t + j*M (j=0..7)
 *   -> wl_tslice_fft8 (8-pt fixed FFT, 172 cyc, Q14 constants, /8 per call)
 *   -> outputs m=1..7 multiplied by W_L^{m*t} via wl_tslice_cmul16x8_w64hi
 *      (129 cyc, W at spad 32..47, Q15 rounding +16384; m=0 uses (32767,0))
 *   -> scatter back to RAM (in place).
 *
 * Data movement: tiled AGU (cgracc_target_gather_run_lb). Buffers stay in the
 * caller's interleaved RAM array (no CPU transpose):
 *   data lanes 0..15 : spad word l <- RAM word (src_off[l] + x), x = t*TSTEP
 *                      l<8: re of j=l, l>=8: im of j=l-8
 *                      src_off = 2*j*M + (im?1:0), TSTEP=2 (stride one complex)
 *   W lanes 16..31   : wr m=0..7 -> spad 32..39 ; wi m=0..7 -> spad 40..47
 *                      src_off = m*M (+8*M for wi), TSTEP=1
 *   level 3 (M=1)    : groups g0..g0+15 for 16 tiles, TSTEP=16 (8 complex per group)
 *   level 2 (M=8)    : tiles=8 (one group per batch), 64 batches
 * TSTEP is toggled per batch (2 <-> 1) with one 64-bit MMIO write.
 *
 * Cached line caveat: RAM is written by the array/AGU directly; caller's D$
 * is write-through so only invalidation around the call is needed.
 */
#include <stdint.h>

#include "cgracc_target.h"
#include "gpcp_cgra_rt.h"
#include "wl_tiled_fft4096.h"
#include "wl_fft4096_xfer_gen.inc"

#ifndef CGRA_TARGET_BASE
#define CGRA_TARGET_BASE 0x80060000ul
#endif

extern int cgracc_target_gather_run_lb_ready(uintptr_t base, int dir, uint32_t lane_base, uint32_t src_byte);
/* P4.17：同层内同一 kernel 连续调用时，首调用走 *_spad() 完成 owner/常量/IMEM，
 * 之后直接 run_row 省掉每次 owner/IMEM 检查与统计（行为/反馈一致）。 */
extern void wl_tslice_fft8_spad(void);
extern void wl_tslice_fft8_tw_spad(void);
extern void wl_tslice_fft8_b1_spad(void);
extern void wl_tslice_fft8_tw_b1_spad(void);
extern void wl_tslice_fft8_tw_b3_spad(void);

#ifndef WL_FFT4096_XFER_LVLS
#define WL_FFT4096_XFER_LVLS 0xFu   /* bit lvl：该 level 用生成 plan（默认 4 层全开） */
#endif
#define FFT4096_XFER_ON(lvl) (((WL_FFT4096_XFER_LVLS) >> (lvl)) & 1u)

#if defined(WL_FFT4096_XFER)
/* 数据 spair/tburst 落 bank0 word j（re）+ bank1 word j（im）→ 用 b1 布局核 */
#define FFT4096_K_FFT8(lvl)    (FFT4096_XFER_ON(lvl) ? wl_tslice_fft8_b1_spad()    : wl_tslice_fft8_spad())
#define FFT4096_K_FFT8_TW(lvl) ((FFT4096_XFER_ON(lvl) && (lvl) < 3u) \
                                 ? wl_tslice_fft8_tw_b3_spad() \
                                 : (FFT4096_XFER_ON(lvl) ? wl_tslice_fft8_tw_b1_spad() : wl_tslice_fft8_tw_spad()))
/* 后续批次的 run_row：b1 变体在 emitter 中的 IMEM 基址/拍数 */
#define FFT4096_K_ROW_FFT8(lvl)  (FFT4096_XFER_ON(lvl) ? 172u : 0u)
#define FFT4096_K_CYC_FFT8(lvl)  (FFT4096_XFER_ON(lvl) ? 154u : 172u)
#define FFT4096_K_ROW_TW(lvl)    (FFT4096_XFER_ON(lvl) ? 0u : 113u)
#define FFT4096_K_CYC_TW(lvl)    (FFT4096_XFER_ON(lvl) ? 334u : 308u)
#else
#define FFT4096_K_FFT8(lvl)    wl_tslice_fft8_spad()
#define FFT4096_K_FFT8_TW(lvl) wl_tslice_fft8_tw_spad()
#endif

/* level table word-base (32-bit words) inside fft4096_tw.bin (levels 0..2) */
static const uint32_t s_tw_base[3] = { 0u, 16384u, 18432u };

#ifdef WL_FFT4096_PROF
uint32_t g_fft_prof[8];
static inline uint32_t fp_cyc(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#define FP_T0(v) uint32_t v = fp_cyc()
#define FP_ADD(i, v) (g_fft_prof[(i)] += fp_cyc() - (v))
#define FP_CNT()   (g_fft_prof[7]++)
#else
#define FP_T0(v) do { } while (0)
#define FP_ADD(i, v) do { } while (0)
#define FP_CNT() do { } while (0)
#endif

static inline void fft_agu_tstep(uintptr_t base, uint32_t ts)
{
    cgracc_target_gather_tstep(base, ts, 0u);
    /* CVA6 写缓冲可能把这条配置写推迟到 start 之后落地（TSTEP 在 start 时被
     * 锁存进 g_tstep_r，晚到会改掉运行中的步进）——读回强制写先完成。 */
    (void)*(volatile uint32_t *)(base + 0x0410u);
}

static inline void fft_agu_setup(uintptr_t base, uint32_t tiles, uint32_t tstep,
                                 const uint64_t *tab)
{
    cgracc_target_gather_setup_tab(base, 0u, tiles, 16u, tstep, 0u,
                                   128u, 0u, tab, 32u);
    (void)*(volatile uint32_t *)(base + 0x0408u);   /* 排空配置写 */
    (void)*(volatile uint32_t *)(base + 0x0410u);
    (void)*(volatile uint32_t *)(base + 0x0418u);
}

static uint64_t s_lane_tab[32] __attribute__((aligned(8)));
static void fft4096_lanes(uint32_t M);

#if defined(WL_FFT4096_XFER)
/* C4b：数据/W 搬运改用 cgracc.fft4096_xfer 生成的 lane 表 + 每 level 形状。
 * data：L0-L2 spair（8 lanes × tiles beats）、L3 tburst（16 lanes × 8 beats）。 */
static inline void fft4096_setup_lvl(uintptr_t base, uint32_t lvl,
                                     uint32_t M, uint32_t tiles, uint32_t tstep)
{
    const fft4096_xfer_desc_t *d = &fft4096_xfer_desc[lvl];
    if (FFT4096_XFER_ON(lvl)) {
        cgracc_target_gather_load(base, 0u, d->data_tab, d->lanes);
        if (d->w_tab)
            cgracc_target_gather_load(base, 8u, d->w_tab, d->w_lanes);
        cgracc_target_gather_dst(base, 128u, 0u);
    } else {
        fft4096_lanes(M);
        fft_agu_setup(base, tiles, tstep, s_lane_tab);
    }
    (void)*(volatile uint32_t *)(base + 0x0408u);
    (void)*(volatile uint32_t *)(base + 0x0410u);
    (void)*(volatile uint32_t *)(base + 0x0418u);
}

static inline int fft4096_data_run(uintptr_t base, uint32_t lvl, int dir, uint32_t src)
{
    const fft4096_xfer_desc_t *d = &fft4096_xfer_desc[lvl];
    if (!FFT4096_XFER_ON(lvl))
        return cgracc_target_gather_run_lb_ready(base, dir, 0u, src);
    cgracc_target_gather_tiles(base, d->tiles, d->lanes);
    cgracc_target_gather_dst(base, 128u, 0u);
    fft_agu_tstep(base, d->tstep);
    return cgracc_target_gather_run_lb_mode(base, dir, 0u, src, d->ctrl);
}

static inline uint32_t fft4096_w_word_base(uint32_t lvl)
{
#if defined(WL_FFT4096_XFER)
    if (FFT4096_XFER_ON(lvl))
        return fft4096_xfer_desc[lvl].w_base;
#endif
    return s_tw_base[lvl];
}

static inline int fft4096_w_run(uintptr_t base, uint32_t lvl, uint32_t src)
{
    const fft4096_xfer_desc_t *d = &fft4096_xfer_desc[lvl];
    if (!FFT4096_XFER_ON(lvl))
        return cgracc_target_gather_run_lb_ready(base, 0, 16u, src);
    cgracc_target_gather_tiles(base, d->w_tiles, d->w_lanes);
    cgracc_target_gather_dst(base, 128u, 0u);   /* W: lane_dst=8..15 → bank0 8..15 / bank1 72..79 */
    fft_agu_tstep(base, d->w_tstep);
    return cgracc_target_gather_run_lb_mode(base, 0, 8u, src, d->w_ctrl);
}
#else
static inline void fft4096_setup_lvl(uintptr_t base, uint32_t lvl,
                                     uint32_t M, uint32_t tiles, uint32_t tstep)
{
    (void)lvl;
    fft4096_lanes(M);
    fft_agu_setup(base, tiles, tstep, s_lane_tab);
}
static inline int fft4096_data_run(uintptr_t base, uint32_t lvl, int dir, uint32_t src)
{
    (void)lvl;
    return cgracc_target_gather_run_lb_ready(base, dir, 0u, src);
}
static inline int fft4096_w_run(uintptr_t base, uint32_t lvl, uint32_t src)
{
    (void)lvl;
    return cgracc_target_gather_run_lb_ready(base, 0, 16u, src);
}
static inline uint32_t fft4096_w_word_base(uint32_t lvl)
{
    return s_tw_base[lvl];
}
#define FFT4096_K_FFT8(lvl)      wl_tslice_fft8_spad()
#define FFT4096_K_FFT8_TW(lvl)   wl_tslice_fft8_tw_spad()
#define FFT4096_K_ROW_FFT8(lvl)  0u
#define FFT4096_K_CYC_FFT8(lvl)  172u
#define FFT4096_K_ROW_TW(lvl)    113u
#define FFT4096_K_CYC_TW(lvl)    308u
#endif

#ifdef WL_FFT4096_DBG
uint32_t g_fft_dbg_a[16], g_fft_dbg_b[16];
#endif

/* lane entries: e0[15:0]=src_off (RAM word offset), e1[31:16]=dst_off (spad word) */
static void fft4096_lanes(uint32_t M)
{
    uint32_t l, m;
    for (l = 0; l < 16u; l++) {
        uint32_t j = (l < 8u) ? l : (l - 8u);
        uint32_t src = 2u * j * M + ((l >= 8u) ? 1u : 0u);
        s_lane_tab[l] = ((uint64_t)l << 48) | (uint64_t)src;
    }
    for (m = 0; m < 8u; m++) {
        s_lane_tab[16u + m] = ((uint64_t)(16u + m) << 48)
                            | (uint64_t)(m * 2u * M);
        s_lane_tab[24u + m] = ((uint64_t)(24u + m) << 48)
                            | (uint64_t)(16u * M + m * 2u * M);
    }
}

void wl_tiled_fft4096(int32_t *x)
{
    const uintptr_t base = (uintptr_t)CGRA_TARGET_BASE;
    const uint32_t xb = (uint32_t)(uintptr_t)x;
    uint32_t lvl, g, t0;
#ifdef WL_FFT4096_PROF
    FP_T0(t_all);
#endif

    rt_dcache_flush();        /* 调用方 CPU 对 x 的写已直达 RAM（WT），开始前清缓存 */

#ifndef WL_FFT4096_LEVELS
#define WL_FFT4096_LEVELS 4
#endif
#ifndef WL_FFT4096_LVL0
#define WL_FFT4096_LVL0 0
#endif
    for (lvl = (uint32_t)WL_FFT4096_LVL0;
         lvl < (uint32_t)WL_FFT4096_LEVELS && lvl < 4u; lvl++) {
        const uint32_t L = 4096u >> (3u * lvl);
        const uint32_t M = L >> 3;
        const uint32_t groups = 4096u / L;
        const uint32_t tiles = (lvl == 2u) ? 8u : 16u;
        const uint32_t tstep = (lvl == 3u) ? 16u : 2u;

#ifdef WL_FFT4096_PROF
        FP_T0(t_set);
#endif
        fft4096_setup_lvl(base, lvl, M, tiles, tstep);
#ifdef WL_FFT4096_PROF
        FP_ADD(6, t_set);
#endif

        if (lvl == 3u) {
            /* M=1: batch = 16 groups (16 tiles), TSTEP=16, no twiddle */
            int kfirst = 1;
            for (g = 0; g < groups; g += 16u) {
                uint32_t src = xb + 64u * g;   /* byte: word 16*g (8 complex/group) */
                uint32_t h;
#ifdef WL_FFT4096_PROF
                FP_T0(tg);
#endif
                if (fft4096_data_run(base, lvl, 0, src) != 0) {
                    return;
                }
#ifdef WL_FFT4096_PROF
                FP_ADD(1, tg);
                FP_T0(tk);
#endif
                if (kfirst) {
                    FFT4096_K_FFT8(lvl);
                    kfirst = 0;
                } else if (cgracc_target_run_row(base, FFT4096_K_ROW_FFT8(lvl), FFT4096_K_CYC_FFT8(lvl)) != 0) {
                    return;
                }
#ifdef WL_FFT4096_PROF
                FP_ADD(3, tk);
                FP_T0(ts);
#endif
                if (fft4096_data_run(base, lvl, 1, src) != 0) {
                    return;
                }
#ifdef WL_FFT4096_PROF
                FP_ADD(5, ts);
#endif
                FP_CNT();
                h = g; (void)h;
            }
            continue;
        }

        {
        int kfirst = 1;
        if (lvl == 0u) {
        for (g = 0; g < groups; g++) {
            for (t0 = 0; t0 < M; t0 += 16u) {
#ifdef WL_FFT4096_ONEBATCH
                if (lvl == 0u && t0 >= 16u) break;
#endif
                uint32_t src_d = xb + 8u * (g * L + t0);                  /* byte */
                uint32_t src_w = (uint32_t)WL_FFT4096_TW_ADDR
                               + 4u * (fft4096_w_word_base(lvl) + 2u * t0); /* byte */
#ifdef WL_FFT4096_PROF
                FP_T0(tg);
#endif
                if (fft4096_data_run(base, lvl, 0, src_d) != 0) {
                    return;
                }
#ifdef WL_FFT4096_PROF
                FP_ADD(1, tg);
                FP_T0(tw);
#endif
                /* P4.8：W 先 gather 到 spad16..31，再由融合核 fft8+twiddle 一次算完 */
                if (fft4096_w_run(base, lvl, src_w) != 0) {
                    return;
                }
#ifdef WL_FFT4096_PROF
                FP_ADD(2, tw);
                FP_T0(tk);
#endif
                if (kfirst) {
                    FFT4096_K_FFT8_TW(lvl);
                    kfirst = 0;
                } else if (FFT4096_XFER_ON(lvl) && lvl < 3u) {
                    FFT4096_K_FFT8_TW(lvl);   /* b3：行号由 stub 内部管理 */
                } else if (cgracc_target_run_row(base, FFT4096_K_ROW_TW(lvl), FFT4096_K_CYC_TW(lvl)) != 0) {
                    return;
                }
#ifdef WL_FFT4096_DBG
                if (lvl == 0u && g == 0u && t0 == 0u)
                    (void)cgracc_target_download(base, 128u, g_fft_dbg_b, 16);
#endif
#ifdef WL_FFT4096_PROF
                FP_ADD(3, tk);
                FP_T0(ts);
#endif
                if (fft4096_data_run(base, lvl, 1, src_d) != 0) {
                    return;
                }
#ifdef WL_FFT4096_PROF
                FP_ADD(5, ts);
#endif
                FP_CNT();
            }
        }
        } else {
            /* P4.26：lvl1/2 的 W 只依赖 t0（同 t0 下所有 group 相同；lvl2 M=8 仅 t0=0，
             * 64 组共用同一张 W）。按 t0 外层、g 内层，W 每 t0 只 gather 一次常驻
             * spad16..31（fft8_tw 只写 0..15、常量 32..39），g 内层只搬 data。 */
            for (t0 = 0; t0 < M; t0 += 16u) {
                uint32_t src_w = (uint32_t)WL_FFT4096_TW_ADDR
                               + 4u * (fft4096_w_word_base(lvl) + 2u * t0); /* byte */
#ifdef WL_FFT4096_PROF
                FP_T0(tw);
#endif
                if (fft4096_w_run(base, lvl, src_w) != 0) {
                    return;
                }
#ifdef WL_FFT4096_PROF
                FP_ADD(2, tw);
#endif
                for (g = 0; g < groups; g++) {
                    uint32_t src_d = xb + 8u * (g * L + t0);              /* byte */
#ifdef WL_FFT4096_PROF
                    FP_T0(tg);
#endif
                    if (fft4096_data_run(base, lvl, 0, src_d) != 0) {
                        return;
                    }
#ifdef WL_FFT4096_PROF
                    FP_ADD(1, tg);
                    FP_T0(tk);
#endif
                    if (kfirst) {
                        FFT4096_K_FFT8_TW(lvl);
                        kfirst = 0;
                    } else if (FFT4096_XFER_ON(lvl) && lvl < 3u) {
                        FFT4096_K_FFT8_TW(lvl);
                    } else if (cgracc_target_run_row(base, FFT4096_K_ROW_TW(lvl), FFT4096_K_CYC_TW(lvl)) != 0) {
                        return;
                    }
#ifdef WL_FFT4096_PROF
                    FP_ADD(3, tk);
                    FP_T0(ts);
#endif
                    if (fft4096_data_run(base, lvl, 1, src_d) != 0) {
                        return;
                    }
#ifdef WL_FFT4096_PROF
                    FP_ADD(5, ts);
#endif
                    FP_CNT();
                }
            }
        }
        }
    }

    rt_dcache_flush();        /* 阵列/AGU 已直接写 RAM：CPU 读前失效 D$ */
#ifdef WL_FFT4096_PROF
    uint32_t tend = fp_cyc();
    (void)tend;
    g_fft_prof[0] += fp_cyc() - t_all;
#endif
}
