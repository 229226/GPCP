/* wl_ldpc_tiled_rg —— tiled LDPC 通用行组调度器实现（见头文件说明）。
 *
 * 搬运：直接写 AGU 寄存器（0x0404 SRC、0x0408 TILES、0x0410 TSTEP+MOD、
 * 0x0418 TDST、0x0420 lane 表），0x0400 CTRL 32-bit 启动并同地址轮询。
 * 每组把 post 表装 lane 基址 0、msg 表装基址 8，只装一次、4 次搬运复用；
 * 形状（TILES/LANES）按组缓存；内核链 patch 按 DEG 缓存。
 *
 * msg_burst=1 时：msg 走转置布局 [layer][chunk][k][i]（chunk=16 行），
 * 每个 lane 的 16 字连续 → CTRL[13] burst（lane_base = 8|0x80、tstep=1、
 * mod=0）；post 按描述符 grp_post_burst[]（cgracc.ldpc_rg 规划）：tiles==16
 * 且 zc>=16 的组走同一 CTRL[13] burst（lane_base = 0|0x80、tstep=1、
 * mod=Zc 行回绕，RTL 自动分两段），其余组保持 element 单拍。
 *
 * 内核走 LTE 大层 DEG8 五核链（353 拍）。Zc、层表、行分组、burst 开关全部
 * 由描述符给出；本文件不含标准专用代码。
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_ldpc_tiled_rg.h"

#if defined(WL_CGRA_TILED)
#include "cgracc_target.h"
#include "gpcp_cgra_rt.h"

extern void cgracc_spad_invalidate_keep_imem(void);
extern uint32_t cgracc_stub_err;
extern void wl_tslice_ldpcbig_spad(void);
extern void wl_tslice_ldpcbig_patch(int deg);

#define RG_G_CTRL   0x0400u
#define RG_G_SRC    0x0404u
#define RG_G_TILES  0x0408u
#define RG_G_TSTEP  0x0410u
#define RG_G_TDST   0x0418u
#define RG_G_LANE   0x0420u

#define RG_MSG_LBASE 8u          /* msg 表 lane 基址（post 在 0） */
#define RG_BURST     0x80u       /* CTRL[13]：lane-major burst（经 <<6 入 CTRL） */

static int rg_patched_deg = -1;
static uint32_t rg_tiles_cur = 0xFFFFFFFFu;
static uint32_t rg_tstep_cur = 0xFFFFFFFFu, rg_mod_cur = 0xFFFFFFFFu;

static inline void rg_set_shape(const wl_tiled_rg_desc_t *d, uint32_t tiles)
{
    if (rg_tiles_cur == tiles)
        return;
    rg_tiles_cur = tiles;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + RG_G_TILES) =
        ((uint64_t)d->lanes << 32) | (uint64_t)tiles;
}

static inline void rg_set_tstep(uint32_t tstep, uint32_t mod)
{
    /* P4.21：同一 tstep/mod 不重复写（post 27、msg 0 交替，每 group 少 2 次写） */
    if (rg_tstep_cur == tstep && rg_mod_cur == mod)
        return;
    rg_tstep_cur = tstep;
    rg_mod_cur = mod;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + RG_G_TSTEP) =
        ((uint64_t)(mod & 0xFFFFu) << 32) | (uint64_t)(tstep & 0xFFFFu);
}

/* 一次装两组表：post -> lane 0..lanes-1，msg -> lane 8..8+lanes-1。 */
static inline void rg_load_tabs(const wl_tiled_rg_desc_t *d, uint32_t g)
{
    volatile uint64_t *dst = (volatile uint64_t *)(uintptr_t)
        (CGRA_TARGET_BASE + RG_G_LANE);
    const uint64_t *pt = d->post_tabs[g];
    const uint64_t *mt = d->msg_tabs[g];

    if (d->lanes == 8u) {
        dst[0] = pt[0]; dst[1] = pt[1]; dst[2] = pt[2]; dst[3] = pt[3];
        dst[4] = pt[4]; dst[5] = pt[5]; dst[6] = pt[6]; dst[7] = pt[7];
        dst[8] = mt[0]; dst[9] = mt[1]; dst[10] = mt[2]; dst[11] = mt[3];
        dst[12] = mt[4]; dst[13] = mt[5]; dst[14] = mt[6]; dst[15] = mt[7];
    } else {
        uint32_t i;
        for (i = 0; i < d->lanes; i++) {
            dst[i] = pt[i];
            dst[RG_MSG_LBASE + i] = mt[i];
        }
    }
}

/* 一笔搬运：写 SRC → fence → CTRL 启动（同地址轮询完成）。
 * lane_base 低 6 位是起始 lane，bit7 置位 = CTRL[13] burst。 */
static inline void rg_run(uint32_t lane_base, int dir, uint32_t src_byte)
{
    uint32_t i;
    *(volatile uint32_t *)(uintptr_t)(CGRA_TARGET_BASE + RG_G_SRC) = src_byte;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)(uintptr_t)(CGRA_TARGET_BASE + RG_G_CTRL) =
        1u | ((uint32_t)(dir != 0) << 1) | ((lane_base & 0x3FFu) << 6);
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + RG_G_CTRL);
        if ((st & 2u) && !(st & 1u))
            return;
    }
}

