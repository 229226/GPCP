/* 双页流水 A/B：串行 vs 重叠。
 * 模拟编译器要生成的桩形态：n 批独立数据，页 0/1 ping-pong。
 * 用 VP 的异步接口手工编排，验证重叠收益。
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define NBATCH 64
#define WORDS  384      /* 每批输入字数 */
#define OUTW   96       /* 每批输出字数 */
#define PAGE   1024     /* spad 一页的字数（逻辑地址 bit10） */

static uint32_t in_buf[NBATCH][WORDS];
static uint32_t out_buf[NBATCH][OUTW];
static uint32_t probe_out[OUTW];

extern void gpcp_vp_reset(void);
extern void gpcp_vp_dma_begin_write(uint32_t, const uint32_t *, uint32_t);
extern void gpcp_vp_dma_begin_read(uint32_t, uint32_t *, uint32_t);
extern void gpcp_vp_dma_wait(void);
extern void gpcp_vp_array_begin(uint32_t, uint32_t, uint32_t, uint32_t);
extern void gpcp_vp_array_wait(void);
extern uint64_t gpcp_vp_cycles(void);
extern uint64_t gpcp_vp_overlap_saved(void);
extern uint32_t gpcp_vp_perf(uint32_t);
extern int gpcp_vp_array_busy_flag(void);

/* 一个"内核"：固定 230 拍（与 eq_llr 96 元素一致），无真实计算 */
static void run_kernel_once(int i) {
    gpcp_vp_array_begin(0, 230, 0, (uint32_t)(i & 1));
    gpcp_vp_array_wait();
}

static void serial(void) {
    int i;
    gpcp_vp_reset();
    for (i = 0; i < NBATCH; ++i) {
        gpcp_vp_dma_begin_write(0, in_buf[i], WORDS);
        gpcp_vp_dma_wait();
        run_kernel_once(i);
        gpcp_vp_dma_begin_read(0, out_buf[i], OUTW);
        gpcp_vp_dma_wait();
    }
}

static void pipelined(void) {
    int i;
    gpcp_vp_reset();
    /* 预取第 0 批到页 0 */
    gpcp_vp_dma_begin_write(0, in_buf[0], WORDS);
    gpcp_vp_dma_wait();
    for (i = 0; i < NBATCH; ++i) {
        uint32_t page = (uint32_t)(i & 1);
        uint32_t off = page * PAGE;
        /* 预取下一批到另一页（异步，与本次计算重叠） */
        if (i + 1 < NBATCH)
            gpcp_vp_dma_begin_write(((i + 1) & 1) * PAGE, in_buf[i + 1], WORDS);
        /* 启动本次计算（异步），然后等计算完 */
        gpcp_vp_array_begin(0, 230, 0, page);
        gpcp_vp_array_wait();
        /* 等预取完成（若已重叠完则立即返回） */
        gpcp_vp_dma_wait();
        /* 下载本批输出 */
        gpcp_vp_dma_begin_read(off, out_buf[i], OUTW);
        gpcp_vp_dma_wait();
    }
}

int main(void) {
    int i;
    for (i = 0; i < NBATCH * WORDS; ++i) ((uint32_t *)in_buf)[i] = (uint32_t)i;

    serial();
    uint64_t cs = gpcp_vp_cycles();
    uint32_t arr_s = gpcp_vp_perf(1), dma_s = gpcp_vp_perf(54);

    pipelined();
    uint64_t cp = gpcp_vp_cycles();
    uint32_t arr_p = gpcp_vp_perf(1), dma_p = gpcp_vp_perf(54);
    uint64_t saved = gpcp_vp_overlap_saved();

    printf("批数 %d，每批 输入%d字/输出%d字/计算230拍\n", NBATCH, WORDS, OUTW);
    printf("串行    : %llu 周期  (阵列忙 %u, DMA忙 %u)\n",
           (unsigned long long)cs, arr_s, dma_s);
    printf("双页流水: %llu 周期  (阵列忙 %u, DMA忙 %u)\n",
           (unsigned long long)cp, arr_p, dma_p);
    printf("cycles vs perf0: %llu vs %u\n",(unsigned long long)cp,gpcp_vp_perf(0));
    printf("重叠节省: %llu 周期  加速 %.2fx\n",
           (unsigned long long)saved, (double)cs / (double)cp);
    (void)probe_out;
    return 0;
}
