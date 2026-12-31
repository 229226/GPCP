#ifndef WL_LDPC_TILED_RG_H
#define WL_LDPC_TILED_RG_H

/* wl_ldpc_tiled_rg.h —— tiled LDPC 通用“行组”调度器（row-group runner）
 *
 * 适用族：分层 min-sum 的校验行组（每层 Z 行按 <=16 行一组），每组 <=8 条边，
 * 复用 DEG8 五核链（LTE 大层 A/B 块布局，SPAD 0..18）。标准差异全部在描述符
 * 表里（层表、行分组、lane 表、Zc），调度器本身不含任何标准专用代码。
 */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t  *grp_layer;    /* [ngroups] 组所属层 */
    const uint8_t  *grp_row0;     /* [ngroups] 起始校验行 */
    const uint8_t  *grp_tiles;    /* [ngroups] 有效 tile 数（=行数, <=16） */
    const uint8_t  *layer_deg;    /* [mb] 每层边数（msg tstep） */
    const uint64_t (*post_tabs)[8];  /* [ngroups][8] post lane 表 */
    const uint64_t (*msg_tabs)[8];   /* [ngroups][8] msg lane 表 */
    uint32_t ngroups;
    uint32_t zc;                  /* post 行回绕 mod（=Z） */
    uint32_t lanes;               /* 每组 lane 数（8） */
    uint32_t tdst;                /* 每 tile 步距（128 字） */
    uint32_t kernel_row;          /* 内核链起始 IMEM 行 */
    uint32_t kernel_cycles;       /* 内核链拍数（DEG8 = 353） */
    uint32_t kernel_deg;          /* 内核链 DEG（8；patch 缓存用） */
    uint32_t msg_burst;           /* 1 = msg 转置布局 + AGU burst（lane_base|0x80） */
    uint32_t msg_words;           /* msg 工作区字数（解码入口清零用） */
    const uint8_t *grp_post_burst;  /* [ngroups] 1 = 第 g 组 post gather/scatter 走
                                     CTRL[13] lane-major burst（cgracc.ldpc_rg 规划：
                                     tiles==16 且 zc>=16）；0 或 NULL = element 单拍 */
    const uint32_t (*grp_plan)[4];  /* [ngroups][4] 生成的行组派发控制字
                                     (pg, mg, ps, ms)；NULL → 通用路径（wl_tiled_rg_group） */
    const int32_t *msg_zero;        /* ≥ msg_words 字的零源：首迭代 msg gather 从它读
                                     （等价入口清零 msg；NULL → 旧清零路径） */
} wl_tiled_rg_desc_t;

/* 1 = 描述符带生成派发计划且几何满足快路径（lane 表双 bank，需 msg_burst） */
int wl_tiled_rg_plan_ok(const wl_tiled_rg_desc_t *d);

/* 一次性预热：常量/IMEM 装载（同步跑一次 DEG10 全链）+ patch DEG8。 */
void wl_tiled_rg_preheat(void);

/* 单组：gather post/msg → 内核（DEG8 链）→ scatter msg/post。 */
void wl_tiled_rg_group(const wl_tiled_rg_desc_t *d, uint32_t g,
                       int32_t *post, int32_t *msg);

/* 一次迭代：顺序跑完描述符的全部 ngroups 组。 */
void wl_tiled_rg_iter(const wl_tiled_rg_desc_t *d, int32_t *post, int32_t *msg);

/* C7：一次迭代（msg_zero_src != NULL 时 msg gather 从该零区读：首迭代免清零；
 * 仅在 wl_tiled_rg_plan_ok(d) 时生效，否则等价 wl_tiled_rg_iter）。 */
void wl_tiled_rg_iter_ex(const wl_tiled_rg_desc_t *d, int32_t *post,
                         int32_t *msg, const int32_t *msg_zero_src);

/* C7：硬判决向量化（8 个 int32 符号位拼 1 个 64-bit 字写 cw，8B 对齐段用
 * 64-bit store；对齐头/尾按字节兜底）。语义同 for v: cw[v]=(post[v]<0)。 */
void wl_tiled_rg_decision(const int32_t *post, uint8_t *cw, uint32_t n);

/* 通用分层解码主循环（调用前须 preheat 一次）：每迭代跑一轮调度器 →
 * D$ 失效 → 读 648/1296 个 post 符号成 cw → 非末轮判伴随式（回调由标准
 * 自带）。新制式只需提供描述符 + 伴随式函数，不使用标准专用驱动代码。 */
int wl_tiled_rg_decode(const wl_tiled_rg_desc_t *d, int32_t *llr, int32_t *msg,
                       int max_iter, uint8_t *cw, uint32_t n,
                       int (*syndrome_ok)(const uint8_t *cw));

#ifdef __cplusplus
}
#endif

#endif /* WL_LDPC_TILED_RG_H */
