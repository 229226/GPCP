/* G3 跨算子自检：FIR8 运行期增益（wl_tslice_fir8_var）。
 * 结果区 @0x81E00000：[0]=MAGIC [1]=fails [2]=passes [3]=first_bad
 *   [4]=batches [5]=EPI [6]=stub_err [7]=stub_sat
 * 8 批 × 16 tile × 8 输出 = 1024 个逐字检查。
 */
#include <stdint.h>
#include "host_stubs.c"
#include "cgracc_target.h"

#define FV_RESULT_BASE 0x81E00000u
#define FV_EXIT_ADDR   0x40010000u
#define FV_MAGIC       0x46495638u   /* "FIV8" */
#define FV_EPI         0x46495645u   /* "FIVE" */
#define FV_TILE_STRIDE 26            /* 16 tile × 26 字（input_words 25 对齐） */

static uint32_t g_fail, g_pass, g_first, g_got, g_want;
static uint32_t s_rng = 0x2468ace1u;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static int32_t rnd_val(void)
{
    return (int32_t)(rnd() % 16385u) - 8192;   /* [-8192, 8192] */
}

static void chk(uint32_t got, uint32_t want, uint32_t idx)
{
    if (got != want) {
        if (g_fail == 0) { g_first = idx; g_got = got; g_want = want; }
        g_fail++;
    } else {
        g_pass++;
    }
}

int main(void)
{
    uint32_t *out = (uint32_t *)FV_RESULT_BASE;
    int32_t buf[16 * FV_TILE_STRIDE], refy[16][8];
    int b, t, i;

    for (b = 0; b < 8; b++) {
        for (t = 0; t < 16; t++) {
            int32_t *p = &buf[t * FV_TILE_STRIDE];
            int32_t sh;
            for (i = 0; i < FV_TILE_STRIDE; i++) p[i] = 0;
            for (i = 0; i < 15; i++) p[i] = rnd_val();        /* x[0..14] */
            for (i = 16; i < 24; i++) p[i] = rnd_val();       /* h[0..7] */
            sh = (int32_t)(rnd() & 15u);                      /* 0..15 */
            p[24] = sh;
            for (i = 0; i < 8; i++) {
                int32_t acc = 0;
                acc += p[i + 0] * p[16];
                acc += p[i + 1] * p[17];
                acc += p[i + 2] * p[18];
                acc += p[i + 3] * p[19];
                acc += p[i + 4] * p[20];
                acc += p[i + 5] * p[21];
                acc += p[i + 6] * p[22];
                acc += p[i + 7] * p[23];
                refy[t][i] = acc >> sh;
            }
        }
        wl_tslice_fir8_var(buf);
        for (t = 0; t < 16; t++)
            for (i = 0; i < 8; i++)
                chk((uint32_t)buf[t * FV_TILE_STRIDE + i],
                    (uint32_t)refy[t][i],
                    (uint32_t)b * 128u + (uint32_t)t * 8u + (uint32_t)i);
    }

    out[0] = FV_MAGIC;
    out[1] = g_fail;
    out[2] = g_pass;
    out[3] = g_first;
    out[4] = 8u;
    out[5] = FV_EPI;
    out[6] = (uint32_t)cgracc_stub_err;
    out[7] = (uint32_t)cgracc_stub_sat;
    out[8] = g_got;
    out[9] = g_want;
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)FV_EXIT_ADDR = FV_EPI;
    return 0;
}