/* P4.21：msg burst 用 0x0520 packed start（SRC 高半 + tstep=1[31:16] +
 * burst[13] + lane_base=8[11:6] + dir[1] + start[0]）省 SRC/tstep/CTRL 三次写。 */
static inline void rg_run_msg_burst(int dir, uint32_t src_byte)
{
    uint32_t i;
    uint64_t w;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    w = ((uint64_t)src_byte << 32)
      | (1ULL << 16)
      | (1ULL << 13)
      | ((uint64_t)RG_MSG_LBASE << 6)
      | ((uint64_t)(dir != 0) << 1)
      | 1ULL;
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + 0x0520u) = w;
    rg_tstep_cur = 1u;
    rg_mod_cur = 0u;
    for (i = 0; i < 400000u; i++) {
        uint32_t st = *(volatile uint32_t *)(uintptr_t)
            (CGRA_TARGET_BASE + RG_G_CTRL);
        if ((st & 2u) && !(st & 1u))
            return;
    }
}

/* C6：post 搬运模式由描述符 `grp_post_burst[g]` 给出（cgracc.ldpc_rg 规划）：
 * 1 → 该组 post gather/scatter 走 AGU CTRL[13] lane-major burst（与 LTE 大层
 * 驱动同一路径；tstep=1、mod=Zc 跨 mod 自动分两段；仅 tiles==16 且 zc>=16 的
 * 组满足 RTL 前提）；0 → 保持 element 4B 单拍。
 * WL_RG_POST_BURST=0 编译期回退全 element（同树 A/B 用）。 */
#ifndef WL_RG_POST_BURST
#define WL_RG_POST_BURST 1
#endif

static inline void rg_xfer(const wl_tiled_rg_desc_t *d, uint32_t g, int dir,
                           uint32_t src_byte, int is_post)
{
    if (is_post) {
        rg_set_tstep(1u, d->zc);
#if WL_RG_POST_BURST
        if (d->grp_post_burst && d->grp_post_burst[g]) {
            rg_run(RG_BURST, dir, src_byte);
            return;
        }
#endif
        rg_run(0u, dir, src_byte);
    } else if (d->msg_burst) {
        rg_run_msg_burst(dir, src_byte);
    } else {
        rg_set_tstep(d->layer_deg[d->grp_layer[g]], 0u);
        rg_run(RG_MSG_LBASE, dir, src_byte);
    }
}

void wl_tiled_rg_group(const wl_tiled_rg_desc_t *d, uint32_t g,
                       int32_t *post, int32_t *msg)
{
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t msg_src = (uint32_t)(uintptr_t)msg;

    rg_set_shape(d, d->grp_tiles[g]);
    rg_load_tabs(d, g);

    rg_xfer(d, g, 0, post_src, 1);
    rg_xfer(d, g, 0, msg_src, 0);

    if (d->kernel_deg != (uint32_t)rg_patched_deg) {
        wl_tslice_ldpcbig_patch((int)d->kernel_deg);
        rg_patched_deg = (int)d->kernel_deg;
    }
    if (cgracc_target_run_row(CGRA_TARGET_BASE, d->kernel_row,
                              d->kernel_cycles))
        cgracc_stub_err++;

    rg_xfer(d, g, 1, msg_src, 0);
    rg_xfer(d, g, 1, post_src, 1);
}

void wl_tiled_rg_iter(const wl_tiled_rg_desc_t *d, int32_t *post, int32_t *msg)
{
    uint32_t g;
    for (g = 0; g < d->ngroups; g++)
        wl_tiled_rg_group(d, g, post, msg);
}

int wl_tiled_rg_decode(const wl_tiled_rg_desc_t *d, int32_t *llr, int32_t *msg,
                       int max_iter, uint8_t *cw, uint32_t n,
                       int (*syndrome_ok)(const uint8_t *cw))
{
    int32_t *post = llr;
    int iter, v, ok = 0;

    if (max_iter < 1)
        max_iter = 1;
    for (v = 0; v < (int)d->msg_words; v++)
        msg[v] = 0;
    __asm__ __volatile__("fence" ::: "memory");

    for (iter = 0; iter < max_iter; iter++) {
        wl_tiled_rg_iter(d, post, msg);
        rt_dcache_flush();
        for (v = 0; v < (int)n; v++)
            cw[v] = (uint8_t)(post[v] < 0);
        if (iter + 1 < max_iter && syndrome_ok(cw)) {
            ok = 1;
            iter++;
            break;
        }
    }
    return ok ? iter : max_iter;
}

void wl_tiled_rg_preheat(void)
{
    cgracc_spad_invalidate_keep_imem();
    wl_tslice_ldpcbig_spad();
    wl_tslice_ldpcbig_patch(8);
    rg_patched_deg = 8;
    /* TDST=128、DSTB=0（bank0）固定；shape 缓存失效强制下一组重写。 */
    *(volatile uint64_t *)(uintptr_t)(CGRA_TARGET_BASE + RG_G_TDST) = 128u;
    rg_tiles_cur = 0xFFFFFFFFu;
    rg_tstep_cur = 0xFFFFFFFFu;
    rg_mod_cur = 0xFFFFFFFFu;
}

#endif /* WL_CGRA_TILED */
