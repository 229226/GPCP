/* P4.6: tiled CGRA K=7 Viterbi driver on wl_tslice_viterbi_acs.
 *
 * State relabeling: CPU reference uses ns = ((s<<1)|u) & 63 with
 *   c0 = parity(reg & 0x5B), c1 = parity(reg & 0x79). Under s' = bitrev6(s)
 * the transition becomes s' = (u<<5) | (s'>>1), which is exactly the kernel's
 * shift-right convention: for target state st = 4*t+k, predecessors are
 *   p0 = (st & 31) << 1,  p1 = p0 | 1,  input bit b = st >> 5.
 * The kernel takes the 4-bit trellis flags per state from data[10]:
 *   bit4k+0 = O0[p0][b], bit4k+1 = O1[p0][b], bit4k+2 = O0[p1][b], bit4k+3 = O1[p1][b]
 * which the host precomputes once (code is time-invariant).
 *
 * Data flow per step (s_vwork int32 words):
 *   [0..127]   pm2 = pm[0..63] || pm[0..63]  (scatter writes both copies)
 *   [128..249] l0/l1 adjacent pairs at 128 + 8*t, 129 + 8*t (64-bit store)
 *   [384..511] flags copies at 384 + 8*t  (written once per call)
 *   [512 + n*64 + 4*t] decision words of step n, tile t
 * Gather (lanes 0..15, TSTEP=8, MOD=0): tile t reads pm2[8t..8t+7] (lanes 0..7),
 *   l0 (lane 8, off 128), l1 (lane 9, off 256), flags (lane 10, off 384).
 * Scatter (lanes 16..31, TSTEP=4): lanes 16..19 write spad 11..14 (npm k=0..3)
 *   to pm[4t+k]; lanes 20..23 with shift=64 write the mirrored copy; lane 24
 *   writes spad 15 (dec) to 512 + n*64 + 4t (shift set per step); lanes 25..31
 *   are harmless scratch writes. TSTEP toggles 8 <-> 4 each step (write+readback
 *   to drain the CVA6 write buffer), hence no per-step D$ flush is needed:
 *   unique dec slots are only read after the final rt_dcache_flush().
 */
#include <stdint.h>

#include "cgracc_target.h"
#include "gpcp_cgra_rt.h"
#include "wl_tiled_viterbi.h"

#ifndef CGRA_TARGET_BASE
#define CGRA_TARGET_BASE 0x80060000ul
#endif

extern void wl_tslice_viterbi_acs_spad(void);
/* S3.1：tiled 运行时的阵列异步/等待原语（cgracc_target.c；非 hostgen 的 page 版接口） */
extern int cgracc_target_run_row_async(uintptr_t base, uint32_t row, uint32_t cycles);
extern int cgracc_target_array_wait(uintptr_t base);


#define VIT_NEG        (-(1 << 29))
#define VIT_MAX_STEPS  48
#define VWORK_WORDS    (512 + VIT_MAX_STEPS * 64)

static int32_t s_vwork[VWORK_WORDS] __attribute__((aligned(8)));
static uint64_t s_tab[32] __attribute__((aligned(8)));
static uint32_t s_flags[16];
static int s_flags_ready;

#if defined(WL_VIT_XFER)
/* C5（CB-06 非 pair 分支）：搬运/布局由 cgracc.viterbi_xfer + cgracc.layout 生成。
 * gather 改 tburst（pm+llr 12 字块，16 lanes × 5 beats）、npm/dec/flags 维持单拍
 * （npm 落独立槽 bank0 word 6..9，零 WAR；H-06 后可升级 burst）。 */
#include "wl_viterbi_xfer_gen.inc"
extern void wl_tslice_viterbi_acs_b1_spad(void);
/* b1 核 IMEM 行号/拍数取自 emit 产物（cgracc/build/wb_cgra_tiled/host_stubs.c 中
 * wl_tslice_viterbi_acs_b1_spad 的 run_row 参数）；重 emit 若行号变化需同步。 */
#define VITX_B1_ROW   0u
#define VITX_B1_CYC   334u
/* lane 表布局：0..15 gather（tburst）、16..19 npm、20 dec（每拍 patch）、21 flags */
#define VITX_LANE_NPM   16u
#define VITX_LANE_DEC   20u
#define VITX_LANE_FLAGS 21u
#define VITX_LANE_LLR   22u

