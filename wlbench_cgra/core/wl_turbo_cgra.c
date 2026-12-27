/* wl_turbo_cgra.c —— P4.2b：LTE Turbo tiled CGRA 递推驱动。
 *
 * 8 状态 RSC 前向/后向递推由 wl_tslice_turbo_fwd/bwd 切片核执行
 * （每调用 3 步，157 拍；16 tile 广播同一份微码，tile0 为有效数据）；
 * 分支度量打包、QPP 交织与 LLR 合并由 CPU 完成，口径与 wl_turbo.c 的
 * Q256 定点参考逐位一致（TURBO_NEG=-(1<<28)，ext 钳位 ±2e6）。
 */
#include <stdint.h>

#include "wl_turbo.h"
#include "cgracc_target.h"
#if defined(WL_CGRA_TILED)
#include "gpcp_cgra_rt.h"
#else
static inline void rt_dcache_flush(void) {}
#endif

/* 与 wl_tslice_turbo.inc（gen_turbo_tslice.py）保持同步的布局常量；
 * 切片核本身由 wl_tslice.c 编入 WCC_CHAIN_OBJ，桩在 WCC_STUB_OBJ，
 * 此处只声明调用，避免重复定义内核函数。
 * 驱动用 SPAD 常驻直通：直接写/读 tile0 的 SPAD 0..45，再调 *_spad()，
 * 省去普通桩每次 16 tile 上传/下载（~10k 拍/调用）。 */
#define WL_TURBO_TSLICE_STEPS    3
#define WL_TURBO_TSLICE_OUT_BASE 22
#define N (WL_TURBO_K + 3)
#define TNEG WL_TURBO_NEG
#define TSP (WL_TURBO_TSLICE_OUT_BASE + 8 * WL_TURBO_TSLICE_STEPS)

extern void wl_tslice_turbo_fwd_spad(void);
extern void wl_tslice_turbo_bwd_spad(void);

static int32_t s_tbuf[16 * TSP] __attribute__((aligned(8)));

static inline void turbo_run(int bwd)
{
    cgracc_target_upload(CGRA_TARGET_BASE, 0, (const uint32_t *)s_tbuf, TSP);
    if (bwd) wl_tslice_turbo_bwd_spad();
    else     wl_tslice_turbo_fwd_spad();
    cgracc_target_download(CGRA_TARGET_BASE, 0, (uint32_t *)s_tbuf, TSP);
    /* DMA 写回 s_tbuf（RAM）：CPU 读前必须失效 D$。 */
    rt_dcache_flush();
}
static int32_t s_alpha_c[N + 1][8];
static int32_t s_beta_c[N + 1][8];
static uint8_t s_hard_c[N];

static void rsc_q(int state, int u, int *ns, int *pk)
{
    int a1 = (state >> 2) & 1, a2 = (state >> 1) & 1, a3 = state & 1;
    int ak = u ^ a2 ^ a3;
    *ns = (ak << 2) | (a1 << 1) | a2;
    *pk = ak ^ a1 ^ a3;
}

