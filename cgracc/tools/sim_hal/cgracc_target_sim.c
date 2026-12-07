/* 离线验收用的 HAL 仿真：语义对齐 cgracc/frontend/imemsim.py。
 * 仅用于在没有真实 GDCP 硬件的机器上跑通混合构建；不作为编译器产出。
 */
#include <stdint.h>
#include <string.h>

#include "cgracc_target.h"

#define SPAD_WORDS 8192
#define UNITS 16
#define COLS 4
#define REGS 8

enum { OP_NOP, OP_MOV, OP_ADD, OP_SUB, OP_MUL, OP_MAC, OP_LACC,
       OP_SHR, OP_SHL, OP_AND, OP_XOR, OP_MAX, OP_MIN, OP_MACL,
       OP_LD, OP_ST };

static uint32_t spad_mem[SPAD_WORDS];
static int32_t acc[UNITS];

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

/* 多段内核：IMEM 模型 + 按行取指（语义对齐 run_row：寄存器每段复位，
 * 跨段值只经 spad 传递区） */
#define IMEM_WORDS 32768
static uint32_t imem_mem[IMEM_WORDS];

int cgracc_target_load_segment_bank(uintptr_t base, const uint32_t *seg,
                                    uint32_t words, uint32_t word_offset,
                                    uint32_t bank)
{
    (void)base; (void)bank;
    if (word_offset + words > IMEM_WORDS) return 1;
    memcpy(&imem_mem[word_offset], seg, (size_t)words * 4);
    return 0;
}

int cgracc_target_load_segment(uintptr_t base, const uint32_t *seg,
                               uint32_t words, uint32_t word_offset)
{
    return cgracc_target_load_segment_bank(base, seg, words, word_offset, 0u);
}

static void sim_exec(const uint32_t *prog, uint32_t prog_words, uint32_t cycles)
{
    uint32_t regs[UNITS][REGS], nregs[UNITS][REGS];
    uint32_t link[UNITS], nlink[UNITS];
    uint32_t c;
    memset(regs, 0, sizeof regs);
    memset(link, 0, sizeof link);
    memset(acc, 0, sizeof acc);

    for (c = 0; c < cycles; c++) {
        const uint32_t *row = prog + (size_t)c * UNITS;
        int u;
        memcpy(nregs, regs, sizeof regs);
        memcpy(nlink, link, sizeof nlink);
        for (u = 0; u < UNITS; u++) {
            uint32_t w = ((size_t)c * UNITS + (uint32_t)u < prog_words) ? row[u] : 0u;
            uint32_t op, sa, sb, dst, imm;
            int32_t a, b, v;
            int has = 0;
            if (w == 0) continue;
            op = (w >> 27) & 0xF;
            sa = (w >> 23) & 0xF;
            sb = (w >> 19) & 0xF;
            dst = (w >> 16) & 0x7;
            imm = w & 0xFFFF;

#define SRC(sel) ((sel) < 8 ? (int32_t)regs[u][(sel)] : \
                  (sel) == 8 ? (u >= COLS ? (int32_t)link[u - COLS] : 0) : \
                  (sel) == 9 ? ((u % COLS) < COLS - 1 ? (int32_t)link[u + 1] : 0) : \
                  (sel) == 10 ? (u + COLS < UNITS ? (int32_t)link[u + COLS] : 0) : \
                  (sel) == 11 ? ((u % COLS) > 0 ? (int32_t)link[u - 1] : 0) : \
                  (sel) == 12 ? 0 : \
                  (sel) == 13 ? sx16(imm) : \
                  (sel) == 14 ? acc[u] : (int32_t)link[u])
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
            case OP_ST:   spad_mem[imm & 0xFFFF] = (uint32_t)a; break;
            default: break;
            }
            if (has) {
                nregs[u][dst] = (uint32_t)v;
                nlink[u] = (uint32_t)v;
            }
        }
        memcpy(regs, nregs, sizeof regs);
        memcpy(link, nlink, sizeof nlink);
    }
}

int cgracc_target_run(uintptr_t base, const uint32_t *prog,
                      uint32_t prog_words, uint32_t cycles)
{
    (void)base;
    sim_exec(prog, prog_words, cycles);
    return 0;
}

int cgracc_target_run_row(uintptr_t base, uint32_t row, uint32_t cycles)
{
    (void)base;
    sim_exec(imem_mem + (size_t)row * UNITS,
             IMEM_WORDS - (size_t)row * UNITS, cycles);
    return 0;
}

int cgracc_target_run_row_bank(uintptr_t base, uint32_t row, uint32_t cycles,
                               uint32_t bank)
{
    (void)base; (void)bank;
    sim_exec(imem_mem + (size_t)row * UNITS,
             IMEM_WORDS - (size_t)row * UNITS, cycles);
    return 0;
}
