/* GPCP SoC — WiFi LDPC（N648_R12, Z=27）迭代扩展性基准
 *
 * 与 wlbench_ldpc_iter_bm.c 同口径：LLR 确定性（wl_wifi_test_llr(1234)，
 * 实测 max_iter<=8 不早停），先预热一次，再依次跑 max_iter = 1/2/4/8：
 *   - 每次先把 LLR 从原始副本恢复（tiled 解码就地改写 post）；
 *   - 每次前清硬件 perf 计数器，记录 rdcycle 与 array_busy（perf[1]）；
 *   - 预热（wl_wifi_preheat + 一次 1 迭代译码）不计入结果。
 *
 * 结果区（RESULT_BASE = 0x81E00000，32-bit words）：
 *   [0..3]   max_iter = 1/2/4/8 的 rdcycle 墙钟
 *   [4..7]   对应 array_busy（perf[1]）
 *   [8..11]  对应返回值（实际迭代数）
 *   [12]     cgracc_stub_err（四次的最大值）
 *   [13]     0x600D
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_compat.h"
#include "wl_wifi_ldpc.h"
#include "cgracc_target.h"
#include "gpcp_cgra.h"

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u
#define EXIT_MAGIC  0x600Du

extern uint32_t cgracc_stub_err;

static uint32_t rdcycle_(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static void perf_clear_(void)
{
    gpcp_cgra_write(CGRA_TARGET_BASE, 0x0068u, 1u);
}

int main(void)
{
    static int32_t llr0[WL_WIFI_N] __attribute__((aligned(8)));
    static int32_t llr[WL_WIFI_N] __attribute__((aligned(8)));
    static uint8_t cw[WL_WIFI_N] __attribute__((aligned(8)));
    static const int k_iters[4] = {1, 2, 4, 8};
    uint32_t *res = (uint32_t *)RESULT_BASE;
    uint32_t t0, t1, err = 0;
    int i, k, it;

    wl_wifi_test_llr(1234u, llr0);

    /* 预热：装常量/IMEM + patch DEG8 链，再跑一次 1 迭代译码 */
    wl_wifi_preheat();
    for (i = 0; i < WL_WIFI_N; i++)
        llr[i] = llr0[i];
    (void)wl_wifi_decode_cgra_tiled(llr, 1, cw);

    for (k = 0; k < 4; k++) {
        for (i = 0; i < WL_WIFI_N; i++)
            llr[i] = llr0[i];
        perf_clear_();
        t0 = rdcycle_();
        it = wl_wifi_decode_cgra_tiled(llr, k_iters[k], cw);
        t1 = rdcycle_();
        res[k] = t1 - t0;
        res[4 + k] = gpcp_cgra_read(CGRA_TARGET_BASE, 0x0104u);  /* perf[1] */
        res[8 + k] = (uint32_t)it;
        if (cgracc_stub_err > err)
            err = cgracc_stub_err;
    }
    res[12] = err;
    res[13] = EXIT_MAGIC;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
