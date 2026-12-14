/* GPCP SoC - CPU + DMA + CGRA 三者并行门
 *
 * 8 个 cplx_mul block 在 CGRA 上做流水，双 page ping-pong：
 *   block k 在 page (k&1) 上算，同时 copy engine 把 block k+1 载入另一页；
 *   与此同时 CPU 执行一段确定性的 LCG 忙计算（不是空等）。三者并发推进。
 *
 * 并行证据（全部写入结果区，check 断言）：
 *   清除 REG_PERF_CTRL 后在流水段读 CGRA perf 计数器：
 *     total_cycles  = perf[0]  （流水段总拍）
 *     array_busy    = perf[1]
 *     dma_busy      = perf[14]
 *   CPU 忙计算前后用 rdcycle(mtime) 与 perf 快照求差：
 *     cpu_work_busy     = rdcycle 差
 *     cpu_overlap_array = 计算期间 array_busy 的增量
 *     cpu_overlap_dma   = 计算期间 dma_busy 的增量
 *   若三者在同一时间段推进，则 cpu_overlap_array>0 且 cpu_overlap_dma>0，
 *   且 total_cycles < cpu_work_busy + array_busy + dma_busy（串行和）。
 *
 * 结果区（32-bit words）：
 *   [0..255]   8 block x (H[0..15].re, H[0..15].im)
 *   [256]      marker 0xCAFEBABE
 *   [257]      total_cycles (perf)
 *   [258]      array_busy
 *   [259]      dma_busy
 *   [260]      cpu_work_busy
 *   [261]      cpu_overlap_array
 *   [262]      cpu_overlap_dma
 *   [263]      block count
 *   [264]      on-chip error count (DMA/array timeouts + software self-check)
 *   [265]      CPU LCG 最终结果
 *   [266]      epilogue 0x600D
 */
#include <stdint.h>
#include "../../include/gpcp_cgra.h"
#include "cplx_mul_prog.h"
#include "cplx_mul_layout.h"

#define CGRA_BASE    0x50000000ul
#define RESULT_BASE  ((uint32_t *)0x80010000ul)
#define EXIT_ADDR    0x40010000ul

#define NBLK         8u
#define CYCLES       CPLX_MUL_PROG_CYCLES
#define PERF_CTRL    0x0068u
#define PERF_BASE    0x0100u
#define PERF_CYC     0u
#define PERF_ARR_BUSY 1u
#define PERF_DMA_BUSY 14u

#define CPU_ITERS    4u
#define CPU_SEED     0x12345678u

/* The copy engine moves 64-bit beats, so both ends must be 8-byte aligned */
static int32_t slots[NBLK][64] __attribute__((aligned(8)));
static int32_t out[NBLK][32] __attribute__((aligned(8)));
static uint32_t errs;

static uint32_t perf_read(uint32_t idx)
{
    return gpcp_cgra_read(CGRA_BASE, PERF_BASE + 4u * idx);
}

static uint32_t mtime(void)
{
    return gpcp_cgra_read(0x0200BFF8ul, 0);
}

/* 确定性的整数忙计算：volatile 防止编译器把 LCG 折成闭式解。 */
static uint32_t cpu_work(uint32_t seed, uint32_t iters)
{
    volatile uint32_t acc = seed;
    for (uint32_t i = 0; i < iters; i++)
        acc = acc * 1664525u + 1013904223u;
    return acc;
}

static void fill_slot(uint32_t s)
{
    for (uint32_t i = 0; i < 64; i++) {
        int v = ((s * 31 + i * 17 + 11) % 20001) - 10000;
        int k = i & 3;
        slots[s][i] = (k >= 2) ? (v >= 0 ? 23170 : -23170) : v;
    }
}

static void load_program(void)
{
    if (GPCP_CGRA_MAX_CYCLES < CYCLES) { errs++; return; }
    /* IMEM 是 64-bit 槽（每条指令一个 8B 槽）：必须整槽写。 */
    for (uint32_t i = 0; i < CYCLES * 16; i++)
        gpcp_cgra_write64(CGRA_BASE, GPCP_CGRA_IMEM_BASE + i * 8u,
                          (uint64_t)cplx_mul_prog[i]);
}

