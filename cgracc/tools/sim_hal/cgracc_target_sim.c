/* 离线验收用的 HAL 仿真：语义对齐 RTL（cgra_top/gpcp_sim）。
 * 仅用于在没有真实硬件的机器上跑通混合构建；不作为编译器产出。
 *
 * 2026-12: 升到 64-bit ABI（run/load_segment 收 uint64_t*，每行 16 槽、
 * 低 40 位有效），并实现：
 *   - reg_write(0x7C) 硬件循环寄存器 [start(9)=0..8, end(9)=9..17, count=18..31]
 *   - 硬件循环回跳：命中 loop_end 且仍有剩余次数 → 跳回 loop_start
 *   - loop_idx：带 imm[14] 的 ld/st 地址按迭代号平移（+it）
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#include "cgracc_target.h"

#define SPAD_WORDS 8192
#define UNITS 16
#define COLS 4
#define REGS 16
#define IMEM_WORDS 65536           /* 64-bit 字；一行 = UNITS 字 */

enum { OP_NOP, OP_MOV, OP_ADD, OP_SUB, OP_MUL, OP_MAC, OP_LACC,
       OP_SHR, OP_SHL, OP_AND, OP_XOR, OP_MAX, OP_MIN, OP_MACL,
       OP_LD, OP_ST };

#define LOOP_IMM_FLAG 0x4000u

static uint32_t spad_mem[SPAD_WORDS];
static int32_t acc[UNITS];
static uint64_t imem_mem[IMEM_WORDS];

/* 硬件循环寄存器（0x7C） */
static uint32_t g_loop_start, g_loop_end, g_loop_count, g_loop_active;

static int32_t sx16(uint32_t x)
{
    int16_t v = (int16_t)(x & 0xFFFFu);
    return v;
}

int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                         const uint32_t *src, uint32_t words)
{
    (void)base;
    if (spad_word + words > SPAD_WORDS) return 1;
    memcpy(&spad_mem[spad_word], src, (size_t)words * 4);
    return 0;
}

int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                           uint32_t *dst, uint32_t words)
{
    (void)base;
    if (spad_word + words > SPAD_WORDS) return 1;
    memcpy(dst, &spad_mem[spad_word], (size_t)words * 4);
    return 0;
}

int cgracc_target_reg_write(uintptr_t base, uint32_t reg, uint32_t value)
{
    (void)base;
    if (reg == 0x7Cu) {
        g_loop_start  = value & 0x1FFu;
        g_loop_end    = (value >> 9) & 0x1FFu;
        g_loop_count  = (value >> 18) & 0x3FFFu;
        g_loop_active = (g_loop_count > 0u);
#ifdef SIM_DEBUG
        fprintf(stderr, "[reg] 0x7C=%u start=%u end=%u cnt=%u active=%u\n",
                value, g_loop_start, g_loop_end, g_loop_count, g_loop_active);
#endif
    }
    return 0;
}

int cgracc_target_load_segment_bank(uintptr_t base, const uint64_t *seg,
                                    uint32_t words, uint32_t word_offset,
                                    uint32_t bank)
{
    (void)base; (void)bank;
    if (word_offset + words > IMEM_WORDS) return 1;
    memcpy(&imem_mem[word_offset], seg, (size_t)words * 8);
    return 0;
}

int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                               uint32_t words, uint32_t word_offset)
{
    return cgracc_target_load_segment_bank(base, seg, words, word_offset, 0u);
}

