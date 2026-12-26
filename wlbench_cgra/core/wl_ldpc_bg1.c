/* wl_ldpc_bg1 —— NR BG1 分层归一化 min-sum 参考译码器（P4.1）。
 *
 * 与 `GPCP_RTL/tools/models/nr_ldpc.py:layered_decode(bg=1)` 同算法：
 *   total[v] 初始化为信道 LLR（打孔位为 0）
 *   每层 r：对每条边 k 与每个提升 i
 *       v_k = total[col_k*zc + (i+sh_k)%zc] - msg[r][k][i]
 *       m1/m2/parity 取除 k 外的最小值/次小值/符号
 *       out_k = ±int(0.75 * min_except_k)
 *   立即更新 total 与 msg（layered）
 *   每轮结束做一次 H·c^T 检查，通过即提前退出。
 *
 * 只用于 CPU 参考与 tiled 金版；容量固定 Zc<=128。
 */
#include <stdint.h>

#include "wl_ldpc_bg1.h"
#include "wl_ldpc_bg1_tables.h"

#define BG1_MAXD 20

static int32_t s_total[WL_BG1_MAX_N] __attribute__((aligned(8)));
static int16_t s_msg[WL_BG1_MAX_E][WL_BG1_MAX_ZC]
    __attribute__((aligned(8)));
static int s_eoff[WL_BG1_ROWS + 1];
static int32_t s_min1[WL_BG1_MAX_ZC];
static int32_t s_min2[WL_BG1_MAX_ZC];
static uint8_t s_arg[WL_BG1_MAX_ZC];
static uint8_t s_par[WL_BG1_MAX_ZC];

static const int16_t (*bg1_shift(int zc))[WL_BG1_COLS]
{
    int ils = wl_bg1_ils_for_zc(zc);
    if (ils == 0) return wl_bg1_ils0_shift;
    if (ils == 2) return wl_bg1_ils2_shift;
    return 0;
}

int wl_ldpc_bg1_syndrome_ok(int zc, const uint8_t *cw)
{
    const int16_t (*sh)[WL_BG1_COLS] = bg1_shift(zc);
    int r, c, i;
    if (!sh || zc <= 0 || zc > WL_BG1_MAX_ZC) return 0;
    for (r = 0; r < WL_BG1_ROWS; r++) {
        int cols[BG1_MAXD], shs[BG1_MAXD], deg = 0;
        for (c = 0; c < WL_BG1_COLS; c++) {
            if (sh[r][c] >= 0) {
                cols[deg] = c;
                shs[deg] = (int)sh[r][c] % zc;
                deg++;
            }
        }
        for (i = 0; i < zc; i++) {
            int parity = 0, k;
            for (k = 0; k < deg; k++) {
                int pos = i + shs[k];
                if (pos >= zc) pos -= zc;
                parity ^= (cw[cols[k] * zc + pos] & 1u);
            }
            if (parity) return 0;
        }
    }
    return 1;
}

int wl_ldpc_bg1_decode(int zc, const int32_t *llr, int max_iter, uint8_t *cw)
{
    const int16_t (*sh)[WL_BG1_COLS] = bg1_shift(zc);
    int r, c, k, i, iter;
    int n;

    if (!sh || !llr || !cw || zc <= 0 || zc > WL_BG1_MAX_ZC || max_iter <= 0)
        return -1;
    n = WL_BG1_COLS * zc;

    for (i = 0; i < n; i++) s_total[i] = llr[i];
    {
        int e = 0;
        for (r = 0; r < WL_BG1_ROWS; r++) {
            s_eoff[r] = e;
            for (c = 0; c < WL_BG1_COLS; c++)
                if (sh[r][c] >= 0) e++;
        }
        s_eoff[WL_BG1_ROWS] = e;
        for (i = 0; i < e * zc; i++) ((int16_t *)s_msg)[i] = 0;
    }

    for (iter = 0; iter < max_iter; iter++) {
        int ok = 1;
        for (r = 0; r < WL_BG1_ROWS; r++) {
            int cols[BG1_MAXD];
            int shs[BG1_MAXD];
            int deg = 0;
            int ebase = s_eoff[r];
            for (c = 0; c < WL_BG1_COLS; c++) {
                if (sh[r][c] >= 0) {
                    cols[deg] = c;
                    shs[deg] = (int)sh[r][c] % zc;
                    deg++;
                }
            }
            if (deg == 0) continue;

            /* CN：每个提升 i 上的一次遍历算 m1/m2/arg/parity */
            for (i = 0; i < zc; i++) {
                int32_t m1 = 0x7fffffff, m2 = 0x7fffffff;
                int arg = 0, par = 0;
                for (k = 0; k < deg; k++) {
                    int pos = i + shs[k];
                    int idx;
                    if (pos >= zc) pos -= zc;
                    idx = cols[k] * zc + pos;
                    int32_t v = s_total[idx] - (int32_t)s_msg[ebase + k][i];
                    int32_t av;
                    if (v < 0) { par ^= 1; av = -v; }
                    else av = v;
                    if (av < m1) { m2 = m1; m1 = av; arg = k; }
                    else if (av < m2) m2 = av;
                }
                s_min1[i] = m1;
                s_min2[i] = m2;
                s_arg[i] = (uint8_t)arg;
                s_par[i] = (uint8_t)par;
            }

            /* VN：按层立即更新 total 与 msg（与 Python 逐边即时更新一致） */
            for (k = 0; k < deg; k++) {
                int col = cols[k];
                int s = shs[k];
                for (i = 0; i < zc; i++) {
                    int pos = i + s;
                    int idx;
                    if (pos >= zc) pos -= zc;
                    idx = col * zc + pos;
                    int32_t old = (int32_t)s_msg[ebase + k][i];
                    int32_t v = s_total[idx] - old;
                    int32_t mag = (k == (int)s_arg[i]) ? s_min2[i] : s_min1[i];
                    int32_t out;
                    int par = s_par[i];
                    if (v < 0) par ^= 1;
                    if (mag == 0x7fffffff) mag = 0;
                    mag = (mag * 3) >> 2;          /* floor(0.75 * mag) */
                    out = par ? -mag : mag;
                    s_total[idx] += out - old;
                    s_msg[ebase + k][i] = (int16_t)out;
                }
            }
        }

        /* 提前终止：硬判 + 伴随式 */
        for (i = 0; i < n; i++) cw[i] = (s_total[i] < 0) ? 1u : 0u;
        ok = wl_ldpc_bg1_syndrome_ok(zc, cw);
        if (ok) return iter + 1;
    }
    return max_iter;
}
