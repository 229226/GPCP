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
 *   0x0150/0x0158/0x0160/0x0268 线性 DMA（RAM <-> 平坦 SPAD 字；0x0150 bit14=1
 *                              时改为 RAM -> IMEM，word 字段复用为起始行）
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
#define TREG_DMA_CTRL    0x0150u
#define TREG_DMA_RAM     0x0158u
#define TREG_DMA_LEN     0x0160u
#define TREG_DMA_STAT    0x0268u

#define T_IMEM_ROWS      512u
#define T_IMEM_WORDS     (T_IMEM_ROWS * 16u)
#define T_RUN_START      (1u << 31)
#define T_SPAD_WORDS     (CGRACC_TILED_TILES * CGRACC_TILED_WORDS_PER_TILE)
#define T_DMA_DONE       (1u << 0)
#define T_DMA_BUSY       (1u << 1)
/* 0x0150 bit14：目标选择。0 = 平坦 SPAD（旧行为），1 = per-tile IMEM。
 * IMEM 模式下 0x0150 的 word[13:2] 复用为起始行号，0x0160 的“字数”是
 * 64-bit 槽数；拷贝引擎把一个 AXI beat 直接写成一个 IMEM 槽（beat k →
 * tile k%16、row base+k/16），与 MMIO 自动推进的槽序完全一致。 */
#define T_DMA_TGT_IMEM   (1u << 14)
/* 0x0150 bit15：IMEM 广播模式。一个 AXI beat = 一整行，同时写 16 个 tile；
 * 0x0160 的字数变成“行数”。用于 wl_tslice_* 这类 16 tile 微码完全相同的核。 */
#define T_DMA_IMEM_BCAST (1u << 15)

/* 逐字 MMIO 与硬件拷贝引擎的分界：小传输（CRC 的 1~2 字）走 MMIO 省去
 * 一次配置/等待；大传输走 DMA（实测 128 字：上行 185 拍 vs MMIO 约 1.2k，
 * 下行 463 拍 vs MMIO 约 4.5k）。 */
#ifndef CGRACC_TILED_MMIO_UP_WORDS
#define CGRACC_TILED_MMIO_UP_WORDS 8u
#endif
#ifndef CGRACC_TILED_MMIO_DOWN_WORDS
#define CGRACC_TILED_MMIO_DOWN_WORDS 4u
#endif
/* IMEM 装载至少这么多 64-bit 槽才走拷贝引擎；小段保持 MMIO 自动推进
 * （小传输的 DMA 启动/确认开销和逐槽写差不多）。 */
#ifndef CGRACC_TILED_DMA_IMEM_WORDS
#define CGRACC_TILED_DMA_IMEM_WORDS 32u
#endif

/* ---- 可选运行统计（-DCGRACC_TILED_STATS 打开；默认不编译，零开销）----
 * 给基准/性能分析用：按接口统计搬运字数、调用次数与 CPU 侧耗时（rdcycle）。
 * 不改变 HAL 行为；关闭时所有宏为空。 */
