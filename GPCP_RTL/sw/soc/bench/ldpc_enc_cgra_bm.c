/* -----------------------------------------------------------------------------
 * A 类下沉第 1 批：38.212 LDPC 编码整条落 CGRA（BG1/BG2 × Zc=20/64）
 *
 * 同一个激励（TD 与 run-ldpc-enc 相同）跑两条路：
 *   ① CVA6 标量 ldpc_encode（B1 的参照实现，已与 ldpc_nr.encode 逐位一致）；
 *   ② CGRA 镜像 ldpc_enc_bg*_zc*_prog.h（cgra/tools/ldpc_enc_sched.py 生成）：
 *      DMA 搬入信息块 → 阵列编码（含 syndrome）→ DMA 搬出码字 + syndrome。
 * 逐位比对两条路的码字，并检查阵列 syndrome 全 0；周期数两侧都上报。
 *
 *    TD (0x8040_0000): magic, bg, ils, zc, kb_used, nbits, -, -, 信息位（LSB-first）
 *    结果 0x8001_0000：
 *      [0] marker 0x1D5C0DE2 [1] bg [2] ils [3] zc [4] kb_used [5] rows
 *      [6] cols [7] 阵列 syndrome 权（必须 0） [8] CPU 编码周期
 *      [9] 阵列运行次数 [10] errors [11] 0x600D
 *      [12] 镜像拍数 [13] 与 CPU 不同的码位 [14] CGRA 路径周期 [15] IMEM 字数
 *      [16..] 阵列码字位（LSB-first 打包）
 * ----------------------------------------------------------------------------- */
#include "../../include/gpcp_cgra.h"
#include "../../include/soc_io.h"
#include "../../include/ldpc_enc_tables.h"
#include "ldpc_enc.inc"

#include "ldpc_enc_bg2_zc20_prog.h"
#include "ldpc_enc_bg2_zc64_prog.h"
#include "ldpc_enc_bg1_zc20_prog.h"
#include "ldpc_enc_bg1_zc64_prog.h"

#define CGRA_BASE    0x50000000ul
#define EXIT_ADDR    0x40010000ul
#define RESULT_BASE  ((uint32_t *)0x80010000ul)
#define TD_BASE      0x80400000ul
#define TD_MAGIC     0x1D5C0DE1ul
#define OUT_MARKER   0x1D5C0DE2ul
#define MAX_ROWS     46
#define MAX_COLS     68
#define MAX_ZC       64
#define META         16

typedef struct {
    uint32_t bg, zc, rows, cols, kb, nb;
    const unsigned long long *prog;  /* 生成头用 unsigned long long；与 uint64_t 同宽 */
    uint32_t cycles, in_flat, in_words, cw_flat, cw_words, syn_flat, syn_words,
             out_words;
} enc_img_t;

