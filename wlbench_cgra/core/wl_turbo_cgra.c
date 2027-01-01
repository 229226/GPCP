/* wl_turbo_cgra.c —— P4.2b：LTE Turbo tiled CGRA 递推驱动（S=8，异步重叠）。
 *
 * 8 状态 RSC 前向/后向递推由 wl_tslice_turbo_fwd/bwd 切片核执行
 * （每调用 8 步，397/393 拍；16 tile 广播同一份微码，tile0 为有效数据）；
 * 分支度量打包、QPP 交织与 LLR 合并由 CPU 完成，口径与 wl_turbo.c 的
 * Q256 定点参考逐位一致（TURBO_NEG=-(1<<28)，ext 钳位 ±2e6）。
 *
 * L4 布局（S=8，SPAD 数据 80 字 + 常量 6 字）：
 *   data[0..55]  = 执行顺序输出 t=0..6（fwd: alpha[k0+1..k0+7]）
 *   data[56..63] = 初值（第 8 步输出覆盖 → 正好是下一块的初值）
 *   data[64..79] = 8 步 (sap,par)
 * 递推块之间初值不出 SPAD：上一块末步输出就写在 56..63，下一块直接续跑，
 * 每块只上传 meas 16 字（MMIO 自增写）并下载 64 字（DMA 直落 alpha/beta 表）。
 *
 * 执行顺序（先 fwd 后 bwd；bwd 段用异步阵列把 CPU 的 LLR 重叠进阵列窗口）：
 *   1) fwd 段：每块 下载(异步) ‖ 装配下一块度量 → 等 DMA → 上传度量 → 同步跑下一块；
 *      段末 D$ 整片失效一次（表按 64B 对齐，32B 行独占 16B D$ 行，bwd 段逐块读
 *      DMA 新写的行无需再 flush）。
 *   2) bwd 段：先做 k=n-1 的 LLR（只需 beta[n] 初值）；每块
 *      下载(异步) ‖ 装配下一块度量 → 等 DMA → 上传度量 → 启动下一块阵列(异步)
 *      ‖ LLR(本块解锁的 k∈[t0-1, k0-2]) → 等阵。
 *      （bwd 先跑 + LLR 进 fwd 段的排布在 SoC 上出现过 hard[2] 1 bit 错，未采用。）
 *
 * 后向数组用反转行号存：s_brev[r] = beta[N-r]（r=0..N），这样 bwd 核按
 * 执行顺序吐出的行（beta[k0-1], beta[k0-2], ...）在内存里也是升序连续，
 * 与 fwd 共用同一套"下载即入表"的写法。
 */
#include <stdint.h>

#include "wl_turbo.h"
#include "cgracc_target.h"
#if defined(WL_CGRA_TILED)
#include "gpcp_cgra_rt.h"
#else
static inline void rt_dcache_flush(void) {}
#endif

/* 与 wl_tslice_turbo.inc（gen_turbo_tslice.py，P4.9 S=10）保持同步的布局常量 */
#define WL_TURBO_TSLICE_STEPS     10
#define WL_TURBO_TSLICE_INIT_BASE 72
#define WL_TURBO_TSLICE_MEAS_BASE 80
#define WL_TURBO_TSLICE_SPAN      100
/* C13b：发射-only DMA 驱动（launch/wait2 + fwd async 化）。默认开；
 * WL_TURBO_FASTDRV=0 回退 download_async/wait_fast + 同步 run_row。 */
#ifndef WL_TURBO_FASTDRV
#define WL_TURBO_FASTDRV 1
#endif
/* 与 host_stubs.c 里 *_spad() 的 run_row(row, cycles) 一致（IMEM 基址 0） */
#define WL_TURBO_FWD_CYCLES       493
#define WL_TURBO_BWD_CYCLES       489
#define N (WL_TURBO_K + 3)
#define TNEG WL_TURBO_NEG
#define WL_TURBO_DEAD (-100000000)   /* 不可达态阈值（真实 |alpha| 远离此值） */

extern void wl_tslice_turbo_fwd_spad(void);
extern void wl_tslice_turbo_bwd_spad(void);
extern void wl_tslice_turbo_llr_spad(void);   /* C13：LLR 批处理核（emit 生成） */
extern int cgracc_target_upload_inc(uintptr_t base, uint32_t spad_word,
                                    const uint32_t *src, uint32_t words);