#ifdef CGRACC_TILED_STATS
struct cgracc_tiled_stats {
    uint32_t up_words, dn_words, up_calls, dn_calls;
    uint32_t imem_words, imem_calls;
    uint32_t run_calls, sync_calls;
    uint32_t cyc_up, cyc_dn, cyc_imem, cyc_run, cyc_sync;
};
struct cgracc_tiled_stats g_cgracc_tiled_stats;
void cgracc_tiled_stats_reset(void)
{
    uint32_t *p = (uint32_t *)&g_cgracc_tiled_stats;
    unsigned i;
    for (i = 0; i < sizeof(g_cgracc_tiled_stats) / sizeof(uint32_t); i++)
        p[i] = 0u;
}
/* 统计项按字段顺序索引（0=up_words ... 12=cyc_sync），越界返回 0。 */
uint32_t cgracc_tiled_stats_get(unsigned idx)
{
    const uint32_t *p = (const uint32_t *)&g_cgracc_tiled_stats;
    if (idx >= sizeof(g_cgracc_tiled_stats) / sizeof(uint32_t))
        return 0u;
    return p[idx];
}
static inline uint32_t t_stat_rd(void)
{
    uint32_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
#define T_STAT_ADD(f, v) (g_cgracc_tiled_stats.f += (uint32_t)(v))
#define T_STAT_T0()      t_stat_rd()
#define T_STAT_ELAPSED(t0, f) T_STAT_ADD(f, t_stat_rd() - (t0))
#else
#define T_STAT_ADD(f, v) ((void)0)
#define T_STAT_T0()      0u
#define T_STAT_ELAPSED(t0, f) ((void)0)
#endif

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

/* 广播选择：bit15=1，同一 (bank,word) 一次写进 16 个 tile 的私有 SPAD。
 * 用于 tslice 内核的常量区（16 个 tile 内容完全相同）。 */
/* 广播 + local word 自增：连续常量区只写一次选择，后续只写数据。 */
static inline void t_spad_sel_bcast_inc(uintptr_t base, uint32_t local)
{
    gpcp_cgra_write(base, TREG_SPAD_SEL,
                    0xC000u | (((local >> 6) & 1u) << 6) | (local & 0x3Fu));
}

static inline uint32_t t_spad_get(uintptr_t base, uint32_t word)
{
    t_spad_sel(base, word);
    t_fence();
    /* bank 输出是寄存的：第一次读让地址落进 raddr2，第二次读回目标字。 */
    (void)gpcp_cgra_read(base, TREG_SPAD_RDATA);
    return gpcp_cgra_read(base, TREG_SPAD_RDATA);
}

/* 配置新传输前先等上一笔结束（start 只有 IDLE 时生效，忙时写会被忽略）。 */
static int t_dma_wait_idle(uintptr_t base)
{
    uint32_t g = 0;
    while (gpcp_cgra_read(base, TREG_DMA_STAT) & T_DMA_BUSY) {
        if (++g > 200000u)
            return -1;
    }
    return 0;
}

/* 等一次拷贝引擎传输完成（写 CTRL 之后调用）。 */
static int t_dma_wait_done(uintptr_t base)
{
    uint32_t g;

    /* 先确认本次 start 生效（BUSY 置位 或 旧 done 被清），否则上一次留下
     * 的 done=1 会被错当成本次完成。
     *
     * 但短传输（实测 10~12 字：RAM→SPAD ~30 拍）可能在 CPU 第一次读状态之前
     * 就已经跑完，看到的 done=1/busy=0 就是本次完成的合法状态。此时不能判
     * 失败：需要"确认 start 生效"的只有"旧 done=1 且本次还没开始"这一种情况，
     * 而 start 写经 fence 后几百拍内必然到达桥；连续若干次都读到完成态，
     * 只可能是传输已在读之前完成（若真没启动，忙态会立即被看到）。
     * 轮询上限取 16 次（每次读约 10 拍，共 ~160 拍 > 最短传输 30 拍）：
     * 旧值 512 次会让每次短 DMA 白等 ~5k 拍（实测 12 字 DMA 首次 5280 拍、
     * 第二次 120 拍，差值就是这段空转）。 */
    g = 0;
    for (;;) {
        uint32_t s = gpcp_cgra_read(base, TREG_DMA_STAT);
        if ((s & T_DMA_BUSY) || !(s & T_DMA_DONE))
            break;
        if (++g > 16u)
            return 0;
    }
    g = 0;
    for (;;) {
        uint32_t s = gpcp_cgra_read(base, TREG_DMA_STAT);
        if (!(s & T_DMA_BUSY) && (s & T_DMA_DONE))
            return 0;
        if (++g > 200000u)
            return -1;
    }
}

/* 一次线性搬运（RAM <-> 平坦 SPAD 字）：RAM 地址必须 8 字节对齐（拷贝引擎
 * 按 64-bit beat 走 AXI），spad_word 是平坦字索引（tile*128 + local），
 * 允许跨 tile 边界；word 字段 12 位、总 SPAD 2048 字。 */
static int t_dma_run(uintptr_t base, uintptr_t ram, uint32_t spad_word,
                     uint32_t words, uint32_t dir_out)
{
    if (words == 0u)
        return 0;
    if ((ram & 7u) != 0u)
        return -1;
    if (spad_word >= T_SPAD_WORDS || words > T_SPAD_WORDS - spad_word)
        return -1;
    if (t_dma_wait_idle(base))
        return -1;
    gpcp_cgra_write(base, TREG_DMA_RAM, (uint32_t)ram);
    gpcp_cgra_write(base, TREG_DMA_LEN, words);
    gpcp_cgra_write(base, TREG_DMA_CTRL,
                    ((spad_word & 0xFFFu) << 2) | ((dir_out & 1u) << 1) | 1u);
    t_fence();
    return t_dma_wait_done(base);
}

/* RAM -> IMEM 批量装载：只发起不等待（words>0 且已校验）。 */
static int t_dma_imem_start_ex(uintptr_t base, uintptr_t ram, uint32_t start_row,
                               uint32_t words, int bcast)
{
    if ((ram & 7u) != 0u)
        return -1;
    if (start_row > 0x1FFu)
        return -1;
    if (bcast) {
        if (words > T_IMEM_ROWS || start_row + words > T_IMEM_ROWS)
            return -1;
    } else if (words > T_IMEM_WORDS ||
               (uint64_t)start_row * 16u + words > T_IMEM_WORDS) {
        return -1;
    }
    if (t_dma_wait_idle(base))
        return -1;
    gpcp_cgra_write(base, TREG_DMA_RAM, (uint32_t)ram);
    gpcp_cgra_write(base, TREG_DMA_LEN, words);
    gpcp_cgra_write(base, TREG_DMA_CTRL,
                    ((start_row & 0x3FFu) << 2) | T_DMA_TGT_IMEM |
                    (bcast ? T_DMA_IMEM_BCAST : 0u) | 1u);
    t_fence();
    return 0;
}

static int t_dma_imem_run_ex(uintptr_t base, uintptr_t ram, uint32_t start_row,
                             uint32_t words, int bcast)
{
    if (words == 0u)
        return 0;
    if (t_dma_imem_start_ex(base, ram, start_row, words, bcast))
        return -1;
    return t_dma_wait_done(base);
}

static int t_dma_imem_run(uintptr_t base, uintptr_t ram, uint32_t start_row,
                          uint32_t words)
{
    return t_dma_imem_run_ex(base, ram, start_row, words, 0);
}

static int t_upload_impl(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words)
{
    uint32_t i;
    if (words && src == 0)
        return -1;
    if (words > CGRACC_TILED_MMIO_UP_WORDS && ((uintptr_t)src & 7u) == 0u)
        return t_dma_run(base, (uintptr_t)src, spad_word, words, 0u);
    for (i = 0; i < words; i++) {
        uint32_t a = spad_word + i;
        if (a >= T_SPAD_WORDS)
            return -1;
        t_spad_sel(base, a);
        gpcp_cgra_write(base, TREG_SPAD_DATA, src[i]);
    }
    t_fence();
    return 0;
}

/* 常量区广播上传：local 是 tile 内偏移（0..127），同一数据写入全部 16 tile。 */
int cgracc_target_upload_bcast(uintptr_t base, uint32_t local,
                               const uint32_t *src, uint32_t words)
{
    uint32_t i;
    uint32_t t0 = T_STAT_T0();
    if (words && src == 0)
        return -1;
    if (words && local + words > CGRACC_TILED_WORDS_PER_TILE)
        return -1;
    /* 连续字区间：0x130 bit14 自动递增，避免每字都写一次选择寄存器。 */
    if (words) {
        t_spad_sel_bcast_inc(base, local);
        for (i = 0; i < words; i++)
            gpcp_cgra_write(base, TREG_SPAD_DATA, src[i]);
    }
    t_fence();
    T_STAT_ADD(up_words, words);
    T_STAT_ADD(up_calls, 1u);
    T_STAT_ELAPSED(t0, cyc_up);
    return 0;
}

static int t_download_impl(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words)
{
    uint32_t i;
    if (words && dst == 0)
        return -1;
    if (words > CGRACC_TILED_MMIO_DOWN_WORDS && ((uintptr_t)dst & 7u) == 0u)
        return t_dma_run(base, (uintptr_t)dst, spad_word, words, 1u);
    for (i = 0; i < words; i++) {
        uint32_t a = spad_word + i;
        if (a >= T_SPAD_WORDS)
            return -1;
        dst[i] = t_spad_get(base, a);
    }
    return 0;
}

/* 私有 spad 的逐 tile 下载全部完成后调用一次：拷贝引擎直接写 RAM，CPU 读
 * 之前必须整片失效 D$（每次 download 都失效太贵：一次 ~900 拍，一次 stub
 * 调用有 16 个 tile 的下载）。 */
static int t_dcache_sync_impl(uintptr_t base)
{
    (void)base;
    rt_dcache_flush();
    return 0;
}

/* 微码在 host 侧是 [row][16 PE] 的行主序 64-bit 槽；tiled 每个 tile 有自己的
 * IMEM，所以按 k%16 选 tile、offset/16 + k/16 选行分发。 */
/* IMEM 广播装载：微码 16 个 tile 逐字相同（切片核按单 PE 程序广播生成），
 * 只写一份行数据，硬件同时写 16 个 tile。`seg` 仍是 [row][tile] 布局，
 * 取每行 tile0 的槽即可；rows = 总槽数/16。SEL[15]=1 进入广播模式，写
 * DATA64 后只推进 row（不推进 tile）。省 15/16 的 MMIO 写。 */
static int t_load_segment_bcast_impl(uintptr_t base, const uint64_t *seg,
                                     uint32_t rows, uint32_t word_offset)
{
    uint32_t r;
    if (rows && seg == 0)
        return -1;
    if ((word_offset & 15u) != 0u)
        return -1;
    if ((uint64_t)word_offset + (uint64_t)rows * 16u > (uint64_t)T_IMEM_WORDS)
        return -1;
    if (rows == 0) {
        t_fence();
        return 0;
    }
    /* seg 是 hostgen 生成的紧凑数组（每行一个 64-bit 槽，不含 16 tile
     * 复制）。大段直接 DMA 一行一个 beat 广播写 16 tile；小段 MMIO。 */
    if (rows >= CGRACC_TILED_DMA_IMEM_WORDS && rows <= T_IMEM_ROWS)
        return t_dma_imem_run_ex(base, (uintptr_t)seg,
                                 word_offset >> 4, rows, 1);
    gpcp_cgra_write(base, TREG_IMEM_SEL,
                    0x8000u | ((word_offset >> 4) & 0x1FFu));
    for (r = 0; r < rows; r++)
        gpcp_cgra_write64(base, TREG_IMEM_DATA, seg[r]);
    t_fence();
    return 0;
}

static int t_load_segment_impl(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset)
{
    uint32_t k;
    if (words && seg == 0)
        return -1;
    if ((word_offset & 15u) != 0u)
        return -1;
    if ((uint64_t)word_offset + (uint64_t)words > (uint64_t)T_IMEM_WORDS)
        return -1;
    if (words == 0) {
        t_fence();
        return 0;
    }
    /* 大段交给拷贝引擎直接 RAM→IMEM（一个 AXI beat 一个槽）；小段仍走
     * MMIO 自动推进（省一次 DMA 配置/握手）。 */
    if (words >= CGRACC_TILED_DMA_IMEM_WORDS && ((uintptr_t)seg & 7u) == 0u)
        return t_dma_imem_run(base, (uintptr_t)seg, word_offset >> 4, words);
    /* 写一次 SEL 指向首槽（tile 0, row=word_offset/16），之后连续写 DATA64：
     * 硬件每收一个槽自动 tile++（满 16 个换下一 row），MMIO 写减半。 */
    gpcp_cgra_write(base, TREG_IMEM_SEL, (word_offset >> 4) & 0x1FFu);
    for (k = 0; k < words; k++)
        gpcp_cgra_write64(base, TREG_IMEM_DATA, seg[k]);
    t_fence();
    return 0;
}

/* tiled top 与共享 top 同契约：[31] start | [30:17] 起始行 | [15:0] 周期数。
 * 多段内核各段用不同起始行（微码常驻 IMEM，不重装）。 */
/* 改写 IMEM 的一行（广播 16 tile）：用于大层链运行期切换 DEG8/DEG10 的
 * jmp 目标（只改 1 行 64-bit 槽）。SEL[15]=1 广播模式 + 一次 DATA64。 */
int cgracc_target_patch_imem_row_bcast(uintptr_t base, uint32_t row,
                                       uint64_t word)
{
    if (row > 0x1FFu)
        return -1;
    gpcp_cgra_write(base, TREG_IMEM_SEL, 0x8000u | (row & 0x1FFu));
    gpcp_cgra_write64(base, TREG_IMEM_DATA, word);
    t_fence();
    return 0;
}

static int t_run_row_impl(uintptr_t base, uint32_t row, uint32_t cycles)
{
    if (row > 0x1FFu)
        return -1;
    /* 单次 32-bit 写带 start 位，避免同 8 字节字内 NUM_CYCLES+CTRL 的写合并
     * 风险（cgra_top_tiled 已支持 [31] start | [15:0] cycles 打包写）。 */
    gpcp_cgra_write(base, GPCP_CGRA_NUM_CYCLES,
                    (cycles & 0xFFFFu) | T_RUN_START | ((row & 0x3FFu) << 17));
    /* 写 0x0004 后读同一个地址：tiled top 的 0x0004 读回 busy/done，
     * CVA6 同地址 store→load 保序，省掉每次 run 的 fence（~14 拍）。 */
    {
        uint32_t g = 0;
        uint32_t st = gpcp_cgra_read(base, GPCP_CGRA_NUM_CYCLES);
        while (!(st & (GPCP_CGRA_STATUS_BUSY | GPCP_CGRA_STATUS_DONE))) {
            if (++g > RT_SPIN_LIMIT)
                return -1;
            st = gpcp_cgra_read(base, GPCP_CGRA_NUM_CYCLES);
        }
        g = 0;
        while (st & GPCP_CGRA_STATUS_BUSY) {
            if (++g > RT_SPIN_LIMIT)
                return -1;
            st = gpcp_cgra_read(base, GPCP_CGRA_NUM_CYCLES);
        }
    }
    return 0;
}

int cgracc_target_reg_write(uintptr_t base, uint32_t reg, uint32_t value)
{
    (void)base;
    (void)value;
    if (reg == 0x7Cu)                 /* tiled 没有共享 LOOP_CTRL（循环走分支） */
        return 0;
    return 0;
}

/* tile 内连续写：0x130 bit14 = local word 自增（跨 64 自动翻 bank）。
 * 一次 SEL + N 次 DATA，单 tile 直达 SPAD。用于 Turbo 每 chunk 的度量上传：
 * 16 字约 17 次 MMIO 写，而短 DMA（24 字实测 ~475 拍）要付启动+done 确认
 * 轮询的固定开销。调用方保证 spad_word 不跨 tile 边界。 */
int cgracc_target_upload_inc(uintptr_t base, uint32_t spad_word,
                             const uint32_t *src, uint32_t words)
{
    uint32_t i, tile, local;
    if (words && src == 0)
        return -1;
    tile = (spad_word >> 7) & 0xFu;
    local = spad_word & 0x7Fu;
    if (words > CGRACC_TILED_WORDS_PER_TILE - local)
        return -1;
    if (words == 0)
        return 0;
    gpcp_cgra_write(base, TREG_SPAD_SEL,
                    (1u << 14) | (tile << 7) |
                    (((local >> 6) & 1u) << 6) | (local & 0x3Fu));
    for (i = 0; i < words; i++)
        gpcp_cgra_write(base, TREG_SPAD_DATA, src[i]);
    t_fence();
    return 0;
}

/* ---- 非阻塞 DMA 下行 + 快速等待（Turbo 递推驱动用）----
 * download_async 只做参数校验与寄存器启动，不在本函数里轮询 done；
 * 调用方发起后先做一段 CPU 工作（下一块度量装配 / LLR），再收尾。 */
int cgracc_target_download_async(uintptr_t base, uint32_t spad_word,
                                 uint32_t *dst, uint32_t words)
{
    if (words && dst == 0)
        return -1;
    if (words == 0)
        return 0;
    if (((uintptr_t)dst & 7u) != 0u)
        return -1;
    if (spad_word >= T_SPAD_WORDS || words > T_SPAD_WORDS - spad_word)
        return -1;
    if (t_dma_wait_idle(base))
        return -1;
    gpcp_cgra_write(base, TREG_DMA_RAM, (uint32_t)(uintptr_t)dst);
    gpcp_cgra_write(base, TREG_DMA_LEN, words);
    gpcp_cgra_write(base, TREG_DMA_CTRL,
                    ((spad_word & 0xFFFu) << 2) | (1u << 1) | 1u);
    t_fence();
    /* 确认 start 生效（BUSY 置位或 done 被清，最多 16 读）：否则上一笔留下的
     * done=1 会被后续单次状态读错当成本次已完成。确认后调用方只需轻量轮询
     * done（cgracc_target_dma_wait_fast），不用每次再付 16 读的确认圈。 */
    {
        uint32_t g = 0;
        for (;;) {
            uint32_t st = gpcp_cgra_read(base, TREG_DMA_STAT);
            if ((st & T_DMA_BUSY) || !(st & T_DMA_DONE))
                break;
            if (++g > 16u)
                break;
        }
    }
    return 0;
}

/* C13b：发射-only 下行（Turbo 递推驱动热循环专用）。
 * 与 download_async 的差异：不读 STAT（省 idle 检查与 start 确认圈，
 * 每次省 3~5 次 MMIO 慢通道读）。调用方契约：
 *   1) 引擎必空闲（上一笔已 wait_fast 收敛）——Turbo 每块 download 前都
 *      wait_fast 过，满足；
 *   2) 收敛必须用 dma_wait2（2-phase：先见 BUSY 再等 done）——因为本函数
 *      不确认 start，旧 done=1 残留会骗过单读 done 判据。 */
int cgracc_target_download_launch(uintptr_t base, uint32_t spad_word,
                                  uint32_t *dst, uint32_t words)
{
    if (words && dst == 0)
        return -1;
    if (words == 0)
        return 0;
    if (((uintptr_t)dst & 7u) != 0u)
        return -1;
    if (spad_word >= T_SPAD_WORDS || words > T_SPAD_WORDS - spad_word)
        return -1;
    gpcp_cgra_write(base, TREG_DMA_RAM, (uint32_t)(uintptr_t)dst);
    gpcp_cgra_write(base, TREG_DMA_LEN, words);
    gpcp_cgra_write(base, TREG_DMA_CTRL,
                    ((spad_word & 0xFFFu) << 2) | (1u << 1) | 1u);
    t_fence();
    return 0;
}

/* C13b：2-phase 快速等待（配 download_launch）。phase1 等本次 start 生效
 * （BUSY 置位；若 CPU 先做了一段工作、DMA 已完成——Turbo fill 覆盖 DMA 的
 * 快路径——读到 done&&!busy 即本次已完成，直接返回）；phase2 等 done。 */
int cgracc_target_dma_wait2(uintptr_t base)
{
    uint32_t g = 0;
    for (;;) {
        uint32_t s = gpcp_cgra_read(base, TREG_DMA_STAT);
        if ((s & T_DMA_DONE) && !(s & T_DMA_BUSY))
            return 0;               /* 已完成（含快路径：本次 done 已覆盖旧值） */
        if (s & T_DMA_BUSY)
            break;                  /* start 生效，转 phase2 */
        if (++g > 16u)
            break;                  /* start 迟迟未达：按已完成处理（同 t_dma_wait_done 尾） */
        s = gpcp_cgra_read(base, TREG_DMA_STAT);
        /* 继续等 start 生效（写已过 fence，几百拍内必达） */
    }
    g = 0;
    for (;;) {
        uint32_t s = gpcp_cgra_read(base, TREG_DMA_STAT);
        if ((s & T_DMA_DONE) && !(s & T_DMA_BUSY))
            return 0;
        if (++g > 200000u)
            return -1;
    }
}

/* 等上面那笔 DMA 完成。download_async 返回前已确认 start 生效，所以这里
 * 只做 done&&!busy 轮询（省掉 t_dma_wait_done 的 16 读确认圈）。 */
int cgracc_target_dma_wait_fast(uintptr_t base)
{
    uint32_t g = 0;
    for (;;) {
        uint32_t s = gpcp_cgra_read(base, TREG_DMA_STAT);
        if ((s & T_DMA_DONE) && !(s & T_DMA_BUSY))
            return 0;
        if (++g > 200000u)
            return -1;
    }
}

/* ---- 非阻塞阵列启动 + 等待（语义同 t_run_row_impl 的拆分）----
 * run_row_async 只写 NUM_CYCLES[31]=start；array_wait 轮询同一地址
 * （同址 store→load 保序，CVA6 NR_NI 下必须同址）。 */
int cgracc_target_run_row_async(uintptr_t base, uint32_t row, uint32_t cycles)
{
    if (row > 0x1FFu)
        return -1;
    gpcp_cgra_write(base, GPCP_CGRA_NUM_CYCLES,
                    (cycles & 0xFFFFu) | T_RUN_START | ((row & 0x3FFu) << 17));
    return 0;
}

int cgracc_target_array_wait(uintptr_t base)
{
    uint32_t g = 0;
    uint32_t st = gpcp_cgra_read(base, GPCP_CGRA_NUM_CYCLES);
    while (!(st & (GPCP_CGRA_STATUS_BUSY | GPCP_CGRA_STATUS_DONE))) {
        if (++g > RT_SPIN_LIMIT)
            return -1;
        st = gpcp_cgra_read(base, GPCP_CGRA_NUM_CYCLES);
    }
    g = 0;
    while (st & GPCP_CGRA_STATUS_BUSY) {
        if (++g > RT_SPIN_LIMIT)
            return -1;
        st = gpcp_cgra_read(base, GPCP_CGRA_NUM_CYCLES);
    }
    return 0;
}

/* 公开 HAL 入口：统计开关打开时包一层周期/字数计数，关闭时直接转发。 */
int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words)
{
    uint32_t t0 = T_STAT_T0();
    int rc = t_upload_impl(base, spad_word, src, words);
    T_STAT_ADD(up_words, words);
    T_STAT_ADD(up_calls, 1u);
    T_STAT_ELAPSED(t0, cyc_up);
    return rc;
}