void siso_cgra(const int32_t *sys, const int32_t *par,
                      const int32_t *apr, int n, int end_zero,
                      int32_t *ext, uint8_t *hard)
{
    int k0, j, s, u, k, i;
    const int S = WL_TURBO_TSLICE_STEPS;
    const int OB = WL_TURBO_TSLICE_OUT_BASE;

    /* ---- 前向 alpha 递推 ---- */
    for (s = 0; s < 8; s++) s_alpha_c[0][s] = (s == 0) ? 0 : TNEG;
    for (k0 = 0; k0 < n; k0 += S) {
        int len = n - k0;
        if (len > S) len = S;
        for (s = 0; s < 8; s++) s_tbuf[s] = s_alpha_c[k0][s];
        for (j = 0; j < S; j++) {
            int32_t sap = 0, pp = 0;
            if (j < len) {
                sap = sys[k0 + j] + apr[k0 + j];
                pp = par[k0 + j];
            }
            s_tbuf[8 + 2 * j] = sap;
            s_tbuf[9 + 2 * j] = pp;
        }
        turbo_run(0);
        for (j = 0; j < len; j++)
            for (s = 0; s < 8; s++)
                s_alpha_c[k0 + 1 + j][s] = s_tbuf[OB + 8 * j + s];
    }

    /* ---- 后向 beta 递推（核内按 step 递减执行） ---- */
    for (s = 0; s < 8; s++)
        s_beta_c[n][s] = (!end_zero || s == 0) ? 0 : TNEG;
    for (k0 = n; k0 > 0; k0 -= S) {
        int len = k0 < S ? k0 : S;
        int t0 = k0 - len;
        for (s = 0; s < 8; s++) s_tbuf[s] = s_beta_c[k0][s];
        /* 核内 step j 输出 out[j] = beta[t0+j]，对应输入 k=t0+j 的 (sap,par) */
        for (j = 0; j < S; j++) {
            int32_t sap = 0, pp = 0;
            if (j < len) {
                sap = sys[t0 + j] + apr[t0 + j];
                pp = par[t0 + j];
            }
            s_tbuf[8 + 2 * j] = sap;
            s_tbuf[9 + 2 * j] = pp;
        }
        turbo_run(1);
        for (j = 0; j < len; j++)
            for (s = 0; s < 8; s++)
                s_beta_c[t0 + j][s] = s_tbuf[OB + 8 * j + s];
    }

    /* ---- 外信息 / 硬判（与 siso_q 尾段一致） ---- */
    for (k = 0; k < n; k++) {
        int32_t b0 = TNEG, b1 = TNEG;
        for (s = 0; s < 8; s++) {
            int32_t a = s_alpha_c[k][s];
            /* 核内 NEG+g 不溢出也不跳过，不可达态仍停在 ~TNEG 量级；
             * 用阈值跳过，与 siso_q 的 `a == NEG` 语义一致。 */
            if (a <= TNEG + (1 << 24)) continue;
            for (u = 0; u < 2; u++) {
                int ns, pk;
                int32_t v;
                rsc_q(s, u, &ns, &pk);
                v = a + s_beta_c[k + 1][ns]
                    + (u ? 1 : -1) * (sys[k] + apr[k])
                    + (pk ? 1 : -1) * par[k];
                if (u == 1) { if (v > b1) b1 = v; }
                else        { if (v > b0) b0 = v; }
            }
        }
        {
            int32_t post = b1 - b0;
            int32_t e = post - (sys[k] + apr[k]);
            hard[k] = (post > 0) ? 1u : 0u;
            if (e > WL_TURBO_CLAMP) e = WL_TURBO_CLAMP;
            if (e < -WL_TURBO_CLAMP) e = -WL_TURBO_CLAMP;
            ext[k] = e;
        }
    }
    (void)i;
}

int wl_turbo_decode_cgra(int iters, const double *d0, const double *p1,
                         const double *p2, uint8_t *hard)
{
    int32_t L[N], par1[N], par2[N];
    int32_t e1[N], e2[N], e2d[N], sys2[N], apr2[N], zero[N];
    int perm[WL_TURBO_K];
    int i, it;

    for (i = 0; i < N; i++) s_tbuf[i] = 0;
    for (i = 0; i < WL_TURBO_K; i++)
        perm[i] = (WL_TURBO_F1 * i + WL_TURBO_F2 * i * i) % WL_TURBO_K;
    for (i = 0; i < N; i++) {
        L[i] = -wl_turbo_q(d0[i]);
        par1[i] = -wl_turbo_q(p1[i]);
        par2[i] = -wl_turbo_q(p2[i]);
        e1[i] = 0;
        zero[i] = 0;
    }
    for (it = 0; it < iters; it++) {
        siso_cgra(L, par1, zero, N, 1, e1, s_hard_c);
        for (i = 0; i < WL_TURBO_K; i++) {
            apr2[i] = e1[perm[i]];
            sys2[i] = L[perm[i]];
        }
        for (i = WL_TURBO_K; i < N; i++) {
            apr2[i] = 0;
            sys2[i] = L[i];
        }
        siso_cgra(sys2, par2, apr2, N, 0, e2, s_hard_c);
        for (i = 0; i < N; i++) e2d[i] = 0;
        for (i = 0; i < WL_TURBO_K; i++) e2d[perm[i]] = e2[i];
        for (i = 0; i < WL_TURBO_K; i++) L[i] = L[i] + e1[i] + e2d[i];
    }
    for (i = 0; i < N; i++) hard[i] = (L[i] > 0) ? 1u : 0u;
    hard[N] = 0u;
    return iters;
}
