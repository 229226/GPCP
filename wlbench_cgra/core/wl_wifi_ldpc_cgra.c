/* wl_wifi_ldpc_cgra —— WiFi N648_R12（Z=27）tiled 切片核驱动。
 *
 * 复用 LTE 大层 DEG8 五核链（st4_b→st4→merge_ab→ap4→ap4_b，353 拍）：
 * 每次内核调用 = 一个校验行组的 8 条边（A/B 块布局 0..28），16 tile 并行
 * 处理 16 个连续校验行。层内 27 行 = 2 组（16+11），12 层共 24 组/迭代。
 * deg=7 的层用 const 恒等元（post=+32000/msg=0）填第 8 条边。
 *
 * 与 LTE 大层的差别：
 *   - 无 CTRL[14]（bit8）自动步进：每组显式换 lane 表（表内 src_off 已含
 *     row0 起始偏移），post tstep=1/mod=27（变量字回绕）、msg tstep=DEG/
 *     mod=0（行步进不回绕）；
 *   - 无双 bank c 流水：单组内内核只跑一次（组间串行），post/msg gather
 *     与内核同 bank（bank0）也串行 —— 正确性优先，性能靠后续批处理；
 *   - msg 布局保持自然序（金标准同布局），无转置。
 *
 * 差分语义：post/msg 写回 RAM 后与 wl_wifi_decode_layers（金标准宏版）
 * 逐位一致；解码主循环按组序跑完 24 组 = 一次迭代。
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_compat.h"
#include "wl_wifi_ldpc.h"
#include "wl_wifi_lanes.h"
#include "wifi_ldpc_648_r12.h"

#if defined(WL_CGRA_TILED)
#include "cgracc_target.h"
#include "gpcp_cgra_rt.h"

extern void cgracc_spad_invalidate_keep_imem(void);
extern uint32_t cgracc_stub_err;

/* 差分台用的层元数据（wl_wifi_lanes.h 里是 static，这里给公开别名）。 */
static const uint8_t ww_layer_deg[WL_WIFI_MB] = {
    7, 8, 7, 7, 7, 8, 7, 7, 8, 7, 8, 7
};
const uint8_t wl_wifi_layer_deg_pub[WL_WIFI_MB] = {
    7, 8, 7, 7, 7, 8, 7, 7, 8, 7, 8, 7
};
const uint16_t wl_wifi_layer_lbase_pub[WL_WIFI_MB] = {
    0, 189, 405, 594, 783, 972, 1188, 1377, 1566, 1782, 1971, 2187
};

/* 大层 DEG8 五核链（0x0528 pe_flip32=1 由行启动字 bit26 携带）。 */
extern void wl_tslice_ldpcbig_spad(void);
extern void wl_tslice_ldpcbig_patch(int deg);
#define WW_LDPCBIG_ROW      0u
#define WW_LDPCBIG8_CYCLES  353u

/* ---- 全部走官方 HAL（cgracc_target.h）----
 * post/msg 每组各一张 8-lane 表；每次搬运 = setup_tab（写 SRC/TILES/
 * TSTEP/TDST/lane 表）+ gather_run_lb（0x0520 单笔启动，SRC 在高 32）。
 * 与 LTE 小层调度同路径，无自定义寄存器操作。 */

#define WW_G_GROUPS WL_WIFI_LANES_GROUPS

/* 单组搬运：dir=0 gather / 1 scatter。post 用 tstep=1/mod=27、
 * msg 用 tstep=deg/mod=0；tdst=128、dstbase=0。 */
static void ww_xfer(int g, int dir, uint32_t src_byte, int is_post,
                    uint32_t tiles, uint32_t deg)
{
    const uint64_t *tab = is_post ? wl_wifi_post0[g] : wl_wifi_msg0[g];
    const uint32_t tstep = is_post ? 1u : deg;
    const uint32_t mod = is_post ? 27u : 0u;
    cgracc_target_gather_setup_tab(CGRA_TARGET_BASE, src_byte, tiles, 8u,
                                   tstep, mod, 128u, 0u, tab, 8u);
    (void)cgracc_target_gather_run(CGRA_TARGET_BASE, dir);
}

/* 单组：gather post/msg → 内核（DEG8 五核链）→ scatter msg/post。 */
static void ww_group(int g, int32_t *post, int32_t *msg,
                     uint32_t post_src, uint32_t msg_src)
{
    const uint32_t layer = wl_wifi_grp_layer[g];
    const uint32_t tiles = wl_wifi_grp_tiles[g];
    const uint32_t deg = ww_layer_deg[layer];

    ww_xfer(g, 0, post_src, 1, tiles, deg);
    ww_xfer(g, 0, msg_src, 0, tiles, deg);

    wl_tslice_ldpcbig_patch(8);
    if (cgracc_target_run_row(CGRA_TARGET_BASE, WW_LDPCBIG_ROW,
                              WW_LDPCBIG8_CYCLES))
        cgracc_stub_err++;

    ww_xfer(g, 1, msg_src, 0, tiles, deg);
    ww_xfer(g, 1, post_src, 1, tiles, deg);
}

/* 一次性预热：装 ldpcbig 常量/IMEM（桩同步跑 462 拍 DEG10 全链）并
 * patch 到 DEG8 五核链。所有 ww_group 调用前必须先调一次。 */
void wl_wifi_preheat(void)
{
    cgracc_spad_invalidate_keep_imem();
    wl_tslice_ldpcbig_spad();
    wl_tslice_ldpcbig_patch(8);
}

/* 差分台入口：单组（层 L 的组 g）跑完整 gather+内核+scatter。
 * 单组模式（tiles=16/11 由表给出）；金标准侧由 bench 负责。 */
void wl_wifi_test_group(int g, int32_t *post, int32_t *msg)
{
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t msg_src = (uint32_t)(uintptr_t)msg;
    ww_group(g, post, msg, post_src, msg_src);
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
    static int32_t msg[WL_WIFI_E];
    int32_t *post = llr;
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t msg_src = (uint32_t)(uintptr_t)msg;
    int iter, v, ok = 0;

    if (max_iter < 1)
        max_iter = 1;

    for (v = 0; v < WL_WIFI_E; v++)
        msg[v] = 0;
    __asm__ __volatile__("fence" ::: "memory");

    /* 大层常量/IMEM 首次装载 + DEG8 链 patch（一次，全程不变）：
     * 桩同步跑一次 462 拍全链（DEG10 默认链），兼做常量上传；IMEM/常量
     * 之后常驻。数据区不被该次调用触碰（下写任意初值即可 —— 这里用
     * post[0..3] 的初值，随后第一组的 gather 会覆盖数据区）。 */
    wl_wifi_preheat();

    for (iter = 0; iter < max_iter; iter++) {
        for (int g = 0; g < WL_WIFI_LANES_GROUPS; g++)
            ww_group(g, post, msg, post_src, msg_src);
        /* CPU 硬判决：post 由引擎写回 RAM（WT），先排空 store buffer，
         * 再 D$ 失效一次后读符号。 */
        rt_dcache_flush();
        for (v = 0; v < WL_WIFI_N; v++)
            cw[v] = (uint8_t)(post[v] < 0);
        if (iter + 1 < max_iter && wl_wifi_syndrome_ok(cw)) {
            ok = 1;
            iter++;
            break;
        }
    }
    return ok ? iter : max_iter;
}

#endif /* WL_CGRA_TILED */