int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words)
{
    uint32_t t0 = T_STAT_T0();
    int rc = t_download_impl(base, spad_word, dst, words);
    T_STAT_ADD(dn_words, words);
    T_STAT_ADD(dn_calls, 1u);
    T_STAT_ELAPSED(t0, cyc_dn);
    return rc;
}

int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset)
{
    uint32_t t0 = T_STAT_T0();
    int rc = t_load_segment_impl(base, seg, words, word_offset);
    T_STAT_ADD(imem_words, words);
    T_STAT_ADD(imem_calls, 1u);
    T_STAT_ELAPSED(t0, cyc_imem);
    return rc;
}

int cgracc_target_load_segment_bcast(uintptr_t base, const uint64_t *seg,
                                     uint32_t rows, uint32_t word_offset)
{
    uint32_t t0 = T_STAT_T0();
    int rc = t_load_segment_bcast_impl(base, seg, rows, word_offset);
    T_STAT_ADD(imem_words, rows * 16u);
    T_STAT_ADD(imem_calls, 1u);
    T_STAT_ELAPSED(t0, cyc_imem);
    return rc;
}

/* 非阻塞广播装载：大段（>=CGRACC_TILED_DMA_IMEM_WORDS 行）只发起 DMA，
 * 调用方在需要时用 cgracc_target_dma_wait 等待；小段同步走 MMIO（已完成的
 * 语义，后续 dma_wait 立即返回 0）。 */
