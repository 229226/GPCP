/* GPCP SoC - 私有 SPAD 端到端 benchmark
 *
 * 走完整条编译链：kernel YAML -> 私有 SPAD 微码 + DMA 搬运表 -> SoC 实跑。
 *
 *   1. 按搬运表把源数据从 RAM 搬进 16 个 tile 的私有 SPAD
 *   2. 把生成的微码装进每个 tile 的 IMEM
 *   3. 跑一次阵列
 *   4. 从各 tile 读回结果，和黄金值逐字比对
 *
 * 生成物来自 cgra/tools/gen_kernel_prog.py（目标 = cgra/target_tiled.yaml）：
 *   TILED_ADD16_ADDR_*_BASE/STRIDE、TILED_ADD16_DMA_PLAN、tiled_add16_prog[]
 */

typedef unsigned int  u32;
typedef unsigned long u64;

#include "../../include/gpcp_cgra_rt.h"
#include "gen/tiled_add16_prog.h"

#define CGRA_BASE      0x50000000UL

#define REG_CTRL       0x0000u
#define REG_NUM        0x0004u
#define REG_STATUS     0x0000u

#define REG_IMEM_SEL   0x0100u
#define REG_IMEM_DATA  0x0108u
#define REG_SPAD_SEL   0x0130u
#define REG_SPAD_DATA  0x0138u
#define REG_SPAD_RDATA 0x0140u
#define REG_DMA_CTRL   0x0150u
#define REG_DMA_RAM    0x0158u
#define REG_DMA_LEN    0x0160u
#define REG_DMA_STAT   0x0168u

#define STATUS_DONE    (1u << 1)
#define DMA_BUSY       (1u << 1)
#define DMA_DONE       (1u << 0)

#define RESULT_BASE    0x80002000UL
#define EXIT_ADDR      0x40010000UL
#define EXIT_MAGIC     0x600Du

#define NINST          16u
/* 源镜像长度：a 在 [0,16)，b 在 [1,17)，s 在 [1024,1040)（由生成的头文件决定） */
#define SRC_WORDS      1040u

static inline void mmio_w(u64 a, u32 v) { *(volatile u32 *)a = v; }
static inline u32  mmio_r(u64 a)        { return *(volatile u32 *)a; }

static u32 src[SRC_WORDS] __attribute__((aligned(64)));

static void imem_write(u32 tile, u32 row, u64 w)
{
    mmio_w(CGRA_BASE + REG_IMEM_SEL, ((tile & 0xFu) << 9) | (row & 0x1FFu));
    *(volatile u64 *)(CGRA_BASE + REG_IMEM_DATA) = w;
}

static u32 spad_read(u32 addr)
{
    u32 tile = (addr >> 7) & 0xFu;
    u32 local = addr & 0x7Fu;
    mmio_w(CGRA_BASE + REG_SPAD_SEL,
           ((tile & 0xFu) << 7) | (((local >> 6) & 1u) << 6) | (local & 0x3Fu));
    /* bank 输出是寄存的，SEL 写下去之后要等地址真正落到 raddr2 再读，
     * 否则会读到上一次选择的数据（表现为整体错位一个字）。 */
    for (volatile u32 d = 0; d < 50u; d++) { }
    for (u32 k = 0; k < 4u; k++) (void)mmio_r(CGRA_BASE + REG_SPAD_RDATA);
    return mmio_r(CGRA_BASE + REG_SPAD_RDATA);
}

static void spad_write(u32 addr, u32 v)
{
    u32 tile = (addr >> 7) & 0xFu;
    u32 local = addr & 0x7Fu;
    mmio_w(CGRA_BASE + REG_SPAD_SEL,
           ((tile & 0xFu) << 7) | (((local >> 6) & 1u) << 6) | (local & 0x3Fu));
    mmio_w(CGRA_BASE + REG_SPAD_DATA, v);
}

static void dma_start(u32 dir, u32 ram, u32 word, u32 words)
{
    mmio_w(CGRA_BASE + REG_DMA_RAM, ram);
    mmio_w(CGRA_BASE + REG_DMA_LEN, words);
    mmio_w(CGRA_BASE + REG_DMA_CTRL, ((word & 0xFFFu) << 2) | ((dir & 1u) << 1) | 1u);
}

