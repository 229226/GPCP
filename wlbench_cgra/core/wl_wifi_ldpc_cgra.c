/* wl_wifi_ldpc_cgra —— WiFi N648_R12（Z=27）tiled 描述符实例。
 *
 * 标准差异（层表、行分组、lane 表、Zc）全部在生成的 wl_wifi_lanes.h 里；
 * 调度逻辑在通用行组调度器 wl_ldpc_tiled_rg.c（gather post/msg → 复用 LTE
 * 大层 DEG8 五核链 353 拍 → scatter msg/post）。本文件只做三件事：
 *   1) 把生成的表装进 wl_tiled_rg_desc_t 描述符；
 *   2) 解码主循环（每迭代 = 调度器跑完 24 组，随后 CPU 硬判决 + 伴随式）；
 *   3) 差分台入口与组元数据访问器。
 *
 * 24 组/迭代 = 12 层 × 2 行组（16 + 11 行）；deg=7 的层第 8 条 lane 是
 * const 恒等元（post=+32000 / msg=0）。msg 为转置布局
 * [layer][chunk][k][i]（chunk=16 行，chunk1 补 5 行 pad），AGU burst 搬运；
 * 每调用前 msg 清零（金标准宏版仍是自然序，差分台做映射）。
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_compat.h"
#include "wl_wifi_ldpc.h"
#include "wl_wifi_lanes.h"
#include "wl_ldpc_tiled_rg.h"

#if defined(WL_CGRA_TILED)
#include "gpcp_cgra_rt.h"

static const wl_tiled_rg_desc_t wl_wifi_rg_desc = {
    .grp_layer = wl_wifi_grp_layer,
    .grp_row0 = wl_wifi_grp_row0,
    .grp_tiles = wl_wifi_grp_tiles,
    .layer_deg = wl_wifi_layer_deg,
    .post_tabs = wl_wifi_post0,
    .msg_tabs = wl_wifi_msg0,
    .ngroups = WL_WIFI_LANES_GROUPS,
    .zc = WL_WIFI_LANES_Z,
    .lanes = 8u,
    .tdst = 128u,
    .kernel_row = 0u,
    .kernel_cycles = 353u,      /* LTE 大层 DEG8 五核链 */
    .kernel_deg = 8u,
    .msg_burst = 1u,            /* msg 转置布局 + AGU burst */
    .msg_words = WL_WIFI_MSG_WORDS,
    .grp_post_burst = wl_wifi_grp_post_burst, /* cgracc.ldpc_rg 规划 */
    .grp_plan = wl_wifi_rg_step,             /* C7 生成派发计划（双 bank） */
    .msg_zero = wl_wifi_msg_zero,            /* 首迭代 msg 零源 */
};

/* 一次性预热：装 ldpcbig 常量/IMEM 并 patch 到 DEG8 五核链。 */
void wl_wifi_preheat(void)
{
    wl_tiled_rg_preheat();
}

/* 差分台入口：单组（层 L 的行组 g）跑完整 gather+内核+scatter。 */
void wl_wifi_test_group(int g, int32_t *post, int32_t *msg)
{
    wl_tiled_rg_group(&wl_wifi_rg_desc, (uint32_t)g, post, msg);
    rt_dcache_flush();    /* bench 读引擎写回的 post/msg 前失效 D$ */
}

void wl_wifi_group_desc(int g, int *layer, int *row0, int *tiles)
{
    *layer = (int)wl_wifi_grp_layer[g];
    *row0 = (int)wl_wifi_grp_row0[g];
    *tiles = (int)wl_wifi_grp_tiles[g];
}

int wl_wifi_decode_cgra_tiled(int32_t *llr, int max_iter, uint8_t *cw)
{
    static int32_t msg[WL_WIFI_MSG_WORDS];
    int32_t *post = llr;
    int iter, v, ok = 0;
    int fast = wl_tiled_rg_plan_ok(&wl_wifi_rg_desc) &&
               wl_wifi_rg_desc.msg_zero != 0;

    if (max_iter < 1)
        max_iter = 1;

    if (!fast) {
        for (v = 0; v < WL_WIFI_MSG_WORDS; v++)
            msg[v] = 0;
        __asm__ __volatile__("fence" ::: "memory");
    }

    /* 调用者须先执行一次 wl_wifi_preheat()（常量/IMEM 常驻，不随调用
     * 重装）——性能基准测的就是纯译码迭代成本。 */

    for (iter = 0; iter < max_iter; iter++) {
        wl_tiled_rg_iter_ex(&wl_wifi_rg_desc, post, msg,
                            (iter == 0 && fast) ? wl_wifi_rg_desc.msg_zero : 0);
        /* CPU 硬判决：post 由引擎写回 RAM（WT），先排空 store buffer，
         * 再 D$ 失效一次后读符号。 */
        rt_dcache_flush();
        wl_tiled_rg_decision(post, cw, WL_WIFI_N);
        if (iter + 1 < max_iter && wl_wifi_syndrome_ok(cw)) {
            ok = 1;
            iter++;
            break;
        }
    }
    return ok ? iter : max_iter;
}

#endif /* WL_CGRA_TILED */