extern int cgracc_target_download_async(uintptr_t base, uint32_t spad_word,
                                        uint32_t *dst, uint32_t words);
extern int cgracc_target_dma_wait_fast(uintptr_t base);
extern int cgracc_target_run_row_async(uintptr_t base, uint32_t row,
                                       uint32_t cycles);
extern int cgracc_target_array_wait(uintptr_t base);
/* C13b：发射-only 下行 + 2-phase 等待（runtime HAL；FASTDRV 热循环专用） */
extern int cgracc_target_download_launch(uintptr_t base, uint32_t spad_word,
                                         uint32_t *dst, uint32_t words);
extern int cgracc_target_dma_wait2(uintptr_t base);
extern void cgracc_target_gather_tiles(uintptr_t base, uint32_t tiles,
                                       uint32_t lanes);
extern void cgracc_target_gather_tstep(uintptr_t base, uint32_t tstep,
                                       uint32_t mod);
extern void cgracc_target_gather_dst(uintptr_t base, uint32_t tdst,
                                     uint32_t dstb);
extern void cgracc_target_gather_load(uintptr_t base, uint32_t lane_base,
                                      const uint64_t *lane_e01, uint32_t n);
extern int cgracc_target_gather_run_lb_mode(uintptr_t base, int dir,
                                            uint32_t lane_base,
                                            uint32_t src_byte,
                                            uint32_t ctrl_extra);

/* 64B 对齐：D$ 行宽 16B（cv64a6_imafdc_sv39 DcacheLineWidth=128bit），32B 一行
 * 的 alpha/beta 表因此每行独占缓存行、行间不共享；bwd 段 LLR 逐块读 DMA 新写的
 * 行时不必每块整片 flush（只在 fwd 段末 flush 一次即可看到全部 alpha/beta）。 */
static int32_t s_init8[8] __attribute__((aligned(64)));
static union {
    int32_t w[2 * WL_TURBO_TSLICE_STEPS];
    uint64_t q[WL_TURBO_TSLICE_STEPS];
} s_meas __attribute__((aligned(64)));
static int32_t s_alpha_c[N + 1][8] __attribute__((aligned(64)));
static int32_t s_brev[N + 1][8] __attribute__((aligned(64)));
static uint8_t s_hard_c[N] __attribute__((aligned(64)));

/* 分支无关的 int32 max/min（CVA6 上 bge+mv 的误预测代价比算术版高）。 */
static inline int32_t tmax32(int32_t x, int32_t y)
{
    uint32_t d = (uint32_t)x - (uint32_t)y;
    uint32_t m = (uint32_t)((int32_t)d >> 31);
    return (int32_t)((uint32_t)x - (d & m));
}

static inline int32_t tmin32(int32_t x, int32_t y)
{
    return -tmax32(-x, -y);
}

/* 填 S 步 (sap, par) 度量（每步 64-bit 一写：low=sap, high=par）。 */
#define TS WL_TURBO_TSLICE_STEPS
static inline void fill_meas_fwd(const int32_t *sys, const int32_t *par,
                                 const int32_t *apr, int k0, int len)
{
    int j;
    if (len == TS) {
        for (j = 0; j < TS; j++)
            s_meas.q[j] = ((uint64_t)(uint32_t)par[k0 + j] << 32)
                        | (uint32_t)(sys[k0 + j] + apr[k0 + j]);
    } else {
        for (j = 0; j < TS; j++) {
            uint32_t sap = 0, pp = 0;
            if (j < len) {
                sap = (uint32_t)(sys[k0 + j] + apr[k0 + j]);
                pp = (uint32_t)par[k0 + j];
            }
            s_meas.q[j] = ((uint64_t)pp << 32) | sap;
        }
    }
}

