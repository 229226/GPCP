/* P4.6: tiled CGRA FFT256 engine (4x8x8 mixed-radix DIF, 16 tiles).
 *
 * Decomposition (DIF, in-place standard layout):
 *   stage 1: radix-4, L=256, M=64 -> wl_tslice_fft4x2 (2 butterflies/tile).
 *            A tile handles block pair (t=2u, 2u+1); 32 pairs -> 2 batches of
 *            16 tiles (TSTEP=4), twiddle W256^{m*t} via wl_tslice_cmul16x8.
 *            fft4x2 reads spad 16..31 and writes 0..15 (no in-place WAR), so
 *            data gather runs with DSTB=16 while W gather/scatter use DSTB=0.
 *   stage 2: radix-8, L=64, M=8, groups=4 (m0=0..3); per group 8 blocks
 *            (t1=0..7) -> tiles=8, TSTEP=2; fft8 + cmul (W64^{m1*t1}).
 *   stage 3: radix-8, L=8, M=1, 32 blocks of 8 contiguous complex ->
 *            2 batches of 16 tiles (TSTEP=16); fft8 only.
 * Per symbol: 2 + 4 + 2 = 8 batches. All symbols are processed stage-by-stage
 * so kernel/IMEM switches happen only twice per chain call.
 *
 * Output storage is digit-reversed: for natural k = m0 + 4*m1 + 32*q2
 * (m0=k&3, m1=(k>>2)&7, q2=k>>5), the data sits at complex slot
 * 64*m0 + 8*m1 + q2 = wl_fft256_idx(k).
 *
 * Input prescale is folded into stage 1: the data gather reads the raw WiFi
 * TD samples directly (same interleaved word offsets as s_work) and the
 * fft4x2 kernel applies (x+16)>>5 to its 16 inputs before the butterflies
 * (raw TD reaches +-468k, which would wrap tiled 16-bit value storage; after
 * >>5 every stage stays <= ~14.6k).  X ~ (out << 5); measured max |diff| vs
 * CPU fft256 = 72 LSB (rms ~19).
 */
#include <stdint.h>

#include "cgracc_target.h"
#include "gpcp_cgra_rt.h"
#include "wl_tiled_fft256.h"
/* S1.2：stage2 数据 spair / stage3 tburst 的 lane 表与参数由 cgracc.xfer_gen 生成
 * （xfer.plan_pairs 规划）→ 生成物，勿手改；重生成规则见 GPCP_RTL/sw/soc/Makefile。 */
#include "wl_fft256_xfer_gen.inc"

#ifndef CGRA_TARGET_BASE
#define CGRA_TARGET_BASE 0x80060000ul
#endif

extern int cgracc_target_gather_run_lb_ready(uintptr_t base, int dir, uint32_t lane_base, uint32_t src_byte);
extern int cgracc_target_gather_run_lb_mode(uintptr_t base, int dir,
                                            uint32_t lane_base, uint32_t src_byte,
                                            uint32_t ctrl_extra);
extern void wl_tslice_fft8_b1_spad(void);
extern void wl_tslice_fft8_spad(void);
extern void wl_tslice_fft8_tw_spad(void);
extern void wl_tslice_fft8_tw_b1_spad(void);
extern void wl_tslice_cmul16x8_spad(void);
extern void wl_tslice_cmul16x8_b1_spad(void);
extern void wl_tslice_fft4x2_spad(void);
extern void wl_tslice_fft4x2_b1_spad(void);
extern void wl_tslice_fft4x2_b2_spad(void);   /* H-06：a_q/b_q 相邻配对布局 */
extern void wl_tslice_cmul16x8_b2_spad(void);
extern void cgracc_spad_invalidate_keep_imem(void);

#define FFT256_PRESCALE 4
#define FFT256_TW_STAGE2_WORDS 2048u

