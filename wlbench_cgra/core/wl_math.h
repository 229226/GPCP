/* 无 libm 的确定性数学函数（纯 C11，double）
 *
 * 只实现协议模型真正用到的函数：sqrt / exp / log / log10 / pow10 /
 * sin / cos / 整数幂。全部用加减乘除与循环实现，不依赖数学库、不依赖
 * 字节序，因此同一份源码在不同主机 ABI 上语义一致（精度以内）。
 */
#ifndef WLBENCH_MATH_H
#define WLBENCH_MATH_H

#define WL_PI       3.14159265358979323846
#define WL_LN2      0.69314718055994530942
#define WL_LN10     2.30258509299404568402
#define WL_INV_LN2  1.44269504088896340736
#define WL_INV_LN10 0.43429448190325182765
#define WL_2_OVER_PI 0.63661977236758134308

static inline double wl_abs(double x)
{
    return x < 0.0 ? -x : x;
}

static inline double wl_sqrt(double x)
{
    double g;
    int i;
    union { double d; uint64_t u; } v;
    if (x <= 0.0) return 0.0;
    /* P4.65：bit-hack 初值（误差~3%）+ 6 次 Newton（相对误差 <1e-15），
     * 替代 48 次从 x 起步的 Newton（48 次除法）。 */
    v.d = x;
    v.u = 0x1FF8000000000000ULL + (v.u >> 1);
    g = v.d;
    for (i = 0; i < 6; i++)
        g = 0.5 * (g + x / g);
    return g;
}

static inline double wl_scale2(double x, int k)
{
    /* 2^k 缩放：正常数直接改 IEEE754 指数域（一次位操作，与逐次乘 2 或
     * 乘 0.5 逐位等价）；亚正常/溢出边界退回原循环。wl_exp 的 k 可达
     * ±1010，原循环是 EESM 软件浮点的最大单项（实测 ~61k 拍/整链）。 */
    union { double d; uint64_t u; } v;
    int e, ne;
    if (k == 0 || x == 0.0) return x;
    v.d = x;
    e = (int)((v.u >> 52) & 0x7FFu);
    ne = e + k;
    if (e != 0 && e != 0x7FF && ne > 0 && ne < 0x7FF) {
        v.u = (v.u & ~(0x7FFULL << 52)) | ((uint64_t)ne << 52);
        return v.d;
    }
    while (k > 0) { x *= 2.0; k--; }
    while (k < 0) { x *= 0.5; k++; }
    return x;
}

/* exp(x)：范围归约到 [-ln2/2, ln2/2] 后做 18 项 Taylor。 */
static inline double wl_exp(double x)
{
    double r, term, sum;
    int k, i;
    if (x > 700.0) x = 700.0;
    if (x < -700.0) x = -700.0;
    k = (int)(x * WL_INV_LN2 + (x >= 0.0 ? 0.5 : -0.5));
    r = x - (double)k * WL_LN2;
    /* P4.62：18 项 Taylor 完全展开（保留每次 r/i 除法顺序，逐位一致），去循环分支。 */
    sum = 1.0;
    term = 1.0;
    term *= r * (1.0 / 1.0);  sum += term;
    term *= r * (1.0 / 2.0);  sum += term;
    term *= r * (1.0 / 3.0);  sum += term;
    term *= r * (1.0 / 4.0);  sum += term;
    term *= r * (1.0 / 5.0);  sum += term;
    term *= r * (1.0 / 6.0);  sum += term;
    term *= r * (1.0 / 7.0);  sum += term;
    term *= r * (1.0 / 8.0);  sum += term;
    term *= r * (1.0 / 9.0);  sum += term;
    term *= r * (1.0 / 10.0); sum += term;
    term *= r * (1.0 / 11.0); sum += term;
    term *= r * (1.0 / 12.0); sum += term;
    term *= r * (1.0 / 13.0); sum += term;
    term *= r * (1.0 / 14.0); sum += term;
    term *= r * (1.0 / 15.0); sum += term;
    term *= r * (1.0 / 16.0); sum += term;
    term *= r * (1.0 / 17.0); sum += term;
    term *= r * (1.0 / 18.0); sum += term;
    return wl_scale2(sum, k);
}

/* P4.40：EESM 热点专用快速 exp：同一范围归约后 10 阶 Horner 多项式
 * （|r|<=ln2/2，截断误差 <3e-13 相对）；与 18 项 Taylor 循环相比去掉
 * 每项 int->double + 除法 + 循环控制，仅 10 乘 10 加。仅用于 wl_eff_sinr。 */
