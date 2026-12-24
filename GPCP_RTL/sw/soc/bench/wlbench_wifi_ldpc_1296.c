/* GPCP SoC — WiFi LDPC N1296_R12（Z=54）第二描述表实例差分门
 *
 * 证明“加制式 = 加描述表”：本 bench 不含任何 N1296 专用驱动代码 ——
 * 直接使用生成器产出的 wl_wifi1296_desc（wl_wifi_1296_lanes.h）调用通用
 * 行组调度器 wl_tiled_rg_decode()；金标准为通用 golden（基图表 + Z 驱动，
 * wl_wifi_ldpc_gen.c，已与 648 宏版逐位对账）。
 *
 * 覆盖：max_iter = 1/2/3 整解码差分（post 1296 + cw + 迭代数）。
 *
 * 结果区（RESULT_BASE = 0x81E00000，32-bit words）：
 *   [0]  n (=1296)
 *   [1]  stub_err
 *   [4+4k+0] post_diffs  [4+4k+1] cw_diffs
 *   [4+4k+2] it_hw       [4+4k+3] it_ref     (k=0..2, max_iter=1..3)
 *   [16] 0x600D
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_compat.h"
#include "wl_wifi_ldpc_gen.h"
#include "wl_ldpc_tiled_rg.h"
#include "wifi_ldpc_1296_r12.h"
#include "wl_wifi_1296_lanes.h"

extern uint32_t cgracc_stub_err;

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u
#define EXIT_MAGIC  0x600Du
#define WN          WIFI_LDPC_N       /* 1296 */
#define WE          4698              /* 87 非零块 * Z=54 */

static int32_t g_llr_hw[WN] __attribute__((aligned(8)));
static int32_t g_llr_ref[WN] __attribute__((aligned(8)));
static int32_t g_msg_hw[WL_WIFI1296_MSG_WORDS] __attribute__((aligned(8)));
static int32_t g_msg_ref[WE];
static uint8_t g_cw_hw[WN];
static uint8_t g_cw_ref[WN];

static const wl_wifi_code_t g_code = {
    WIFI_LDPC_Z, WIFI_LDPC_MB, WIFI_LDPC_NB, WIFI_LDPC_N, WE,
    &wifi_ldpc_base_1296[0][0]
};

static void fill_llr(uint32_t seed)
{
    uint32_t st = seed ? seed : 1u;
    int v;
    for (v = 0; v < WN; v++) {
        st ^= st << 13;
        st ^= st >> 17;
        st ^= st << 5;
        g_llr_hw[v] = (int32_t)(st % 2001u) - 1000;
        g_llr_ref[v] = g_llr_hw[v];
    }
}

static int syn1296(const uint8_t *cw)
{
    return wl_wifi_gen_syndrome_ok(&g_code, cw);
}

int main(void)
{
    volatile uint32_t *res = (volatile uint32_t *)RESULT_BASE;
    int cs, i;

    wl_tiled_rg_preheat();

    for (cs = 0; cs < 3; cs++) {
        int it_hw, it_ref;
        uint32_t pd = 0, cd = 0;

        fill_llr(1234u);        /* 实测 max_iter<=8 不早停 */
        it_hw = wl_tiled_rg_decode(&wl_wifi1296_desc, g_llr_hw, g_msg_hw,
                                   cs + 1, g_cw_hw, WN, syn1296);
        it_ref = wl_wifi_gen_decode(&g_code, g_llr_ref, g_msg_ref,
                                    cs + 1, g_cw_ref);
        for (i = 0; i < WN; i++) {
            if (g_llr_hw[i] != g_llr_ref[i])
                pd++;
            if (g_cw_hw[i] != g_cw_ref[i])
                cd++;
        }
        res[4 + 4 * cs + 0] = pd;
        res[4 + 4 * cs + 1] = cd;
        res[4 + 4 * cs + 2] = (uint32_t)it_hw;
        res[4 + 4 * cs + 3] = (uint32_t)it_ref;
    }

    res[0] = (uint32_t)WN;
    res[1] = cgracc_stub_err;
    res[16] = EXIT_MAGIC;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