int cgracc_target_load_segment_bcast_async(uintptr_t base, const uint64_t *seg,
                                           uint32_t rows, uint32_t word_offset)
{
    uint32_t t0 = T_STAT_T0();
    int rc;
    if (rows && seg == 0)
        return -1;
    if ((word_offset & 15u) != 0u)
        return -1;
    if ((uint64_t)word_offset + (uint64_t)rows * 16u > (uint64_t)T_IMEM_WORDS)
        return -1;
    if (rows == 0) {
        t_fence();
        rc = 0;
    } else if (rows >= CGRACC_TILED_DMA_IMEM_WORDS && rows <= T_IMEM_ROWS) {
        rc = t_dma_imem_start_ex(base, (uintptr_t)seg, word_offset >> 4,
                                 rows, 1);
    } else {
        rc = t_load_segment_bcast_impl(base, seg, rows, word_offset);
    }
    T_STAT_ADD(imem_words, rows * 16u);
    T_STAT_ADD(imem_calls, 1u);
    T_STAT_ELAPSED(t0, cyc_imem);
    return rc;
}

/* 等待上一笔异步 DMA（IMEM 装载等）完成。 */
int cgracc_target_dma_wait(uintptr_t base)
{
    return t_dma_wait_done(base);
}

int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles)
{
    uint32_t t0 = T_STAT_T0();
    int rc = t_run_row_impl(base, row, cycles);
    T_STAT_ADD(run_calls, 1u);
    T_STAT_ELAPSED(t0, cyc_run);
    return rc;
}