static const enc_img_t IMAGES[] = {
    { 2, 20, LDPC_ENC_BG2_ZC20_ROWS, LDPC_ENC_BG2_ZC20_COLS,
      LDPC_ENC_BG2_ZC20_KB, LDPC_ENC_BG2_ZC20_NB, ldpc_enc_bg2_zc20_prog,
      LDPC_ENC_BG2_ZC20_PROG_CYCLES, LDPC_ENC_BG2_ZC20_IN_FLAT,
      LDPC_ENC_BG2_ZC20_IN_WORDS, LDPC_ENC_BG2_ZC20_CW_FLAT,
      LDPC_ENC_BG2_ZC20_CW_WORDS, LDPC_ENC_BG2_ZC20_SYN_FLAT,
      LDPC_ENC_BG2_ZC20_SYN_WORDS, LDPC_ENC_BG2_ZC20_OUT_WORDS },
    { 2, 64, LDPC_ENC_BG2_ZC64_ROWS, LDPC_ENC_BG2_ZC64_COLS,
      LDPC_ENC_BG2_ZC64_KB, LDPC_ENC_BG2_ZC64_NB, ldpc_enc_bg2_zc64_prog,
      LDPC_ENC_BG2_ZC64_PROG_CYCLES, LDPC_ENC_BG2_ZC64_IN_FLAT,
      LDPC_ENC_BG2_ZC64_IN_WORDS, LDPC_ENC_BG2_ZC64_CW_FLAT,
      LDPC_ENC_BG2_ZC64_CW_WORDS, LDPC_ENC_BG2_ZC64_SYN_FLAT,
      LDPC_ENC_BG2_ZC64_SYN_WORDS, LDPC_ENC_BG2_ZC64_OUT_WORDS },
    { 1, 20, LDPC_ENC_BG1_ZC20_ROWS, LDPC_ENC_BG1_ZC20_COLS,
      LDPC_ENC_BG1_ZC20_KB, LDPC_ENC_BG1_ZC20_NB, ldpc_enc_bg1_zc20_prog,
      LDPC_ENC_BG1_ZC20_PROG_CYCLES, LDPC_ENC_BG1_ZC20_IN_FLAT,
      LDPC_ENC_BG1_ZC20_IN_WORDS, LDPC_ENC_BG1_ZC20_CW_FLAT,
      LDPC_ENC_BG1_ZC20_CW_WORDS, LDPC_ENC_BG1_ZC20_SYN_FLAT,
      LDPC_ENC_BG1_ZC20_SYN_WORDS, LDPC_ENC_BG1_ZC20_OUT_WORDS },
    { 1, 64, LDPC_ENC_BG1_ZC64_ROWS, LDPC_ENC_BG1_ZC64_COLS,
      LDPC_ENC_BG1_ZC64_KB, LDPC_ENC_BG1_ZC64_NB, ldpc_enc_bg1_zc64_prog,
      LDPC_ENC_BG1_ZC64_PROG_CYCLES, LDPC_ENC_BG1_ZC64_IN_FLAT,
      LDPC_ENC_BG1_ZC64_IN_WORDS, LDPC_ENC_BG1_ZC64_CW_FLAT,
      LDPC_ENC_BG1_ZC64_CW_WORDS, LDPC_ENC_BG1_ZC64_SYN_FLAT,
      LDPC_ENC_BG1_ZC64_SYN_WORDS, LDPC_ENC_BG1_ZC64_OUT_WORDS },
};

static uint8_t cw_cpu[MAX_COLS * MAX_ZC];
static uint8_t info[MAX_ROWS * MAX_ZC];
static uint32_t enc_in[96];
static uint32_t enc_out[224];

static uint32_t errors, runs;

static inline uint32_t mtime(void) { return mmio_r(0x0200BFF8ul); }

static void unpack_bits(const uint32_t *in, uint32_t n, uint8_t *bits)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        bits[i] = (uint8_t)((in[i / 32u] >> (i % 32u)) & 1u);
}

static int dma_wait(void)
{
    uint32_t g = 0;
    while (gpcp_cgra_read(CGRA_BASE, GPCP_CGRA_DMA_CTRL) & GPCP_CGRA_DMA_BUSY)
        if (++g > 200000u) { errors++; return -1; }
    gpcp_cgra_write(CGRA_BASE, GPCP_CGRA_DMA_CTRL, GPCP_CGRA_DMA_CLRDONE);
    return 0;
}

static void array_run(const enc_img_t *im)
{
    uint32_t g = 0;
    if (gpcp_cgra_imem_load(CGRA_BASE, (const uint64_t *)im->prog, im->cycles * 16u) != 0) {
        errors++;
        return;
    }
    gpcp_cgra_write(CGRA_BASE, GPCP_CGRA_CTRL, GPCP_CGRA_CTRL_CLRDONE);
    while (mmio_r(CGRA_BASE + GPCP_CGRA_STATUS) & GPCP_CGRA_STATUS_DONE)
        if (++g > 100000u) { errors++; break; }
    gpcp_cgra_array_start(CGRA_BASE, 0, im->cycles);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    g = 0;
    while (!(mmio_r(CGRA_BASE + GPCP_CGRA_STATUS) & GPCP_CGRA_STATUS_DONE))
        if (++g > 400000u) { errors++; break; }
    runs++;
}

/* 拼输入缓冲：[mask 表（Zc=64）][信息块，block-major、位 i = 字的第 i 位] */
static void build_input(const enc_img_t *im, uint32_t nbits)
{
    uint32_t i, n = 32u + im->kb * im->nb;
    for (i = 0; i < n; i++)
        enc_in[i] = 0;
    if (im->nb == 2) {
        for (i = 1; i < 32u; i++)
            enc_in[i] = (1u << (32u - i)) - 1u;      /* tab[r] = (1<<(32-r))-1 */
    }
    for (i = 0; i < nbits; i++) {
        uint32_t col = i / im->zc, off = i % im->zc;
        enc_in[32u * (im->nb == 2 ? 1u : 0u) + col * im->nb + off / 32u]
            |= (uint32_t)info[i] << (off % 32u);
    }
}

