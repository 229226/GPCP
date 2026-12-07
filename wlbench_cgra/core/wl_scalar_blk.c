/* wl_scalar_blk.c —— 单 SC MMSE 与单符号 demap 的标量下沉叶核（C-BLK@1）
 *
 * 叶核只做单块标量运算：参数全为 double/标量，无 restrict，无数组下标
 * 运行期变化，无 i32/i16 数组，循环全部展开，供 cgracc 判为 kernel 下沉。
 * 星座电平与 wl_phy.c / wl_demap_cgra.c 同一套归一化常量
 * （1/sqrt(2)、1/sqrt(10)、1/sqrt(42)），Gray 反查位序与 s_ginv 一致。
 *
 * host 侧 wl_mmse_run_blk / wl_demap_run_blk 按 SC/符号循环传基址，只在
 * 主机执行，不属于下沉范围。
 */
#include <stdint.h>

#include "wl_cgra_blk.h"
#include "wl_math.h"

#define WL_BLK_MIN(a, b) ((a) < (b) ? (a) : (b))
#define WL_BLK_CLAMP64(x) ((x) > 64.0 ? 64.0 : ((x) < -64.0 ? -64.0 : (x)))
#define WL_BLK_INV(s) ((s) > 1e-12 ? 1.0 / (s) : 1e12)

/* ---------------------------------------------------------------- MMSE */

__attribute__((noipa)) void wl_mmse_sc_blk(double yr, double yi, double hr, double hi,
                    double sigma2, double *out)
{
    double den = hr * hr + hi * hi + sigma2;

    if (den <= 0.0) den = 1e-30;
    out[0] = (yr * hr + yi * hi) / den;
    out[1] = (yi * hr - yr * hi) / den;
}

/* -------------------------------------------------------------- demap I/Q
 *
 * 每轴 M-PAM（M = 2/4/8），逐 bit LLR = (min_{bit=1} d² - min_{bit=0} d²)·inv，
 * 限幅 ±64。星座电平以字面常量展开，位分组表恒为编译期常量。
 */

/* QPSK：m=1，电平 ±1/sqrt(2)。 */
__attribute__((noipa)) void wl_demap_qpsk_blk(double yr, double yi, double sigma2, double *out)
{
    double inv = WL_BLK_INV(sigma2);
    double a0 = -0.7071067811865476;
    double a1 = 0.7071067811865476;
    double dr0 = (yr - a0) * (yr - a0);
    double dr1 = (yr - a1) * (yr - a1);
    double di0 = (yi - a0) * (yi - a0);
    double di1 = (yi - a1) * (yi - a1);

    out[0] = WL_BLK_CLAMP64((dr1 - dr0) * inv);
    out[1] = WL_BLK_CLAMP64((di1 - di0) * inv);
}

/* 16QAM：m=2，电平 (2k-3)/sqrt(10)。Gray 位 {00,01,11,10}。 */
__attribute__((noipa)) void wl_demap_qam16_blk(double yr, double yi, double sigma2, double *out)
{
    double inv = WL_BLK_INV(sigma2);
    double a0 = -0.9486832980505138;
    double a1 = -0.31622776601683794;
    double a2 = 0.31622776601683794;
    double a3 = 0.9486832980505138;
    double d0, d1, d2, d3, b0, b1;

    /* I 轴 -> out[0..1] */
    d0 = (yr - a0) * (yr - a0);
    d1 = (yr - a1) * (yr - a1);
    d2 = (yr - a2) * (yr - a2);
    d3 = (yr - a3) * (yr - a3);
    b0 = WL_BLK_MIN(d0, d1);
    b1 = WL_BLK_MIN(d2, d3);
    out[0] = WL_BLK_CLAMP64((b1 - b0) * inv);
    b0 = WL_BLK_MIN(d0, d3);
    b1 = WL_BLK_MIN(d1, d2);
    out[1] = WL_BLK_CLAMP64((b1 - b0) * inv);

    /* Q 轴 -> out[2..3] */
    d0 = (yi - a0) * (yi - a0);
    d1 = (yi - a1) * (yi - a1);
    d2 = (yi - a2) * (yi - a2);
    d3 = (yi - a3) * (yi - a3);
    b0 = WL_BLK_MIN(d0, d1);
    b1 = WL_BLK_MIN(d2, d3);
    out[2] = WL_BLK_CLAMP64((b1 - b0) * inv);
    b0 = WL_BLK_MIN(d0, d3);
    b1 = WL_BLK_MIN(d1, d2);
    out[3] = WL_BLK_CLAMP64((b1 - b0) * inv);
}