int cgracc_target_dcache_sync(uintptr_t base)
{
    uint32_t t0 = T_STAT_T0();
    int rc = t_dcache_sync_impl(base);
    T_STAT_ADD(sync_calls, 1u);
    T_STAT_ELAPSED(t0, cyc_sync);
    return rc;
}

/* C10：CPU 快速写 scratch（base+0x0100_0000，4 KiB）-> RAM 内部突发 DMA。
 * 避免 CVA6 WT 逐 8B store 等 DDR-M；由 gpcp_soc.sv 的 R_SCR 窗口实现。 */
#define CGRACC_SCR_OFFSET     0x01000000u
#define TREG_SCR_DMA_SRC      0x1000u
#define TREG_SCR_DMA_DST      0x1008u
#define TREG_SCR_DMA_LEN      0x1010u
#define TREG_SCR_DMA_CTRL     0x1018u

int cgracc_target_scr_dma_write(uintptr_t base, uint32_t scr_word,
                                uint32_t ram_bytes, uint32_t words)
{
    uintptr_t sb = base + CGRACC_SCR_OFFSET;
    volatile uint32_t *r_src = (volatile uint32_t *)(uintptr_t)(sb + TREG_SCR_DMA_SRC);
    volatile uint32_t *r_dst = (volatile uint32_t *)(uintptr_t)(sb + TREG_SCR_DMA_DST);
    volatile uint32_t *r_len = (volatile uint32_t *)(uintptr_t)(sb + TREG_SCR_DMA_LEN);
    volatile uint32_t *r_ctl = (volatile uint32_t *)(uintptr_t)(sb + TREG_SCR_DMA_CTRL);
    uint32_t g;

    if (words == 0u)
        return 0;
    if (scr_word + words > 512u || (ram_bytes & 7u) != 0u)
        return -1;
    *r_src = scr_word;
    *r_dst = ram_bytes >> 3;
    *r_len = words;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *r_ctl = 1u;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    for (g = 0; g < 200000u; g++) {
        uint32_t st = *r_ctl;
        if (!(st & 1u) && (st & 2u))
            return 0;
    }
    return -1;
}