static void vit_xfer_setup(uintptr_t base)
{
    uint32_t b;
    cgracc_target_gather_tstep(base, VITX_G_TSTEP, 0u);
    cgracc_target_gather_dst(base, 128u, 0u);
    cgracc_target_gather_load(base, 0u, vitx_gather_tab, 16u);
    cgracc_target_gather_load(base, VITX_LANE_NPM, vitx_npm_tab, 4u);
    cgracc_target_gather_load(base, VITX_LANE_DEC, vitx_dec_tab, 1u);
    cgracc_target_gather_load(base, VITX_LANE_FLAGS, vitx_flags_tab, 1u);
#if defined(WL_VIT_LLR_SP)
    /* H-06：llr 改 spair（1 lane × 16 beats；lane 表 1 项，读连续 128..159 字） */
    cgracc_target_gather_load(base, VITX_LANE_LLR, vitx_llr_sp_tab, 1u);
    for (b = 0; b < 16u; b++)
        ((uint64_t *)s_vwork)[VITX_LLR_U64(b)] = 0ull;
#else
    cgracc_target_gather_load(base, VITX_LANE_LLR, vitx_llr_tab, 2u);
    for (b = 0; b < 16u; b++)
        ((uint64_t *)s_vwork)[VITX_LLR_U64_OLD(b)] = 0ull;
#endif
    (void)*(volatile uint32_t *)(base + 0x0408u);
    (void)*(volatile uint32_t *)(base + 0x0410u);
    (void)*(volatile uint32_t *)(base + 0x0418u);
}

/* 每拍 CPU prep：llr 对写 16 个 tile 槽（H-06 连续布局 128+2t；回退 128+8t）*/
static inline void vit_xfer_llr(uintptr_t base, int32_t l0, int32_t l1)
{
    uint32_t t;
    uint64_t w = ((uint64_t)(uint32_t)l1 << 32) | (uint64_t)(uint32_t)l0;
    (void)base;
    for (t = 0; t < 16; t++)
#if defined(WL_VIT_LLR_SP)
        ((uint64_t *)s_vwork)[VITX_LLR_U64(t)] = w;
#else
        ((uint64_t *)s_vwork)[VITX_LLR_U64_OLD(t)] = w;
#endif
}

/* 每拍 llr gather run：spair 1 lane × 16 beats（H-06）或旧 2 lanes × 16 tiles 单拍 */
static inline void vit_xfer_llr_run(uintptr_t base)
{
#if defined(WL_VIT_LLR_SP)
    cgracc_target_gather_tiles(base, VITX_LLR_SP_TILES, VITX_LLR_SP_LANES);
    cgracc_target_gather_tstep(base, VITX_LLR_SP_TSTEP, 0u);
    (void)cgracc_target_gather_run_lb_mode(base, 0, VITX_LANE_LLR,
                                           (uint32_t)(uintptr_t)s_vwork,
                                           VITX_LLR_SP_CTRL);
#else
    cgracc_target_gather_tiles(base, VITX_LLR_TILES, VITX_LLR_LANES);
    cgracc_target_gather_tstep(base, VITX_LLR_TSTEP, 0u);
    (void)cgracc_target_gather_run_lb_mode(base, 0, VITX_LANE_LLR,
                                           (uint32_t)(uintptr_t)s_vwork, 0u);
#endif
}

/* 每拍 dec 槽 lane patch：src_off = 判决槽基址 512+64n（写 0x0420 后读回排空）*/
static inline void vit_xfer_dec_patch(uintptr_t base, uint32_t n)
{
    uint64_t de = ((uint64_t)VITX_DEC_WORD << 48)
                | (uint64_t)(512u + 64u * n);
    cgracc_target_gather_load(base, VITX_LANE_DEC, &de, 1u);
    (void)*(volatile uint32_t *)(base + 0x0420u + VITX_LANE_DEC * 8u);
    (void)*(volatile uint32_t *)(base + 0x0420u + VITX_LANE_DEC * 8u + 4u);
}
#endif /* WL_VIT_XFER */

static int v_parity(uint32_t x)
{
    x ^= x >> 4;
    x ^= x >> 2;
    x ^= x >> 1;
    return (int)(x & 1u);
}

