/* wl_ldpc_cgra_decode42.h —— 混合 decode 集成（契约 C-DECODE-PIPE@1）
 *
 * 默认（无开关）逐层走原始 host 宏路径 wl_ldpc_layer_{L}_cgra（scale=49152），
 * 与 wl_ldpc_decode_cgra 逐位一致；仅显式 WL_LDPC_CGRA_COMPACT=1 才把层下沉到
 * 紧凑单层 ABI（wl_ldpc_layer_{L}_compact_host）。循环/迭代/syndrome 判停/硬判
 * 写 cw 语义与 wl_ldpc_decode_cgra 一致。
 *
 * 可下沉集由 layers42 VERDICT=OK 的层决定，调用方构造 use_cgra[42]。
 */
#ifndef WL_LDPC_CGRA_DECODE42_H
#define WL_LDPC_CGRA_DECODE42_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

/* 混合分层译码：llr[4160] → cw[4160]，返回实际迭代次数（未收敛时为 max_iter）。
 * 纯函数：同一输入（含同一 use_cgra）重复调用结果一致。 */
int wl_ldpc_decode_cgra_mixed(const int32_t *llr, int max_iter, uint8_t *cw,
                              const int *use_cgra);

/* 双 CB 交错译码（C-DECODE-PIPE@1）：A/B 独立状态，按层交错 launch/join
 * （A 用 page 组0、B 用 page 组1），使 B 的上传与 A 的阵列计算重叠（R2）。
 * 输出与分别调用 wl_ldpc_decode_cgra_mixed 逐位一致；各 CB 独立收敛停止。
 * HAL 失败时内部回退同步路径。返回 0，iterA/iterB 回填各自迭代数。 */
int wl_ldpc_decode_cgra_mixed_pair(const int32_t *llrA, const int32_t *llrB,
                                   int max_iter, uint8_t *cwA, uint8_t *cwB,
                                   const int *useA, const int *useB,
                                   int *iterA, int *iterB);

/* 解码后台化（C-DECODE-PIPE@1 / R3）：submit 预发起首层阵列计算后立即返回
 * （不阻塞到完成），调用方可继续 CPU 侧工作；finish 收敛并返回实际迭代数。
 * submit 重入返回 -1；finish 无 pending 返回 -1；二者由 pending 标志保护。 */
int wl_ldpc_decode_async_submit(const int32_t *llr, int max_iter, uint8_t *cw,
                                const int *use_cgra);
int wl_ldpc_decode_async_finish(void);

WL_EXTERN_C_END

#endif /* WL_LDPC_CGRA_DECODE42_H */