/* ---- 地址生成拷贝（CGRA 自己整理数据，C-AGU@1）-----------------------
 * 线性 DMA 只能搬连续段；LDPC 一层的数据在 RAM 里是按列存、每列再循环
 * 移位的散点，过去只能由 CPU 逐字装配。这里把地址计算交给 CGRA 里的
 * 地址生成引擎：主机给一张 lane 表 + 步进参数，引擎自己算源地址并直接
 * 读写每个 tile 的私有 SPAD（gather = RAM→SPAD，scatter = SPAD→RAM）。
 *
 * 寄存器（CGRA 窗口，0x400 段）：
 *   0x0400 CTRL  W[0]=start [1]=dir(0 gather,1 scatter)  R[0]=busy [1]=done
 *   0x0404 SRC   RAM 字节地址（数组基址；32 位单写）
 *   0x0408 {LANES[47:32], TILES[15:0]}   64 位写
 *   0x0410 {MOD[47:32],   TSTEP[15:0]}   64 位写
 *   0x0418 {DSTB[47:32],  TDST[15:0]}    64 位写
 *   0x0420+8l {e1[63:32], e0[31:0]}      64 位写
 *             e0=[31]const,[30:16]const 值,[15:0]源偏移(字)
 *             e1=[15:0]移位,[31:16]目标偏移(字)
 * 成对寄存器用 64 位单写：CVA6 写缓冲会把同一 8 字节字上的两次 32 位写折叠
 * 成一次 64 位写，高半边的寄存器会丢（实测 MOD/DSTB 没写到）。
 * 每个 (tile t, lane l)：
 *   x   = t*TSTEP + shift[l]; x = MOD ? x % MOD : x
 *   src = SRC/4 + src_off[l] + x
 *   dst = t*TDST + DSTB + dst_off[l]
 */