static u32 dma_wait(void)
{
    /* 1 字的搬运只有 2 拍，可能比第一次读 STAT 还快；先留出完成时间，
     * 否则会把「还没开始」误判成「已完成」。 */
    for (volatile u32 d = 0; d < 300u; d++) { }
    for (u32 i = 0; i < 200000u; i++) {
        u32 s = mmio_r(CGRA_BASE + REG_DMA_STAT);
        if (!(s & DMA_BUSY)) return s & DMA_DONE;
    }
    return 0;
}

int main(void)
{
    u32 *res = (u32 *)RESULT_BASE;
    u32 n = 0, fails = 0;

    /* ---- 0. 宿主窗口自检：每个 tile 的 word 63 写一个独有值再读回 ---- */
    for (u32 t = 0; t < NINST; t++) spad_write(t * 128u + 63u, 0xDEAD0000u + t);
    for (u32 t = 0; t < NINST; t++) {
        u32 got = spad_read(t * 128u + 63u);
        res[n++] = got;
        if (got != 0xDEAD0000u + t) fails++;
    }

    /* ---- 源镜像：每个实例 2 个字，a 从 word 2t，b 从 word 2+2t ---- */
    for (u32 i = 0; i < SRC_WORDS; i++) src[i] = 0xA0000000u + i;
    rt_dcache_flush();

    /* ---- 1. 按生成的搬运表装载叶子（sink 不需要上传，跳过） ---- */
    u32 copies = TILED_ADD16_DMA_COPIES;
    for (u32 c = 0; c < copies; c++) {
        u32 tile = tiled_add16_dma_plan[c][0];
        u32 sw   = tiled_add16_dma_plan[c][1];
        u32 dw   = tiled_add16_dma_plan[c][2];
        u32 cnt  = tiled_add16_dma_plan[c][3];
        (void)tile;
        if (sw >= 1024u) continue;          /* 汇地址，不需要预装 */
        dma_start(0u, (u32)(u64)&src[sw], dw, cnt);
        if (!dma_wait()) fails++;
    }

    /* ---- 1b. 回读装载结果（诊断） ---- */
    for (u32 t = 0; t < 4u; t++) {
        res[n++] = spad_read(TILED_ADD16_ADDR_A_BASE + TILED_ADD16_ADDR_A_STRIDE * t);
    }
    for (u32 t = 0; t < 4u; t++) {
        res[n++] = spad_read(TILED_ADD16_ADDR_B_BASE + TILED_ADD16_ADDR_B_STRIDE * t);
    }

    /* ---- 2. 装微码：prog 是 [cycles][PE] 的 64-bit 槽 ---- */
    for (u32 cyc = 0; cyc < TILED_ADD16_PROG_CYCLES; cyc++)
        for (u32 pe = 0; pe < TILED_ADD16_PROG_PES; pe++)
            imem_write(pe, cyc, tiled_add16_prog[cyc * TILED_ADD16_PROG_PES + pe]);

    /* ---- 3. 跑阵列 ---- */
    mmio_w(CGRA_BASE + REG_NUM, TILED_ADD16_PROG_CYCLES);
    mmio_w(CGRA_BASE + REG_CTRL, 1u);
    u32 done = 0;
    for (u32 i = 0; i < 100000u; i++) {
        if (mmio_r(CGRA_BASE + REG_STATUS) & STATUS_DONE) { done = 1; break; }
    }
    res[n++] = 0xD0E00000u | done;

    /* ---- 4. 读回 s 并比对 ---- */
    for (u32 t = 0; t < NINST; t++) {
        u32 addr = TILED_ADD16_ADDR_S_BASE + TILED_ADD16_ADDR_S_STRIDE * t;
        u32 got  = spad_read(addr);
        u32 want = src[2u * t] + src[2u + 2u * t];
        res[n++] = got;
        if (got != want) fails++;
    }

    res[n++] = fails;
    res[n++] = 0xC0DE0000u | n;

    *(volatile u32 *)EXIT_ADDR = EXIT_MAGIC;
    for (;;) { }
}
