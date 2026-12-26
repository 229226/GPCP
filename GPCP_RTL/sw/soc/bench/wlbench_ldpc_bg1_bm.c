/* GPCP SoC — NR BG1 CPU 参考译码门（P4.1 首步）。
 *
 * TD 由 `tools/models/nr_ldpc.py dump --bg 1 --zc <20|64|80|128>` 生成，
 * 加载到 0x80400000：
 *   [0]=0x5A433634 [1]=bg [2]=zc [3]=rows [4]=cols [5]=iters
 *   [6]=nllr [7]=ninfo，随后 cols*zc 个 int32 LLR，再 ninfo 个 0/1 info 字。
 *
 * 结果区 0x80010000（32-bit words）：
 *   [0] marker 'LBG1' = 0x3147424C
 *   [1] errors（信息位不一致数）
 *   [2] zc    [3] iters    [4] syndrome
 *   [5] FNV-1a(decoded info bits)
 *   [6] FNV-1a(TD info bits)
 *   [7] 0x600D
 */
#include <stdint.h>

#include "wl_ldpc_bg1.h"

#define TD_BASE      0x80400000u
#define RESULT_BASE  ((volatile uint32_t *)0x80010000u)
#define EXIT_ADDR    0x40010000u
#define TD_MAGIC     0x5A433634u
#define MARKER       0x3147424Cu
#define EXIT_MAGIC   0x600Du

static int32_t s_llr[WL_BG1_MAX_N] __attribute__((aligned(8)));
static uint8_t s_cw[WL_BG1_MAX_N] __attribute__((aligned(8)));

static uint32_t fnv_bits(const uint8_t *p, int n)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i < n; i++) {
        h ^= (uint32_t)(p[i] & 1u);
        h *= 16777619u;
    }
    return h;
}

int main(void)
{
    const volatile uint32_t *td = (const volatile uint32_t *)TD_BASE;
    int zc, nllr, ninfo, i, bad = 0, iters, syn;
    int cols;
    uint32_t fnv_dec, fnv_ref;

    if (td[0] != TD_MAGIC || td[1] != 1u) {
        RESULT_BASE[0] = MARKER;
        RESULT_BASE[1] = 0xFFFFFFFFu;
        RESULT_BASE[7] = EXIT_MAGIC;
        *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
        return 0;
    }
    zc = (int)td[2];
    cols = (int)td[4];
    nllr = (int)td[6];
    ninfo = (int)td[7];
    if (nllr > WL_BG1_MAX_N || ninfo > WL_BG1_KB * zc) bad = 0xFFFFu;

    for (i = 0; i < nllr; i++)
        s_llr[i] = (int32_t)td[8 + i];

    iters = wl_ldpc_bg1_decode(zc, s_llr, (int)td[5], s_cw);
    syn = wl_ldpc_bg1_syndrome_ok(zc, s_cw);

    for (i = 0; i < ninfo; i++)
        if ((uint32_t)(s_cw[i] & 1u) != td[8 + nllr + i]) bad++;

    fnv_dec = fnv_bits(s_cw, ninfo);
    {
        /* 独立重算 TD 信息位 FNV，防止读取偏移错误 */
        uint32_t h = 2166136261u;
        for (i = 0; i < ninfo; i++) {
            h ^= (td[8 + nllr + i] & 1u);
            h *= 16777619u;
        }
        fnv_ref = h;
    }

    RESULT_BASE[0] = MARKER;
    RESULT_BASE[1] = (uint32_t)bad;
    RESULT_BASE[2] = (uint32_t)zc;
    RESULT_BASE[3] = (uint32_t)iters;
    RESULT_BASE[4] = (uint32_t)syn;
    RESULT_BASE[5] = fnv_dec;
    RESULT_BASE[6] = fnv_ref;
    RESULT_BASE[7] = EXIT_MAGIC;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = EXIT_MAGIC;
    return 0;
}
