/* GPCP SoC — LDPC 译码分阶段 profile 基准
 *
 * 与 wlbench_ldpc_perf.c 同负载（Zc=80、BG2、1 次迭代、tiled 全切片核），
 * 但要求 wl_ldpc_cgra.c 以 -DWL_LDPC_PROFILE 编译，输出 8 个 rdcycle 桶：
 *   [0] 层内 host（地址计算/循环/表索引）
 *   [1] AGU lane 表装载
 *   [2] gather 等待
 *   [3] 阵列 kernel 等待
 *   [4] scatter 等待
 *   [5] decode 层外 host（LLR 拷贝/硬判决/dcache flush）
 *   [6..7] 保留
 * 结果区（32-bit，dump 里按 64-bit 打包）：
 *   [0] 总拍数 [1] 迭代数 [2..9] 桶 0..7         （max_iter = 2，预热后）
 *   [10] 总拍数 [11] 迭代数 [12..19] 桶 0..7     （max_iter = 3，同上）
 *   [20] EXIT_MAGIC
 * 两次都先恢复 LLR（解码原地改写 post）；先做一次 1 迭代预热，保证两次都是
 * 稳态（不把 IMEM/常量/序列器程序装载算进哪个桶）。
 * 取 2/3 而非 1/2 对比：max_iter=1 时 iter0 走 0x0540 序列器快路径，而
 * 多迭代的 iter0 走慢路径（要写 msg），1→2 的增量会混入这次路径切换；
 * 2→3 的增量才是纯稳态单次迭代（iter0 固定，iter1 与 iter2 等价）。
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_ldpc.h"
#include "wl_ldpc_cgra.h"
extern int wl_ldpc_decode_cgra_inplace(int32_t *llr, int max_iter, uint8_t *cw);

#define RESULT_BASE 0x81E00000u
#define EXIT_MAGIC  0x600Du

extern void wl_ldpc_cgra_prof_reset(void);
extern uint32_t wl_ldpc_cgra_prof_get(unsigned i);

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
    static int32_t llr0[WL_LDPC_CGRA_N];
    static int32_t llr[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
    static uint8_t cw[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
    uint32_t *res = (uint32_t *)RESULT_BASE;
    uint32_t t0, t1;
    int i, it;

    for (i = 0; i < WL_LDPC_CGRA_N; i++)
        llr0[i] = (i < 160) ? 0 : ((i * 37) % 2001) - 1000;

    /* 预热：装 IMEM/常量/序列器程序，不计入任何桶 */
    for (i = 0; i < WL_LDPC_CGRA_N; i++)
        llr[i] = llr0[i];
    (void)wl_ldpc_decode_cgra_inplace(llr, 1, cw);

    /* 点 1：max_iter = 2（iter0 慢路径 + iter1 稳态） */
    for (i = 0; i < WL_LDPC_CGRA_N; i++)
        llr[i] = llr0[i];
    wl_ldpc_cgra_prof_reset();
    t0 = rdcycle_();
    it = wl_ldpc_decode_cgra_inplace(llr, 2, cw);
    t1 = rdcycle_();
    res[0] = t1 - t0;
    res[1] = (uint32_t)it;
    for (i = 0; i < 8; i++)
        res[2 + i] = wl_ldpc_cgra_prof_get((unsigned)i);

    /* 点 2：max_iter = 3（增量 = 纯稳态 iter2） */
    for (i = 0; i < WL_LDPC_CGRA_N; i++)
        llr[i] = llr0[i];
    wl_ldpc_cgra_prof_reset();
    t0 = rdcycle_();
    it = wl_ldpc_decode_cgra_inplace(llr, 3, cw);
    t1 = rdcycle_();
    res[10] = t1 - t0;
    res[11] = (uint32_t)it;
    for (i = 0; i < 8; i++)
        res[12 + i] = wl_ldpc_cgra_prof_get((unsigned)i);

    res[20] = EXIT_MAGIC;
    return 0;
}