static int dma_idle(void)
{
    uint32_t guard = 0;
    while (gpcp_cgra_read(CGRA_BASE, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_BUSY) {
        if (++guard > 200000u) { errs++; return -1; }
    }
    return 0;
}

static void dma_start(uintptr_t src, uint32_t dst, uint32_t len, uint32_t page,
                      uint32_t dir, uint32_t stride, uint32_t row)
{
    if (dma_idle())
        return;
    gpcp_cgra_dma_start(CGRA_BASE, src, dst, len, page, dir, stride, row);
}

/* One block = 64 words (16 banks x 4 words): 2D walk, row = 4, stride = 32. */
static void dma_in(uint32_t s, uint32_t page)
{
    dma_start((uintptr_t)&slots[s][0], 0, 64, page, 0, 32, 4);
}

/* 32 results = 16 banks x 2 words taken from the upper half of the page. */
static void dma_out(uint32_t s, uint32_t page)
{
    dma_start((uintptr_t)&out[s][0], CPLX_MUL_SPAD_SINK_HR(0), 32, page, 1, 32, 2);
}

static void dma_wait(void)
{
    uint32_t guard = 0;
    while (!(gpcp_cgra_read(CGRA_BASE, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_DONE)) {
        if (++guard > 200000u) { errs++; return; }
    }
}

static void array_start(uint32_t page)
{
    gpcp_cgra_array_start(CGRA_BASE, page, CYCLES);
}

static void array_wait(void)
{
    uint32_t guard = 0;
    while (!(gpcp_cgra_read(CGRA_BASE, GPCP_CGRA_STATUS) & GPCP_CGRA_STATUS_DONE)) {
        if (++guard > 200000u) { errs++; return; }
    }
}

/* --------------------------------------------------------------- software */
static int32_t sx16_s(int32_t v)
{
    v &= 0xFFFF;
    return (v & 0x8000) ? v - 0x10000 : v;
}

static uint32_t self_check(void)
{
    uint32_t bad = 0;
    for (uint32_t s = 0; s < NBLK; s++) {
        for (uint32_t p = 0; p < 16u; p++) {
            int32_t yr = sx16_s(slots[s][p * 4 + 0]);
            int32_t yi = sx16_s(slots[s][p * 4 + 1]);
            int32_t xr = sx16_s(slots[s][p * 4 + 2]);
            int32_t xi = sx16_s(slots[s][p * 4 + 3]);
            int32_t hre = (yr * xr + yi * xi) >> 15;
            int32_t him = (yi * xr - yr * xi) >> 15;
            if ((uint32_t)out[s][2 * p + 0] != ((uint32_t)hre & 0xFFFFFFFFu))
                bad++;
            if ((uint32_t)out[s][2 * p + 1] != ((uint32_t)him & 0xFFFFFFFFu))
                bad++;
        }
    }
    return bad;
}

/* ----------------------------------------------------------------- main */
int main(void)
{
    uint32_t *res = RESULT_BASE;
    uint32_t k, cyc, abusy, dbusy;
    uint32_t cpu_work_busy = 0, cpu_compute = 0, cpu_ov_arr = 0, cpu_ov_dma = 0;
    uint32_t cpu_acc = CPU_SEED;

    for (uint32_t s = 0; s < NBLK; s++) {
        fill_slot(s);
        for (uint32_t i = 0; i < 32u; i++)
            out[s][i] = 0;
    }

    load_program();

    /* 首个 block 先落到 page0，阵列启动时才有数据 */
    dma_in(0, 0);
    dma_wait();

    gpcp_cgra_write(CGRA_BASE, PERF_CTRL, 1u);          /* 清 perf 计数 */
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");

    uint32_t c_all0 = mtime();
    for (k = 0; k < NBLK; k++) {
        uint32_t page = k & 1u;
        uint32_t a0, a1, d0, d1, c0, c1;

        if (k + 1u < NBLK)
            dma_in(k + 1u, (k + 1u) & 1u);              /* 先把下一块交给 DMA */
        array_start(page);                              /* 阵列随即启动 */

        /* CPU 在阵列/DMA 推进的同时做确定性的忙计算 */
        a0 = perf_read(PERF_ARR_BUSY);
        d0 = perf_read(PERF_DMA_BUSY);
        c0 = mtime();
        cpu_acc = cpu_work(cpu_acc, CPU_ITERS);
        c1 = mtime();
        a1 = perf_read(PERF_ARR_BUSY);
        d1 = perf_read(PERF_DMA_BUSY);

        cpu_compute   += c1 - c0;
        cpu_ov_arr    += a1 - a0;                       /* 计算期间阵列仍在推进 */
        cpu_ov_dma    += d1 - d0;                       /* 计算期间 DMA 仍在推进 */

        array_wait();
        dma_wait();                                     /* in(k+1) 在此期间完成 */
        dma_out(k, page);
        dma_wait();                                     /* 搬出落定，避免下一块吞启动 */
    }
    cpu_work_busy = mtime() - c_all0;                   /* CPU 全程（计算 + 轮询）拍数 */

    cyc   = perf_read(PERF_CYC);
    abusy = perf_read(PERF_ARR_BUSY);
    dbusy = perf_read(PERF_DMA_BUSY);

    for (k = 0; k < NBLK; k++)
        for (uint32_t i = 0; i < 32u; i++)
            res[k * 32u + i] = (uint32_t)out[k][i];

    res[256] = 0xCAFEBABEu;
    res[257] = cyc;
    res[258] = abusy;
    res[259] = dbusy;
    res[260] = cpu_work_busy;
    res[261] = cpu_ov_arr;
    res[262] = cpu_ov_dma;
    res[263] = NBLK;
    res[264] = errs + self_check();
    res[265] = cpu_acc;
    res[266] = cpu_compute;
    res[267] = 0x600Du;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = 0x600Du;
    return 0;
}