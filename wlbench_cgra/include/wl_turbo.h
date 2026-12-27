/* wl_turbo.h —— LTE Turbo (K=104, QPP f1=7 f2=26) max-log-MAP 参考译码。
 *
 * 算法口径 = GPCP_RTL/proto/models/lte_pdsch.py: turbo_decode / _siso
 * （double 运算、8 迭代、三拍零终止）。用于 P4.2 跨制式块的 CPU 金版。
 */
#ifndef WLBENCH_TURBO_H
#define WLBENCH_TURBO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WL_TURBO_K        104
#define WL_TURBO_TAIL     4
#define WL_TURBO_NPOL     (WL_TURBO_K + WL_TURBO_TAIL)   /* 108 */
#define WL_TURBO_F1       7
#define WL_TURBO_F2       26
#define WL_TURBO_E        800
#define WL_TURBO_Q        256
#define WL_TURBO_NEG      (-(1 << 28))
#define WL_TURBO_CLAMP    2000000

static inline int32_t wl_turbo_q(double x)
{
    double v = x * (double)WL_TURBO_Q;
    return (int32_t)(v >= 0.0 ? v + 0.5 : v - 0.5);
}

/* 解速率匹配（RV=0, E=800）：E 个 LLR -> d0/p1/p2 各 NPOL 个 double。 */
void wl_turbo_de_rate_match(const double *e_llr, double *d0, double *p1,
                            double *p2);

/* d0/p1/p2 各 NPOL 个 double LLR（e 经解速率匹配后的三元组）；
 * hard 输出 NPOL 个 0/1（前 K 为信息位，再 3 个尾位，第 4 尾位固定 0）。
 * 返回使用的迭代次数（=iters）。 */
int wl_turbo_decode(int iters, const double *d0, const double *p1,
                    const double *p2, uint8_t *hard);

/* P4.2b：Q256 定点 max-log-MAP 译码（与 tiled CGRA 核逐位同口径）。 */
int wl_turbo_decode_q(int iters, const double *d0, const double *p1,
                      const double *p2, uint8_t *hard);

/* P4.2b：tiled CGRA 递推版（需链接 tiled stubs）。 */
int wl_turbo_decode_cgra(int iters, const double *d0, const double *p1,
                         const double *p2, uint8_t *hard);

/* P4.2b：Q256 定点单 SISO（供 lte_stages.inc 的 LTE PDSCH 整链注入）。 */
void siso_cgra(const int32_t *sys, const int32_t *par, const int32_t *apr,
               int n, int end_zero, int32_t *ext, uint8_t *hard);

#ifdef __cplusplus
}
#endif

#endif /* WLBENCH_TURBO_H */
