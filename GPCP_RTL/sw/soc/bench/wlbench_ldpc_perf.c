/* GPCP SoC — LDPC 译码（tiled CGRA）性能基准
 *
 * 口径：只跑一次 `wl_ldpc_decode_cgra_inplace(llr, 1, cw)`（Zc=80、BG2、1 次迭代、
 * 分层 min-sum、42 层全部走 tiled 切片核），不跑整链 smoke。这样
 *   - 硬件性能计数器（perf 0..63）只覆盖 LDPC 译码；
 *   - HAL 统计（-DCGRACC_TILED_STATS）给出搬运字数/次数/CPU 侧耗时；
 *   - 分核统计（-DCGRACC_STATS）给出每个核的调用/常量重传/微码重装次数。
 *
 * 结果区（RESULT_BASE = 0x81E00000，32-bit words）：
 *   [0]        rdcycle 墙钟周期
 *   [1]        迭代数（wl_ldpc_decode_cgra 返回值）
 *   [2]        cgracc_stub_err
 *   [3..66]    64 个 CGRA 性能计数器（perf.h 索引，含 tiled 扩展 57..63）
 *   [67..71]   HAL: up_words, dn_words, up_calls, dn_calls, imem_words
 *   [72..80]   HAL: imem_calls, run_calls, sync_calls, cyc_up, cyc_dn,
 *              cyc_imem, cyc_run, cyc_sync, (保留)
 *   [81]       分核统计个数 N
 *   [82..82+3N) 每个核：calls, const_loads, imem_loads（顺序 = manifest）
 *   [82+3N]    0x600D 结尾字
 * 共 82+3*23+1 = 152 个 32-bit 字 → tb `--nwords 80`。
 */
#include <stdint.h>
#include <stddef.h>

#include "wl_ldpc.h"
#include "wl_ldpc_cgra.h"
extern int wl_ldpc_decode_cgra_inplace(int32_t *llr, int max_iter, uint8_t *cw);
#include "cgracc_target.h"
#include "gpcp_cgra.h"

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

#define RESULT_BASE   0x81E00000u
#define EXIT_ADDR     0x40010000u
#define EXIT_MAGIC    0x600Du

extern uint32_t cgracc_stub_err;
extern uint32_t cgracc_stub_sat;

#ifdef CGRACC_TILED_STATS
/* 字段顺序：up_words,dn_words,up_calls,dn_calls,imem_words,imem_calls,
 * run_calls,sync_calls,cyc_up,cyc_dn,cyc_imem,cyc_run,cyc_sync */
extern uint32_t cgracc_tiled_stats_get(unsigned idx);
extern void cgracc_tiled_stats_reset(void);
#endif
#ifdef CGRACC_STATS
extern void cgracc_stats_reset(void);
extern int cgracc_stats_get(int idx, uint32_t *out);
extern const char *cgracc_stats_name(int idx);
#endif

static uint32_t rdcycle_(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

int main(void)
{
    static int32_t llr[WL_LDPC_CGRA_N];
    static uint8_t cw[WL_LDPC_CGRA_N] __attribute__((aligned(8)));
    uint32_t *res = (uint32_t *)RESULT_BASE;
    uint32_t t0, t1;
    int i, it, n = 0, w;

    /* 确定性 LLR：前 2*Zc 个系统比特打孔（0），其余伪随机 ±1000 内。
     * 与 smoke 同源（i<160 为 0），但这里只关心统计量，不比对码字。 */
    for (i = 0; i < WL_LDPC_CGRA_N; i++)
        llr[i] = (i < 160) ? 0 : ((i * 37) % 2001) - 1000;

    /* 清硬件计数器 + 软件统计 */
    gpcp_cgra_write(CGRA_TARGET_BASE, 0x0068u, 1u);
#ifdef CGRACC_TILED_STATS
    cgracc_tiled_stats_reset();
#endif
#ifdef CGRACC_STATS
    cgracc_stats_reset();
#endif

    t0 = rdcycle_();
    it = wl_ldpc_decode_cgra_inplace(llr, 1, cw);
    t1 = rdcycle_();

    res[0] = t1 - t0;
    res[1] = (uint32_t)it;
    res[2] = cgracc_stub_err;

    for (i = 0; i < 64; i++)
        res[3 + i] = gpcp_cgra_read(CGRA_TARGET_BASE,
                                    0x0100u + 4u * (uint32_t)i);

    w = 67;
#ifdef CGRACC_TILED_STATS
    for (i = 0; i < 13; i++)
        res[w++] = cgracc_tiled_stats_get((unsigned)i);
#else
    for (i = 0; i < 13; i++) res[w++] = 0;
#endif

    /* 分核统计（顺序 = manifest.json） */
#ifdef CGRACC_STATS
    while (cgracc_stats_name(n) != 0 && n < 64) n++;
    res[w++] = (uint32_t)n;
    for (i = 0; i < n; i++) {
        uint32_t st[3] = {0, 0, 0};
        (void)cgracc_stats_get(i, st);
        res[w++] = st[0];
        res[w++] = st[1];
        res[w++] = st[2];
    }
#else
    res[w++] = 0;
#endif

    res[w++] = EXIT_MAGIC;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
