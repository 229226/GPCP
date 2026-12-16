/* GPCP 4x4 tiled（私有 per-tile SPAD）的 cgracc 主机 HAL 实现。
 *
 * 与共享架构 gpcp_4x4/runtime/cgracc_target.c 的区别：SoC 的 tiled 桥
 * （gpcp_soc.sv 的 g_tiled_bridge）没有共享的 spad/IMEM 线性窗口，而是
 * 一组间接口：
 *   0x0100 W {tile[3:0], row[8:0]}  IMEM 槽选择
 *   0x0108 W 64-bit 槽数据
 *   0x0130 W {tile[3:0], bank, word[5:0]}  SPAD 字选择
 *   0x0138 W 32-bit SPAD 写数据
 *   0x0240 R 32-bit SPAD 读数据（bank 输出寄存，需要一次哑读再读）
 *   0x0150/0x0158/0x0160/0x0268 线性 DMA（RAM <-> 平坦 SPAD 字）
 *   0x0000/0x0004 控制/状态（与共享 top 同布局）
 *
 * 编译器生成的 tiled 桩按“平坦字地址 = tile*128 + local”调用 upload/download
 * （每 tile 一次），并把行主序的 16 槽/行微码交给 load_segment；本文件负责
 * 把这些调用映射到上面的间接口。当前实现覆盖同步 CRC/叶核桩需要的 5 个入口
 * （upload/download/load_segment/run_row/reg_write）；2D/异步/视图 HAL 留给
 * LDPC compact42 等后续内核。
 */
#include "cgracc_target.h"

#include "gpcp_cgra.h"
#include "gpcp_cgra_rt.h"

#ifndef CGRACC_TILED_TILES
#define CGRACC_TILED_TILES 16u
#endif
#ifndef CGRACC_TILED_WORDS_PER_TILE
#define CGRACC_TILED_WORDS_PER_TILE 128u
#endif

#define TREG_IMEM_SEL    0x0100u
#define TREG_IMEM_DATA   0x0108u
#define TREG_SPAD_SEL    0x0130u
#define TREG_SPAD_DATA   0x0138u
#define TREG_SPAD_RDATA  0x0240u

#define T_IMEM_ROWS      512u
#define T_IMEM_WORDS     (T_IMEM_ROWS * 16u)
#define T_RUN_START      (1u << 31)

static inline void t_fence(void)
{
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
}

/* 平坦字 -> {tile[10:7], bank[6], word[5:0]}，与 tiled_dma_bm 的选择字一致。 */
static inline void t_spad_sel(uintptr_t base, uint32_t word)
{
    uint32_t tile = (word >> 7) & 0xFu;
    uint32_t local = word & 0x7Fu;
    gpcp_cgra_write(base, TREG_SPAD_SEL,
                    ((tile & 0xFu) << 7) | (((local >> 6) & 1u) << 6)
                    | (local & 0x3Fu));
}

static inline uint32_t t_spad_get(uintptr_t base, uint32_t word)
{
    t_spad_sel(base, word);
    t_fence();
    /* bank 输出是寄存的：第一次读让地址落进 raddr2，第二次读回目标字。 */
    (void)gpcp_cgra_read(base, TREG_SPAD_RDATA);
    return gpcp_cgra_read(base, TREG_SPAD_RDATA);
}

int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words)
{
    uint32_t i;
    if (words && src == 0)
        return -1;
    for (i = 0; i < words; i++) {
        uint32_t a = spad_word + i;
        if (a >= CGRACC_TILED_TILES * CGRACC_TILED_WORDS_PER_TILE)
            return -1;
        t_spad_sel(base, a);
        gpcp_cgra_write(base, TREG_SPAD_DATA, src[i]);
    }
    t_fence();
    return 0;
}

int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words)
{
    uint32_t i;
    if (words && dst == 0)
        return -1;
    for (i = 0; i < words; i++) {
        uint32_t a = spad_word + i;
        if (a >= CGRACC_TILED_TILES * CGRACC_TILED_WORDS_PER_TILE)
            return -1;
        dst[i] = t_spad_get(base, a);
    }
    return 0;
}

/* 微码在 host 侧是 [row][16 PE] 的行主序 64-bit 槽；tiled 每个 tile 有自己的
 * IMEM，所以按 k%16 选 tile、offset/16 + k/16 选行分发。 */
int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset)
{
    uint32_t k;
    if (words && seg == 0)
        return -1;
    if ((word_offset & 15u) != 0u)
        return -1;
    if ((uint64_t)word_offset + (uint64_t)words > (uint64_t)T_IMEM_WORDS)
        return -1;
    for (k = 0; k < words; k++) {
        uint32_t tile = k & 15u;
        uint32_t row = (word_offset >> 4) + (k >> 4);
        gpcp_cgra_write(base, TREG_IMEM_SEL,
                        ((tile & 0xFu) << 9) | (row & 0x1FFu));
        gpcp_cgra_write64(base, TREG_IMEM_DATA, seg[k]);
    }
    t_fence();
    return 0;
}

/* tiled top 与共享 top 同契约：[31] start | [30:17] 起始行 | [15:0] 周期数。
 * 多段内核各段用不同起始行（微码常驻 IMEM，不重装）。 */
int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles)
{
    if (row > 0x1FFu)
        return -1;
    /* 单次 32-bit 写带 start 位，避免同 8 字节字内 NUM_CYCLES+CTRL 的写合并
     * 风险（cgra_top_tiled 已支持 [31] start | [15:0] cycles 打包写）。 */
    gpcp_cgra_write(base, GPCP_CGRA_NUM_CYCLES,
                    (cycles & 0xFFFFu) | T_RUN_START | ((row & 0x3FFu) << 17));
    t_fence();
    return rt_wait_array(base);
}

int cgracc_target_reg_write(uintptr_t base, uint32_t reg, uint32_t value)
{
    (void)base;
    (void)value;
    if (reg == 0x7Cu)                 /* tiled 没有共享 LOOP_CTRL（循环走分支） */
        return 0;
    return 0;
}
