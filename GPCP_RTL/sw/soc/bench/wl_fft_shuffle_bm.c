/* wl_fft_shuffle_bm —— AGU SPAD shuffle（addr_mode=2）单元测试（P2.R1d-1）
 *
 * 不依赖任何 CGRA 内核，直接配置 AGU 0x0400 段：
 *   - 4×4 复转置（4 tile × 4 复点）
 *   - 8×8 复转置（8 tile × 8 复点，dual_bank=1：bank0=实、bank1=虚）
 *   - 乒乓区链式两次（A→B→A，转置两次应回到原值）
 * 结果区 12 字（32-bit）@0x81E00000：
 *   [0] MAGIC 0x53485546 ("SHUF" little-endian)  [1] schema=1
 *   [2] diff4  [3] diff8  [4] diff_pingpong
 *   [5] cycles_8x8  [6] cycles_4x4
 *   [7] done4  [8] done8  [9] done_pp1  [10] done_pp2
 *   [11] 0x600D
 */
#include <stdint.h>

#define CGRA_BASE   0x50000000u
#define REG32(a)    (*(volatile uint32_t *)(CGRA_BASE + (a)))
#define REG64(a)    (*(volatile uint64_t *)(CGRA_BASE + (a)))

#define SPAD_SEL    0x0130u
#define SPAD_DATA   0x0138u
#define SPAD_RDATA  0x0240u

#define AGU_CTRL    0x0400u
#define AGU_SRC     0x0404u
#define AGU_SHAPE   0x0408u
#define AGU_STEP    0x0410u
#define AGU_DST     0x0418u
#define AGU_LANE    0x0420u

#define PERF_CLEAR  0x0068u
#define PERF_SHUF   0x0154u   /* perf index 21：AGU shuffle 占用拍数 */

#define RESULT_BASE 0x81E00000u
#define EXIT_ADDR   0x40010000u

#define SHUF_MAGIC  0x53485546u
#define SHUF_EPI    0x600Du
#define SHUF_WORDS  12u

static void spad_wr(uint32_t flat, uint32_t v)
{
    uint32_t tile = (flat >> 7) & 0xFu;
    uint32_t local = flat & 0x7Fu;
    REG32(SPAD_SEL) = (tile << 7) | (((local >> 6) & 1u) << 6) | (local & 0x3Fu);
    REG32(SPAD_DATA) = v;
}

static uint32_t spad_rd(uint32_t flat)
{
    uint32_t tile = (flat >> 7) & 0xFu;
    uint32_t local = flat & 0x7Fu;
    REG32(SPAD_SEL) = (tile << 7) | (((local >> 6) & 1u) << 6) | (local & 0x3Fu);
    (void)REG32(SPAD_RDATA);
    return REG32(SPAD_RDATA);
}

static uint32_t agu_wait(void)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < 100000; i++) {
        v = REG32(AGU_CTRL);
        if (v & 2u) break;
    }
    return v;
}

/* 配置并运行一次 shuffle：src_base/dst_base 都是 tile 内字偏移（0..63）。
 * dual_bank=1：bank0/bank1 同 word 读写（1 复点/拍）。 */
static uint32_t agu_shuffle(uint32_t src_base, uint32_t dst_base,
                            uint32_t tiles, uint32_t lanes,
                            uint32_t dual_bank)
{
    uint32_t l;
    uint32_t st;

    for (l = 0; l < lanes; l++) {
        uint64_t e0 = (uint64_t)(l * 128u);          /* src_off */
        uint64_t e1 = ((uint64_t)l) << 48;           /* dst_off，shift=0 */
        REG64(AGU_LANE + 8u * l) = e0 | e1;
    }
    REG64(AGU_SHAPE) = ((uint64_t)lanes << 32) | (uint64_t)tiles;
    REG64(AGU_STEP)  = 1ull;                         /* tstep=1, mod=0 */
    REG64(AGU_DST)   = ((uint64_t)dst_base << 32) | 128ull;

    REG32(PERF_CLEAR) = 1u;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    /* 0x0400 64-bit：高 32 = G_SRC（SPAD 字基址），低 32 = CTRL。
     * CTRL: start[0], addr_mode=2[16:15], dual_bank[18]。 */
    REG64(AGU_CTRL) = ((uint64_t)src_base << 32) |
                      1ull | (2ull << 15) | ((uint64_t)(dual_bank ? 1u : 0u) << 18);
    st = agu_wait();
    return st;
}