/* 64QAM：m=3，电平 (2k-7)/sqrt(42)。Gray 位 {000,001,011,010,111,110,100,101}。 */
__attribute__((noipa)) void wl_demap_qam64_blk(double yr, double yi, double sigma2, double *out)
{
    double inv = WL_BLK_INV(sigma2);
    double a0 = -1.0801234497346435;
    double a1 = -0.7715167498104595;
    double a2 = -0.4629100498862757;
    double a3 = -0.15430334996209191;
    double a4 = 0.15430334996209191;
    double a5 = 0.4629100498862757;
    double a6 = 0.7715167498104595;
    double a7 = 1.0801234497346435;
    double d0, d1, d2, d3, d4, d5, d6, d7, b0, b1;

    /* I 轴 -> out[0..2] */
    d0 = (yr - a0) * (yr - a0);
    d1 = (yr - a1) * (yr - a1);
    d2 = (yr - a2) * (yr - a2);
    d3 = (yr - a3) * (yr - a3);
    d4 = (yr - a4) * (yr - a4);
    d5 = (yr - a5) * (yr - a5);
    d6 = (yr - a6) * (yr - a6);
    d7 = (yr - a7) * (yr - a7);
    b0 = WL_BLK_MIN(WL_BLK_MIN(d0, d1), WL_BLK_MIN(d2, d3));
    b1 = WL_BLK_MIN(WL_BLK_MIN(d4, d5), WL_BLK_MIN(d6, d7));
    out[0] = WL_BLK_CLAMP64((b1 - b0) * inv);
    b0 = WL_BLK_MIN(WL_BLK_MIN(d0, d1), WL_BLK_MIN(d6, d7));
    b1 = WL_BLK_MIN(WL_BLK_MIN(d2, d3), WL_BLK_MIN(d4, d5));
    out[1] = WL_BLK_CLAMP64((b1 - b0) * inv);
    b0 = WL_BLK_MIN(WL_BLK_MIN(d0, d3), WL_BLK_MIN(d5, d6));
    b1 = WL_BLK_MIN(WL_BLK_MIN(d1, d2), WL_BLK_MIN(d4, d7));
    out[2] = WL_BLK_CLAMP64((b1 - b0) * inv);

    /* Q 轴 -> out[3..5] */
    d0 = (yi - a0) * (yi - a0);
    d1 = (yi - a1) * (yi - a1);
    d2 = (yi - a2) * (yi - a2);
    d3 = (yi - a3) * (yi - a3);
    d4 = (yi - a4) * (yi - a4);
    d5 = (yi - a5) * (yi - a5);
    d6 = (yi - a6) * (yi - a6);
    d7 = (yi - a7) * (yi - a7);
    b0 = WL_BLK_MIN(WL_BLK_MIN(d0, d1), WL_BLK_MIN(d2, d3));
    b1 = WL_BLK_MIN(WL_BLK_MIN(d4, d5), WL_BLK_MIN(d6, d7));
    out[3] = WL_BLK_CLAMP64((b1 - b0) * inv);
    b0 = WL_BLK_MIN(WL_BLK_MIN(d0, d1), WL_BLK_MIN(d6, d7));
    b1 = WL_BLK_MIN(WL_BLK_MIN(d2, d3), WL_BLK_MIN(d4, d5));
    out[4] = WL_BLK_CLAMP64((b1 - b0) * inv);
    b0 = WL_BLK_MIN(WL_BLK_MIN(d0, d3), WL_BLK_MIN(d5, d6));
    b1 = WL_BLK_MIN(WL_BLK_MIN(d1, d2), WL_BLK_MIN(d4, d7));
    out[5] = WL_BLK_CLAMP64((b1 - b0) * inv);
}

/* ---------------------------------------------------------------- host 循环 */

void wl_mmse_run_blk(const double *yr, const double *yi,
                     const double *hr, const double *hi,
                     double sigma2, double *or_, double *oi, int n_sc)
{
    int i;

    for (i = 0; i < n_sc; i++) {
        double t[2];
        wl_mmse_sc_blk(yr[i], yi[i], hr[i], hi[i], sigma2, t);
        or_[i] = t[0];
        oi[i] = t[1];
    }
}

void wl_demap_run_blk(const double *yr, const double *yi, double sigma2,
                      int16_t *llr, int nsym, int qm)
{
    int i;

    for (i = 0; i < nsym; i++) {
        double t[6];
        int j;
        if (qm == 2) {
            wl_demap_qpsk_blk(yr[i], yi[i], sigma2, t);
        } else if (qm == 4) {
            wl_demap_qam16_blk(yr[i], yi[i], sigma2, t);
        } else {
            wl_demap_qam64_blk(yr[i], yi[i], sigma2, t);
        }
        for (j = 0; j < qm; j++)
            llr[i * qm + j] = (int16_t)wl_round_i(t[j] * 64.0);
    }
}