static uint32_t v_rev6(uint32_t x)
{
    uint32_t r = 0;
    int i;
    for (i = 0; i < 6; i++) {
        r = (r << 1) | (x & 1u);
        x >>= 1;
    }
    return r;
}

static void vit_build_flags(void)
{
    uint32_t t, k;
    for (t = 0; t < 16u; t++) {
        uint32_t word = 0;
        for (k = 0; k < 4u; k++) {
            uint32_t st = 4u * t + k;
            uint32_t b = st >> 5;
            uint32_t p0 = (st & 31u) << 1;
            uint32_t p1 = p0 | 1u;
            uint32_t f = 0, j;
            for (j = 0; j < 2u; j++) {
                uint32_t p = j ? p1 : p0;
                uint32_t s = v_rev6(p);
                uint32_t reg = (s << 1) | b;
                uint32_t c0 = (uint32_t)v_parity(reg & 0x5Bu);
                uint32_t c1 = (uint32_t)v_parity(reg & 0x79u);
                f |= (c0 << (2u * j)) | (c1 << (2u * j + 1u));
            }
            word |= f << (4u * k);
        }
        s_flags[t] = word;
    }
    s_flags_ready = 1;
}

static void vit_setup(uintptr_t base)
{
    uint32_t l;
    for (l = 0; l < 16u; l++) {
        uint32_t so;
        if (l < 8u)
            so = l;
        else if (l == 8u)
            so = 128u;
        else if (l == 9u)
            so = 129u;
        else if (l == 10u)
            so = 384u;
        else
            so = 0u;
        s_tab[l] = ((uint64_t)l << 48) | (uint64_t)so;
    }
    for (l = 0; l < 4u; l++) {
        /* pm natural copy: spad 11+l -> RAM l + 4t */
        s_tab[16u + l] = ((uint64_t)(11u + l) << 48) | (uint64_t)l;
        /* mirrored copy at +64 words (shift=64) */
        s_tab[20u + l] = ((uint64_t)(11u + l) << 48)
                       | ((uint64_t)64u << 32) | (uint64_t)l;
    }
    s_tab[24] = ((uint64_t)15u << 48);   /* dec; shift patched per step */
    /* P4.15b：scatter 与 gather 共用 shape lanes=11（16..26）。25/26 置 const
     * lane → scatter 读侧跳过（不发 AXI 写），gather 只用 lanes0..10 不涉及。 */
    for (l = 25u; l < 32u; l++)
        s_tab[l] = 1ULL << 31;   /* e0 bit31=const，scatter 直接跳过 */
    cgracc_target_gather_setup_tab(base, 0u, 16u, 10u, 8u, 0u, 128u, 0u,
                                   s_tab, 32u);
    (void)*(volatile uint32_t *)(base + 0x0408u);
    (void)*(volatile uint32_t *)(base + 0x0410u);
    (void)*(volatile uint32_t *)(base + 0x0418u);
}

static inline void vit_tstep(uintptr_t base, uint32_t ts)
{
    cgracc_target_gather_tstep(base, ts, 0u);
    (void)*(volatile uint32_t *)(base + 0x0410u);
}

static inline void vit_shape(uintptr_t base, uint32_t tiles, uint32_t lanes)
{
    cgracc_target_gather_tiles(base, tiles, lanes);
    (void)*(volatile uint32_t *)(base + 0x0408u);
}

/* P4.15b：0x0520 packed start（SRC 高半 + TSTEP[31:16] + MOD[15] + lane_base[11:6]
 * + dir[1] + start[0]），shape 常驻 (tiles=16, lanes=11) 不再每步切；AGU 空闲
 * 由上一笔 run 完成保证，省掉 busy 预轮询与 tstep/shape 配置写读回。 */
static inline int vit_run_packed(uintptr_t base, int dir, uint32_t lane_base,
                                 uint32_t src_byte, uint32_t tstep)
{
    uint32_t i;
    uint64_t w;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    w = ((uint64_t)src_byte << 32)
      | ((uint64_t)(tstep & 0xFFFFu) << 16)
      | ((uint64_t)(lane_base & 0x3Fu) << 6)
      | ((uint64_t)(dir != 0) << 1)
      | 1ULL;
    gpcp_cgra_write64(base, 0x0520u, w);
    for (i = 0; i < 400000u; i++) {
        uint32_t s = gpcp_cgra_read(base, 0x0400u);
        if ((s & 2u) && !(s & 1u))
            return 0;
    }
    return -1;
}

