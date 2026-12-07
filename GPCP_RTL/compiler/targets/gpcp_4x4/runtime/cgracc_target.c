/* GPCP 4x4 的 cgracc 主机 HAL 实现。
 *
 * 编译器只生成三个 HAL 调用，本文件把它们映射到 GPCP 的裸机驱动：
 *   upload   -> 小传输走 spad 的 host 窗口；大传输走 rt_dma_run
 *   run      -> 同一段微码不重装 IMEM + rt_array_run
 *   download -> 小传输走 spad 的 host 窗口；大传输走 rt_dma_run + D$ 失效
 *
 * 两条路径的分界由 CGRACC_MMIO_UP_WORDS / CGRACC_MMIO_DOWN_WORDS 决定
 * （默认 16 / 128 字）：上传小前缀用 MMIO 写，下载小输出用 MMIO 读。
 *
 * 为什么小传输不走 DMA：
 *   - 一次 DMA 至少几十拍的配置/等待，而 2 字的标量返回值不值得；
 *   - 复制引擎是直接写 RAM，**不会**让 CVA6 的 D$ 失效。大传输下载后必须
 *     rt_dcache_flush()（整片 32 KiB，约 4k 拍）；小传输走 MMIO 读窗口可以
 *     完全避开这次失效，否则常量常驻省下来的搬运又会被 flush 吃掉。
 *   - upload 从 CPU RAM 读：D$ 是写穿（WT），CPU 写会同时落到 RAM，不需要
 *     额外维护；所以大传输上传仍可用 DMA。
 *
 * spad 的 host 窗口：0xA000 + word*4，逻辑地址与微码 ld/st 的 imm 一致
 * （RTL 里按同一个 spad_swz 映射到物理 bank）。
 *
 * 编译时需要：
 *   - 本目录之外生成的 cgracc_target.h（cgracc --emit-host 的产物）；
 *   - GPCP_RTL/sw/include 在头文件搜索路径里。
 */
#include "cgracc_target.h"

#include "gpcp_cgra.h"
#include "gpcp_cgra_rt.h"

#ifndef CGRACC_MMIO_UP_WORDS
#define CGRACC_MMIO_UP_WORDS 16u      /* 小输入前缀：MMIO 写比 DMA 配置便宜 */
#endif
#ifndef CGRACC_MMIO_DOWN_WORDS
#define CGRACC_MMIO_DOWN_WORDS 128u   /* 小输出：MMIO 读避开整片 D$ 失效 */
#endif

static inline uint32_t spad_mmio_off(uint32_t word)
{
    return GPCP_CGRA_SPAD_BASE + word * 4u;
}

/* 已装入 IMEM 的微码（run 的缓存）；prog 指向只读数组时可直接复用 */
static const uint64_t *g_loaded_prog;
static uint32_t g_loaded_words;

/* IMEM 每槽 64-bit（低 40 位是指令）：DMA 以 8B/beat 读 RAM，DMA_DST/DMA_LEN
 * 均按槽计，等价于主机字节地址 >>3。 */
static int imem_load_words(uintptr_t base, const uint64_t *prog, uint32_t words)
{
    uint32_t off = 0;

    if (!prog || words == 0u || words > GPCP_CGRA_IMEM_WORDS)
        return -1;
    while (off < words) {
        uint32_t n = words - off;
        uint32_t guard = 0;
        if (n > 1024u)
            n = 1024u;
        while (gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_BUSY)
            if (++guard > 100000u)
                return -2;
        gpcp_cgra_write(base, GPCP_CGRA_DMA_SRC,
                        (uint32_t)(uintptr_t)(prog + off));
        gpcp_cgra_write(base, GPCP_CGRA_DMA_DST, off);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_LEN, n);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_STRIDE, 0);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_ROW, 0);
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL,
                        GPCP_CGRA_DMA_START | GPCP_CGRA_DMA_TGT_IMEM);
        guard = 0;
        while (!(gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_DONE))
            if (++guard > 100000u)
                return -3;
        gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL, GPCP_CGRA_DMA_CLRDONE);
        off += n;
    }
    return 0;
}

int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words)
{
    uint32_t i;

    if (words <= CGRACC_MMIO_UP_WORDS) {
        for (i = 0; i < words; i++)
            gpcp_cgra_write(base, spad_mmio_off(spad_word + i), src[i]);
        /* 写端口是 AXI-Lite：排队完成后再启动阵列，避免阵列读到旧值 */
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        return 0;
    }
    return rt_dma_run(base, (uintptr_t)src, spad_word, words, 0u, 0u, 0u, 0u);
}