static inline void fill_meas_bwd(const int32_t *sys, const int32_t *par,
                                 const int32_t *apr, int t0, int len)
{
    int j;
    if (len == TS) {
        for (j = 0; j < TS; j++) {
            int kk = t0 + TS - 1 - j;
            s_meas.q[j] = ((uint64_t)(uint32_t)par[kk] << 32)
                        | (uint32_t)(sys[kk] + apr[kk]);
        }
    } else {
        for (j = 0; j < TS; j++) {
            uint32_t sap = 0, pp = 0;
            if (j < len) {
                int kk = t0 + len - 1 - j;
                sap = (uint32_t)(sys[kk] + apr[kk]);
                pp = (uint32_t)par[kk];
            }
            s_meas.q[j] = ((uint64_t)pp << 32) | sap;
        }
    }
}
#undef TS

static void cgra_flush_dcache(void)
{
#if defined(WL_CGRA_TILED)
    rt_dcache_flush();
#endif
}

static inline void upload_meas(void)
{
    cgracc_target_upload_inc(CGRA_TARGET_BASE, WL_TURBO_TSLICE_MEAS_BASE,
                             (const uint32_t *)s_meas.w,
                             2 * WL_TURBO_TSLICE_STEPS);
}

/* [lo, hi] 范围的外信息 / 硬判（独立循环函数：避免内联进大循环后寄存器变差）。
 * k<3 时 alpha 有不可达态（~TNEG，按 DEAD 阈值跳过，等价旧实现的拆包钳位）；
 * k>=3 时 8 态全可达，走 4 分组形式（边分组见 gen_turbo_tslice.py 同表）：
 *   (u=0,pk=0): 0->0,1->4,6->7,7->3   (u=0,pk=1): 2->5,3->1,4->2,5->6
 *   (u=1,pk=0): 2->1,3->5,4->6,5->2   (u=1,pk=1): 0->4,1->0,6->3,7->7
 *   m[u][pk] = max over 该组 4 条边 (a[s] + b[ns])
 *   b0 = max(m00 - par, m01 + par) - sap;  b1 = max(m10 - par, m11 + par) + sap
 */
static void llr_range(int lo, int hi, const int32_t *sys, const int32_t *par,
                      const int32_t *apr, int32_t *ext, uint8_t *hard)
{
    int k;
    for (k = lo; k < 3 && k <= hi; k++) {
        const int32_t sap = sys[k] + apr[k];
        const int32_t pk_l = par[k];
        const int32_t *ak = s_alpha_c[k];
        const int32_t *bk = s_brev[N - 1 - k];
        int32_t b0v = TNEG, b1v = TNEG, v, a;
#define WL_TBR(NS, U, P) do {                                               \
            v = a + bk[(NS)] + ((U) ? sap : -sap) + ((P) ? pk_l : -pk_l);   \
            if ((U)) { b1v = tmax32(b1v, v); }                                \
            else     { b0v = tmax32(b0v, v); }                                \
        } while (0)
#define WL_TSTATE(S_, N0, U0, P0, N1, U1, P1) do {                          \
            a = ak[(S_)];                                                    \
            if (a >= WL_TURBO_DEAD) {                                        \
                WL_TBR(N0, U0, P0);                                          \
                WL_TBR(N1, U1, P1);                                          \
            }                                                                \
        } while (0)
        WL_TSTATE(0, 0, 0, 0, 4, 1, 1);
        WL_TSTATE(1, 4, 0, 0, 0, 1, 1);
        WL_TSTATE(2, 5, 0, 1, 1, 1, 0);
        WL_TSTATE(3, 1, 0, 1, 5, 1, 0);
        WL_TSTATE(4, 2, 0, 1, 6, 1, 0);
        WL_TSTATE(5, 6, 0, 1, 2, 1, 0);
        WL_TSTATE(6, 7, 0, 0, 3, 1, 1);
        WL_TSTATE(7, 3, 0, 0, 7, 1, 1);
