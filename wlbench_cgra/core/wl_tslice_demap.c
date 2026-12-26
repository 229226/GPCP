/* P3.1：64QAM max-log demap 三组 tslice 核（wl_tslice_demap64_g0/g1/g2）。
 * 每个核：每 tile 1 个 SC 的 1 组 LLR（实轴+虚轴各 1 个），16 tile = 16 SC。
 *   - 输入（每 tile 同址）：data[0]=yr, data[1]=yi (Q12, |.|<=16384),
 *                            data[2]=i1=invs>>14 (<=16384), data[3]=i0=invs&16383
 *   - 输出：g0→data[4,5]、g1→data[6,7]、g2→data[8,9]（实轴/虚轴各 1 个），
 *           int32，|v|<=4096；与 wl_phy.c FX 路径 fx_demap_axis3 + fx_llr_d2 逐位一致。
 *   - 组（与 fx_demap_axis3 相同）：
 *       g0: {0,1,2,3} vs {4,5,6,7}
 *       g1: {0,1,6,7} vs {2,3,4,5}
 *       g2: {0,3,5,6} vs {1,2,4,7}
 *   - 星座电平 Q12：[-4424,-3160,-1896,-632,632,1896,3160,4424]
 * LLR 的 int64 乘法（diff*invs±2^25 >> 26）用 14-bit 分肢在 32-bit 上精确实现
 * （Python 30 万随机 + 边界对拍 0 失配；SoC 逐字 PASS）。
 * 每核 2 条独立 LLR 链（16 寄存器内可 3 段完成，235 节点 / 275 拍）。
 * 接链用法（wl_phy.c [5]）：_spad 直通版 + AGU burst gather(4 lane)/scatter(2 lane)。 */
#include <stdint.h>

static inline int32_t dm_d2(int32_t y, int32_t a) { int32_t d = y - a; return d * d; }
static inline int32_t dm_min2(int32_t a, int32_t b) { return a < b ? a : b; }
static inline int32_t dm_min4(int32_t a, int32_t b, int32_t c, int32_t d)
{
    return dm_min2(dm_min2(a, b), dm_min2(c, d));
}

static int32_t dm_llr(int32_t b0, int32_t b1, int32_t i1, int32_t i0)
{
    int32_t diff = b1 - b0;
    int32_t mask = diff >> 31;
    int32_t A = (diff ^ mask) - mask;
    int32_t a1 = (A >> 14) & 32767;
    int32_t a0 = A & 16383;
    int32_t t2 = a1 * i1;
    int32_t t1 = a1 * i0 + a0 * i1;
    int32_t t0 = a0 * i0;
    int32_t q0, t1b, q1, t2b, t1h, q;

    t1 += 2048 + (mask & 4095);
    t0 += mask & 16383;
    q0 = t0 >> 14;
    t1b = t1 + q0;
    q1 = t1b >> 14;
    t2b = t2 + q1;
    t1h = t1b & 16383;
    q = (t2b << 2) + (t1h >> 12);
    if (q > 4096) q = 4096;
    return (q ^ mask) - mask;
}

void wl_tslice_demap64_g0(int32_t *data)
{
    int32_t yr = data[0], yi = data[1];
    int32_t i1 = data[2], i0 = data[3];
    int32_t b0 = dm_min4(dm_d2(yr, -4424), dm_d2(yr, -3160),
                         dm_d2(yr, -1896), dm_d2(yr, -632));
    int32_t b1 = dm_min4(dm_d2(yr, 632), dm_d2(yr, 1896),
                         dm_d2(yr, 3160), dm_d2(yr, 4424));
    data[4] = dm_llr(b0, b1, i1, i0);
    b0 = dm_min4(dm_d2(yi, -4424), dm_d2(yi, -3160),
                 dm_d2(yi, -1896), dm_d2(yi, -632));
    b1 = dm_min4(dm_d2(yi, 632), dm_d2(yi, 1896),
                 dm_d2(yi, 3160), dm_d2(yi, 4424));
    data[5] = dm_llr(b0, b1, i1, i0);
}

void wl_tslice_demap64_g1(int32_t *data)
{
    int32_t yr = data[0], yi = data[1];
    int32_t i1 = data[2], i0 = data[3];
    int32_t b0 = dm_min4(dm_d2(yr, -4424), dm_d2(yr, -3160),
                         dm_d2(yr, 3160), dm_d2(yr, 4424));
    int32_t b1 = dm_min4(dm_d2(yr, -1896), dm_d2(yr, -632),
                         dm_d2(yr, 632), dm_d2(yr, 1896));
    data[6] = dm_llr(b0, b1, i1, i0);
    b0 = dm_min4(dm_d2(yi, -4424), dm_d2(yi, -3160),
                 dm_d2(yi, 3160), dm_d2(yi, 4424));
    b1 = dm_min4(dm_d2(yi, -1896), dm_d2(yi, -632),
                 dm_d2(yi, 632), dm_d2(yi, 1896));
    data[7] = dm_llr(b0, b1, i1, i0);
}

void wl_tslice_demap64_g2(int32_t *data)
{
    int32_t yr = data[0], yi = data[1];
    int32_t i1 = data[2], i0 = data[3];
    int32_t b0 = dm_min4(dm_d2(yr, -4424), dm_d2(yr, -632),
                         dm_d2(yr, 1896), dm_d2(yr, 3160));
    int32_t b1 = dm_min4(dm_d2(yr, -3160), dm_d2(yr, -1896),
                         dm_d2(yr, 632), dm_d2(yr, 4424));
    data[8] = dm_llr(b0, b1, i1, i0);
    b0 = dm_min4(dm_d2(yi, -4424), dm_d2(yi, -632),
                 dm_d2(yi, 1896), dm_d2(yi, 3160));
    b1 = dm_min4(dm_d2(yi, -3160), dm_d2(yi, -1896),
                 dm_d2(yi, 632), dm_d2(yi, 4424));
    data[9] = dm_llr(b0, b1, i1, i0);
}
