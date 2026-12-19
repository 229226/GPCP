/* GPCP SoC — LDPC 译码（纯 CPU / CVA6）性能基准
 *
 * 与 wlbench_ldpc_perf.c 完全同负载（Zc=80、BG2、1 次迭代、layered min-sum、
 * 42 层、相同确定性 LLR），但译码走 wlbench 的纯 C 实现 wl_ldpc_decode()。
 * 用于给 tiled CGRA 版算同平台（CVA6 + 同编译选项）的加速比，避免用 x86
 * 主机时间冒充加速比分母。
 *
 * 结果区（RESULT_BASE = 0x81E00000）：
 *   [0] rdcycle 墙钟周期
 *   [1] 迭代数（wl_ldpc_decode 返回值）
 *   [2] EXIT_MAGIC (0x600D)
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_ldpc.h"

#define RESULT_BASE 0x81E00000u
#define EXIT_MAGIC  0x600Du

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

int main(void)
{
    static int32_t llr[WL_LDPC_N_HOST];
    static uint8_t cw[WL_LDPC_N_HOST];
    uint32_t *res = (uint32_t *)RESULT_BASE;
    uint32_t t0, t1;
    int i, it;

    /* 与 wlbench_ldpc_perf.c 相同的确定性 LLR（前 2*Zc 系统比特打孔）。 */
    for (i = 0; i < WL_LDPC_N_HOST; i++)
        llr[i] = (i < 160) ? 0 : ((i * 37) % 2001) - 1000;

    t0 = rdcycle_();
    it = wl_ldpc_decode(WL_LDPC_Z_HOST, llr, 1, 1, cw);
    t1 = rdcycle_();

    res[0] = t1 - t0;
    res[1] = (uint32_t)it;
    res[2] = EXIT_MAGIC;
    return 0;
}