int main(void)
{
    uint32_t *res = RESULT_BASE;
    const uint32_t *td = (const uint32_t *)TD_BASE;
    const ldpc_bg_t *g = 0;
    const enc_img_t *im = 0;
    uint32_t bg, ils, zc, kb_used, nbits, i, t0, rc, syn_cpu, syn_hw = 0;
    uint32_t bad = 0, t_cpu = 0, t_hw = 0;

    if (td[0] != TD_MAGIC) {
        res[0] = 0x0BAD1D5Cu;
        res[META - 1] = 0x600Du;
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        *(volatile uint32_t *)EXIT_ADDR = 0x600Du;
        return 0;
    }
    bg = td[1];
    ils = td[2];
    zc = td[3];
    kb_used = td[4];
    nbits = td[5];

    for (i = 0; i < sizeof(IMAGES) / sizeof(IMAGES[0]); i++)
        if (IMAGES[i].bg == bg && IMAGES[i].zc == zc)
            im = &IMAGES[i];
    if (bg == 1 && ils == 0) g = &LDPC_BG1_ILS0;
    else if (bg == 1 && ils == 2) g = &LDPC_BG1_ILS2;
    else if (bg == 2 && ils == 0) g = &LDPC_BG2_ILS0;
    else if (bg == 2 && ils == 2) g = &LDPC_BG2_ILS2;

    if (!g || !im || zc == 0 || zc > MAX_ZC || kb_used > g->kb ||
        nbits != kb_used * zc) {
        res[0] = 0x0BAD1D5Cu;
        res[1] = bg;
        res[2] = ils;
        res[3] = zc;
        res[4] = kb_used;
        res[META - 1] = 0x600Du;
        __asm__ __volatile__("fence iorw, iorw" ::: "memory");
        *(volatile uint32_t *)EXIT_ADDR = 0x600Du;
        return 0;
    }

    unpack_bits(td + 8, nbits, info);

    /* ① CVA6 标量参照 */
    t0 = mtime();
    rc = ldpc_encode(g, info, kb_used, zc, cw_cpu);
    t_cpu = mtime() - t0;
    syn_cpu = (rc == 0) ? ldpc_syndrome(g, cw_cpu, zc) : 0xFFFFFFFFu;
    if (rc != 0 || syn_cpu != 0)
        errors++;

    /* ② CGRA：搬入 → 阵列 → 搬出 */
    t0 = mtime();
    build_input(im, nbits);
    gpcp_cgra_dma_start(CGRA_BASE, (uintptr_t)enc_in, im->in_flat,
                        im->in_words, 0u, 0u, 0u, 0u);
    if (dma_wait() != 0)
        errors++;
    array_run(im);
    gpcp_cgra_dma_start(CGRA_BASE, (uintptr_t)enc_out, im->cw_flat,
                        im->out_words, 0u, 1u, 0u, 0u);
    if (dma_wait() != 0)
        errors++;
    t_hw = mtime() - t0;

    /* 逐位比对 + 阵列 syndrome */
    for (i = 0; i < g->cols * zc; i++) {
        uint32_t col = i / zc, off = i % zc;
        uint32_t w = enc_out[col * im->nb + off / 32u];
        uint32_t bit = (w >> (off % 32u)) & 1u;
        if (bit != (uint32_t)cw_cpu[i])
            bad++;
    }
    if (bad)
        errors++;
    for (i = 0; i < im->syn_words; i++) {
        uint32_t w = enc_out[im->syn_flat - im->cw_flat + i];
        if (w)
            syn_hw++;
    }
    if (syn_hw)
        errors++;

    for (i = 0; i < (g->cols * zc + 31u) / 32u; i++)
        res[META + i] = 0;
    for (i = 0; i < g->cols * zc; i++) {
        uint32_t col = i / zc, off = i % zc;
        uint32_t w = enc_out[col * im->nb + off / 32u];
        uint32_t bit = (w >> (off % 32u)) & 1u;
        if (bit)
            res[META + i / 32u] |= 1u << (i % 32u);
    }

    res[0]  = OUT_MARKER;
    res[1]  = bg;
    res[2]  = ils;
    res[3]  = zc;
    res[4]  = kb_used;
    res[5]  = g->rows;
    res[6]  = g->cols;
    res[7]  = syn_hw;
    res[8]  = t_cpu;
    res[9]  = runs;
    res[10] = errors;
    res[11] = 0x600Du;
    res[12] = im->cycles;
    res[13] = bad;
    res[14] = t_hw;
    res[15] = im->cycles * 16u;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = 0x600Du;
    return 0;
}