int cgracc_target_run(uintptr_t base, const uint64_t *prog,
                      uint32_t prog_words, uint32_t cycles)
{
    /* IMEM 里已经是同一段程序就不重装：单段内核（如 wl_exp）被反复调用时，
     * 每次重装 5200 字的开销比 325 拍的计算还大。
     *
     * 前提：prog 指向只读的微码数组（kernels.h 里的 static const），且除本
     * HAL 外没有别人写 IMEM。主机若直接改过 IMEM，调用
     * cgracc_target_forget_prog() 让缓存失效。 */
    if (prog != g_loaded_prog || prog_words != g_loaded_words) {
        if (imem_load_words(base, prog, prog_words))
            return -1;
        g_loaded_prog = prog;
        g_loaded_words = prog_words;
    }
    return rt_array_run(base, 0u, cycles);
}

/* 把整个内核镜像装入 IMEM（一次），之后各段用 cgracc_target_run_row 从
 * 自己的行开始跑，不再重装。row 单位是 IMEM 行（= 64-bit 槽数 / PE 数）。 */
int cgracc_target_load_image(uintptr_t base, const uint64_t *prog, uint32_t words)
{
    if (imem_load_words(base, prog, words))
        return -1;
    /* 已装的不再是单段指针，让 run 的缓存失效以免误命中 */
    g_loaded_prog = 0;
    g_loaded_words = 0;
    return 0;
}

/* 把一段微码装到 IMEM 的指定 word 偏移处。
 *
 * 为什么不直接用 gpcp_cgra_imem_load（它固定从 word 0 装）：实测一次装
 * 2800 字（3 块 DMA）会让第三块的内容错位，而按段分别装（每段 ≤2 块、
 * 各段从自己的 word 偏移开始）结果正确。所以多段内核一律逐段装。
 * word_offset 单位是 64-bit 槽（8B），行号 = word_offset / PE 数。 */
static uint32_t g_imem_bank_sel;      /* 上次写进 REG_IMEM_BANK 的 bank */

static inline void imem_bank_select(uintptr_t base, uint32_t bank)
{
    if (bank == g_imem_bank_sel)
        return;
    g_imem_bank_sel = bank;
    gpcp_cgra_write(base, GPCP_CGRA_IMEM_BANK, bank & 1u);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
}

int cgracc_target_load_segment_bank(uintptr_t base, const uint64_t *seg,
                                    uint32_t words, uint32_t word_offset,
                                    uint32_t bank)
{
    uint32_t off = 0;
    imem_bank_select(base, bank & 1u);
    while (off < words) {
        uint32_t n = words - off;
        uint32_t guard = 0;
        if (n > 1024u) n = 1024u;
        while (gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_BUSY)
            if (++guard > 100000u) return -2;
        gpcp_cgra_write(base, GPCP_CGRA_DMA_SRC,
                        (uint32_t)(uintptr_t)(seg + off));
        gpcp_cgra_write(base, GPCP_CGRA_DMA_DST, word_offset + off);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_LEN, n);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_STRIDE, 0);
        gpcp_cgra_write(base, GPCP_CGRA_DMA_ROW, 0);
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL,
                        GPCP_CGRA_DMA_START | GPCP_CGRA_DMA_TGT_IMEM);
        guard = 0;
        while (!(gpcp_cgra_read(base, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_DONE))
            if (++guard > 100000u) return -3;
        gpcp_cgra_write(base, GPCP_CGRA_DMA_CTRL, GPCP_CGRA_DMA_CLRDONE);
        off += n;
    }
    return 0;
}

int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset)
{
    return cgracc_target_load_segment_bank(base, seg, words, word_offset, 0u);
}

/* 从 IMEM 的 row 行开始跑一段（镜像已装好）。
 *
 * bank 必须显式写 0：另一路内核（例如 bank1 常驻的 Viterbi）可能刚把
 * REG_IMEM_RUN_BANK 设成 1；如果这里沿用寄存器旧值，默认生成的桩会从
 * bank1 取指，表现为"调用序列没变但结果全错"。每次 run 多一次 MMIO 写
 * （约 4 拍），相对于 187 拍/run 可忽略。 */
int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles)
{
    gpcp_cgra_array_start_at_bank(base, 0u, cycles, row, 0u);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    return rt_wait_array(base);
}

/* 双 bank 常驻：从指定 bank 的 row 行取指跑一段。
 * 不去缓存 bank 选择——两路内核交替运行时，本地缓存无法感知对方改过寄存器。 */
int cgracc_target_run_row_bank(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t bank)
{
    gpcp_cgra_array_start_at_bank(base, 0u, cycles, row, bank & 1u);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    return rt_wait_array(base);
}

void cgracc_target_forget_prog(void)
{
    g_loaded_prog = 0;
    g_loaded_words = 0;
}

int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words)
{
    uint32_t i;
    int rc;

    if (words <= CGRACC_MMIO_DOWN_WORDS) {
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        for (i = 0; i < words; i++)
            dst[i] = gpcp_cgra_read(base, spad_mmio_off(spad_word + i));
        return 0;
    }

    rc = rt_dma_run(base, (uintptr_t)dst, spad_word, words, 0u, 1u, 0u, 0u);
    if (rc == 0)
        rt_dcache_flush();       /* 引擎直接写 RAM：CPU 读前必须失效 D$ */
    return rc;
}