static uint32_t check_transpose(uint32_t tiles, uint32_t words,
                                uint32_t dst_base, const int32_t *re,
                                const int32_t *im)
{
    uint32_t t, l, diff = 0;
    for (t = 0; t < tiles; t++) {
        for (l = 0; l < words; l++) {
            int32_t ere = re[l * words + t];   /* 源 tile l, word t */
            int32_t eim = im[l * words + t];
            uint32_t gre = (uint32_t)spad_rd(t * 128u + dst_base + l);
            uint32_t gim = (uint32_t)spad_rd(t * 128u + 64u + dst_base + l);
            if (gre != (uint32_t)ere || gim != (uint32_t)eim) diff++;
        }
    }
    return diff;
}

static uint32_t check_identity(uint32_t tiles, uint32_t words,
                               uint32_t base, const int32_t *re,
                               const int32_t *im)
{
    uint32_t t, w, diff = 0;
    for (t = 0; t < tiles; t++) {
        for (w = 0; w < words; w++) {
            int32_t ere = re[t * words + w];
            int32_t eim = im[t * words + w];
            uint32_t gre = (uint32_t)spad_rd(t * 128u + base + w);
            uint32_t gim = (uint32_t)spad_rd(t * 128u + 64u + base + w);
            if (gre != (uint32_t)ere || gim != (uint32_t)eim) diff++;
        }
    }
    return diff;
}

static void fill_src(uint32_t tiles, uint32_t words, uint32_t src_base,
                     int32_t *re, int32_t *im)
{
    uint32_t t, w;
    for (t = 0; t < tiles; t++) {
        for (w = 0; w < words; w++) {
            int32_t v = (int32_t)(t * 100u + w + 1u);
            re[t * words + w] = v;
            im[t * words + w] = -v - 7;
            spad_wr(t * 128u + src_base + w, (uint32_t)v);
            spad_wr(t * 128u + 64u + src_base + w, (uint32_t)(-v - 7));
        }
    }
}

int main(void)
{
    uint32_t *out = (uint32_t *)RESULT_BASE;
    int32_t re[64], im[64], re_orig[64];
    uint32_t st4, st8, stp1, stp2;
    uint32_t cyc4, cyc8;
    uint32_t t, i;

    for (i = 0; i < SHUF_WORDS; i++) out[i] = 0;
    out[0] = SHUF_MAGIC;
    out[1] = 1u;

    /* ---- 4×4 复转置：源 A word0..3 → 目的 B word8..11 ---- */
    fill_src(4, 4, 0, re, im);
    st4 = agu_shuffle(0, 8, 4, 4, 1);
    cyc4 = REG32(PERF_SHUF);
    out[2] = check_transpose(4, 4, 8, re, im);
    out[6] = cyc4;
    out[7] = (st4 & 2u) ? 1u : 0u;

    /* ---- 8×8 复转置：源 A word0..7 → 目的 B word8..15 ---- */
    fill_src(8, 8, 0, re, im);
    st8 = agu_shuffle(0, 8, 8, 8, 1);
    cyc8 = REG32(PERF_SHUF);
    out[3] = check_transpose(8, 8, 8, re, im);
    out[5] = cyc8;
    out[8] = (st8 & 2u) ? 1u : 0u;

    /* ---- 乒乓链式：A→B→A，两次转置应回到原值 ---- */
    fill_src(8, 8, 0, re, im);
    for (t = 0; t < 64u; t++) re_orig[t] = re[t];
    stp1 = agu_shuffle(0, 8, 8, 8, 1);       /* A → B */
    stp2 = agu_shuffle(8, 0, 8, 8, 1);       /* B → A */
    out[4] = check_identity(8, 8, 0, re_orig, im);
    out[9] = (stp1 & 2u) ? 1u : 0u;
    out[10] = (stp2 & 2u) ? 1u : 0u;

    out[11] = SHUF_EPI;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)EXIT_ADDR = SHUF_EPI;
    return 0;
}
