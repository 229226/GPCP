#ifndef WL_LDPC_CGRA_COMPACT_H
#define WL_LDPC_CGRA_COMPACT_H

/* wl_ldpc_cgra_compact.h —— layer_22 紧凑单层 ABI（契约 C-COMPACT-ABI@1）
 *
 * 真实叶核的 post/msg 全局视图（2640/9920 字）超出 spad 单页窗口；紧凑 ABI 把
 * layer_22 实际触及的数据重排进 spad word 0 起的 496 字 data 区：word 0..239 为
 * post 三列，word 256..495 为该层 msg 区，word 240..255 留给段间/中转。host 包装
 * 负责 pack/unpack，消费者只使用下列两个符号。
 */
#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

#define WL_LDPC_COMPACT_ZC 80             /* 提升因子 */
#define WL_LDPC_COMPACT_DEG 3             /* layer_22 度数 */
#define WL_LDPC_COMPACT_LBASE 9680        /* layer_22 边消息基址 */
#define WL_LDPC_COMPACT_DATA_WORDS 496    /* 微码数据区字数 */
#define WL_LDPC_COMPACT_MSG_OFF 256       /* msg 区在 data 内的起点 */
#define WL_LDPC_COMPACT_SCALE_Q16 49152   /* 3 << 14 */

/* 微码侧叶核：data 为 spad word 0 起的 496 字数据区（由 ldpcs22_compact.c 定义）。 */
void wl_ldpc_layer_22_compact(int32_t *data);

/* host 包装：pack post/msg 到 data，执行 layer_22，再逆映射回写 post/msg。
 * 纯函数式搬运，无全局状态；同一输入重复调用结果一致。 */
void wl_ldpc_layer_22_compact_host(int32_t *post, int32_t *msg);

WL_EXTERN_C_END

#endif