#ifdef WL_FFT256_PROF
#include "perf.h"
/* g_fft256_prof 索引语义（P4.30 扩 8→20；S1.3 扩 20→24 加 stage3 墙钟）：
 *   时间（rdcycle）：[0] total  [1] init  [2] stage1  [3] stage2  [4] stage3
 *                   [5] flush  [6] stage2 gather+scatter  [7] stage2 kernel
 *   AGU busy（perf_read(PERF_AGU_BUSY) delta，P4.30）：
 *     [8] stage1 总  [9] stage2 总  [10] stage3 总
 *     [11] stage1 data gather   [12] stage1 W gather  [13] stage1 scatter
 *     [14] stage2 W 常驻 gather [15] stage2 data gather [16] stage2 scatter
 *     [17] stage3 gather        [18] stage3 scatter
 *   stage3 墙钟（rdcycle，S1.3）：[19] gather  [20] scatter  [21] kernel
 *   stage1 墙钟（rdcycle，S1.4）：[22] fft4x2 核  [23] cmul 核
 *     [24] AGU run（data+W+scatter）  [25] 配置写+invalidate（tiles/tstep/sync） */
uint32_t g_fft256_prof[26];
static inline uint32_t fft256_cyc(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
static inline uint32_t fft256_agu(void)
{
    return perf_read(PERF_AGU_BUSY);
}
#define FP_T0(v) uint32_t v = fft256_cyc()
#define FP_ADD(i, v) (g_fft256_prof[(i)] += fft256_cyc() - (v))
#define FP_G0(v) uint32_t v = fft256_agu()
#define FP_AGU(i, v) (g_fft256_prof[(i)] += fft256_agu() - (v))
#else
#define FP_T0(v) do { } while (0)
#define FP_ADD(i, v) do { } while (0)
#define FP_G0(v) do { } while (0)
#define FP_AGU(i, v) do { } while (0)
#endif

static int32_t s_work[WL_FFT256_MAX_SYM][512] __attribute__((aligned(8)));
#if !defined(WL_FFT256_S1SPAIR) || !defined(WL_FFT256_S2SPAIR) || \
    !defined(WL_FFT256_TBURST)
static uint64_t s_tab[32] __attribute__((aligned(8)));   /* 仅回退路径（宏关闭）用 */
#endif

static inline void fft256_agu_sync(uintptr_t base)
{
    /* CVA6 写缓冲会把配置写推迟到 run 之后，读回强制排空。 */
    (void)*(volatile uint32_t *)(base + 0x0408u);
    (void)*(volatile uint32_t *)(base + 0x0410u);
    (void)*(volatile uint32_t *)(base + 0x0418u);
}

static inline void fft256_set_dstb(uintptr_t base, uint32_t dstb)
{
    cgracc_target_gather_dst(base, 128u, dstb);
    (void)*(volatile uint32_t *)(base + 0x0418u);
}

#if !defined(WL_FFT256_S1SPAIR) || !defined(WL_FFT256_S2SPAIR) || \
    !defined(WL_FFT256_TBURST)
static void fft256_setup(uintptr_t base, uint32_t tiles, uint32_t tstep,
                         const uint64_t *tab, uint32_t n)
{
    cgracc_target_gather_setup_tab(base, 0u, tiles, 16u, tstep, 0u, 128u, 0u,
                                   tab, n);
    fft256_agu_sync(base);
}
#endif

#if !defined(WL_FFT256_S1SPAIR)
/* stage 1 lanes (radix-4 pair): data words -> spad 0..15 in fft4x2 layout
 *   spad 0..3 A re (RAM 128m+0)   spad 4..7  B re (128m+2)
 *   spad 8..11 A im (128m+1)      spad 12..15 B im (128m+3)
 * W lanes: wr rows m*128 (dst 16+m), wi rows (8+m)*128 (dst 24+m). */
static void fft256_lanes_s1(void)
{
    uint32_t l, m;
    for (l = 0; l < 16u; l++) {
        uint32_t off;
        if (l < 4u)
            off = 128u * l;              /* A re */
        else if (l < 8u)
            off = 128u * (l - 4u) + 2u;  /* B re */
        else if (l < 12u)
            off = 128u * (l - 8u) + 1u;  /* A im */
        else
            off = 128u * (l - 12u) + 3u; /* B im */
        s_tab[l] = ((uint64_t)l << 48) | (uint64_t)off;
    }
    for (m = 0; m < 8u; m++) {
        s_tab[16u + m] = ((uint64_t)(16u + m) << 48) | (uint64_t)(m * 128u);
        s_tab[24u + m] = ((uint64_t)(24u + m) << 48)
                       | (uint64_t)((8u + m) * 128u);
    }
}
#endif

#if !defined(WL_FFT256_S2SPAIR) || !defined(WL_FFT256_TBURST)
/* radix-8 stage lanes: data 0..15 (re j=0..7 at spad 0..7, im at 8..15),
 * W lanes 16..23 (wr -> spad 16..23) / 24..31 (wi -> spad 24..31).
 * dim = rows-per-wr-block (8 for stage 2; with_w=0 for stage 3). */
static void fft256_lanes_r8(uint32_t M, int with_w, uint32_t dim)
{
    uint32_t l, m;
    for (l = 0; l < 16u; l++) {
        uint32_t j = (l < 8u) ? l : (l - 8u);
        uint32_t src = 2u * j * M + ((l >= 8u) ? 1u : 0u);
        s_tab[l] = ((uint64_t)l << 48) | (uint64_t)src;
    }
    for (m = 0; m < 8u; m++) {
        if (with_w) {
            s_tab[16u + m] = ((uint64_t)(16u + m) << 48)
                           | (uint64_t)(m * 2u * M);
            s_tab[24u + m] = ((uint64_t)(24u + m) << 48)
                           | (uint64_t)(dim * 2u * M + m * 2u * M);
        } else {
            s_tab[16u + m] = 0;
            s_tab[24u + m] = 0;
        }
    }
}
#endif


void wl_tiled_fft256_chain(const int32_t *td, int td_stride_words,
                           int td_off_words, int nsym, int32_t *out)
{
    const uintptr_t base = (uintptr_t)CGRA_TARGET_BASE;
    const uint32_t tw = (uint32_t)WL_FFT256_TW_ADDR;
    uint32_t s, g, b;

    if (nsym <= 0)
        return;
    if (nsym > WL_FFT256_MAX_SYM)
        nsym = WL_FFT256_MAX_SYM;

    FP_T0(t_all);
    FP_ADD(1, t_all);
    /* ---- stage 1: radix-4 (fft4x2) + W256, 2 batches/symbol, TSTEP=4 ---- */
    FP_T0(t_s1);
    FP_G0(g_s1);
#if defined(WL_FFT256_S1SPAIR)
    /* C3：stage1 三搬全 spair/双 bank（编译器布局协同）。data/W 各 8 lanes×16 beats
     * （原 16 lanes×16 tiles 单拍 4B 的 1/16 事务数）；scatter 仍 16 lanes 单拍
     * （RAM 平面布局不变），dst 改为 re/im 双 bank。
     * S1.3：三搬合并表（data@0..7 + W@8..15 + scatter@16..31）与参数宏由
     * cgracc.xfer_gen 生成（wl_fft256_xfer_gen.inc），不再手写。 */
    cgracc_target_gather_setup_tab(base, 0u, WL_FFT256_S1_DATA_TILES,
                                   WL_FFT256_S1_DATA_LANES,
                                   WL_FFT256_S1_DATA_TSTEP, 0u, 128u, 0u,
                                   wl_fft256_s1_tab, WL_FFT256_S1_TAB_N);
#if defined(WL_FFT256_S1SCT)
    /* H-06：scatter 改 tburst（16 lanes × 2 beats，dstbase=8+2q）——把生成表
     * 装到 lane 16..31（覆盖旧单拍 scatter 的 16 项），dstbase 逐 q 设。 */
    cgracc_target_gather_load(base, WL_FFT256_S1SCT_LANE_BASE,
                              wl_fft256_s1sct_tab, WL_FFT256_S1SCT_N);
#endif
    fft256_agu_sync(base);
    for (s = 0; s < (uint32_t)nsym; s++) {
        uint32_t *ws = (uint32_t *)&s_work[s][0];
        const int32_t *tds = td + (int)(s * (uint32_t)td_stride_words)
                                + td_off_words;
        for (b = 0; b < 2u; b++) {
            uint32_t sw = (uint32_t)(uintptr_t)(ws + 64u * b);
            /* data/W：8 lanes（spair，beat=tile），tstep 不参与地址 */
            { FP_T0(t_c1);
              cgracc_target_gather_tiles(base, WL_FFT256_S1_DATA_TILES,
                                         WL_FFT256_S1_DATA_LANES);
              cgracc_target_gather_tstep(base, WL_FFT256_S1_DATA_TSTEP, 0u);
              FP_ADD(25, t_c1); }
            { FP_T0(t_w1); FP_G0(ga1);
              cgracc_target_gather_run_lb_mode(base, 0,
                  WL_FFT256_S1_DATA_LANE_BASE,
                  (uint32_t)(uintptr_t)(tds + 256u * b),
                  WL_FFT256_S1_DATA_CTRL);
              FP_AGU(11, ga1); FP_ADD(24, t_w1); }
            { FP_T0(t_k1a);
#if defined(WL_FFT256_S1SCT)
              wl_tslice_fft4x2_b2_spad();
#else
              wl_tslice_fft4x2_b1_spad();
#endif
              FP_ADD(22, t_k1a); }
            { FP_T0(t_c2); cgracc_spad_invalidate_keep_imem(); FP_ADD(25, t_c2); }
            { FP_T0(t_w2); FP_G0(gw1);
              cgracc_target_gather_run_lb_mode(base, 0,
                  WL_FFT256_S1_W_LANE_BASE,
                  (uint32_t)(uintptr_t)((const uint32_t *)tw + 2560u + 32u * b),
                  WL_FFT256_S1_W_CTRL);
              FP_AGU(12, gw1); FP_ADD(24, t_w2); }
            { FP_T0(t_k1c);
#if defined(WL_FFT256_S1SCT)
              wl_tslice_cmul16x8_b2_spad();
#else
              wl_tslice_cmul16x8_b1_spad();
#endif
              FP_ADD(23, t_k1c); }
#if defined(WL_FFT256_S1SCT)
            /* H-06 scatter：4 个平面 q × tburst（16 lanes × 2 beats）——
             * 每 run 写 s_work[128q+64b+4t .. +3]（a_q,b_q 两对 8B）；SPAD 读
             * 布局 b2（a_q 在 bank0/1 word 8+2q、b_q 在 8+2q+1），dstbase=8+2q。 */
            {
              uint32_t q;
              for (q = 0; q < 4u; q++) {
                fft256_set_dstb(base, WL_FFT256_S1SCT_DSTB0 +
                                       WL_FFT256_S1SCT_DSTB_STEP * q);
                { FP_T0(t_c3);
                  cgracc_target_gather_tiles(base, WL_FFT256_S1SCT_TILES,
                                             WL_FFT256_S1SCT_LANES);
                  cgracc_target_gather_tstep(base, WL_FFT256_S1SCT_TSTEP, 0u);
                  FP_ADD(25, t_c3); }
                { FP_T0(t_w3); FP_G0(gs1);
                  cgracc_target_gather_run_lb_mode(base, 1,
                      WL_FFT256_S1SCT_LANE_BASE,
                      (uint32_t)(uintptr_t)(ws + 128u * q + 64u * b),
                      WL_FFT256_S1SCT_CTRL);
                  FP_AGU(13, gs1); FP_ADD(24, t_w3); }
              }
              /* 复位 dstbase=0：下一批 data/W spair 写 word lane_dst(0..7) 依赖
               * dstbase=0（否则仍带上一 q 的 14，写偏）。 */
              fft256_set_dstb(base, 0u);
            }
#else
            /* scatter：16 lanes 单拍（TSTEP=4），dst 改为 re/im 双 bank */
            { FP_T0(t_c3);
              cgracc_target_gather_tiles(base, WL_FFT256_S1_SCATTER_TILES,
                                         WL_FFT256_S1_SCATTER_LANES);
              cgracc_target_gather_tstep(base, WL_FFT256_S1_SCATTER_TSTEP, 0u);
              FP_ADD(25, t_c3); }
            { FP_T0(t_w3); FP_G0(gs1);
              cgracc_target_gather_run_lb_ready(base, 1,
                  WL_FFT256_S1_SCATTER_LANE_BASE, sw);
              FP_AGU(13, gs1); FP_ADD(24, t_w3); }
#endif
        }
    }
#else
    fft256_lanes_s1();
    fft256_setup(base, 16u, 4u, s_tab, 32u);
    for (s = 0; s < (uint32_t)nsym; s++) {
        uint32_t *ws = (uint32_t *)&s_work[s][0];
        const int32_t *tds = td + (int)(s * (uint32_t)td_stride_words)
                                + td_off_words;
        for (b = 0; b < 2u; b++) {
            uint32_t sw = (uint32_t)(uintptr_t)(ws + 64u * b);
            uint32_t st = (uint32_t)(uintptr_t)(tds + 64u * b);
            /* 输入（原始 TD）放 spad 16..31（DSTB=16），fft4x2 核内预缩并输出 spad 0..15 */
            fft256_set_dstb(base, 16u);
            { FP_G0(ga1); cgracc_target_gather_run_lb_ready(base, 0, 0u, st);
              FP_AGU(11, ga1); }
            wl_tslice_fft4x2_spad();
            /* fft4x2 的 spill 紧贴数据区末尾（32..），会盖掉 cmul 常驻常量
             * 32..37；失效 spad owner（保留 IMEM）让 cmul 重传常量。 */
            cgracc_spad_invalidate_keep_imem();
            fft256_set_dstb(base, 0u);
            { FP_G0(gw1);
              cgracc_target_gather_run_lb_ready(base, 0, 16u, tw + 4u * 64u * b);
              FP_AGU(12, gw1); }
            wl_tslice_cmul16x8_spad();
            { FP_G0(gs1); cgracc_target_gather_run_lb_ready(base, 1, 0u, sw);
              FP_AGU(13, gs1); }
        }
    }
#endif

    FP_ADD(2, t_s1);
    FP_AGU(8, g_s1);
    /* ---- stage 2: radix-8 on each m0 block (L=64, M=8), tiles=8, TSTEP=2 ---- */
    FP_T0(t_s2);
    FP_G0(g_s2);
#if defined(WL_FFT256_S2SPAIR)
    /* P4.74 编译器优先 C2：stage2 数据搬运由 cgracc.xfer 规划为 spair
     * （CTRL[13]|CTRL[19]）：8 lanes（复数 j=0..7，lane 表 off=16j、dst_off=j），
     * 每 lane 一笔 8-beat 8B INCR burst（beat = tile 0..7）：低/高 32 位分别
     * 写/读 tile 的 bank0/bank1 word j → fft8_tw_b1 布局（re @ 0..7、im @
     * SPAD 64..71；W 常驻 16..31 不动）。原路径每批 128 笔单拍 ×2 方向。
     * S1.3：W 常驻表/参数也由 cgracc.xfer_gen 生成（wl_fft256_s2_w_tab）。 */
    /* P4.15：stage2 的 W 因子只依赖 tile t（8 个），与 group g / 符号 s 无关；
     * 在 spad16..31 常驻一次即可（常量在 72..79）。 */
    cgracc_target_gather_setup_tab(base, 0u, WL_FFT256_S2_W_TILES,
                                   WL_FFT256_S2_W_LANES, WL_FFT256_S2_W_TSTEP,
                                   0u, 128u, 0u, wl_fft256_s2_w_tab,
                                   WL_FFT256_S2_W_N);
    fft256_agu_sync(base);
    {
        FP_T0(t_g2);
        { FP_G0(gw2);
          cgracc_target_gather_run_lb_ready(base, 0, WL_FFT256_S2_W_LANE_BASE,
                                    tw + 4u * FFT256_TW_STAGE2_WORDS);
          FP_AGU(14, gw2); }
        FP_ADD(6, t_g2);
    }
    {
        int kfirst = 1;
        /* S1.2：数据 spair 的表/参数由 cgracc.xfer_gen 生成（wl_fft256_xfer_gen.inc），
         * 与 P4.74 手写表逐项一致（lane j: off=16j, dst=j；ctrl=CTRL[13]|CTRL[19]）。 */
        cgracc_target_gather_setup_tab(base, 0u, WL_FFT256_S2_SPAIR_TILES,
                                       WL_FFT256_S2_SPAIR_LANES,
                                       WL_FFT256_S2_SPAIR_TSTEP, 0u, 128u, 0u,
                                       wl_fft256_s2_spair_tab,
                                       WL_FFT256_S2_SPAIR_N);
        fft256_agu_sync(base);
        for (s = 0; s < (uint32_t)nsym; s++) {
            uint32_t *ws = (uint32_t *)&s_work[s][0];
            for (g = 0; g < 4u; g++) {
                uint32_t sw = (uint32_t)(uintptr_t)(ws + 128u * g);
                { FP_T0(t_g); FP_G0(ga2);
                  cgracc_target_gather_run_lb_mode(base, 0, 0u, sw,
                                                   WL_FFT256_S2_SPAIR_CTRL);
                  FP_AGU(15, ga2); FP_ADD(6, t_g); }
                { FP_T0(t_k);
                  if (kfirst) { wl_tslice_fft8_tw_b1_spad(); kfirst = 0; }
                  else if (cgracc_target_run_row(base, 0u, 334u) != 0) return;
                  FP_ADD(7, t_k); }
                { FP_T0(t_g3); FP_G0(gs2);
                  cgracc_target_gather_run_lb_mode(base, 1, 0u, sw,
                                                   WL_FFT256_S2_SPAIR_CTRL);
                  FP_AGU(16, gs2); FP_ADD(6, t_g3); }
            }
        }
    }
#else
    fft256_lanes_r8(8u, 1, 8u);
    fft256_setup(base, 8u, 2u, s_tab, 32u);
    /* P4.15：stage2 的 W 因子只依赖 tile t（8 个），与 group g / 符号 s 无关；
     * 在 spad16..31 常驻一次即可（fft8_tw 只读 16..31、只写 0..15，常量在
     * 32..39），省去 28 批重复 W gather。 */
    {
        FP_T0(t_g2);
        { FP_G0(gw2);
          cgracc_target_gather_run_lb_ready(base, 0, 16u,
                                    tw + 4u * FFT256_TW_STAGE2_WORDS);
          FP_AGU(14, gw2); }
        FP_ADD(6, t_g2);
    }
    {
        int kfirst = 1;
        for (s = 0; s < (uint32_t)nsym; s++) {
            uint32_t *ws = (uint32_t *)&s_work[s][0];
            for (g = 0; g < 4u; g++) {
                uint32_t sw = (uint32_t)(uintptr_t)(ws + 128u * g);
                { FP_T0(t_g); FP_G0(ga2);
                  cgracc_target_gather_run_lb_ready(base, 0, 0u, sw);
                  FP_AGU(15, ga2); FP_ADD(6, t_g); }
                { FP_T0(t_k);
                  if (kfirst) { wl_tslice_fft8_tw_spad(); kfirst = 0; }
                  else if (cgracc_target_run_row(base, 113u, 308u) != 0) return;
                  FP_ADD(7, t_k); }
                { FP_T0(t_g3); FP_G0(gs2);
                  cgracc_target_gather_run_lb_ready(base, 1, 0u, sw);
                  FP_AGU(16, gs2); FP_ADD(6, t_g3); }
            }
        }
    }
#endif

    FP_ADD(3, t_s2);
    FP_AGU(9, g_s2);
    /* ---- stage 3: radix-8, L=8, M=1, 32 blocks -> 2 batches, TSTEP=16 ---- */
    FP_T0(t_s3);
    FP_G0(g_s3);
#ifdef WL_FFT256_TBURST
    /* P4.70b stage3（tburst，CTRL[13]|CTRL[20]）：lane = tile、beat = 复数序。
     * s_work 每 tile 占连续 16 字（64B 块）：word 16t+2j = re、16t+2j+1 = im
     * （旧 gather 的 src=2j+im 与 tstep=16 即此布局）。tburst gather：lane t
     * 源 off=16t，每 lane 一笔 8-beat 8B INCR burst（beat j = 复数 j），beat j
     * 低/高 32 位分别写 tile t 的 bank0/bank1 word j → 即 fft8_b1 布局
     * （re @ word 0..7、im @ 逻辑 word 64..71 = bank1 word 0..7）。
     * 输出同样每 tile 连续 16 字：tburst scatter lane t 读本 tile 的
     * bank0/bank1 word j 拼 8B，写回 out 的 word 16t+2j(+1)；gather/scatter
     * 共用同一 lane 表与形状（tstep=8 = 每 lane beat 数）。 */
    {
        int kfirst = 1;
        /* S1.2：tburst 的表/参数由 cgracc.xfer_gen 生成（lane t: off=16t；
         * ctrl=CTRL[13]|CTRL[20]；gather/scatter 共用同一表与形状）。 */
        cgracc_target_gather_setup_tab(base, 0u, WL_FFT256_S3_TBURST_TILES,
                                       WL_FFT256_S3_TBURST_LANES,
                                       WL_FFT256_S3_TBURST_TSTEP, 0u, 128u, 0u,
                                       wl_fft256_s3_tburst_tab,
                                       WL_FFT256_S3_TBURST_N);
        fft256_agu_sync(base);
        for (s = 0; s < (uint32_t)nsym; s++) {
            uint32_t *ws = (uint32_t *)&s_work[s][0];
            uint32_t *os = (uint32_t *)(out + 512 * (int)s);
            for (b = 0; b < 2u; b++) {
                { FP_T0(t_d3w); FP_G0(gd3);
                  cgracc_target_gather_run_lb_mode(base, 0, 0u,
                                            (uint32_t)(uintptr_t)(ws + 256u * b),
                                            WL_FFT256_S3_TBURST_CTRL);
                  FP_AGU(17, gd3); FP_ADD(19, t_d3w); }
                { FP_T0(t_k3w);
                  if (kfirst) { wl_tslice_fft8_b1_spad(); kfirst = 0; }
                  else if (cgracc_target_run_row(base, 172u, 154u) != 0) return;
                  FP_ADD(21, t_k3w); }
                { FP_T0(t_s3w); FP_G0(gs3);
                  cgracc_target_gather_run_lb_mode(base, 1, 0u,
                                            (uint32_t)(uintptr_t)(os + 256u * b),
                                            WL_FFT256_S3_TBURST_CTRL);
                  FP_AGU(18, gs3); FP_ADD(20, t_s3w); }
            }
        }
    }
#else
    fft256_lanes_r8(1u, 0, 0u);
    fft256_setup(base, 16u, 16u, s_tab, 32u);
    {
        int kfirst = 1;
        for (s = 0; s < (uint32_t)nsym; s++) {
            uint32_t *ws = (uint32_t *)&s_work[s][0];
            uint32_t *os = (uint32_t *)(out + 512 * (int)s);
            for (b = 0; b < 2u; b++) {
                { FP_G0(gd3);
                  cgracc_target_gather_run_lb_ready(base, 0, 0u,
                                            (uint32_t)(uintptr_t)(ws + 256u * b));
                  FP_AGU(17, gd3); }
                if (kfirst) { wl_tslice_fft8_spad(); kfirst = 0; }
                else if (cgracc_target_run_row(base, 0u, 172u) != 0) return;
                { FP_G0(gs3);
                  cgracc_target_gather_run_lb_ready(base, 1, 0u,
                                            (uint32_t)(uintptr_t)(os + 256u * b));
                  FP_AGU(18, gs3); }
            }
        }
    }
#endif

    FP_ADD(4, t_s3);
    FP_AGU(10, g_s3);
    FP_T0(t_fl);
    rt_dcache_flush();
    FP_ADD(5, t_fl);
#ifdef WL_FFT256_PROF
    g_fft256_prof[0] += fft256_cyc() - t_all;
#endif
}
