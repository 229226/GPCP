/* wl_ldpc_cgra_compact42.h —— 42 层紧凑单层 ABI 内核声明（契约 C-LAYER42-KERNEL@1）
 *
 * 每层叶核 void wl_ldpc_layer_{L}_compact(int32_t *data) 在 L 层紧凑数据区上执行
 * 一次分层 min-sum 更新。对层 L、DEG=d、该层第 k 条边 (col_k, sh_k)：
 *     data[k*80 + r]              = post[col_k*80 + (r+sh_k)%80]   (word 0 .. d*80-1)
 *     data[MSG_OFF + k*80 + r]    = msg[LBASE + r*d + k]           (word MSG_OFF ..)
 *     MSG_OFF = d*80 + 16,  data_words = MSG_OFF + d*80
 * pack/unpack 由 host 包装（C-LAYER42-HOST@1）负责，内核只使用下列符号。
 */
#ifndef WL_LDPC_CGRA_COMPACT42_H
#define WL_LDPC_CGRA_COMPACT42_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

#define WL_LDPC_COMPACT42_ZC 80   /* 提升因子 */

/* 42 层紧凑内核（定义于 wl_ldpc_cgra_compact42.c）。 */
void wl_ldpc_layer_0_compact(int32_t *data);
void wl_ldpc_layer_1_compact(int32_t *data);
void wl_ldpc_layer_2_compact(int32_t *data);
void wl_ldpc_layer_3_compact(int32_t *data);
void wl_ldpc_layer_4_compact(int32_t *data);
void wl_ldpc_layer_5_compact(int32_t *data);
void wl_ldpc_layer_6_compact(int32_t *data);
void wl_ldpc_layer_7_compact(int32_t *data);
void wl_ldpc_layer_8_compact(int32_t *data);
void wl_ldpc_layer_9_compact(int32_t *data);
void wl_ldpc_layer_10_compact(int32_t *data);
void wl_ldpc_layer_11_compact(int32_t *data);
void wl_ldpc_layer_12_compact(int32_t *data);
void wl_ldpc_layer_13_compact(int32_t *data);
void wl_ldpc_layer_14_compact(int32_t *data);
void wl_ldpc_layer_15_compact(int32_t *data);
void wl_ldpc_layer_16_compact(int32_t *data);
void wl_ldpc_layer_17_compact(int32_t *data);
void wl_ldpc_layer_18_compact(int32_t *data);
void wl_ldpc_layer_19_compact(int32_t *data);
void wl_ldpc_layer_20_compact(int32_t *data);
void wl_ldpc_layer_21_compact(int32_t *data);
void wl_ldpc_layer_22_compact(int32_t *data);
void wl_ldpc_layer_23_compact(int32_t *data);
void wl_ldpc_layer_24_compact(int32_t *data);
void wl_ldpc_layer_25_compact(int32_t *data);
void wl_ldpc_layer_26_compact(int32_t *data);
void wl_ldpc_layer_27_compact(int32_t *data);
void wl_ldpc_layer_28_compact(int32_t *data);
void wl_ldpc_layer_29_compact(int32_t *data);
void wl_ldpc_layer_30_compact(int32_t *data);
void wl_ldpc_layer_31_compact(int32_t *data);
void wl_ldpc_layer_32_compact(int32_t *data);
void wl_ldpc_layer_33_compact(int32_t *data);
void wl_ldpc_layer_34_compact(int32_t *data);
void wl_ldpc_layer_35_compact(int32_t *data);
void wl_ldpc_layer_36_compact(int32_t *data);
void wl_ldpc_layer_37_compact(int32_t *data);
void wl_ldpc_layer_38_compact(int32_t *data);
void wl_ldpc_layer_39_compact(int32_t *data);
void wl_ldpc_layer_40_compact(int32_t *data);
void wl_ldpc_layer_41_compact(int32_t *data);

WL_EXTERN_C_END

#endif /* WL_LDPC_CGRA_COMPACT42_H */