#undef WL_TSTATE
#undef WL_TBR
        {
            int32_t post = b1v - b0v;
            int32_t e = post - sap;
            hard[k] = (post > 0) ? 1u : 0u;
            e = tmax32(-WL_TURBO_CLAMP, tmin32(WL_TURBO_CLAMP, e));
            ext[k] = e;
        }
    }
    for (; k <= hi; k++) {
        const int32_t sap = sys[k] + apr[k];
        const int32_t pk_l = par[k];
        const int32_t *ak = s_alpha_c[k];
        const int32_t *bk = s_brev[N - 1 - k];
        int32_t m00, m11, m01, m10, b0v, b1v, post, e;
        {
            const int32_t a0 = ak[0], a1 = ak[1], a6 = ak[6], a7 = ak[7];
            const int32_t b0 = bk[0], b3 = bk[3], b4 = bk[4], b7 = bk[7];
            m00 = tmax32(tmax32(a0 + b0, a1 + b4), tmax32(a6 + b7, a7 + b3));
            m11 = tmax32(tmax32(a0 + b4, a1 + b0), tmax32(a6 + b3, a7 + b7));
        }
        {
            const int32_t a2 = ak[2], a3 = ak[3], a4 = ak[4], a5 = ak[5];
            const int32_t b1 = bk[1], b2 = bk[2], b5 = bk[5], b6 = bk[6];
            m01 = tmax32(tmax32(a2 + b5, a3 + b1), tmax32(a4 + b2, a5 + b6));
            m10 = tmax32(tmax32(a2 + b1, a3 + b5), tmax32(a4 + b6, a5 + b2));
        }
        b0v = tmax32(m00 - pk_l, m01 + pk_l) - sap;
        b1v = tmax32(m10 - pk_l, m11 + pk_l) + sap;
        post = b1v - b0v;
        hard[k] = (post > 0) ? 1u : 0u;
        e = post - sap;
        e = tmax32(-WL_TURBO_CLAMP, tmin32(WL_TURBO_CLAMP, e));
        ext[k] = e;
    }
}

