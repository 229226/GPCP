/* GPCP VP 侧 fft 微码参考执行器（C-TRACE@1 金标）。
 *
 * 复现 GPCP_RTL/sw/soc/bench/fft_bm.c 的 fft 微码与输入：
 *   - 同 fft_stage_prog / fft_block_prog 微码；
 *   - 同 build/fft/twiddle.bin 各段（LUT_OFS_256/1024/4096 + LUT_TAIL）；
 *   - 同 fill_input(seed=0x1357/0x2468/0x369C) 生成的 Q15 复数数据；
 *   - 同 [size -> stage -> tile] 与 [size -> tail block] 的执行顺序。
 *
 * fft_bm 用描述符环 + 双页 DMA 搬数据；这里用 upload/download 逐 tile 把同一
 * 份 host 数据搬进 spad page0 再跑阵列。双页只是物理摆放，逻辑数据与 run 顺序
 * 完全一致，因此 VP 的 spad_wr 事件（page 相对 addr + 写值）与 DUT 对齐，供
 * tools/difftest/difftest.py 作 expected（本 harness 已自检：256/1024/4096
 * 三种尺寸的最终谱与 tools/fft_plan.py 参考逐点 0 差异）。
 *
 * C-VPTR@1：VP 的 spad 金标只在每个 run_end 之后回放“写入”事件（不产出
 * spad_rd），run 编号从 0 起与 DUT 对齐。
 *
 * 两种运行模式：
 *   --block0  只跑“第一个融合 radix-16 尾块”（256 点 FFT 的子块 0）作为 run=0。
 *             前级 256 点的 radix-4 stage 在 trace 关闭下算完（不计入 run 号），
 *             随后开启 trace 跑该 block，于是 trace 里唯一的 run 就是 block0。
 *             这用于 run-fft-diff 的最小对拍，首个数据差落在 spad addr 16..47。
 *   默认（无 --block0）  完整执行 141 个 run 的全序列，供全量金标对账。
 *
 * CLI（与 DUT 同名参数，另加 --twiddle / --block0）：
 *   --trace <mask>         run|spad|dma|...
 *   --trace-file <path>
 *   --trace-from <cyc>
 *   --trace-to <cyc>
 *   --twiddle <path>       Q15 twiddle ROM 镜像（默认 build/fft/twiddle.bin）
 *   --block0               只跑第一个融合尾块（256 点 block0）作为 run0
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fft_stage_prog.h"   /* fft_stage_prog[448*16], FFT_STAGE_PROG_CYCLES */
#include "fft_block_prog.h"   /* fft_block_prog[336*16], FFT_BLOCK_PROG_CYCLES */

#define NPES             16u
#define TILE_BFLIES      64u
#define TW_BASE          512u
#define TW_WORDS         384u
#define TAIL_WORDS       120u
#define TAIL_BLOCK       64u
#define TAIL_BLOCK_WORDS 128u

#define LUT_OFS_256      0u
#define LUT_OFS_1024     384u
#define LUT_OFS_4096     3456u
#define LUT_TAIL         21888u

/* gpcp_vp 的 C HAL（签名见 vp/include/gpcp_vp.h，此处按 C 链接声明）。 */
extern void gpcp_vp_reset(void);
extern void gpcp_vp_trace_config(const char *mask, const char *file,
                                 unsigned long long from, unsigned long long to);
extern int cgracc_target_upload(uintptr_t base, uint32_t spad_word,
                                const uint32_t *src, uint32_t words);
extern int cgracc_target_download(uintptr_t base, uint32_t spad_word,
                                  uint32_t *dst, uint32_t words);
extern int cgracc_target_load_segment(uintptr_t base, const uint64_t *seg,
                                      uint32_t words, uint32_t word_offset);
extern int cgracc_target_run_row_bank(uintptr_t base, uint32_t row,
                                      uint32_t cycles, uint32_t bank);

static int32_t d256[512];
static int32_t d1024[2048];
static int32_t d4096[8192];
static uint32_t *tw;          /* 整个 twiddle ROM 镜像 */
static uint32_t tw_words;

