/* GPCP SoC - bare-metal test for the tiled CGRA copy engine
 *
 * Exercises the private-SPAD DMA path from the CVA6 core:
 *   1. fill a RAM buffer with a known pattern
 *   2. start a RAM -> SPAD copy into a few tiles
 *   3. read the words back through the host SPAD window and compare
 *   4. start an SPAD -> RAM copy and compare the RAM image
 *   5. run a tiny microcode program that loads a DMA'd word into a PE register
 *
 * Everything is written to RAM at RESULT_BASE so the Verilator testbench can
 * check the outcome without a UART.
 */

typedef unsigned int  u32;
typedef unsigned long u64;

/* the copy engine writes RAM directly, bypassing the CPU's D-cache */
#include "../../include/gpcp_cgra_rt.h"

#define CGRA_BASE      0x50000000UL

/* control (same as the shared-SPAD variant) */
#define REG_CTRL       0x0000u
#define REG_NUM        0x0004u
#define REG_STATUS     0x0000u

/* tiled indirect ports (see gpcp_soc.sv g_tiled_bridge) */
#define REG_IMEM_SEL   0x0100u
#define REG_IMEM_DATA  0x0108u
#define REG_DBG_SEL    0x0110u
#define REG_DBG_DATA   0x0118u
#define REG_DBG_RDATA  0x0120u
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

#define OP_MOV  1u
#define OP_LD   14u
#define SRC_IMM  21u
#define SRC_ZERO 20u

#define NCHK 16

static inline void mmio_w(u64 a, u32 v) { *(volatile u32 *)a = v; }
static inline u32  mmio_r(u64 a)        { return *(volatile u32 *)a; }

static u32 ram_buf[NCHK] __attribute__((aligned(64)));

/* pack one 64-bit microcode slot: op/src_a/src_b/dst/imm plus jmp/jtgt */
static u64 enc(u32 op, u32 sa, u32 sb, u32 dst, u32 imm, u32 jmp, u32 jtgt)
{
    u64 w = 0;
    /* 与 cgra_pkg.pack_inst 一致：[33:30] op [29:25] a [24:20] b [19:16] dst [15:0] imm */
    w |= (u64)(op  & 0xFu)  << 30;
    w |= (u64)(sa  & 0x1Fu) << 25;
    w |= (u64)(sb  & 0x1Fu) << 20;
    w |= (u64)(dst & 0xFu)  << 16;
    w |= (u64)(imm & 0xFFFFu);
    w |= (u64)(jmp ? 1u : 0u) << 34;
    w |= (u64)(jtgt & 0x7FFu) << 35;
    return w;
}

static void imem_write(u32 tile, u32 row, u64 w)
{
    mmio_w(CGRA_BASE + REG_IMEM_SEL, ((tile & 0xFu) << 9) | (row & 0x1FFu));
    *(volatile u64 *)(CGRA_BASE + REG_IMEM_DATA) = w;
}

static void spad_write(u32 tile, u32 bank, u32 word, u32 v)
{
    mmio_w(CGRA_BASE + REG_SPAD_SEL,
           ((tile & 0xFu) << 7) | ((bank & 1u) << 6) | (word & 0x3Fu));
    mmio_w(CGRA_BASE + REG_SPAD_DATA, v);
}

static u32 spad_read(u32 tile, u32 bank, u32 word)
{
    mmio_w(CGRA_BASE + REG_SPAD_SEL,
           ((tile & 0xFu) << 7) | ((bank & 1u) << 6) | (word & 0x3Fu));
    /* the bank output is registered: give the address two cycles to land */
    (void)mmio_r(CGRA_BASE + REG_SPAD_RDATA);
    return mmio_r(CGRA_BASE + REG_SPAD_RDATA);
}

static void dma_start(u32 dir, u32 ram, u32 word, u32 words)
{
    mmio_w(CGRA_BASE + REG_DMA_RAM, ram);
    mmio_w(CGRA_BASE + REG_DMA_LEN, words);
    mmio_w(CGRA_BASE + REG_DMA_CTRL, ((word & 0xFFFu) << 2) | ((dir & 1u) << 1) | 1u);
}

static u32 dma_wait(void)
{
    for (u32 i = 0; i < 200000u; i++) {
        u32 s = mmio_r(CGRA_BASE + REG_DMA_STAT);
        if (!(s & DMA_BUSY)) return s & DMA_DONE;
    }
    return 0;
}

int main(void)
{
    u32 *res = (u32 *)RESULT_BASE;
    u32 n = 0;
    u32 fails = 0;

    /* ---- 1. RAM pattern ---- */
    for (u32 i = 0; i < NCHK; i++) ram_buf[i] = 0xA5A50000u + i;

    /* ---- 2. RAM -> SPAD into tile 2, bank 0 ---- */
    dma_start(0u, (u32)(u64)ram_buf, 2u * 128u, NCHK);
    u32 ok = dma_wait();
    res[n++] = 0xD0A00000u | ok;

    /* ---- 3. read back through the host window ---- */
    u32 f3 = 0;
    for (u32 i = 0; i < NCHK; i++) {
        mmio_w(CGRA_BASE + REG_SPAD_SEL, (2u << 7) | 0u | (i & 0x3Fu));
        /* the bank output is registered: two reads let the address settle */
        (void)mmio_r(CGRA_BASE + REG_SPAD_RDATA);
        u32 got = mmio_r(CGRA_BASE + REG_SPAD_RDATA);
        res[n++] = got;
        if (got != ram_buf[i]) { fails++; f3++; }
    }
    res[n++] = 0xF0030000u | f3;

    /* ---- 4. SPAD -> RAM, compare the RAM image ---- */
    for (u32 i = 0; i < NCHK; i++) ram_buf[i] = 0;
    dma_start(1u, (u32)(u64)ram_buf, 2u * 128u, NCHK);
    ok = dma_wait();
    res[n++] = 0xD0B00000u | ok;
    rt_dcache_flush();
    u32 f4 = 0;
    for (u32 i = 0; i < NCHK; i++) {
        res[n++] = ram_buf[i];
        if (ram_buf[i] != (0xA5A50000u + i)) { fails++; f4++; }
    }
    res[n++] = 0xF0040000u | f4;

    /* ---- 5. microcode: LD from the private SPAD into r0 ----
     * Only tile 2 received the DMA'd data, so give it a program that loads
     * spad word 0; the other tiles run a NOP so they cannot disturb the check. */
    for (u32 t = 0; t < 16u; t++) {
        u64 w = (t == 2u) ? enc(OP_LD, SRC_ZERO, SRC_ZERO, 0u, 0u, 0u, 0u)
                          : enc(0u, SRC_ZERO, SRC_ZERO, 0u, 0u, 0u, 0u);
        imem_write(t, 0u, w);
    }
    mmio_w(CGRA_BASE + REG_NUM, 4u);
    mmio_w(CGRA_BASE + REG_CTRL, 1u);
    for (u32 i = 0; i < 100000u; i++)
        if (mmio_r(CGRA_BASE + REG_STATUS) & STATUS_DONE) break;

    mmio_w(CGRA_BASE + REG_DBG_SEL, (2u << 5) | 0u);
    (void)mmio_r(CGRA_BASE + REG_DBG_RDATA);
    res[n++] = mmio_r(CGRA_BASE + REG_DBG_RDATA);
    if (res[n - 1] != 0xA5A50000u) fails++;

    res[n++] = fails;
    res[n++] = 0xC0DE0000u | (u32)n;

    *(volatile u32 *)EXIT_ADDR = EXIT_MAGIC;
    for (;;) { }
}