#define T_G_CTRL   0x0400u
#define T_G_SRC    0x0404u
#define T_G_TILES  0x0408u
#define T_G_TSTEP  0x0410u
#define T_G_TDST   0x0418u
#define T_G_LANE   0x0420u

void cgracc_target_gather_cfg(uintptr_t base, uint32_t src_byte,
                              uint32_t tiles, uint32_t lanes,
                              uint32_t tstep, uint32_t mod,
                              uint32_t tdst, uint32_t dstbase)
{
    gpcp_cgra_write(base, T_G_SRC, src_byte);
    gpcp_cgra_write64(base, T_G_TILES,
                      ((uint64_t)(lanes & 0xFFFFu) << 32) |
                      (uint64_t)(tiles & 0xFFFFu));
    gpcp_cgra_write64(base, T_G_TSTEP,
                      ((uint64_t)(mod & 0xFFFFu) << 32) |
                      (uint64_t)(tstep & 0xFFFFu));
    gpcp_cgra_write64(base, T_G_TDST,
                      ((uint64_t)(dstbase & 0xFFFFu) << 32) |
                      (uint64_t)(tdst & 0xFFFFu));
}

/* lane 表项：const 时引擎直接写 cval（不读内存），否则读 src_off+shift。 */
void cgracc_target_gather_lane(uintptr_t base, uint32_t lane,
                               uint32_t src_off, uint32_t shift,
                               uint32_t dst_off, int is_const, uint32_t cval)
{
    uint32_t a = T_G_LANE + (lane << 3);
    uint32_t e0 = (src_off & 0xFFFFu) | ((cval & 0x7FFFu) << 16);
    uint32_t e1 = (shift & 0xFFFFu) | (dst_off << 16);
    if (is_const)
        e0 |= 0x80000000u;
    gpcp_cgra_write64(base, a, ((uint64_t)e1 << 32) | (uint64_t)e0);
}

/* 批量配置：一次调用写完 cfg 的 4 个寄存器 + lanes 条 lane 表项。
 * lane_e01[l] 为 64 位打包项 {e1[63:32], e0[31:0]}（编码同 gather_lane）。
 * 逐条 gather_lane 的跨函数调用/参数打包占单次配置的绝大部分，LDPC 层
 * 循环每层要配 20 次，合并成一个调用 + 紧凑循环。 */
void cgracc_target_gather_setup(uintptr_t base, uint32_t src_byte,
                                uint32_t tiles, uint32_t lanes,
                                uint32_t tstep, uint32_t mod,
                                uint32_t tdst, uint32_t dstbase,
                                const uint64_t *lane_e01)
{
    cgracc_target_gather_setup_tab(base, src_byte, tiles, lanes, tstep, mod,
                                   tdst, dstbase, lane_e01, lanes);
}

/* lane 基址版配置：写 tab_entries 条表项（可多于每 run 的 lanes——常驻表
 * 一次装整层，run_lb 从 lane_base 起跑 lanes 条）。 */
void cgracc_target_gather_setup_tab(uintptr_t base, uint32_t src_byte,
                                    uint32_t tiles, uint32_t lanes,
                                    uint32_t tstep, uint32_t mod,
                                    uint32_t tdst, uint32_t dstbase,
                                    const uint64_t *lane_e01,
                                    uint32_t tab_entries)
{
    uint32_t i;
    gpcp_cgra_write(base, T_G_SRC, src_byte);
    gpcp_cgra_write64(base, T_G_TILES,
                      ((uint64_t)(lanes & 0xFFFFu) << 32) |
                      (uint64_t)(tiles & 0xFFFFu));
    gpcp_cgra_write64(base, T_G_TSTEP,
                      ((uint64_t)(mod & 0xFFFFu) << 32) |
                      (uint64_t)(tstep & 0xFFFFu));
    gpcp_cgra_write64(base, T_G_TDST,
                      ((uint64_t)(dstbase & 0xFFFFu) << 32) |
                      (uint64_t)(tdst & 0xFFFFu));
    for (i = 0; i < tab_entries; i++)
        gpcp_cgra_write64(base, T_G_LANE + (i << 3), lane_e01[i]);
}

/* 轻量寄存器写：形状 / TSTEP 分块改，lane 表按基址批量装（不重写整个 cfg）。
 * LDPC 调度用它们把“每 c 一次完整 setup”压成“每层装表 + 每次只切 TSTEP”。 */
void cgracc_target_gather_tiles(uintptr_t base, uint32_t tiles, uint32_t lanes)
{
    gpcp_cgra_write64(base, T_G_TILES,
                      ((uint64_t)(lanes & 0xFFFFu) << 32) |
                      (uint64_t)(tiles & 0xFFFFu));
}

void cgracc_target_gather_tstep(uintptr_t base, uint32_t tstep, uint32_t mod)
{
    gpcp_cgra_write64(base, T_G_TSTEP,
                      ((uint64_t)(mod & 0xFFFFu) << 32) |
                      (uint64_t)(tstep & 0xFFFFu));
}

