/* wl_vitovl_bm.c —— Viterbi acs0：serial vs overlap 的 RTL 对比台架
 *
 * 目的：量「DMA 预取下一批」与「阵列算当前批」重叠后，墙钟能省多少。
 * 同一二进制里跑两遍：g_cgracc_dma_overlap = 0（serial）/ 1（overlap）。
 *   serial ：upload(sync) → run → download(sync)
 *   overlap：upload_async(下一批, 另一页) → run(当前页) → download(current) → dma_wait
 * 两页物理 bank 互不相交（bank={page,swz}），所以异页 DMA 与阵列可安全并发。
 *
 * 数据布局（来自发射产物）：in 0..65，out 66..130，const 131..136（页0），
 * 页1 = +1024。常量两页各传一份。
 *
 * 结果区 0x80010000：
 *   [0] 'VOVL'  [1] errors  [2] N  [3] 0x600D
 *   [8] serial_cycles  [9] overlap_cycles
 *   [10] serial_sum    [11] overlap_sum   [12] mismatches
 */
#include "../../include/gpcp_cgra.h"
#include "../../include/soc_io.h"
#include "cgracc_target.h"
#include "wl_vitovl_prog.h"

#define EXIT_ADDR   0x40010000ul
#define RESULT_BASE ((volatile uint32_t *)0x80010000ul)
#define NB          16
#define OUT_WORDS   65   /* acs0 只写 out[0..64]；out[65] 由 acs1 写，不参与比对 */

#define IN_BASE     0
#define OUT_BASE    66
#define CONST_BASE  VIT_ACS0_CONST_BASE    /* 131 */
#define PAGE_WORDS  1024u

extern int g_cgracc_dma_overlap;           /* HAL 弱符号：1=允许异页重叠 */

static uint32_t errors;
static int32_t  s_in[NB][66];
static int32_t  s_ref[NB][66];
static int32_t  buf[66];

static inline uint64_t rdcycle(void)
{
    uint64_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}

static void load_prog(void)
{
    if (cgracc_target_load_segment(CGRA_TARGET_BASE, vit_acs0_prog,
                                   VIT_ACS0_CYCLES * 16u, 0u) != 0)
        errors++;
}

static void upload_const(void)
{
    /* 常量两页各一份（BUF_PAGE 是全局的） */
    if (cgracc_target_upload(CGRA_TARGET_BASE, CONST_BASE,
                             vit_acs0_const, VIT_ACS0_CONST_LEN) != 0)
        errors++;
    if (cgracc_target_upload(CGRA_TARGET_BASE, CONST_BASE + PAGE_WORDS,
                             vit_acs0_const, VIT_ACS0_CONST_LEN) != 0)
        errors++;
}

/* 返回 serial 总周期，并把每批输出存进 s_ref */
static uint64_t run_serial(void)
{
    int k, i;
    uint64_t t0;
    uint32_t sum = 0;

    g_cgracc_dma_overlap = 0;
    t0 = rdcycle();
    for (k = 0; k < NB; k++) {
        if (cgracc_target_upload(CGRA_TARGET_BASE, IN_BASE,
                                 (const uint32_t *)s_in[k], 66) != 0) errors++;
        if (cgracc_target_run_row_page(CGRA_TARGET_BASE, 0u, VIT_ACS0_CYCLES, 0u) != 0)
            errors++;
        if (cgracc_target_download(CGRA_TARGET_BASE, OUT_BASE,
                                   (uint32_t *)s_ref[k], OUT_WORDS) != 0) errors++;
    }
    t0 = rdcycle() - t0;
    for (k = 0; k < NB; k++)
        for (i = 0; i < OUT_WORDS; i++) sum += (uint32_t)s_ref[k][i];
    RESULT_BASE[10] = sum;
    return t0;
}

/* 返回 overlap 总周期，并与 s_ref 逐值比对 */
static uint64_t run_overlap(void)
{
    int k, i;
    uint64_t t0;
    uint32_t sum = 0, mism = 0;

    g_cgracc_dma_overlap = 1;

    /* 预取第 0 批到页 0 */
    if (cgracc_target_upload(CGRA_TARGET_BASE, IN_BASE,
                             (const uint32_t *)s_in[0], 66) != 0) errors++;
    if (cgracc_target_dma_wait(CGRA_TARGET_BASE) != 0) errors++;

    t0 = rdcycle();
    for (k = 0; k < NB; k++) {
        uint32_t page = (uint32_t)(k & 1);

        /* 预取下一批到另一页（与本次 run 重叠） */
        if (k + 1 < NB) {
            if (cgracc_target_upload_async(CGRA_TARGET_BASE,
                                           IN_BASE + (page ^ 1u) * PAGE_WORDS,
                                           (const uint32_t *)s_in[k + 1], 66) != 0)
                errors++;
        }
        if (cgracc_target_run_row_page(CGRA_TARGET_BASE, 0u, VIT_ACS0_CYCLES, page) != 0)
            errors++;
        if (cgracc_target_download_async(CGRA_TARGET_BASE,
                                         OUT_BASE + page * PAGE_WORDS,
                                         (uint32_t *)buf, OUT_WORDS) != 0) errors++;
        if (cgracc_target_dma_wait(CGRA_TARGET_BASE) != 0) errors++;

        for (i = 0; i < OUT_WORDS; i++) {
            sum += (uint32_t)buf[i];
            if (buf[i] != s_ref[k][i]) mism++;
        }
    }
    t0 = rdcycle() - t0;
    g_cgracc_dma_overlap = 0;

    RESULT_BASE[11] = sum;
    RESULT_BASE[12] = mism;
    if (mism) errors++;
    return t0;
}

int main(void)
{
    int k, i;
    uint32_t x = 20260614u;
    uint64_t cs, co;

    RESULT_BASE[0] = 0x4C564F56u;   /* 'VOVL' */
    RESULT_BASE[1] = 0; RESULT_BASE[2] = NB; RESULT_BASE[3] = 0x600Du;

    /* 造输入的 pm（随机小值）+ l0/l1 */
    for (k = 0; k < NB; k++) {
        for (i = 0; i < 64; i++) {
            x = x * 1664525u + 1013904223u;
            s_in[k][i] = (int32_t)((x >> 20) & 0x3FF) - 512;
        }
        x = x * 1664525u + 1013904223u; s_in[k][64] = (int32_t)((x >> 24) & 0xFF) - 128;
        x = x * 1664525u + 1013904223u; s_in[k][65] = (int32_t)((x >> 24) & 0xFF) - 128;
    }

    load_prog();
    upload_const();
    if (cgracc_target_dma_wait(CGRA_TARGET_BASE) != 0) errors++;

    cs = run_serial();
    co = run_overlap();

    RESULT_BASE[0] = 0x4C564F56u;
    RESULT_BASE[1] = errors;
    RESULT_BASE[8] = (uint32_t)cs;
    RESULT_BASE[9] = (uint32_t)co;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    mmio_w(EXIT_ADDR, 0x600Du);
    for (;;) { }
    return 0;
}
