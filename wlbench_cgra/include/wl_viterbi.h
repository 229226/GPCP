/* wl_viterbi.h —— K=7（64 状态）软判决 Viterbi：host 参考 + in/out 分离的下沉 ABI
 *
 * 语义与 wlbench_cgra/core/wl_phy_fixed.c 的 fx_viterbi/fx_trellis 逐位一致。
 *
 * 下沉形态（见 wl_viterbi_blk.c）：ACS 前向拆成 2×32 状态子内核，**输入/输出分离**：
 *   in  : [0..63] pm，[64] l0，[65] l1                （66 字）
 *   out : [0..63] npm，[64] declo，[65] dechi         （66 字）
 * trellis 表是固定常量，已**烤进代码**（±l0/±l1），内核无需表加载。
 * traceback 串行逆序，留在 host。
 *
 * 适用精度：`int-exact`。
 */
#ifndef WL_VITERBI_H
#define WL_VITERBI_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

#define WL_VIT_STATES 64
#define WL_VIT_NULL   (-1000000000)

#define WL_VIT_IN_WORDS  66
#define WL_VIT_OUT_WORDS 66
#define WL_VIT_PM        0
#define WL_VIT_L0        64
#define WL_VIT_L1        65
#define WL_VIT_DEC       64   /* out[64]=declo, out[65]=dechi */

void wl_viterbi_tables(void);

/* host 参考解码（逐位等价 fx_viterbi）。 */
int wl_viterbi_ref(const int16_t *llr, int n, uint8_t *out, uint64_t *dec);

/* 下沉内核：2×32 状态 ACS，in/out 分离。 */
void viterbi_acs0_blk(const int32_t *in, int32_t *out);
void viterbi_acs1_blk(const int32_t *in, int32_t *out);

/* host 打包/调用/解包：一步 ACS，返回 64 位 decision。
 * inbuf ≥ WL_VIT_IN_WORDS，outbuf ≥ WL_VIT_OUT_WORDS。 */
uint64_t wl_viterbi_step_host(int32_t *pm, int32_t l0, int32_t l1,
                              int32_t *inbuf, int32_t *outbuf);

WL_EXTERN_C_END

#endif /* WL_VITERBI_H */
