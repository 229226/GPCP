/* WiFi LDPC 两个微码的独立自检（不经过解码数据流）：
 *   wifi_vn     ：16 PE × (24 消息 + ch) -> o_k=total-m_k / sg
 *   wifi_cn8_wb ：8 边 × 20 行 min-sum + m' 回写
 * 结果区：0 MAGIC 'WLKT' 1 vn_diff 2 cn_diff 3 errors 4 vn_cycles
 *         5 cn_cycles 6 0x600D
 */
#include <stdint.h>
#include <stddef.h>

#include "gpcp_cgra.h"
#include "gpcp_cgra_rt.h"
#include "soc_io.h"

#define CGRA_BASE 0x50000000ul
#define RESULT_BASE ((volatile uint32_t *)0x80010000ul)
#define EXIT_ADDR 0x40010000ul
#define NPES 16u

#include "wifi_vn_prog.h"
#include "wifi_cn8_wb_prog.h"
#include "wifi_vn_layout.h"

static uint32_t errors;

static void wait_dma(void)
{
    uint32_t g = 0;
    while (!(gpcp_cgra_read(CGRA_BASE, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_DONE))
        if (++g > 200000u) { errors++; break; }
    gpcp_cgra_write(CGRA_BASE, GPCP_CGRA_DMA_CTRL, GPCP_CGRA_DMA_CLRDONE);
}

static void dma_in(const void *src, uint32_t words, uint32_t dst, uint32_t stride, uint32_t row)
{
    gpcp_cgra_dma_start(CGRA_BASE, (uintptr_t)src, dst, words, 0, 0, stride, row);
    wait_dma();
}

static void dma_out(void *dst, uint32_t words, uint32_t src, uint32_t stride, uint32_t row)
{
    gpcp_cgra_dma_start(CGRA_BASE, (uintptr_t)dst, src, words, 0, 1, stride, row);
    wait_dma();
}

static void array_run(uint32_t cycles)
{
    uint32_t g = 0;
    gpcp_cgra_write(CGRA_BASE, GPCP_CGRA_CTRL, GPCP_CGRA_CTRL_CLRDONE);
    while (mmio_r(CGRA_BASE + GPCP_CGRA_STATUS) & GPCP_CGRA_STATUS_DONE)
        if (++g > 100000u) { errors++; break; }
    gpcp_cgra_array_start(CGRA_BASE, 0, cycles);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    g = 0;
    while (!(mmio_r(CGRA_BASE + GPCP_CGRA_STATUS) & GPCP_CGRA_STATUS_DONE))
        if (++g > 200000u) { errors++; break; }
}

int main(void)
{
    volatile uint32_t *res = RESULT_BASE;
    static int32_t in[NPES * 32] __attribute__((aligned(8))), out[NPES * 32] __attribute__((aligned(8)));
    static int32_t cn_in[8 * 20] __attribute__((aligned(8))), cn_out[8 * 20] __attribute__((aligned(8)));
    int32_t want[NPES][24], total[NPES];
    int32_t cnw[20][8];
    uint32_t vn_diff = 0, cn_diff = 0;
    uint32_t t0, t1, vn_cyc, cn_cyc;
    int p, k, w, e;

    errors = 0;
    /* ---- VN：确定性消息，expected total-m ---- */
    for (p = 0; p < (int)NPES; p++) {
        int32_t s = 1000 + 37 * p;
        in[p * 32 + 24] = s;
        in[p * 32 + 25] = 0;
        total[p] = s;
        for (k = 0; k < 24; k++) {
            int32_t m = ((p * 131 + k * 17) % 2001) - 1000;
            in[p * 32 + k] = m;
            want[p][k] = total[p] - m;
            total[p] += m;
            /* 注意：want 应为 ch + sum(all) - m，不是累加后的 total-m；重算 */
        }
    }
    for (p = 0; p < (int)NPES; p++) {
        int32_t s = in[p * 32 + 24];
        for (k = 0; k < 24; k++) s += in[p * 32 + k];
        for (k = 0; k < 24; k++) want[p][k] = s - in[p * 32 + k];
    }
    gpcp_cgra_imem_load(CGRA_BASE, (const uint64_t *)(const void *)wifi_vn_prog,
                        WIFI_VN_PROG_CYCLES * NPES);
    dma_in(in, NPES * 32, 0, 0, 0);
    t0 = (uint32_t)mmio_r(0x0200BFF8ul);
    array_run(WIFI_VN_PROG_CYCLES);
    t1 = (uint32_t)mmio_r(0x0200BFF8ul);
    vn_cyc = t1 - t0;
    dma_out(out, NPES * 32, 512, 0, 0);
    rt_dcache_flush();
    for (p = 0; p < (int)NPES; p++)
        for (k = 0; k < 24; k++)
            if (out[p * 32 + k] != want[p][k]) vn_diff++;
    for (p = 0; p < (int)NPES; p++) {
        int32_t s = in[p * 32 + 24];
        for (k = 0; k < 24; k++) s += in[p * 32 + k];
        if (out[p * 32 + 24] != (int32_t)(s >> 31)) vn_diff++;
    }

    /* ---- CN8 WB：随机 8 边，expected m' (tie 公式) ---- */
    for (w = 0; w < 20; w++)
        for (e = 0; e < 8; e++) {
            int32_t v = ((w * 97 + e * 53) % 6001) - 3000;
            cn_in[e * 20 + w] = v;
            cnw[w][e] = v;
        }
    for (w = 0; w < 20; w++)
        gpcp_cgra_write(CGRA_BASE, GPCP_CGRA_SPAD_BASE + (30u * 32u + (uint32_t)w) * 4u, 32767u);
    gpcp_cgra_write(CGRA_BASE, GPCP_CGRA_ROT_ZC, 32u);
    gpcp_cgra_imem_load(CGRA_BASE, (const uint64_t *)(const void *)cn_wb_prog,
                        CN_WB_PROG_CYCLES * NPES);
    dma_in(cn_in, 8 * 20, 0, 32, 20);
    t0 = (uint32_t)mmio_r(0x0200BFF8ul);
    array_run(CN_WB_PROG_CYCLES);
    t1 = (uint32_t)mmio_r(0x0200BFF8ul);
    cn_cyc = t1 - t0;
    dma_out(cn_out, 8 * 20, 0, 32, 20);
    rt_dcache_flush();
    for (w = 0; w < 20; w++) {
        int32_t min1 = 1 << 29, min2 = 1 << 29;
        int sign = 1;
        for (e = 0; e < 8; e++) {
            int32_t x = cnw[w][e];
            if (x < 0) { sign = -sign; x = -x; }
            if (x < min1) { min2 = min1; min1 = x; }
            else if (x < min2) min2 = x;
        }
        for (e = 0; e < 8; e++) {
            int32_t x = cnw[w][e];
            int se = sign * (x < 0 ? -1 : 1);
            int32_t mag = (x < 0 ? -x : x) == min1 ? min2 : min1;
            if (mag > 32767) mag = 32767;
            int32_t exp = (se < 0) ? -mag : mag;
            if (cn_out[e * 20 + w] != exp) cn_diff++;
        }
    }

    res[0] = 0x574C4B54u;   /* 'WLKT' */
    res[1] = vn_diff;
    res[2] = cn_diff;
    res[3] = errors;
    res[4] = vn_cyc;
    res[5] = cn_cyc;
    res[6] = 0x600Du;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = 0x600Du;
    return 0;
}