static inline double wl_exp_fast(double x)
{
    double r, p;
    int k;
    if (x > 700.0) x = 700.0;
    if (x < -700.0) x = -700.0;
    k = (int)(x * WL_INV_LN2 + (x >= 0.0 ? 0.5 : -0.5));
    r = x - (double)k * WL_LN2;
    p = 2.7557319223985893e-07;          /* 1/10! */
    p = p * r + 2.7557319223985893e-06;  /* 1/9!  */
    p = p * r + 2.4801587301587302e-05;  /* 1/8!  */
    p = p * r + 1.9841269841269841e-04;  /* 1/7!  */
    p = p * r + 1.3888888888888889e-03;  /* 1/6!  */
    p = p * r + 8.3333333333333333e-03;  /* 1/5!  */
    p = p * r + 4.1666666666666667e-02;  /* 1/4!  */
    p = p * r + 1.6666666666666667e-01;  /* 1/3!  */
    p = p * r + 5.0000000000000000e-01;  /* 1/2!  */
    p = p * r + 1.0;                     /* 1/1!  */
    p = p * r + 1.0;                     /* 1/0!  */
    return wl_scale2(p, k);
}

/* log(x)：先规格化到 [1,2)，再用 atanh 级数。 */
static inline double wl_log(double x)
{
    double z, z2, term, sum;
    int k, i;
    if (x <= 0.0) return -700.0;
    k = 0;
    while (x >= 2.0) { x *= 0.5; k++; }
    while (x < 1.0)  { x *= 2.0; k--; }
    z = (x - 1.0) / (x + 1.0);
    z2 = z * z;
    /* P4.61：16 项 atanh 级数展开 + 预置倒数常数（原每项一次除法）。 */
    sum = z;
    term = z;
    term *= z2; sum += term * (1.0 / 3.0);
    term *= z2; sum += term * (1.0 / 5.0);
    term *= z2; sum += term * (1.0 / 7.0);
    term *= z2; sum += term * (1.0 / 9.0);
    term *= z2; sum += term * (1.0 / 11.0);
    term *= z2; sum += term * (1.0 / 13.0);
    term *= z2; sum += term * (1.0 / 15.0);
    term *= z2; sum += term * (1.0 / 17.0);
    term *= z2; sum += term * (1.0 / 19.0);
    term *= z2; sum += term * (1.0 / 21.0);
    term *= z2; sum += term * (1.0 / 23.0);
    term *= z2; sum += term * (1.0 / 25.0);
    term *= z2; sum += term * (1.0 / 27.0);
    term *= z2; sum += term * (1.0 / 29.0);
    term *= z2; sum += term * (1.0 / 31.0);
    return 2.0 * sum + (double)k * WL_LN2;
}

static inline double wl_log10(double x)
{
    return wl_log(x) * WL_INV_LN10;
}

static inline double wl_pow10(double x)
{
    return wl_exp(x * WL_LN10);
}

static inline double wl_exp2(double x)
{
    return wl_exp(x * WL_LN2);
}

/* sin/cos：按 π/2 象限归约，|y| <= π/4 上做 Taylor。 */
static inline void wl_sin_cos(double x, double *s, double *c)
{
    double y, y2, ts, tc, term;
    int k, q;
    k = (int)(x * WL_2_OVER_PI + (x >= 0.0 ? 0.5 : -0.5));
    y = x - (double)k * (WL_PI * 0.5);
    y2 = y * y;

    /* P4.64：两级 Taylor 完全展开（预置倒数常数，替代每项除法）。 */
    ts = y;
    term = y;
    term *= -y2 * (1.0 / 6.0);   ts += term;
    term *= -y2 * (1.0 / 20.0);  ts += term;
    term *= -y2 * (1.0 / 42.0);  ts += term;
    term *= -y2 * (1.0 / 72.0);  ts += term;
    term *= -y2 * (1.0 / 110.0); ts += term;
    term *= -y2 * (1.0 / 156.0); ts += term;
    term *= -y2 * (1.0 / 210.0); ts += term;

    tc = 1.0;
    term = 1.0;
    term *= -y2 * (1.0 / 2.0);   tc += term;
    term *= -y2 * (1.0 / 12.0);  tc += term;
    term *= -y2 * (1.0 / 30.0);  tc += term;
    term *= -y2 * (1.0 / 56.0);  tc += term;
    term *= -y2 * (1.0 / 90.0);  tc += term;
    term *= -y2 * (1.0 / 132.0); tc += term;
    term *= -y2 * (1.0 / 182.0); tc += term;
    term *= -y2 * (1.0 / 240.0); tc += term;

    switch (((k % 4) + 4) % 4) {
    case 0: *s = ts;  *c = tc;  break;
    case 1: *s = tc;  *c = -ts; break;
    case 2: *s = -ts; *c = -tc; break;
    default: *s = -tc; *c = ts; break;
    }
}

static inline double wl_sin(double x)
{
    double s, c;
    wl_sin_cos(x, &s, &c);
    return s;
}

static inline double wl_cos(double x)
{
    double s, c;
    wl_sin_cos(x, &s, &c);
    return c;
}

/* 整数幂（协议里只用到 rank = 1/2）。 */
static inline double wl_pow_int(double b, int n)
{
    double r = 1.0;
    while (n > 0) {
        if (n & 1) r *= b;
        b *= b;
        n >>= 1;
    }
    return r;
}

static inline double wl_floor(double x)
{
    long i = (long)x;
    if ((double)i > x) i--;
    return (double)i;
}

static inline long wl_round_i(double x)
{
    return (long)(x >= 0.0 ? x + 0.5 : x - 0.5);
}

#endif /* WLBENCH_MATH_H */
