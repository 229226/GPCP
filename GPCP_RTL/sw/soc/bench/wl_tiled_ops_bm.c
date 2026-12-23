/* wl_tiled_ops_bm —— 非 LDPC 算子（FFT8 / FIR8）的 tiled CGRA 块核 smoke
 *
 * 目的：给"更多算子下沉 CGRA"一条与 LDPC 无关的门禁，专门覆盖 LDPC min-sum
 * 之外的两类访存/计算形态（置换访问 + 旋转因子复数乘；滑窗重叠读 + 8 抽头乘加）。
 *
 * 被测的两个 tslice 核（wlbench_cgra/core/wl_tslice.c，经 cgracc --arch
 * gpcp_4x4_tiled 发射成 16 tile 切片桩）：
 *   wl_tslice_fft8  每 tile 1 块 8 点复数（data[0..7]=re, data[8..15]=im），
 *                   16 tile = 128 点/调用；输出同布局自然序，整体 /8；
 *   wl_tslice_fir8  每 tile 8 输出（data[0..14]=x, data[16..23]=h），
 *                   16 tile = 128 输出/调用；y=(sum x*h)>>12 覆盖 data[0..7]。
 *
 * 判定口径：整数运算 bit-exact，主机侧用同一语义的参考 C（ref_fft8/ref_fir8）
 * 在 CPU 上算期望，与 CGRA 回读结果逐字比对；另加 FFT 的两个解析锚点
 * （单位冲激 → 全 bin 512；全 1 实部 → bin0=4096 其余 0），不依赖参考实现。
 * 结果区 20 字（32-bit）：
 *   [0] MAGIC 0x574C4F50 ("WLOP")   [1] schema=1   [2] nwords=20
 *   [3] fft_diff  [4] fft_first_idx [5] fft_exp    [6] fft_got
 *   [7] fft_impulse_diff
 *   [8] fir_diff  [9] fir_first_idx [10] fir_exp   [11] fir_got
 *   [12] fft_blocks_checked=16     [13] fir_outputs_checked=128
 *   [14] stub_err [15] stub_sat
 *   [16..18] 保留 0                [19] 0x600D
 */
#include <stdint.h>

#ifndef WL_CGRA_TILED
#error "wl_tiled_ops_bm 只用于 tiled 构建（WCC_TILED=1）"
#endif

extern void wl_tslice_fft8(int32_t *data);
extern void wl_tslice_fir8(int32_t *data);

#ifdef WL_TOPS_STUBS
extern uint32_t cgracc_stub_err;
extern uint32_t cgracc_stub_sat;
#endif

#define WLTOPS_MAGIC 0x574C4F50u
#define WLTOPS_EPI   0x600Du
#define WLTOPS_WORDS 20u

static uint32_t s_rng = 0x9E3779B9u;
static uint32_t wtops_prbs(void)
{
    uint32_t x = s_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng = x;
    return x;
}
/* [-4096, 4095]：同时满足 FFT8/FIR8 的 --outline-bound ±8192 与 sx16 乘法域 */
static int32_t wtops_rand(void)
{
    return (int32_t)(wtops_prbs() & 0x1FFFu) - 4096;
}

