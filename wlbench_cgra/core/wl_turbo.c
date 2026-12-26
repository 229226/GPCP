/* wl_turbo.c —— LTE Turbo max-log-MAP 参考译码（P4.2 首步）。
 *
 * 逐行对应 GPCP_RTL/proto/models/lte_pdsch.py 的 `_siso` / `turbo_decode`：
 * 同一 double 运算顺序、同一 NEG=-1e18、同一 8 状态 RSC 转移与 QPP 交织。
 */
#include <stdint.h>

#include "wl_turbo.h"

#define NEG (-1e18)
#define N (WL_TURBO_K + 3)          /* 107：含 3 拍零终止 */

static double s_alpha[N + 1][8];
static double s_beta[N + 1][8];
static double s_ext[N];
static uint8_t s_hard[N];


static const int s_sub_p[32] = {
    0, 16, 8, 24, 4, 20, 12, 28, 2, 18, 10, 26, 6, 22, 14, 30,
    1, 17, 9, 25, 5, 21, 13, 29, 3, 19, 11, 27, 7, 23, 15, 31
};

/* 10-bit 子块列置换（32 列 x 4 行）的原下标→输出位置 */
static void subblock_pos(int *pos)
{
    int mat[4][32];
    int out_i = 0, p, r, i;
    for (i = 0; i < 4 * 32; i++) mat[i / 32][i % 32] = -1;
    for (i = 0; i < WL_TURBO_NPOL; i++) mat[i / 32][i % 32] = i;
    for (p = 0; p < 32; p++)
        for (r = 0; r < 4; r++) {
            int orig = mat[r][s_sub_p[p]];
            if (orig >= 0) pos[orig] = out_i++;
        }
}

void wl_turbo_de_rate_match(const double *e_llr, double *d0, double *p1,
                            double *p2)
{
    int pos[WL_TURBO_NPOL];
    double acc[3 * WL_TURBO_NPOL];
    int kw = 3 * WL_TURBO_NPOL;
    int k, i;

    for (i = 0; i < kw; i++) acc[i] = 0.0;
    for (k = 0; k < WL_TURBO_E; k++)
        acc[k % kw] += e_llr[k];
    subblock_pos(pos);
    for (i = 0; i < WL_TURBO_NPOL; i++) {
        d0[i] = acc[pos[i]];
        p1[i] = acc[WL_TURBO_NPOL + 2 * pos[i]];
        p2[i] = acc[WL_TURBO_NPOL + 2 * pos[i] + 1];
    }
}

static void rsc(int state, int u, int *ns, int *pk)
{
    int a1 = (state >> 2) & 1;
    int a2 = (state >> 1) & 1;
    int a3 = state & 1;
    int ak = u ^ a2 ^ a3;
    *ns = (ak << 2) | (a1 << 1) | a2;
    *pk = ak ^ a1 ^ a3;
}

static void siso(const double *sys_l, const double *par_l, const double *apr,
                 int n, int end_zero, double *ext, uint8_t *hard)
{
    int k, s, u;

    for (k = 0; k <= n; k++)
        for (s = 0; s < 8; s++) {
            s_alpha[k][s] = NEG;
            s_beta[k][s] = NEG;
        }
    s_alpha[0][0] = 0.0;
    for (k = 0; k < n; k++) {
        for (s = 0; s < 8; s++) {
            double a = s_alpha[k][s];
            if (a == NEG) continue;
            for (u = 0; u < 2; u++) {
                int ns, pk;
                double v;
                rsc(s, u, &ns, &pk);
                v = a + (u ? 1.0 : -1.0) * (sys_l[k] + apr[k])
                      + (pk ? 1.0 : -1.0) * par_l[k];
                if (v > s_alpha[k + 1][ns]) s_alpha[k + 1][ns] = v;
            }
        }
    }
    if (end_zero) {
        s_beta[n][0] = 0.0;
    } else {
        for (s = 0; s < 8; s++) s_beta[n][s] = 0.0;
    }
    for (k = n - 1; k >= 0; k--) {
        for (s = 0; s < 8; s++) {
            double best = NEG;
            for (u = 0; u < 2; u++) {
                int ns, pk;
                double v;
                rsc(s, u, &ns, &pk);
                v = s_beta[k + 1][ns]
                    + (u ? 1.0 : -1.0) * (sys_l[k] + apr[k])
                    + (pk ? 1.0 : -1.0) * par_l[k];
                if (v > best) best = v;
            }
            s_beta[k][s] = best;
        }
    }
    for (k = 0; k < n; k++) {
        double b0 = NEG, b1 = NEG;
        for (s = 0; s < 8; s++) {
            double a = s_alpha[k][s];
            if (a == NEG) continue;
            for (u = 0; u < 2; u++) {
                int ns, pk;
                double v;
                rsc(s, u, &ns, &pk);
                v = a + s_beta[k + 1][ns]
                      + (u ? 1.0 : -1.0) * (sys_l[k] + apr[k])
                      + (pk ? 1.0 : -1.0) * par_l[k];
                if (u == 1) { if (v > b1) b1 = v; }
                else        { if (v > b0) b0 = v; }
            }
        }
        {
            double post = b1 - b0;
            hard[k] = (post > 0.0) ? 1u : 0u;
            ext[k] = post - (sys_l[k] + apr[k]);
        }
    }
}

int wl_turbo_decode(int iters, const double *d0, const double *p1,
                    const double *p2, uint8_t *hard)
{
    double L[N], par1[N], par2[N];
    double e1[N], e2[N], e2d[N], sys2[N], apr2[N], zero[N];
    int perm[WL_TURBO_K];
    int i, it;

    for (i = 0; i < WL_TURBO_K; i++)
        perm[i] = (WL_TURBO_F1 * i + WL_TURBO_F2 * i * i) % WL_TURBO_K;
    for (i = 0; i < N; i++) {
        L[i] = -d0[i];
        par1[i] = -p1[i];
        par2[i] = -p2[i];
        e1[i] = 0.0;
        zero[i] = 0.0;
    }
    for (it = 0; it < iters; it++) {
        siso(L, par1, zero, N, 1, e1, s_hard);
        for (i = 0; i < WL_TURBO_K; i++) {
            apr2[i] = e1[perm[i]];
            sys2[i] = L[perm[i]];
        }
        for (i = WL_TURBO_K; i < N; i++) {
            apr2[i] = 0.0;
            sys2[i] = L[i];
        }
        siso(sys2, par2, apr2, N, 0, e2, s_hard);
        for (i = 0; i < N; i++) e2d[i] = 0.0;
        for (i = 0; i < WL_TURBO_K; i++) e2d[perm[i]] = e2[i];
        for (i = 0; i < WL_TURBO_K; i++) L[i] = L[i] + e1[i] + e2d[i];
    }
    for (i = 0; i < WL_TURBO_K; i++) hard[i] = (L[i] > 0.0) ? 1u : 0u;
    for (i = WL_TURBO_K; i < N; i++) hard[i] = (L[i] > 0.0) ? 1u : 0u;
    hard[N] = 0u;
    return iters;
}