static uint32_t rng;

/* 与 fft_bm.c 的 rnd() 逐位一致。 */
static int32_t rnd(int32_t mod)
{
    rng = rng * 1664525u + 1013904223u;
    return (int32_t)((rng >> 16) % (uint32_t)(2 * mod + 1)) - mod;
}

static void fill_input(int32_t *d, uint32_t n, uint32_t seed)
{
    rng = seed;
    for (uint32_t i = 0; i < n; i++) {
        d[2 * i]     = rnd(3000);
        d[2 * i + 1] = rnd(3000);
    }
}

static int up(uint32_t spad_word, const int32_t *src, uint32_t words)
{
    return cgracc_target_upload(0, spad_word, (const uint32_t *)src, words);
}

static int down(uint32_t spad_word, int32_t *dst, uint32_t words)
{
    return cgracc_target_download(0, spad_word, (uint32_t *)dst, words);
}

/* 一个尺寸的全部 radix-4 full stage（L >= 256）：每 tile 搬 4 个 128 字子块 +
 * 384 字 twiddle 进 spad page0，跑 448 拍，再把结果搬回 host 数据。 */
static int run_full_stages(uint32_t n, int32_t *data, uint32_t lut)
{
    uint32_t tiles = n / 256u, stages = 0;
    while ((n >> (2u * stages)) >= 256u) stages++;
    for (uint32_t s = 0; s < stages; s++) {
        uint32_t L = n >> (2u * s), M = L / 4u;
        for (uint32_t q = 0; q < tiles; q++) {
            uint32_t base = q * TILE_BFLIES, blk = base / M, t0 = base % M;
            uint32_t twidx = lut + (s * tiles + q) * TW_WORDS;
            if (twidx + TW_WORDS > tw_words) {
                fprintf(stderr, "fft_ref_bm: twiddle index out of range\n");
                return 1;
            }
            for (uint32_t j = 0; j < 4u; j++) {
                uint32_t g0 = blk * L + j * M + t0;
                if (up(j * 128u, &data[2u * g0], 128u) != 0) return 1;
            }
            if (up(TW_BASE, (const int32_t *)&tw[twidx], TW_WORDS) != 0) return 1;
            if (cgracc_target_run_row_bank(0, 0u, FFT_STAGE_PROG_CYCLES, 0u) != 0) return 1;
            for (uint32_t j = 0; j < 4u; j++) {
                uint32_t g0 = blk * L + j * M + t0;
                if (down(j * 128u, &data[2u * g0], 128u) != 0) return 1;
            }
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *mask = "";
    const char *trace_file = NULL;
    const char *twiddle = "build/fft/twiddle.bin";
    unsigned long long from = 0, to = 0;
    int block0_only = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--trace") == 0 && i + 1 < argc)          mask = argv[++i];
        else if (strcmp(argv[i], "--trace-file") == 0 && i + 1 < argc) trace_file = argv[++i];
        else if (strcmp(argv[i], "--trace-from") == 0 && i + 1 < argc) from = strtoull(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--trace-to") == 0 && i + 1 < argc)   to = strtoull(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--twiddle") == 0 && i + 1 < argc)    twiddle = argv[++i];
        else if (strcmp(argv[i], "--block0") == 0)                     block0_only = 1;
        else { fprintf(stderr, "fft_ref_bm: unknown argument '%s'\n", argv[i]); return 2; }
    }

    FILE *f = fopen(twiddle, "rb");
    if (!f) { fprintf(stderr, "fft_ref_bm: cannot open twiddle '%s'\n", twiddle); return 1; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 1; }
    long sz = ftell(f);
    if (sz <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 1; }
    tw_words = (uint32_t)(sz / (long)sizeof(uint32_t));
    tw = malloc((size_t)tw_words * sizeof(uint32_t));
    if (!tw || fread(tw, sizeof(uint32_t), tw_words, f) != tw_words) {
        fprintf(stderr, "fft_ref_bm: short read on twiddle '%s'\n", twiddle);
        fclose(f);
        return 1;
    }
    fclose(f);

    fill_input(d256,  256u,  0x1357u);
    fill_input(d1024, 1024u, 0x2468u);
    fill_input(d4096, 4096u, 0x369Cu);

    gpcp_vp_reset();

    if (block0_only) {
        /* 先在 trace 关闭下算出 256 点 stage0（不计 run 号），再开 trace 跑 block0。 */
        if (cgracc_target_load_segment(0, (const uint64_t *)fft_stage_prog,
                                       FFT_STAGE_PROG_CYCLES * NPES, 0u) != 0) {
            fprintf(stderr, "fft_ref_bm: load stage microcode failed\n");
            return 1;
        }
        if (run_full_stages(256u, d256, LUT_OFS_256) != 0) return 1;

        if (cgracc_target_load_segment(0, (const uint64_t *)fft_block_prog,
                                       FFT_BLOCK_PROG_CYCLES * NPES, 0u) != 0) {
            fprintf(stderr, "fft_ref_bm: load block microcode failed\n");
            return 1;
        }
        if (LUT_TAIL + TAIL_WORDS > tw_words) {
            fprintf(stderr, "fft_ref_bm: tail twiddle out of range\n");
            return 1;
        }
        if (up(TW_BASE, (const int32_t *)&tw[LUT_TAIL], TAIL_WORDS) != 0) return 1;
        if (up(0u, d256, TAIL_BLOCK_WORDS) != 0) return 1;

        /* trace 从此刻开启：trace_run_ 归零，block0 即 run=0。 */
        gpcp_vp_trace_config(mask, trace_file, from, to);
        if (cgracc_target_run_row_bank(0, 0u, FFT_BLOCK_PROG_CYCLES, 0u) != 0) return 1;
        gpcp_vp_trace_config("", NULL, 0, 0);
        return 0;
    }

    /* ---- 全序列：phase1 所有 full stage + phase2 所有融合尾块 ---- */
    gpcp_vp_trace_config(mask, trace_file, from, to);

    if (cgracc_target_load_segment(0, (const uint64_t *)fft_stage_prog,
                                   FFT_STAGE_PROG_CYCLES * NPES, 0u) != 0) {
        fprintf(stderr, "fft_ref_bm: load stage microcode failed\n");
        return 1;
    }
    if (run_full_stages(256u,  d256,  LUT_OFS_256)  != 0) return 1;
    if (run_full_stages(1024u, d1024, LUT_OFS_1024) != 0) return 1;
    if (run_full_stages(4096u, d4096, LUT_OFS_4096) != 0) return 1;

    if (cgracc_target_load_segment(0, (const uint64_t *)fft_block_prog,
                                   FFT_BLOCK_PROG_CYCLES * NPES, 0u) != 0) {
        fprintf(stderr, "fft_ref_bm: load block microcode failed\n");
        return 1;
    }
    if (LUT_TAIL + TAIL_WORDS > tw_words) {
        fprintf(stderr, "fft_ref_bm: tail twiddle out of range\n");
        return 1;
    }
    if (up(TW_BASE, (const int32_t *)&tw[LUT_TAIL], TAIL_WORDS) != 0) return 1;
    int32_t *arrays[3] = {d256, d1024, d4096};
    uint32_t ns[3] = {256u, 1024u, 4096u};
    for (int si = 0; si < 3; si++) {
        for (uint32_t b = 0; b < ns[si] / TAIL_BLOCK; b++) {
            uint32_t off = b * TAIL_BLOCK * 2u;
            if (up(0u, &arrays[si][off], TAIL_BLOCK_WORDS) != 0) return 1;
            if (cgracc_target_run_row_bank(0, 0u, FFT_BLOCK_PROG_CYCLES, 0u) != 0) return 1;
            if (down(0u, &arrays[si][off], TAIL_BLOCK_WORDS) != 0) return 1;
        }
    }

    gpcp_vp_trace_config("", NULL, 0, 0);
    return 0;
}