/* ---------------- host 参考：8 点 DIF 定点 FFT（与 wl_tslice_fft8 同语义） */
static void ref_fft8(int32_t *d)
{
    int32_t re[8], im[8];
    int32_t ur, ui, vr, vi, dr, di, tr, ti;
    int n, g, m;
    static const int rev[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

    for (n = 0; n < 8; n++) { re[n] = d[n]; im[n] = d[8 + n]; }

    for (n = 0; n < 4; n++) {
        ur = re[n]; ui = im[n]; vr = re[n + 4]; vi = im[n + 4];
        re[n] = (ur + vr) >> 1; im[n] = (ui + vi) >> 1;
        dr = ur - vr; di = ui - vi;
        if (n == 0) {
            tr = dr >> 1; ti = di >> 1;
        } else if (n == 1) {
            tr = (dr * 11585 + di * 11585) >> 15;
            ti = (di * 11585 - dr * 11585) >> 15;
        } else if (n == 2) {
            tr = di >> 1; ti = (-dr) >> 1;
        } else {
            tr = (di * 11585 - dr * 11585) >> 15;
            ti = (-(dr * 11585 + di * 11585)) >> 15;
        }
        re[n + 4] = tr; im[n + 4] = ti;
    }
    for (g = 0; g < 8; g += 4) {
        ur = re[g]; ui = im[g]; vr = re[g + 2]; vi = im[g + 2];
        re[g] = (ur + vr) >> 1; im[g] = (ui + vi) >> 1;
        re[g + 2] = (ur - vr) >> 1; im[g + 2] = (ui - vi) >> 1;
        ur = re[g + 1]; ui = im[g + 1]; vr = re[g + 3]; vi = im[g + 3];
        re[g + 1] = (ur + vr) >> 1; im[g + 1] = (ui + vi) >> 1;
        dr = ur - vr; di = ui - vi;
        re[g + 3] = di >> 1; im[g + 3] = (-dr) >> 1;
    }
    for (m = 0; m < 8; m += 2) {
        ur = re[m]; ui = im[m]; vr = re[m + 1]; vi = im[m + 1];
        re[m] = (ur + vr) >> 1; im[m] = (ui + vi) >> 1;
        re[m + 1] = (ur - vr) >> 1; im[m + 1] = (ui - vi) >> 1;
    }
    for (n = 0; n < 8; n++) {
        d[n] = re[rev[n]];
        d[8 + n] = im[rev[n]];
    }
}

/* ---------------- host 参考：8 抽头 FIR（与 wl_tslice_fir8 同语义） */
static void ref_fir8(int32_t *d)
{
    int i, t;
    for (i = 0; i < 8; i++) {
        int32_t acc = 0;
        for (t = 0; t < 8; t++)
            acc += d[i + t] * d[16 + t];
        d[i] = acc >> 12;
    }
}

static void wtops_run(uint32_t *out)
{
    static int32_t buf[384] __attribute__((aligned(8)));
    static int32_t ref[384] __attribute__((aligned(8)));
    int32_t x[135], h[8];
    uint32_t fft_diff = 0, fft_first = 0xFFFFFFFFu, fft_exp = 0, fft_got = 0;
    uint32_t imp_diff = 0;
    uint32_t fir_diff = 0, fir_first = 0xFFFFFFFFu, fir_exp = 0, fir_got = 0;
    uint32_t stub_err = 0, stub_sat = 0;
    int i, j, t, k;

    for (i = 0; i < (int)WLTOPS_WORDS; i++) out[i] = 0;

    /* ---- FFT8 随机输入：16 tile × 8 复点 = 128 点 ---- */
    for (i = 0; i < 384; i++) buf[i] = 0;
    for (t = 0; t < 16; t++)
        for (j = 0; j < 8; j++) {
            buf[t * 16 + j] = wtops_rand();
            buf[t * 16 + 8 + j] = wtops_rand();
        }
    for (i = 0; i < 384; i++) ref[i] = buf[i];
    for (t = 0; t < 16; t++) ref_fft8(&ref[t * 16]);
    wl_tslice_fft8(buf);
    for (t = 0; t < 16; t++)
        for (j = 0; j < 16; j++) {
            int idx = t * 16 + j;
            if (buf[idx] != ref[idx]) {
                if (fft_diff == 0) {
                    fft_first = (uint32_t)idx;
                    fft_exp = (uint32_t)ref[idx];
                    fft_got = (uint32_t)buf[idx];
                }
                fft_diff++;
            }
        }

    /* ---- FFT8 解析锚点 1：单位冲激 re[0]=4096 → 全 bin 实部 512、虚部 0 ---- */
    for (i = 0; i < 384; i++) buf[i] = 0;
    for (t = 0; t < 16; t++) buf[t * 16] = 4096;
    wl_tslice_fft8(buf);
    for (t = 0; t < 16; t++)
        for (j = 0; j < 8; j++) {
            if (buf[t * 16 + j] != 512) imp_diff++;
            if (buf[t * 16 + 8 + j] != 0) imp_diff++;
        }

    /* ---- FFT8 解析锚点 2：全 1 实部 4096 → bin0=4096，其余 bin=0 ---- */
    for (i = 0; i < 384; i++) buf[i] = 0;
    for (t = 0; t < 16; t++)
        for (j = 0; j < 8; j++) buf[t * 16 + j] = 4096;
    wl_tslice_fft8(buf);
    for (t = 0; t < 16; t++) {
        if (buf[t * 16] != 4096) imp_diff++;
        for (j = 1; j < 8; j++)
            if (buf[t * 16 + j] != 0) imp_diff++;
        for (j = 8; j < 16; j++)
            if (buf[t * 16 + j] != 0) imp_diff++;
    }

    /* ---- FIR8 随机输入：16 tile × 8 输出 = 128 输出 ---- */
    for (i = 0; i < 135; i++) x[i] = wtops_rand();
    for (k = 0; k < 8; k++) h[k] = wtops_rand();
    for (i = 0; i < 384; i++) buf[i] = 0;
    for (t = 0; t < 16; t++) {
        for (i = 0; i < 15; i++) buf[t * 24 + i] = x[t * 8 + i];
        for (k = 0; k < 8; k++) buf[t * 24 + 16 + k] = h[k];
    }
    for (i = 0; i < 384; i++) ref[i] = buf[i];
    for (t = 0; t < 16; t++) ref_fir8(&ref[t * 24]);
    wl_tslice_fir8(buf);
    for (t = 0; t < 16; t++)
        for (j = 0; j < 8; j++) {
            int idx = t * 24 + j;
            if (buf[idx] != ref[idx]) {
                if (fir_diff == 0) {
                    fir_first = (uint32_t)idx;
                    fir_exp = (uint32_t)ref[idx];
                    fir_got = (uint32_t)buf[idx];
                }
                fir_diff++;
            }
        }

#ifdef WL_TOPS_STUBS
    stub_err = cgracc_stub_err;
    stub_sat = cgracc_stub_sat;
#endif

    out[0] = WLTOPS_MAGIC;
    out[1] = 1u;
    out[2] = WLTOPS_WORDS;
    out[3] = fft_diff;
    out[4] = fft_first;
    out[5] = fft_exp;
    out[6] = fft_got;
    out[7] = imp_diff;
    out[8] = fir_diff;
    out[9] = fir_first;
    out[10] = fir_exp;
    out[11] = fir_got;
    out[12] = 16u;
    out[13] = 128u;
    out[14] = stub_err;
    out[15] = stub_sat;
    out[19] = WLTOPS_EPI;
}

#define WLTOPS_RESULT_BASE 0x81E00000u
#define WLTOPS_EXIT_ADDR   0x40010000u

int main(void)
{
    uint32_t *out = (uint32_t *)WLTOPS_RESULT_BASE;

    wtops_run(out);
    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)WLTOPS_EXIT_ADDR = WLTOPS_EPI;
    return 0;
}
