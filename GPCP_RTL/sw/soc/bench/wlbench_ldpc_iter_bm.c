/* GPCP SoC — LDPC 译码“迭代次数 vs 时间”扩展性基准
 *
 * 目的：主指标（LDPC 单次译码时间）此前只有 max_iter=1 一个工作点，无法
 * 回答“多迭代时摊销如何”。本 bench 用同一份 Zc=80/BG2 LLR（与
 * wlbench_ldpc_perf.c 同源）依次跑 max_iter = 1/2/4/8：
 *   - 每次先把 LLR 从原始副本恢复（解码原地改写 post）；
 *   - 先做一次 max_iter=1 的预热（IMEM/常量/序列器程序装载、lane 表首次
 *     下发），因此四点都是稳态，边际成本 = 差值；
 *   - 每次前清硬件 perf 计数器，记录 rdcycle 与 array_busy。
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

#include "wl_ldpc.h"
#include "wl_ldpc_cgra.h"
extern int wl_ldpc_decode_cgra_inplace(int32_t *llr, int max_iter, uint8_t *cw);
#include "cgracc_target.h"
#include "gpcp_cgra.h"

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u
#define EXIT_MAGIC  0x600Du

extern uint32_t cgracc_stub_err;

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    size_t i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    size_t i;
    for (i = 0; i < n; i++) d[i] = (unsigned char)c;
    return dst;
}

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
    static int32_t llr0[WL_LDPC_CGRA_N];
    static int32_t llr[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
    static uint8_t cw[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
    static const int k_iters[4] = {1, 2, 4, 8};
    uint32_t *res = (uint32_t *)RESULT_BASE;
    uint32_t t0, t1, err = 0;
    int i, k, it;

    /* 与 wlbench_ldpc_perf.c 完全同源的 LLR：前 2*Zc 打孔为 0，其余 ±1000 */
    for (i = 0; i < WL_LDPC_CGRA_N; i++)
        llr0[i] = (i < 160) ? 0 : ((i * 37) % 2001) - 1000;

    /* 预热：一次 1 迭代译码（不计入结果），装 IMEM/常量/序列器程序 */
    for (i = 0; i < WL_LDPC_CGRA_N; i++)
        llr[i] = llr0[i];
    (void)wl_ldpc_decode_cgra_inplace(llr, 1, cw);

    for (k = 0; k < 4; k++) {
        for (i = 0; i < WL_LDPC_CGRA_N; i++)
            llr[i] = llr0[i];
        perf_clear_();
        t0 = rdcycle_();
        it = wl_ldpc_decode_cgra_inplace(llr, k_iters[k], cw);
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