/* 临时性能剖析（-DWL_TURBO_PROF 打开；只用于定位瓶颈，不进正式构建） */
#ifdef WL_TURBO_PROF
uint32_t g_tprof[16];
static inline uint32_t tp_cyc(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#define TP_T0(v) uint32_t v = tp_cyc()
#define TP_ADD(i, v) (g_tprof[(i)] += tp_cyc() - (v))
#define TP_CNT() (g_tprof[7] += 1u)
#else
static inline uint32_t tp_cyc(void) { return 0u; }
#define TP_T0(v) uint32_t v __attribute__((unused)) = 0u
#define TP_ADD(i, v) ((void)0)
#define TP_CNT() ((void)0)
#endif

/* ---- C13：LLR 批处理（编译器生成搬运表 + kernel）----
 * 布局/表：cgracc/cgracc/turbo_llr_xfer.py 生成 wl_turbo_llr_xfer_gen.inc；
 * kernel：gen_turbo_tslice.py 生成 wl_tslice_turbo_llr（cgracc emit 编译）。
 * bwd 全部完成后按 wl_llr_batches[] 分批算 k∈[3,N)（tburst 8B beat：低字
 * →bank0 / 高字→bank1，与 kernel pair 索引一致；每批 ≤16 tile × 2 k）；
 * k<3（DEAD 特判路径）留 CPU。post 缓冲线性：s_llr_post[k - WL_LLR_K_BASE]。 */
#include "wl_turbo_llr_xfer_gen.inc"

static int32_t s_llr_post[WL_LLR_POST_SLOTS] __attribute__((aligned(64)));

/* 一笔 tburst 搬运：装 lane 表（lane_base=0 分时复用）→ 设 tstep/dst →
 * 启动并等完成（run_lb_mode 内部轮询）。 */
static void llr_tb(uintptr_t base, int dir, const uint64_t *tab, uint32_t n,
                   uint32_t tiles, uint32_t tstep, uint32_t dstb,
                   uint32_t src_byte)
{
    cgracc_target_gather_tiles(base, tiles, n);
    cgracc_target_gather_tstep(base, tstep, 0u);
    cgracc_target_gather_dst(base, 128u, dstb);
    cgracc_target_gather_load(base, 0u, tab, n);
    (void)cgracc_target_gather_run_lb_mode(base, dir, 0u, src_byte,
                                           WL_LLR_CTRL_TBURST);
}

/* 一批：alpha/beta gather → 标量 3 数组 gather（共用表）→ kernel →
 * post scatter（RAM=SRC+2t，64-bit beat 低=bank0槽j0、高=bank1槽j1）。 */
static void llr_batch_one(const wl_llr_batch_t *bp, const int32_t *sys,
                          const int32_t *par, const int32_t *apr)
{
    llr_tb(CGRA_TARGET_BASE, 0, bp->alpha, bp->alpha_n, bp->tiles,
           bp->alpha_tstep, WL_LLR_ALPHA_W,
           (uint32_t)(uintptr_t)s_alpha_c);
    llr_tb(CGRA_TARGET_BASE, 0, bp->beta, bp->beta_n, bp->tiles,
           bp->beta_tstep, WL_LLR_BETA_W,
           (uint32_t)(uintptr_t)s_brev);
    llr_tb(CGRA_TARGET_BASE, 0, bp->scal, bp->scal_n, bp->tiles,
           bp->scal_tstep, WL_LLR_SYS_W, (uint32_t)(uintptr_t)sys);
    llr_tb(CGRA_TARGET_BASE, 0, bp->scal, bp->scal_n, bp->tiles,
           bp->scal_tstep, WL_LLR_APR_W, (uint32_t)(uintptr_t)apr);
    llr_tb(CGRA_TARGET_BASE, 0, bp->scal, bp->scal_n, bp->tiles,
           bp->scal_tstep, WL_LLR_PAR_W, (uint32_t)(uintptr_t)par);
    wl_tslice_turbo_llr_spad();
    llr_tb(CGRA_TARGET_BASE, 1, bp->post, bp->post_n, bp->tiles,
           bp->post_tstep, WL_LLR_POST_W,
           (uint32_t)(uintptr_t)(s_llr_post + bp->post_base));
}

static void llr_batch_all(const int32_t *sys, const int32_t *par,
                          const int32_t *apr, int32_t *ext, uint8_t *hard)
{
    int bi, i;
    for (bi = 0; bi < (int)WL_LLR_NBATCH; bi++)
        llr_batch_one(&wl_llr_batches[bi], sys, par, apr);
    cgra_flush_dcache();            /* scatter 写的 post 对 CPU D$ 可见 */
    for (i = 0; i < (int)WL_LLR_POST_SLOTS; i++) {
        const int k = i + (int)WL_LLR_K_BASE;
        const int32_t post = s_llr_post[i];
        const int32_t e = post - (sys[k] + apr[k]);
        hard[k] = (post > 0) ? 1u : 0u;
        ext[k] = tmax32(-WL_TURBO_CLAMP, tmin32(WL_TURBO_CLAMP, e));
    }
    /* k<3（DEAD 特判路径）留 CPU */
    for (i = 0; i < (int)WL_LLR_CPU_N; i++) {
        const int k = (int)wl_llr_cpu_ks[i];
        llr_range(k, k, sys, par, apr, ext, hard);
    }
}

void siso_cgra(const int32_t *sys, const int32_t *par,
                      const int32_t *apr, int n, int end_zero,
                      int32_t *ext, uint8_t *hard)
{
    const int S = WL_TURBO_TSLICE_STEPS;
    int k0, len, s;

    /* ---- 前向 alpha 递推（第一遍）：每块下载(异步) ‖ 装配下一块度量 ---- */
    TP_T0(t_fw);
    for (s = 0; s < 8; s++) {
        s_init8[s] = (s == 0) ? 0 : TNEG;
        s_alpha_c[0][s] = s_init8[s];   /* LLR k=0 读 */
    }
    cgracc_target_upload_inc(CGRA_TARGET_BASE, WL_TURBO_TSLICE_INIT_BASE,
                             (const uint32_t *)s_init8, 8);
    len = n < S ? n : S;
    fill_meas_fwd(sys, par, apr, 0, len);
    upload_meas();
    wl_tslice_turbo_fwd_spad();       /* 首次：装 fwd 常量+IMEM 并同步跑 chunk 0 */
    for (k0 = 0; k0 < n; k0 += S) {
        int nlen;
        len = (n - k0) < S ? (n - k0) : S;
        /* C13b FASTDRV 时序（每块，WAR 安全）：
         *   array_wait(上一块阵列 493 拍) → launch(本块 alpha 下行，无 STAT 读)
         *   → fill(下一块度量，与 DMA drain 重叠) → wait2(DMA)
         *   → upload(下一块度量入 SPAD meas) → run_async(本块阵列 493 拍)。
         * 阵列 493 拍 < CPU 段 launch+fill+wait2（~800 拍）→ 阵列窗口被
         * 完全覆盖、零裸等；upload 在 array_wait 之后 → 无 meas WAR。 */
#if WL_TURBO_FASTDRV
        cgracc_target_array_wait(CGRA_TARGET_BASE);   /* 收上一块（首块已由 wrapper 同步跑完，立即返回） */
        cgracc_target_download_launch(CGRA_TARGET_BASE, 0,
                                      (uint32_t *)&s_alpha_c[k0 + 1][0],
                                      (uint32_t)(len * 8));
        if (k0 + S < n) {
            int nk0 = k0 + S;
            nlen = (n - nk0) < S ? (n - nk0) : S;
            fill_meas_fwd(sys, par, apr, nk0, nlen);   /* 与 DMA 重叠 */
        }
        cgracc_target_dma_wait2(CGRA_TARGET_BASE);
        if (k0 + S < n) {
            upload_meas();
            /* P4.18：本 SISO 首次 fwd 已由循环前 wl_tslice_turbo_fwd_spad()
             * 装好 owner/常量/IMEM；后续块同核直启省 wrapper 检查。 */
            cgracc_target_run_row_async(CGRA_TARGET_BASE, 0u,
                                        WL_TURBO_FWD_CYCLES);
        }
#else
        cgracc_target_download_async(CGRA_TARGET_BASE, 0,
                                     (uint32_t *)&s_alpha_c[k0 + 1][0],
                                     (uint32_t)(len * 8));
        if (k0 + S < n) {
            int nk0 = k0 + S;
            nlen = (n - nk0) < S ? (n - nk0) : S;
            fill_meas_fwd(sys, par, apr, nk0, nlen);   /* 与 DMA 重叠 */
        }
        cgracc_target_dma_wait_fast(CGRA_TARGET_BASE); /* start 已确认，轻量等 done */
        if (k0 + S < n) {
            upload_meas();
            /* P4.18：本 SISO 首次 fwd 已由循环前 wl_tslice_turbo_fwd_spad()
             * 装好 owner/常量/IMEM；后续块同核直启省 wrapper 检查。 */
            (void)cgracc_target_run_row(CGRA_TARGET_BASE, 0u,
                                        WL_TURBO_FWD_CYCLES);
        }
#endif
    }
#if WL_TURBO_FASTDRV
    (void)cgracc_target_array_wait(CGRA_TARGET_BASE);   /* 收最后一块阵列 */
#endif
    cgra_flush_dcache();   /* 整片失效一次：alpha/beta 行对后续 LLR 可见 */
    TP_ADD(6, t_fw);

    /* ---- 后向 beta 递推（第二遍）：阵列运行期间算本块解锁的 LLR ----
     * 块 [t0,k0) 下载完 → 解锁 LLR k∈[t0-1, k0-2]（用到的 beta[k+1] 正好落在
     * 本块行内）；k=n-1 只需 beta[n]（初值），在循环前单独做掉。
     * 块 0（k0=n,t0=99）→ k 98..105；块 12（k0=11,t0=3）→ k 2..9；
     * 块 13（k0=3,t0=0）→ k 0..1。总共 1+13*8+2 = 107 个 k。 */
    TP_T0(t_bw);
    for (s = 0; s < 8; s++) {
        s_init8[s] = (!end_zero || s == 0) ? 0 : TNEG;
        s_brev[0][s] = s_init8[s];      /* beta[N]：LLR k=n-1 读 */
    }
    cgracc_target_upload_inc(CGRA_TARGET_BASE, WL_TURBO_TSLICE_INIT_BASE,
                             (const uint32_t *)s_init8, 8);
    len = n < S ? n : S;
    fill_meas_bwd(sys, par, apr, n - len, len);
    upload_meas();
    wl_tslice_turbo_bwd_spad();       /* 首次：装 bwd 常量+IMEM（驱逐 fwd）并同步跑 chunk 0 */
    for (k0 = n; k0 > 0; k0 -= S) {
        int t0;
        len = k0 < S ? k0 : S;
        t0 = k0 - len;
        /* C13b FASTDRV：与 fwd 同构（array_wait → launch → fill → wait2）。
         * LLR 已在 C13a 下沉为批处理（循环外），块间无 CPU 工作可藏——
         * array_wait（阵列 489 拍）就是主要等待，launch 省掉的 STAT 读
         * 是本段净收益。 */
#if WL_TURBO_FASTDRV
        cgracc_target_array_wait(CGRA_TARGET_BASE);   /* 收上一块（首块由 wrapper 同步跑完） */
        cgracc_target_download_launch(CGRA_TARGET_BASE, 0,
                                      (uint32_t *)&s_brev[N - k0 + 1][0],
                                      (uint32_t)(len * 8));
        if (k0 - S > 0) {
            int nk0 = k0 - S;
            int nlen = nk0 < S ? nk0 : S;
            fill_meas_bwd(sys, par, apr, nk0 - nlen, nlen);   /* 与 DMA 重叠 */
        }
        cgracc_target_dma_wait2(CGRA_TARGET_BASE);
#else
        cgracc_target_download_async(CGRA_TARGET_BASE, 0,
                                     (uint32_t *)&s_brev[N - k0 + 1][0],
                                     (uint32_t)(len * 8));
        if (k0 - S > 0) {
            int nk0 = k0 - S;
            int nlen = nk0 < S ? nk0 : S;
            fill_meas_bwd(sys, par, apr, nk0 - nlen, nlen);   /* 与 DMA 重叠 */
        }
        cgracc_target_dma_wait_fast(CGRA_TARGET_BASE);
#endif
        if (k0 - S > 0) {
            int lo = (t0 == 0) ? 0 : (t0 - 1);
            int hi = k0 - 2;
            upload_meas();
            cgracc_target_run_row_async(CGRA_TARGET_BASE, 0,
                                        WL_TURBO_BWD_CYCLES);
            (void)lo; (void)hi;
        }
    }
#if WL_TURBO_FASTDRV
    cgracc_target_array_wait(CGRA_TARGET_BASE);   /* 收 bwd 最后一块 */
#endif
    /* C13：LLR 批处理（k∈[3,107] 两批 kernel + k<3 CPU）*/
    TP_T0(tllr);
    llr_batch_all(sys, par, apr, ext, hard);
    TP_ADD(5, tllr);
    TP_ADD(14, t_bw);
    (void)s;
}

int wl_turbo_decode_cgra(int iters, const double *d0, const double *p1,
                         const double *p2, uint8_t *hard)
{
    int32_t L[N], par1[N], par2[N];
    int32_t e1[N], e2[N], e2d[N], sys2[N], apr2[N], zero[N];
    int perm[WL_TURBO_K];
    int i, it;

    TP_T0(t_init);
    for (i = 0; i < WL_TURBO_K; i++)
        perm[i] = (WL_TURBO_F1 * i + WL_TURBO_F2 * i * i) % WL_TURBO_K;
    for (i = 0; i < N; i++) {
        L[i] = -wl_turbo_q(d0[i]);
        par1[i] = -wl_turbo_q(p1[i]);
        par2[i] = -wl_turbo_q(p2[i]);
        e1[i] = 0;
        zero[i] = 0;
    }
    TP_ADD(8, t_init);
    for (it = 0; it < iters; it++) {
        TP_T0(t_s1);
        siso_cgra(L, par1, zero, N, 1, e1, s_hard_c);
        TP_ADD(9, t_s1);
        TP_T0(t_il);
        for (i = 0; i < WL_TURBO_K; i++) {
            apr2[i] = e1[perm[i]];
            sys2[i] = L[perm[i]];
        }
        for (i = WL_TURBO_K; i < N; i++) {
            apr2[i] = 0;
            sys2[i] = L[i];
        }
        TP_ADD(11, t_il);
        TP_T0(t_s2);
        siso_cgra(sys2, par2, apr2, N, 0, e2, s_hard_c);
        TP_ADD(10, t_s2);
        TP_T0(t_lu);
        for (i = 0; i < N; i++) e2d[i] = 0;
        for (i = 0; i < WL_TURBO_K; i++) e2d[perm[i]] = e2[i];
        for (i = 0; i < WL_TURBO_K; i++) L[i] = L[i] + e1[i] + e2d[i];
        TP_ADD(12, t_lu);
    }
    TP_T0(t_h);
    for (i = 0; i < N; i++) hard[i] = (L[i] > 0) ? 1u : 0u;
    hard[N] = 0u;
    TP_ADD(13, t_h);
    return iters;
}
