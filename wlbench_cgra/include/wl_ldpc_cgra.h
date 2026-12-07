/* wl_ldpc_cgra.h —— BG2/Zc=80 归一化 min-sum 分层译码叶核契约（C-LDPC@1）
 *
 * 逐层宏生成 42 个叶核（BG2 MB=42），每层固定 Zc=80 的度数、无运行期 layer
 * 下标；主机侧 wl_ldpc_decode_cgra 顺序调度 42 层完成一次迭代扫描，最后硬判
 * 写 cw[4160]。数值语义与 wl_ldpc_decode(zc=80, layered=1) 逐位一致（R4）。
 *
 * post[4160]：后验 LLR（int32）；msg[15760]：边消息（197*80）。
 * 提供者保证：llr 前 160 位打孔擦除（0）由调用方按序初始化。
 */
#ifndef WL_LDPC_CGRA_H
#define WL_LDPC_CGRA_H

#include <stdint.h>

#include "wl_compat.h"
#include "wl_fixed.h"

WL_EXTERN_C_BEGIN

#define WL_LDPC_CGRA_ZC 80      /* 提升因子 */
#define WL_LDPC_CGRA_N  4160    /* 码字比特 = 52*80 */
#define WL_LDPC_CGRA_M  3360    /* 校验比特 = 42*80 */
#define WL_LDPC_CGRA_E  15760   /* 边数 = 197*80 */
#define WL_LDPC_CGRA_MB 42      /* BG2 校验行块数 */

/* 归一化因子 3/4 的 Q16 表示；wl_q16_mul(a, 49152) == (a*3)/4（a>=0）。 */
#define WL_LDPC_CGRA_SCALE_Q16 49152

/* 逐层归一化 min-sum CN/VN 更新，固定 Zc=80 度数，宏生成 L = 0..41。 */
void wl_ldpc_layer_0_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_1_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_2_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_3_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_4_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_5_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_6_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_7_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_8_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_9_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_10_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_11_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_12_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_13_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_14_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_15_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_16_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_17_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_18_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_19_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_20_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_21_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_22_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_23_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_24_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_25_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_26_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_27_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_28_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_29_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_30_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_31_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_32_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_33_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_34_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_35_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_36_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_37_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_38_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_39_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_40_cgra(int32_t *post, int32_t *msg, wl_q16 scale);
void wl_ldpc_layer_41_cgra(int32_t *post, int32_t *msg, wl_q16 scale);

/* 主机侧调度：迭代 max_iter 次，每轮依次调 42 层，硬判写 cw[4160]。
 * 返回实际迭代次数；与 wl_ldpc_decode(80, llr, max_iter, 1, cw) 逐位一致。 */
int wl_ldpc_decode_cgra(const int32_t *llr, int max_iter, uint8_t *cw);

WL_EXTERN_C_END

#endif /* WL_LDPC_CGRA_H */