#if !defined(WL_VIT_NO_ASYNC)
#include "s3_viterbi_step.h"

static int v3_kfirst = 1;
static int v3_sync_step;
static int v3_cur_n;
static int v3_cur_steps;
static const int32_t *v3_cur_llr;

/* cgra 钩子：op 0 = ACS 内核（async=1 时非阻塞启动；首拍走 wrapper 同步装核） */
static int v3_op_cgra(uintptr_t base, unsigned op, int page, int async_)
{
    (void)op;
    (void)page;
    (void)async_;
    if (v3_kfirst) {
#if defined(WL_VIT_XFER)
        wl_tslice_viterbi_acs_b1_spad();
#else
        wl_tslice_viterbi_acs_spad();
#endif
        v3_kfirst = 0;
        v3_sync_step = 1;
        return 0;
    }
    v3_sync_step = 0;
#if defined(WL_VIT_XFER)
    return cgracc_target_run_row_async(base, VITX_B1_ROW, VITX_B1_CYC);
#else
    return cgracc_target_run_row_async(base, 0u, 334u);
#endif
}

/* cpu 钩子：op 1 = 下一拍预备（scatter lane24 dec 槽 + llr(n+1) 写入 s_vwork） */
static int v3_op_cpu(uintptr_t base, unsigned op)
{
    uint64_t de;
    int t;
    (void)op;
#if defined(WL_VIT_XFER)
    de = ((uint64_t)VITX_DEC_WORD << 48)
       | ((uint64_t)(512u + 64u * (uint32_t)v3_cur_n) << 32);
    cgracc_target_gather_load(base, VITX_LANE_DEC, &de, 1u);
    (void)*(volatile uint32_t *)(base + 0x0420u + VITX_LANE_DEC * 8u);
    (void)*(volatile uint32_t *)(base + 0x0420u + VITX_LANE_DEC * 8u + 4u);
#else
    de = ((uint64_t)15u << 48)
       | ((uint64_t)(512u + 64u * (uint32_t)v3_cur_n) << 32);
    cgracc_target_gather_load(base, 24u, &de, 1u);
    (void)*(volatile uint32_t *)(base + 0x0420u + 24u * 8u);
    (void)*(volatile uint32_t *)(base + 0x0420u + 24u * 8u + 4u);
#endif
    if (v3_cur_n + 1 < v3_cur_steps) {
        int32_t l0 = v3_cur_llr[2 * (v3_cur_n + 1)];
        int32_t l1 = v3_cur_llr[2 * (v3_cur_n + 1) + 1];
#if defined(WL_VIT_XFER)
        (void)t;
        vit_xfer_llr(base, l0, l1);
#else
        for (t = 0; t < 16; t++)
            ((uint64_t *)s_vwork)[64 + 4 * t] =
                ((uint64_t)(uint32_t)l1 << 32) | (uint64_t)(uint32_t)l0;
#endif
    }
    return 0;
}

static int v3_op_dma(uintptr_t base, unsigned op)
{
    (void)base;
    (void)op;
    return -1;
}

static int v3_op_wait_array(uintptr_t base)
{
    return v3_sync_step ? 0 : cgracc_target_array_wait(base);
}

static const s3_ops_t v3_ops = {
    v3_op_cgra, v3_op_cpu, v3_op_dma, v3_op_wait_array
};
#endif /* !WL_VIT_NO_ASYNC */