void cgracc_target_gather_dst(uintptr_t base, uint32_t tdst, uint32_t dstbase)
{
    gpcp_cgra_write64(base, T_G_TDST,
                      ((uint64_t)(dstbase & 0xFFFFu) << 32) |
                      (uint64_t)(tdst & 0xFFFFu));
}

void cgracc_target_gather_load(uintptr_t base, uint32_t lane_base,
                               const uint64_t *lane_e01, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        gpcp_cgra_write64(base, T_G_LANE + ((lane_base + i) << 3),
                          lane_e01[i]);
}

/* 启动并等到完成；dir=0 gather（RAM→SPAD），dir=1 scatter（SPAD→RAM）。
 * 调用方负责保证阵列此时空闲（数据摆好后再 run）。 */
int cgracc_target_gather_run(uintptr_t base, int dir)
{
    uint32_t i;
    /* 引擎直接从 RAM 取/写数据：先排空写缓冲，否则刚写的 post/msg 可能还
     * 没落到 RAM。 */
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    /* 先等上一次空闲，再清 done，再 start：这样 start 之后读到的 done=1
     * 一定是本次的完成（start 当拍也会清 done，双保险）。旧写法照搬短 DMA
     * 的"读 16 次完成态就当已完成"，对一次几百拍的 gather 会提前返回、
     * 引擎还在跑，下一次 start 又被 busy 挡掉、配置却被新值覆盖——数据
     * 随机错乱（实测结果每次不同）。 */
    /* 先等上一次空闲；start 当拍硬件清 done，不再需要单独写 0 清 done。 */
    for (i = 0; i < 400000u; i++) {
        if (!(gpcp_cgra_read(base, T_G_CTRL) & 1u))
            break;
    }
    gpcp_cgra_write(base, T_G_CTRL, 1u | ((uint32_t)(dir != 0) << 1));
    for (i = 0; i < 400000u; i++) {
        uint32_t s = gpcp_cgra_read(base, T_G_CTRL);
        if ((s & 2u) && !(s & 1u))
            return 0;
    }
    return -1;
}

/* lane 基址版 run（tiled 独占）：一次 64 位写完成启动。
 *   高 32 位 = 本次 SRC（RAM 字节地址）；低 32 位 = CTRL，
 *   bit0 start、bit1 dir、[11:6] lane 基址。
 * 用途：lane 表已常驻（写一次用整层），每次搬运只发这一笔 MMIO——
 * 小层每层从 ~50 次写降到 2+2 次。旧 32 位 CTRL 写（SoC 半字复制）
 * 高低半相同，硬件据此区分、不会误更新 SRC。 */
int cgracc_target_gather_run_lb(uintptr_t base, int dir,
                                uint32_t lane_base, uint32_t src_byte)
{
    uint32_t i;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    for (i = 0; i < 400000u; i++) {
        if (!(gpcp_cgra_read(base, T_G_CTRL) & 1u))
            break;
    }
    gpcp_cgra_write64(base, T_G_CTRL,
                      ((uint64_t)src_byte << 32) | 1u |
                      ((uint32_t)(dir != 0) << 1) |
                      ((uint64_t)(lane_base & 0x3Fu) << 6));
    for (i = 0; i < 400000u; i++) {
        uint32_t s = gpcp_cgra_read(base, T_G_CTRL);
        if ((s & 2u) && !(s & 1u))
            return 0;
    }
    return -1;
}

/* 调用方保证上一次搬运已经完成（run_lb/ready 返回时必为 done）：
 * 省掉启动前那次 busy 轮询（每次 ~12 拍，LDPC 全译码 630 次搬运）。 */
/* P4.70a：带扩展 CTRL 位的 run_lb（bit20 = tburst tile-major burst）。
 * ctrl_extra 原样 OR 进 CTRL 低 32 位（start/dir/lane_base 之外的新模式位）。 */
int cgracc_target_gather_run_lb_mode(uintptr_t base, int dir,
                                     uint32_t lane_base, uint32_t src_byte,
                                     uint32_t ctrl_extra)
{
    uint32_t i;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    for (i = 0; i < 400000u; i++) {
        if (!(gpcp_cgra_read(base, T_G_CTRL) & 1u))
            break;
    }
    gpcp_cgra_write64(base, T_G_CTRL,
                      ((uint64_t)src_byte << 32) | 1u |
                      ((uint32_t)(dir != 0) << 1) |
                      ((uint64_t)(lane_base & 0x3Fu) << 6) |
                      (uint64_t)(ctrl_extra & 0xFFFFF03Cu));
    for (i = 0; i < 400000u; i++) {
        uint32_t s = gpcp_cgra_read(base, T_G_CTRL);
        if ((s & 2u) && !(s & 1u))
            return 0;
    }
    return -1;
}

int cgracc_target_gather_run_lb_ready(uintptr_t base, int dir,
                                      uint32_t lane_base, uint32_t src_byte)
{
    uint32_t i;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    gpcp_cgra_write64(base, T_G_CTRL,
                      ((uint64_t)src_byte << 32) | 1u |
                      ((uint32_t)(dir != 0) << 1) |
                      ((uint64_t)(lane_base & 0x3Fu) << 6));
    for (i = 0; i < 400000u; i++) {
        uint32_t s = gpcp_cgra_read(base, T_G_CTRL);
        if ((s & 2u) && !(s & 1u))
            return 0;
    }
    return -1;
}
