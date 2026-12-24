#ifndef WL_WIFI_LDPC_H
#define WL_WIFI_LDPC_H

/* wl_wifi_ldpc.h —— IEEE 802.11-2020 N648_R12（Z=27、12x24、rate 1/2）
 * 归一化 min-sum 分层译码（金标准宏版 + tiled 驱动共用接口）。
 */
#include <stdint.h>
#include <stddef.h>

WL_EXTERN_C_BEGIN

#define WL_WIFI_ZC   27     /* 提升因子 */
#define WL_WIFI_MB   12     /* 校验行块数 = 层数 */
#define WL_WIFI_NB   24     /* 变量列块数 */
#define WL_WIFI_N    648    /* 码字比特 */
#define WL_WIFI_K    324    /* 信息比特 */
#define WL_WIFI_E    2376   /* 边数 = 88 * 27 */

/* 金标准宏版：12 个逐层叶核（顺序 = 基图行序）。 */
extern void (*const wl_wifi_layers[WL_WIFI_MB])(int32_t *post, int32_t *msg);

/* 伴随式校验（按 wifi_ldpc_base 移位表）。 */
int wl_wifi_syndrome_ok(const uint8_t *cw);

/* 分层解码（金标准）。llr 就地作 post 工作区，返回实际迭代次数。 */
int wl_wifi_decode_layers(int32_t *llr, int max_iter, uint8_t *cw);

/* tiled 路径（wl_wifi_ldpc_cgra.c）：语义与金标准逐位一致。
 * 调用前必须已执行一次 wl_wifi_preheat()（常量/IMEM 常驻，不随调用重装）。 */
int wl_wifi_decode_cgra_tiled(int32_t *llr, int max_iter, uint8_t *cw);
/* tiled 一次性预热（常量/IMEM 装载 + DEG8 链 patch）；差分台/基准用。 */
void wl_wifi_preheat(void);
/* tiled 单层差分入口与组元数据访问器（bench 用）。 */
void wl_wifi_test_group(int g, int32_t *post, int32_t *msg);
void wl_wifi_group_desc(int g, int *layer, int *row0, int *tiles);

/* 确定性测试 LLR（xorshift32，±1000 内）。 */
void wl_wifi_test_llr(uint32_t seed, int32_t *llr);

WL_EXTERN_C_END

#endif /* WL_WIFI_LDPC_H */