static void sim_exec(const uint64_t *prog, uint32_t cycles)
{
    uint32_t regs[UNITS][REGS], nregs[UNITS][REGS];
    uint32_t link[UNITS], nlink[UNITS];
    uint32_t c, pos = 0, it = 0, left = g_loop_active ? g_loop_count : 0u;
    memset(regs, 0, sizeof regs);
    memset(link, 0, sizeof link);
    memset(acc, 0, sizeof acc);

    for (c = 0; c < cycles; c++) {
        const uint64_t *row = prog + (size_t)pos * UNITS;
        int u;
        memcpy(nregs, regs, sizeof regs);
        memcpy(nlink, link, sizeof nlink);
        for (u = 0; u < UNITS; u++) {
            uint64_t w64 = row[u];
            uint64_t w = w64 & 0xFFFFFFFFFFULL;   /* 40-bit，不能用 uint32 截断 */
            uint32_t op, sa, sb, dst, imm;
            int32_t a, b, v;
            int has = 0;
            if (w == 0) continue;
            op = (w >> 30) & 0xF;
#ifdef SIM_DEBUG
            if (u == 0) fprintf(stderr, "   cyc=%u pos=%u it=%u op=%u imm=%u\n",
                                c, pos, it, op, w & 0xFFFF);
#endif
            sa = (w >> 25) & 0x1F;
            sb = (w >> 20) & 0x1F;
            dst = (w >> 16) & 0xF;
            imm = w & 0xFFFF;
            if ((imm & LOOP_IMM_FLAG) && (op == OP_LD || op == OP_ST))
                imm = (imm & ~LOOP_IMM_FLAG) + it;   /* 地址按迭代号平移 */

#define SRC(sel) ((sel) < 16 ? (int32_t)regs[u][(sel)] : \
                  (sel) == 16 ? (u >= COLS ? (int32_t)link[u - COLS] : 0) : \
                  (sel) == 17 ? ((u % COLS) < COLS - 1 ? (int32_t)link[u + 1] : 0) : \
                  (sel) == 18 ? (u + COLS < UNITS ? (int32_t)link[u + COLS] : 0) : \
                  (sel) == 19 ? ((u % COLS) > 0 ? (int32_t)link[u - 1] : 0) : \
                  (sel) == 20 ? 0 : \
                  (sel) == 21 ? sx16(imm) : \
                  (sel) == 22 ? acc[u] : (int32_t)link[u])
            a = SRC(sa);
            b = SRC(sb);
            switch (op) {
            case OP_MOV:  v = a; has = 1; break;
            case OP_ADD:  v = (int32_t)((uint32_t)a + (uint32_t)b); has = 1; break;
            case OP_SUB:  v = (int32_t)((uint32_t)a - (uint32_t)b); has = 1; break;
            case OP_MUL:  v = sx16((uint32_t)a) * sx16((uint32_t)b); has = 1; break;
            case OP_SHR:  v = a >> (imm & 0x1F); has = 1; break;
            case OP_SHL:  v = (int32_t)((uint32_t)a << (imm & 0x1F)); has = 1; break;
            case OP_AND:  v = a & b; has = 1; break;
            case OP_XOR:  v = a ^ b; has = 1; break;
            case OP_MAX:  v = a > b ? a : b; has = 1; break;
            case OP_MIN:  v = a < b ? a : b; has = 1; break;
            case OP_MAC:
                acc[u] = (int32_t)((uint32_t)acc[u] +
                                   (uint32_t)(sx16((uint32_t)a) * sx16((uint32_t)b)));
                break;
            case OP_MACL:
                acc[u] = (int32_t)((uint32_t)acc[u] +
                                   (uint32_t)(sx16((uint32_t)a) * sx16((uint32_t)b)));
                nlink[u] = (uint32_t)acc[u];
                break;
            case OP_LACC:
                acc[u] = a;
                nlink[u] = (uint32_t)acc[u];
                break;
            case OP_LD:   v = (int32_t)spad_mem[imm & 0xFFFF]; has = 1; break;
            case OP_ST:
#ifdef SIM_DEBUG
                fprintf(stderr, "      ST spad[%d]=%d\n", imm & 0xFFFF, (int)a);
#endif
                spad_mem[imm & 0xFFFF] = (uint32_t)a; break;
            default: break;
            }
            if (has) {
                nregs[u][dst] = (uint32_t)v;
                nlink[u] = (uint32_t)v;
            }
        }
        memcpy(regs, nregs, sizeof regs);
        memcpy(link, nlink, sizeof nlink);

        /* 取指推进：命中 loop_end 且仍有次数 → 跳回 loop_start */
        if (g_loop_active && pos == g_loop_end && left > 0u) {
            pos = g_loop_start;
            left--;
            it++;
        } else {
            pos++;
        }
    }
}

int cgracc_target_run(uintptr_t base, const uint64_t *prog,
                      uint32_t prog_words, uint32_t cycles)
{
    (void)base; (void)prog_words;
#ifdef SIM_DEBUG
    fprintf(stderr, "[run] words=%u cycles=%u loop_act=%u cnt=%u\n",
            prog_words, cycles, g_loop_active, g_loop_count);
#endif
    sim_exec(prog, cycles);
    return 0;
}

int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles)
{
    (void)base;
#ifdef SIM_DEBUG
    fprintf(stderr, "[run_row] row=%u cycles=%u loop_act=%u cnt=%u\n",
            row, cycles, g_loop_active, g_loop_count);
#endif
    sim_exec(imem_mem + (size_t)row * UNITS, cycles);
#ifdef SIM_DEBUG
    fprintf(stderr, "    -> spad0=%d spad8=%d spad16=%d spad17=%d\n", (int)spad_mem[0],(int)spad_mem[8],(int)spad_mem[16], (int)spad_mem[17]);
#endif
    return 0;
}

int cgracc_target_run_row_bank(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t bank)
{
    (void)base; (void)bank;
    sim_exec(imem_mem + (size_t)row * UNITS, cycles);
    return 0;
}