int wl_tiled_viterbi_k7(const int32_t *llr, int nsteps, uint8_t *out)
{
    const uintptr_t base = (uintptr_t)CGRA_TARGET_BASE;
    int t, k, n;

    if (nsteps <= 0)
        return 0;
    if (nsteps > VIT_MAX_STEPS)
        nsteps = VIT_MAX_STEPS;
    if (!s_flags_ready)
        vit_build_flags();

    /* initial pm: state 0 = 0, others NEG */
#if defined(WL_VIT_XFER)
    for (k = 0; k < 64; k++) {
        int32_t v = (k == 0) ? 0 : VIT_NEG;
        s_vwork[vitx_blk_word((uint32_t)k)] = v;   /* 块布局：state→block b 字 s%8 */
    }
#else
    for (k = 0; k < 64; k++) {
        int32_t v = (k == 0) ? 0 : VIT_NEG;
        s_vwork[k] = v;
        s_vwork[64 + k] = v;
    }
#endif
    for (t = 0; t < 16; t++)
        s_vwork[384 + 8 * t] = (int32_t)s_flags[t];

#if defined(WL_VIT_XFER)
    vit_xfer_setup(base);
    /* flags 每 tile 固定（时间不变）：每帧一次 1 lane × 16 tiles 单拍 gather */
    cgracc_target_gather_tiles(base, VITX_FLAGS_TILES, VITX_FLAGS_LANES);
    cgracc_target_gather_tstep(base, VITX_FLAGS_TSTEP, 0u);
    (void)cgracc_target_gather_run_lb_mode(base, 0, VITX_LANE_FLAGS,
                                           (uint32_t)(uintptr_t)s_vwork, 0u);
#else
    vit_setup(base);
    /* P4.17：flags 每 tile 固定（时间不变），viterbi_acs 只读 spad10 且只写
     * 11..15、常量上传 16..41 不碰 10 → 每 call 只 gather 一次到 spad10。 */
    vit_shape(base, 16u, 1u);
    (void)vit_run_packed(base, 0, 10u, (uint32_t)(uintptr_t)s_vwork, 8u);
    vit_shape(base, 16u, 10u);
#endif

#if defined(WL_VIT_NO_ASYNC)
    int kfirst_v = 1;
    for (n = 0; n < nsteps; n++) {
        int32_t l0 = llr[2 * n];
        int32_t l1 = llr[2 * n + 1];
#if defined(WL_VIT_XFER)
        vit_xfer_llr(base, l0, l1);
        /* gather: tburst 16 lanes × 4 beats（pm 4 对 → bank0/bank1 word 0..3） */
        cgracc_target_gather_tiles(base, VITX_G_TILES, VITX_G_LANES);
        cgracc_target_gather_tstep(base, VITX_G_TSTEP, 0u);
        (void)cgracc_target_gather_run_lb_mode(base, 0, 0u,
                                               (uint32_t)(uintptr_t)s_vwork,
                                               VITX_CTRL_TBURST);
        /* llr: 2 lanes × 16 tiles 单拍（bank0/bank1 word 4） */
        vit_xfer_llr_run(base);
        vit_xfer_dec_patch(base, (uint32_t)n);
        if (kfirst_v) { wl_tslice_viterbi_acs_b1_spad(); kfirst_v = 0; }
        else if (cgracc_target_run_row(base, VITX_B1_ROW, VITX_B1_CYC) != 0) return 0;
        /* scatter npm: 4 lanes × 16 tiles 单拍（bank0 word 6..9 → pm[4m..4m+3]） */
        cgracc_target_gather_tiles(base, VITX_NPM_TILES, VITX_NPM_LANES);
        cgracc_target_gather_tstep(base, VITX_NPM_TSTEP, 0u);
        (void)cgracc_target_gather_run_lb_mode(base, 1, VITX_LANE_NPM,
                                               (uint32_t)(uintptr_t)s_vwork, 0u);
        /* scatter dec: 1 lane × 16 tiles 单拍（bank1 word 5 → 判决槽） */
        cgracc_target_gather_tiles(base, VITX_DEC_TILES, VITX_DEC_LANES);
        cgracc_target_gather_tstep(base, VITX_DEC_TSTEP, 0u);
        (void)cgracc_target_gather_run_lb_mode(base, 1, VITX_LANE_DEC,
                                               (uint32_t)(uintptr_t)s_vwork, 0u);
#else
        uint64_t de;
        for (t = 0; t < 16; t++)
            /* 相邻 l0/l1 对位于 word 128+8t / 129+8t → uint64 索引 64+4t */
            ((uint64_t *)s_vwork)[64 + 4 * t] =
                ((uint64_t)(uint32_t)l1 << 32) | (uint64_t)(uint32_t)l0;
        /* gather: TSTEP=8, 10 lanes (0..9: 8 pm + l0 + l1；flags 常驻 spad10) */
        (void)vit_run_packed(base, 0, 0u, (uint32_t)(uintptr_t)s_vwork, 8u);
        /* prepare scatter: per-step dec slot（shape 已常驻 tiles16/lanes11） */
        de = ((uint64_t)15u << 48)
           | ((uint64_t)(512u + 64u * (uint32_t)n) << 32);
        cgracc_target_gather_load(base, 24u, &de, 1u);
        (void)*(volatile uint32_t *)(base + 0x0420u + 24u * 8u);
        (void)*(volatile uint32_t *)(base + 0x0420u + 24u * 8u + 4u);
        /* kernel: 64 states in 334 cycles（P4.18：首步 wrapper 装 owner/IMEM，
         * 后续步同核直启省检查） */
        if (kfirst_v) { wl_tslice_viterbi_acs_spad(); kfirst_v = 0; }
        else if (cgracc_target_run_row(base, 0u, 334u) != 0) return 0;
        /* scatter: TSTEP=4, lanes 16..24 + 25 const 跳过 (pm0..3, mirror, dec) */
        (void)vit_run_packed(base, 1, 16u, (uint32_t)(uintptr_t)s_vwork, 4u);
#endif
    }
#else
    /* S3.1：编译器生成调度（cgracc.socsched_gen → s3_viterbi_step.h）：
     *   步骤表 = [cgra:acs 异步 0..334] → [cpu:prep 117..267] + 尾部 wait_array。
     * 每拍：gather → s3_run（异步启动 ACS 阵列 → CPU 在阵列窗口内预备下一拍：
     *   scatter 的 lane24(dec 槽) + 下一拍 llr 写入 s_vwork → wait_array）→ scatter。
     * 首拍的 ACS 仍走 wl_tslice_viterbi_acs_spad()（同步装 owner/常量/IMEM）。 */
    {
        int32_t l0 = llr[0];
        int32_t l1 = llr[1];
#if defined(WL_VIT_XFER)
        vit_xfer_llr(base, l0, l1);
#else
        for (t = 0; t < 16; t++)
            ((uint64_t *)s_vwork)[64 + 4 * t] =
                ((uint64_t)(uint32_t)l1 << 32) | (uint64_t)(uint32_t)l0;
#endif
    }
    v3_kfirst = 1;
    v3_sync_step = 1;
    v3_cur_llr = llr;
    v3_cur_steps = nsteps;
    for (n = 0; n < nsteps; n++) {
        /* gather: tburst 16 lanes × 4 beats（XFER）/ 旧 10 lanes 单拍 */
#if defined(WL_VIT_XFER)
        cgracc_target_gather_tiles(base, VITX_G_TILES, VITX_G_LANES);
        cgracc_target_gather_tstep(base, VITX_G_TSTEP, 0u);
        (void)cgracc_target_gather_run_lb_mode(base, 0, 0u,
                                               (uint32_t)(uintptr_t)s_vwork,
                                               VITX_CTRL_TBURST);
        vit_xfer_llr_run(base);
#else
        (void)vit_run_packed(base, 0, 0u, (uint32_t)(uintptr_t)s_vwork, 8u);
#endif
        v3_cur_n = n;
        if (s3_run(base, 0, &v3_ops) != 0)
            return 0;
        /* scatter: npm+dec（XFER）/ 旧 lanes 16..24 单拍 */
#if defined(WL_VIT_XFER)
        cgracc_target_gather_tiles(base, VITX_NPM_TILES, VITX_NPM_LANES);
        cgracc_target_gather_tstep(base, VITX_NPM_TSTEP, 0u);
        (void)cgracc_target_gather_run_lb_mode(base, 1, VITX_LANE_NPM,
                                               (uint32_t)(uintptr_t)s_vwork, 0u);
        cgracc_target_gather_tiles(base, VITX_DEC_TILES, VITX_DEC_LANES);
        cgracc_target_gather_tstep(base, VITX_DEC_TSTEP, 0u);
        (void)cgracc_target_gather_run_lb_mode(base, 1, VITX_LANE_DEC,
                                               (uint32_t)(uintptr_t)s_vwork, 0u);
#else
        (void)vit_run_packed(base, 1, 16u, (uint32_t)(uintptr_t)s_vwork, 4u);
#endif
    }
#endif

    rt_dcache_flush();

    {
        uint32_t st = 0;
        for (n = nsteps - 1; n >= 0; n--) {
            uint32_t w = (uint32_t)s_vwork[512 + 64 * n + 4 * (int)(st >> 2)];
            uint32_t bit = (w >> (st & 3u)) & 1u;
            out[n] = (uint8_t)((st >> 5) & 1u);
            st = ((st & 31u) << 1) | bit;
        }
    }
    return nsteps;
}
