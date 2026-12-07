#ifndef WL_LDPC_CGRA_COMPACT42_HOST_H
#define WL_LDPC_CGRA_COMPACT42_HOST_H

/* wl_ldpc_cgra_compact42_host.h —— 42 层紧凑单层 ABI 的 host 包装
 * （契约 C-LAYER42-HOST@1）
 *
 * 每层 host 包装按 C-LAYER42-KERNEL@1 的 data 布局 pack post/msg、执行该层
 * 紧凑内核、再 unpack 回写。视图 stride=96（96=3×32，避免 hw-loop 平移后
 * 物理 bank 冲突），MSG_OFF = DEG*96，data_words = DEG*96*2。
 */
#include <stdint.h>

#include "wl_compat.h"
#include "wl_ldpc_cgra_compact42.h"

WL_EXTERN_C_BEGIN

#define WL_LDPC_COMPACT42_HOST_ZC 80             /* 提升因子/列数 */
#define WL_LDPC_COMPACT42_HOST_STRIDE 96         /* 视图 stride（96=3×32） */
#define WL_LDPC_COMPACT42_HOST_SCALE_Q16 49152   /* host 黄金版归一化因子 3<<14 */
#define WL_LDPC_COMPACT42_HOST_MSG_OFF(d) \
    ((d) * WL_LDPC_COMPACT42_HOST_STRIDE)
#define WL_LDPC_COMPACT42_HOST_DATA_WORDS(d) \
    (WL_LDPC_COMPACT42_HOST_MSG_OFF(d) + (d) * WL_LDPC_COMPACT42_HOST_STRIDE)

/* host 包装：pack post/msg 到 data，执行该层，再逆映射回写 post/msg。
 * 纯搬运 + 确定性执行，无全局状态；同一输入重复调用结果一致。 */
void wl_ldpc_layer_0_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_1_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_2_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_3_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_4_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_5_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_6_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_7_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_8_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_9_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_10_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_11_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_12_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_13_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_14_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_15_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_16_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_17_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_18_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_19_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_20_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_21_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_22_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_23_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_24_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_25_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_26_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_27_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_28_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_29_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_30_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_31_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_32_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_33_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_34_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_35_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_36_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_37_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_38_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_39_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_40_compact_host(int32_t *post, int32_t *msg);
void wl_ldpc_layer_41_compact_host(int32_t *post, int32_t *msg);

/* 契约 C-LDPC-ASYNC@1：分层异步 launch/join（双页/双组重叠）。
 * page 0/1 选 spad 视图组 0/1（各 2048 字，对应页组 0/1 与 2/3）。
 * launch 以 upload_async + 非阻塞 run_row_page_bank_async（按层 bank 0/1）发起（DMA 上传与阵列计算
 * 在 VP 时间轴重叠，不等待）；join 处 array_wait(收敛阵列)+dma_wait(收敛上传)
 * +download 后 unpack。launch/join 必须成对；run_sync = launch + join，数值与
 * wl_ldpc_layer_{L}_compact_host 逐位一致。失败返回非 0。 */
int wl_ldpc_layer_launch(int L, int32_t *post, int32_t *msg, int page);
int wl_ldpc_layer_join(int L, int32_t *post, int32_t *msg);
int wl_ldpc_layer_run_sync(int L, int32_t *post, int32_t *msg, int page);

WL_EXTERN_C_END

#endif /* WL_LDPC_CGRA_COMPACT42_HOST_H */