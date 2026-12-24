/* wl_tiled_ops_bm —— tiled CGRA 非 LDPC 块核 smoke（FFT8 / FIR8 / Viterbi ACS）
 *
 * 目的：给"更多算子下沉 CGRA"一条与 LDPC 无关的门禁，覆盖 LDPC min-sum
 * 之外的三类访存/计算形态：
 *   - FFT8：置换访问 + 旋转因子复数乘（Q14 c=11585，逐级 >>1 整体 /8）
 *   - FIR8：滑窗重叠读 + 8 抽头乘加（系数随数据传入，Q12，先累加再 >>12）
 *   - Viterbi ACS：状态前驱 gather + 符号选择 + 比较/判决（64 状态/16 tile，
 *                  每 tile 4 状态；trellis 标志由 host 打包进 data[10]）
 *
 * 被测 tslice 核（wlbench_cgra/core/wl_tslice.c，经 cgracc --arch
 * gpcp_4x4_tiled 发射成 16 tile 切片桩）：
 *   wl_tslice_fft8         data[0..7]=re, data[8..15]=im（16 字）
 *   wl_tslice_fir8         data[0..14]=x, data[16..23]=h → data[0..7]=y（24 字）
 *   wl_tslice_viterbi_acs  data[0..7]=前驱 pm, data[8]=l0, [9]=l1,
 *                          [10]=16 位 trellis 标志 → data[11..14]=npm, [15]=4 判决位（16 字）
 *
 * 判定口径：整数运算 bit-exact，主机侧用同一语义的参考 C 在 CPU 上算期望，
 * 与 CGRA 回读结果逐字比对；FFT 另加两个解析锚点（单位冲激/全 1 实部）。
 * 结果区 36 字（32-bit）：
 *   [0] MAGIC 0x574C4F50 ("WLOP")  [1] schema=3  [2] nwords=36
 *   [3] fft_diff  [4] fft_first_idx [5] fft_exp  [6] fft_got  [7] fft_imp_diff
 *   [8] fir_diff  [9] fir_first_idx [10] fir_exp [11] fir_got
 *   [12] fft_blocks=16  [13] fir_outputs=128
 *   [14] stub_err [15] stub_sat
 *   [16] vit_pm_diff  [17] vit_dec_diff  [18] vit_steps=24
 *   [19] vit_first_step [20] vit_first_state  [21] vit_exp  [22] vit_got
 *   [23] vit_pm_checks=1536
 *   [24] map_diff  [25] map_first_idx  [26] map_exp  [27] map_got
 *   [28] map_cases=48  [29] map_checks=96  [30..34] 保留 0  [35] 0x600D
 */
#include <stdint.h>

#ifndef WL_CGRA_TILED
#error "wl_tiled_ops_bm 只用于 tiled 构建（WCC_TILED=1）"
#endif

extern void wl_tslice_fft8(int32_t *data);
extern void wl_tslice_fir8(int32_t *data);
extern void wl_tslice_viterbi_acs(int32_t *data);
extern void wl_tslice_map_qpsk(int32_t *data);
extern void wl_tslice_map_qam16(int32_t *data);
extern void wl_tslice_map_qam64(int32_t *data);
extern void wl_tslice_cmul16(int32_t *data);

#ifdef WL_TOPS_STUBS
extern uint32_t cgracc_stub_err;
extern uint32_t cgracc_stub_sat;
#endif

#define WLTOPS_MAGIC 0x574C4F50u
#define WLTOPS_EPI   0x600Du
#define WLTOPS_WORDS 36u
#define WLTOPS_VIT_STEPS 24
#define WLTOPS_VIT_NULL  (-1000000000)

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

/* ---------------- Viterbi 参考（与 wl_viterbi_ref / wl_tslice_viterbi_acs 同语义） */
static int vit_parity(uint32_t v)
{
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return (int)(v & 1u);
}

static uint64_t ref_vit_step(const int32_t *pm, int32_t l0, int32_t l1,
                             int32_t *npm)
{
    uint64_t dec = 0;
    int st;
    for (st = 0; st < 64; st++) {
        int b = (st >> 5) & 1;
        int p0 = (st & 31) << 1;
        int p1 = p0 | 1;
        int32_t m0 = pm[p0]
            + (vit_parity(((uint32_t)(b << 6) | (uint32_t)p0) & 0x5Bu) ? -l0 : l0)
            + (vit_parity(((uint32_t)(b << 6) | (uint32_t)p0) & 0x79u) ? -l1 : l1);
        int32_t m1 = pm[p1]
            + (vit_parity(((uint32_t)(b << 6) | (uint32_t)p1) & 0x5Bu) ? -l0 : l0)
            + (vit_parity(((uint32_t)(b << 6) | (uint32_t)p1) & 0x79u) ? -l1 : l1);
        if (m1 > m0) {
            npm[st] = m1;
            dec |= (uint64_t)1 << st;
        } else {
            npm[st] = m0;
        }
    }
    return dec;
}

