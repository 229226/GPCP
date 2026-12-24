/* wl_ldpc_tiled_rg —— tiled LDPC 通用行组调度器实现（见头文件说明）。
 *
 * 数据搬运走官方 AGU HAL（setup_tab + gather_run），内核走 LTE 大层 DEG8
 * 五核链（353 拍）。post 行回绕 mod=Zc、msg 行步进 tstep=deg 全部由描述符
 * 给出；Zc、层表、行分组改变时本文件不需要修改。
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

static void rg_xfer(const wl_tiled_rg_desc_t *d, uint32_t g, int dir,
                    uint32_t src_byte, int is_post)
{
    const uint64_t *tab = is_post ? d->post_tabs[g] : d->msg_tabs[g];
    const uint32_t tiles = d->grp_tiles[g];
    const uint32_t deg = d->layer_deg[d->grp_layer[g]];
    const uint32_t tstep = is_post ? 1u : deg;
    const uint32_t mod = is_post ? d->zc : 0u;

    cgracc_target_gather_setup_tab(CGRA_TARGET_BASE, src_byte, tiles,
                                   d->lanes, tstep, mod, d->tdst, 0u,
                                   tab, d->lanes);
    (void)cgracc_target_gather_run(CGRA_TARGET_BASE, dir);
}

void wl_tiled_rg_group(const wl_tiled_rg_desc_t *d, uint32_t g,
                       int32_t *post, int32_t *msg)
{
    const uint32_t post_src = (uint32_t)(uintptr_t)post;
    const uint32_t msg_src = (uint32_t)(uintptr_t)msg;

    rg_xfer(d, g, 0, post_src, 1);
    rg_xfer(d, g, 0, msg_src, 0);

    wl_tslice_ldpcbig_patch(8);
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

void wl_tiled_rg_preheat(void)
{
    cgracc_spad_invalidate_keep_imem();
    wl_tslice_ldpcbig_spad();
    wl_tslice_ldpcbig_patch(8);
}

#endif /* WL_CGRA_TILED */