/* ---------------- host 参考：QAM 映射（与 wl_tslice_map_* 同表同值） */
static int32_t ref_map_axis(int qm, int32_t v)
{
    static const int32_t ax2[2] = { -23170, 23170 };
    static const int32_t ax4[4] = { -31086, -10362, 31086, 10362 };
    static const int32_t ax8[8] = { -35393, -25286, -5057, -15171,
                                     25286, 35393, 15171, 5057 };
    if (qm == 2) return ax2[v & 1];
    if (qm == 4) return ax4[v & 3];
    return ax8[v & 7];
}

static void wtops_run(uint32_t *out)
{
    static int32_t buf[384] __attribute__((aligned(8)));
    static int32_t ref[384] __attribute__((aligned(8)));
    static int32_t vit_buf[256] __attribute__((aligned(8)));
    static int32_t map_buf[64] __attribute__((aligned(8)));
    int32_t x[135], h[8];
    uint32_t fft_diff = 0, fft_first = 0xFFFFFFFFu, fft_exp = 0, fft_got = 0;
    uint32_t imp_diff = 0;
    uint32_t fir_diff = 0, fir_first = 0xFFFFFFFFu, fir_exp = 0, fir_got = 0;
    uint32_t vit_pm_diff = 0, vit_dec_diff = 0;
    uint32_t vit_first_step = 0xFFFFFFFFu, vit_first_state = 0xFFFFFFFFu;
    uint32_t vit_exp = 0, vit_got = 0;
    uint32_t map_diff = 0, map_first = 0xFFFFFFFFu, map_exp = 0, map_got = 0;
    uint32_t cmul_diff = 0, cmul_first = 0, cmul_exp = 0, cmul_got = 0;
    uint32_t stub_err = 0, stub_sat = 0;
    int i, j, t, k, step;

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

    /* ---- QAM 映射：QPSK/16QAM/64QAM 各 16 RE，逐 tile 1 RE ---- */
    {
        static const int qms[3] = { 2, 4, 6 };
        for (k = 0; k < 3; k++) {
            int qm = qms[k];
            int mask = (qm == 2) ? 1 : ((qm == 4) ? 3 : 7);
            for (i = 0; i < 64; i++) map_buf[i] = 0;
            for (t = 0; t < 16; t++) {
                map_buf[t * 4 + 0] = (int32_t)(wtops_prbs() & (uint32_t)mask);
                map_buf[t * 4 + 1] = (int32_t)(wtops_prbs() & (uint32_t)mask);
            }
            if (qm == 2) wl_tslice_map_qpsk(map_buf);
            else if (qm == 4) wl_tslice_map_qam16(map_buf);
            else wl_tslice_map_qam64(map_buf);
            for (t = 0; t < 16; t++) {
                int32_t ei = ref_map_axis(qm, map_buf[t * 4 + 0]);
                int32_t eq = ref_map_axis(qm, map_buf[t * 4 + 1]);
                if (map_buf[t * 4 + 2] != ei || map_buf[t * 4 + 3] != eq) {
                    if (map_diff == 0) {
                        map_first = (uint32_t)(qm * 1000 + t * 4 +
                                              (map_buf[t * 4 + 2] != ei ? 2 : 3));
                        map_exp = (uint32_t)(map_buf[t * 4 + 2] != ei ? ei : eq);
                        map_got = (uint32_t)(map_buf[t * 4 + 2] != ei ?
                                            map_buf[t * 4 + 2] : map_buf[t * 4 + 3]);
                    }
                    map_diff++;
                }
            }
        }
    }

    /* ---- 复乘切片核：16 tile × 1 复点，Q15 旋转 + 舍入 >>15 ---- */
    {
        int32_t zbuf[16 * 6];
        for (i = 0; i < 16 * 6; i++) zbuf[i] = 0;
        for (t = 0; t < 16; t++) {
            int32_t zr = (int32_t)(wtops_prbs() & 0x3FFFu) - 8192;
            int32_t zi = (int32_t)(wtops_prbs() & 0x3FFFu) - 8192;
            int32_t wr = (int32_t)(wtops_prbs() & 0xFFFEu) - 32767;
            int32_t wi = (int32_t)(wtops_prbs() & 0xFFFEu) - 32767;
            zbuf[t * 6 + 0] = zr; zbuf[t * 6 + 1] = zi;
            zbuf[t * 6 + 2] = wr; zbuf[t * 6 + 3] = wi;
            zbuf[t * 6 + 4] = 0x5A5A5A5Au;
            zbuf[t * 6 + 5] = 0xA5A5A5A5u;
        }
        wl_tslice_cmul16(zbuf);
        for (t = 0; t < 16; t++) {
            int32_t zr = zbuf[t * 6 + 0], zi = zbuf[t * 6 + 1];
            int32_t wr = zbuf[t * 6 + 2], wi = zbuf[t * 6 + 3];
            int32_t er = (zr * wr - zi * wi + 16384) >> 15;
            int32_t ei = (zr * wi + zi * wr + 16384) >> 15;
            if (zbuf[t * 6 + 4] != er || zbuf[t * 6 + 5] != ei) {
                if (cmul_diff == 0) {
                    cmul_first = (uint32_t)(t * 2 + (zbuf[t * 6 + 4] != er ? 0 : 1));
                    cmul_exp = (uint32_t)(zbuf[t * 6 + 4] != er ? er : ei);
                    cmul_got = (uint32_t)(zbuf[t * 6 + 4] != er ? zbuf[t * 6 + 4]
                                                                : zbuf[t * 6 + 5]);
                }
                cmul_diff++;
            }
        }
    }

    /* ---- Viterbi ACS：24 步、每步 64 状态；16 tile 各 4 状态 ---- */
    {
        int32_t pm[64], npm_ref[64], npm_got[64];
        for (i = 0; i < 64; i++) pm[i] = (i == 0) ? 0 : WLTOPS_VIT_NULL;
        for (step = 0; step < WLTOPS_VIT_STEPS; step++) {
            int32_t l0 = wtops_rand();
            int32_t l1 = wtops_rand();
            uint64_t dec_got = 0;
            uint64_t dec_ref;

            dec_ref = ref_vit_step(pm, l0, l1, npm_ref);

            for (i = 0; i < 256; i++) vit_buf[i] = 0;
            for (t = 0; t < 16; t++) {
                int m = t & 7;
                uint32_t fl = 0;
                for (j = 0; j < 8; j++)
                    vit_buf[t * 16 + j] = pm[8 * m + j];
                vit_buf[t * 16 + 8] = l0;
                vit_buf[t * 16 + 9] = l1;
                for (k = 0; k < 4; k++) {
                    int st = 4 * t + k;
                    int b = (st >> 5) & 1;
                    int p0 = (st & 31) << 1;
                    int p1 = p0 | 1;
                    uint32_t r0 = (uint32_t)(b << 6) | (uint32_t)p0;
                    uint32_t r1 = (uint32_t)(b << 6) | (uint32_t)p1;
                    fl |= (uint32_t)vit_parity(r0 & 0x5Bu) << (4 * k + 0);
                    fl |= (uint32_t)vit_parity(r0 & 0x79u) << (4 * k + 1);
                    fl |= (uint32_t)vit_parity(r1 & 0x5Bu) << (4 * k + 2);
                    fl |= (uint32_t)vit_parity(r1 & 0x79u) << (4 * k + 3);
                }
                vit_buf[t * 16 + 10] = (int32_t)fl;
            }
            wl_tslice_viterbi_acs(vit_buf);

            for (t = 0; t < 16; t++) {
                uint32_t df = (uint32_t)vit_buf[t * 16 + 15] & 15u;
                for (k = 0; k < 4; k++) {
                    int st = 4 * t + k;
                    npm_got[st] = vit_buf[t * 16 + 11 + k];
                    if ((df >> k) & 1u)
                        dec_got |= (uint64_t)1 << st;
                }
            }
            for (i = 0; i < 64; i++) {
                if (npm_got[i] != npm_ref[i]) {
                    if (vit_pm_diff == 0) {
                        vit_first_step = (uint32_t)step;
                        vit_first_state = (uint32_t)i;
                        vit_exp = (uint32_t)npm_ref[i];
                        vit_got = (uint32_t)npm_got[i];
                    }
                    vit_pm_diff++;
                }
                if (((dec_got >> i) & 1u) != ((dec_ref >> i) & 1u)) {
                    if (vit_dec_diff == 0 && vit_pm_diff == 0) {
                        vit_first_step = (uint32_t)step;
                        vit_first_state = (uint32_t)i;
                        vit_exp = (uint32_t)((dec_ref >> i) & 1u);
                        vit_got = (uint32_t)((dec_got >> i) & 1u);
                    }
                    vit_dec_diff++;
                }
            }
            for (i = 0; i < 64; i++) pm[i] = npm_got[i];
        }
    }

#ifdef WL_TOPS_STUBS
    stub_err = cgracc_stub_err;
    stub_sat = cgracc_stub_sat;
#endif

    out[0] = WLTOPS_MAGIC;
    out[1] = 3u;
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
    out[16] = vit_pm_diff;
    out[17] = vit_dec_diff;
    out[18] = WLTOPS_VIT_STEPS;
    out[19] = vit_first_step;
    out[20] = vit_first_state;
    out[21] = vit_exp;
    out[22] = vit_got;
    out[23] = (uint32_t)(64 * WLTOPS_VIT_STEPS);
    out[24] = map_diff;
    out[25] = map_first;
    out[26] = map_exp;
    out[27] = map_got;
    out[28] = 48u;      /* 3 modes × 16 RE */
    out[29] = 96u;      /* 3 modes × 16 RE × 2 (I/Q) */
    out[30] = cmul_diff;
    out[31] = cmul_first;
    out[32] = cmul_exp;
    out[33] = cmul_got;
    out[34] = 32u;      /* 16 RE × 2 (R/I) */
    out[35] = WLTOPS_EPI;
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
