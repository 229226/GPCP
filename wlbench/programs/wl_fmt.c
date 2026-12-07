/* wl_fmt.c —— 与 glibc 格式化逐字等价的定容实现（无 libc / libm / 动态内存）
 *
 * 核心思想（本文件唯一"技巧"所在）：
 *   要把 double 舍入到 N 位小数，等价于把 `a * 10^N` 舍入到整数。麻烦在于
 *   `a * 10^N` 的浮点乘法带舍入误差，恰好落在 0.5 边界时就会与 glibc 分道。
 *   Dekker TwoProduct 给出
 *        a * b = p + e        （p = fl(a*b)，e = 精确残差，两者都是 double）
 *   于是"`p + e` 的小数部分与 0.5 比较"可以化成"两个 double 直接比大小"：
 *        设 fl = trunc(p)，frac = p - fl（精确，p < 2^52 时）
 *        frac + e > 0.5  <=>  (frac - 0.5) > (-e)
 *   `frac - 0.5` 与 `-e` 都精确可表示，故这个比较**没有任何误差**。
 *   相等即精确平局，按 glibc 的 round-half-to-even 收尾。
 *
 * 前置条件：编译必须带 -ffp-contract=off（禁 FMA 收窄），见 Makefile。
 * 若编译器把 a*b 收窄成 fma，p 不再是 fl(a*b)，残差推导失效。
 */
#include "wl_fmt.h"

/* 2^27 + 1，Dekker 拆分常数 */
#define WL_FMT_SPLIT 134217729.0

/* 10^0 .. 10^22：10^22 以内都是 double 精确值，TwoProduct 的前提 */
static const double POW10[23] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,
    1e8,  1e9,  1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
    1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
};

/* 10^0 .. 10^19（10^19 < 2^64，可安全做整数比较） */
static const uint64_t IPOW10[20] = {
    1ull, 10ull, 100ull, 1000ull, 10000ull, 100000ull, 1000000ull, 10000000ull,
    100000000ull, 1000000000ull, 10000000000ull, 100000000000ull,
    1000000000000ull, 10000000000000ull, 100000000000000ull,
    1000000000000000ull, 10000000000000000ull, 100000000000000000ull,
    1000000000000000000ull, 10000000000000000000ull
};

/* ---------------------------------------------------------------- 小工具 */
static int str_copy(char *buf, int cap, const char *s)
{
    int n = 0, i;
    while (s[n] != '\0') n++;
    if (n + 1 > cap) return -1;
    for (i = 0; i < n; i++) buf[i] = s[i];
    buf[n] = '\0';
    return n;
}

static int out_copy(char *buf, int cap, const char *out, int m)
{
    int i;
    if (m + 1 > cap) return -1;
    for (i = 0; i < m; i++) buf[i] = out[i];
    buf[m] = '\0';
    return m;
}

/* 符号位：不用 libm 的 signbit，union 取位即可 */
static int neg_bit(double v)
{
    union { double d; uint64_t u; } x;
    x.d = v;
    return (int)(x.u >> 63);
}

/* 无符号十进制，返回位数；缓冲不足返回 -1 */
static int dec_u64(char *buf, int cap, uint64_t v)
{
    char tmp[20];
    int n = 0, i;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u);
    if (n + 1 > cap) return -1;
    for (i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = '\0';
    return n;
}

/* ---------------------------------------------------------------- 精确乘法 */
static void two_prod(double a, double b, double *p, double *err)
{
    double ca = WL_FMT_SPLIT * a;
    double cb = WL_FMT_SPLIT * b;
    double ahi = ca - (ca - a), alo = a - ahi;
    double bhi = cb - (cb - b), blo = b - bhi;
    double pr = a * b;
    *p = pr;
    *err = ((ahi * bhi - pr) + ahi * blo + alo * bhi) + alo * blo;
}

/* 把精确值 (p + e) 舍入到整数，平局取偶。返回 0 成功，-1 = 超出可用整数域。 */
static int round_even(double p, double e, uint64_t *out)
{
    uint64_t fl;
    double frac, t, ne;

    if (!(p > 0.0)) {                   /* 0（或 NaN）：无小数可舍 */
        *out = 0u;
        return 0;
    }
    if (p >= 1.8e19) return -1;         /* 超出 uint64，本仓不产生 */

    if (p >= 4503599627370496.0) {      /* 2^52 */
        /* p 已是整数，小数部分整体落在残差 e 上（|e| 可远大于 0.5，
         * 等于 ulp(p) 的一半）。此时 p 必为 2 的幂的倍数（偶数），
         * 故"对 e 单独取整"与"对 p+e 取整"的平局判定完全一致。 */
        uint64_t base = (uint64_t)p;               /* p 在该量级是精确整数 */
        double ae = (e < 0.0) ? -e : e;
        uint64_t k = (uint64_t)ae;
        double fr = ae - (double)k;                /* 精确（ae < 2^52） */
        double dt = fr - 0.5;                      /* 精确 */
        if (dt > 0.0) k += 1u;
        else if (dt == 0.0 && (k & 1u)) k += 1u;   /* 平局：base 为偶数 */
        *out = (e < 0.0) ? (base - k) : (base + k);
        return 0;
    }

    fl = (uint64_t)p;                   /* p >= 0，截断到整数 */
    frac = p - (double)fl;              /* 精确（p < 2^52 段内） */
    t = frac - 0.5;                     /* 精确 */
    ne = -e;                            /* 精确 */
    if (t > ne) { *out = fl + 1u; return 0; }
    if (t < ne) { *out = fl;      return 0; }
    *out = (fl & 1u) ? (fl + 1u) : fl;  /* 精确平局：round-half-to-even */
    return 0;
}

/* ---------------------------------------------------------------- 整数族 */
int wl_fmt_u64(char *buf, int cap, uint64_t v)
{
    if (buf == 0 || cap < 2) return -1;
    return dec_u64(buf, cap, v);
}

int wl_fmt_u32(char *buf, int cap, uint32_t v)
{
    if (buf == 0 || cap < 2) return -1;
    return dec_u64(buf, cap, (uint64_t)v);
}

int wl_fmt_i64(char *buf, int cap, int64_t v)
{
    int n;
    if (buf == 0 || cap < 3) return -1;
    if (v < 0) {
        /* -(v+1)+1 避免 INT64_MIN 取负溢出 */
        uint64_t m = (uint64_t)(-(v + 1)) + 1u;
        buf[0] = '-';
        n = dec_u64(buf + 1, cap - 1, m);
        return (n < 0) ? -1 : n + 1;
    }
    return dec_u64(buf, cap, (uint64_t)v);
}

int wl_fmt_i32(char *buf, int cap, int32_t v)
{
    return wl_fmt_i64(buf, cap, (int64_t)v);
}

int wl_fmt_hex(char *buf, int cap, uint32_t v, int width, int zero_pad)
{
    static const char H[16] = { '0','1','2','3','4','5','6','7',
                                '8','9','a','b','c','d','e','f' };
    char tmp[8];
    int n = 0, total, i;
    uint32_t x = v;

    if (buf == 0 || cap < 2) return -1;
    do {
        tmp[n++] = H[x & 0xfu];
        x >>= 4;
    } while (x != 0u);

    total = (n > width) ? n : width;
    if (total + 1 > cap) return -1;
    for (i = 0; i < total; i++) {
        int k = total - 1 - i;                  /* 从高位到低位 */
        if (k < n) buf[i] = tmp[k];
        else buf[i] = zero_pad ? '0' : ' ';
    }
    buf[total] = '\0';
    return total;
}

/* ---------------------------------------------------------------- 浮点族 */

/* 把 a（>= 0，有限）归一化为 sig = d+1 位有效数字：
 *   n ∈ [10^d, 10^(d+1))，a ≈ n * 10^(e10 - d)。返回 0 = 成功。 */
static int normalize(double a, int d, uint64_t *n_out, int *e10_out)
{
    int e10 = 0, k;
    double x = a, p = 0.0, e = 0.0;
    uint64_t n = 0;

    if (a == 0.0) { *n_out = 0u; *e10_out = 0; return 0; }

    /* 量级定位只在副本 x 上做，不污染参与精确乘法的 a */
    if (x >= 1.0) {
        while (x >= 1e16) { x /= 1e16; e10 += 16; }
        while (x >= 10.0) { x /= 10.0; e10 += 1; }
    } else {
        while (x < 1e-16) { x *= 1e16; e10 -= 16; }
        while (x < 1.0)   { x *= 10.0; e10 -= 1; }
    }

    k = d - e10;
    if (k < 0) {
        /* a >= 10^(d+1)：用已归一化的 x 参与定点化（近似路径）。
         * 本仓不产生这类量级（BER 恒 < 1），此处仅作防御性回退。 */
        two_prod(x, POW10[d], &p, &e);
    } else if (k <= 22) {
        two_prod(a, POW10[k], &p, &e);          /* 精确路径 */
    } else if (k <= 44) {
        double h1 = 0.0, h2 = 0.0;
        two_prod(a, POW10[22], &h1, &h2);       /* 精确前半 */
        two_prod(h1, POW10[k - 22], &p, &e);    /* 极端量级：丢弃 h2 的近似 */
    } else {
        return -1;
    }
    if (round_even(p, e, &n) != 0) return -1;

    /* 进位修正：n 进到 10^(d+1) 时右移一位并抬指数（9.999 -> 1.00e+01） */
    if (d + 1 <= 19 && n >= IPOW10[d + 1]) { n /= 10u; e10 += 1; }

    *n_out = n;
    *e10_out = e10;
    return 0;
}

/* 追加 e±XX（指数至少两位，glibc 口径） */
static int put_exp(char *out, int m, int e10)
{
    int ex = e10;
    out[m++] = 'e';
    if (ex < 0) { out[m++] = '-'; ex = -ex; }
    else        { out[m++] = '+'; }
    if (ex >= 100) { out[m++] = (char)('0' + (ex / 100) % 10); ex %= 100; }
    out[m++] = (char)('0' + (ex / 10) % 10);
    out[m++] = (char)('0' + (ex % 10));
    return m;
}

int wl_fmt_fixed(char *buf, int cap, double v, int digits, int always_sign)
{
    char dg[24];
    char out[WL_FMT_BUF];
    double a, p = 0.0, e = 0.0;
    uint64_t q = 0;
    int neg, n, m = 0, i, intlen;

    if (buf == 0 || cap < 2) return -1;
    if (digits < 0) digits = 0;
    if (digits > 15) digits = 15;

    neg = neg_bit(v);
    a = neg ? -v : v;
    if (a != a) return str_copy(buf, cap, "nan");
    if (a > 1.7e308) return str_copy(buf, cap, neg ? "-inf" : "inf");

    two_prod(a, POW10[digits], &p, &e);
    if (round_even(p, e, &q) != 0) return -1;

    n = dec_u64(dg, (int)sizeof dg, q);
    if (n < 0) return -1;

    if (neg)              out[m++] = '-';
    else if (always_sign) out[m++] = '+';

    intlen = n - digits;
    if (intlen <= 0) {
        out[m++] = '0';
        if (digits > 0) {
            out[m++] = '.';
            for (i = 0; i < -intlen; i++) out[m++] = '0';
            for (i = 0; i < n; i++) out[m++] = dg[i];
        }
    } else {
        for (i = 0; i < intlen; i++) out[m++] = dg[i];
        if (digits > 0) {
            out[m++] = '.';
            for (i = intlen; i < n; i++) out[m++] = dg[i];
        }
    }
    return out_copy(buf, cap, out, m);
}

int wl_fmt_sci(char *buf, int cap, double v, int digits)
{
    char dg[24];
    char out[WL_FMT_BUF];
    uint64_t n = 0;
    int e10 = 0, neg, nd, m = 0, i;

    if (buf == 0 || cap < 2) return -1;
    if (digits < 0) digits = 0;
    if (digits > 9) digits = 9;

    neg = neg_bit(v);
    if (v != v) return str_copy(buf, cap, "nan");
    if (v > 1.7e308 || v < -1.7e308) return str_copy(buf, cap, neg ? "-inf" : "inf");
    if (v != 0.0 && normalize(neg ? -v : v, digits, &n, &e10) != 0) return -1;

    nd = dec_u64(dg, (int)sizeof dg, n);
    if (nd < 0) return -1;

    if (neg) out[m++] = '-';
    out[m++] = dg[0];
    if (digits > 0) {
        out[m++] = '.';
        for (i = 1; i <= digits; i++) out[m++] = (i < nd) ? dg[i] : '0';
    }
    m = put_exp(out, m, e10);
    return out_copy(buf, cap, out, m);
}

int wl_fmt_g(char *buf, int cap, double v, int sig)
{
    char dg[24];
    char fs[24];
    char out[WL_FMT_BUF];
    uint64_t n = 0;
    int e10 = 0, neg, nd, m = 0, i, flen;

    if (buf == 0 || cap < 2) return -1;
    if (sig < 1) sig = 6;
    if (sig > 10) sig = 10;

    neg = neg_bit(v);
    if (v != v) return str_copy(buf, cap, "nan");
    if (v > 1.7e308 || v < -1.7e308) return str_copy(buf, cap, neg ? "-inf" : "inf");
    if (v == 0.0) return str_copy(buf, cap, neg ? "-0" : "0");
    if (normalize(neg ? -v : v, sig - 1, &n, &e10) != 0) return -1;

    nd = dec_u64(dg, (int)sizeof dg, n);
    if (nd < 0) return -1;

    if (neg) out[m++] = '-';

    if (e10 < -4 || e10 >= sig) {
        /* e 风格：d[.ddd]e±XX，去尾零 */
        int last = nd - 1;
        while (last > 0 && dg[last] == '0') last--;
        out[m++] = dg[0];
        if (last > 0) {
            out[m++] = '.';
            for (i = 1; i <= last; i++) out[m++] = dg[i];
        }
        m = put_exp(out, m, e10);
        return out_copy(buf, cap, out, m);
    }

    /* f 风格：小数点落在第 e10+1 位数字之后 */
    if (e10 + 1 <= 0) {
        out[m++] = '0';
    } else {
        for (i = 0; i < e10 + 1; i++) out[m++] = (i < nd) ? dg[i] : '0';
    }
    /* 小数位：先拼（可能带前导零），再去尾零 */
    flen = 0;
    {
        int lead = (e10 + 1 < 0) ? -(e10 + 1) : 0;
        int start = (e10 + 1 > 0) ? e10 + 1 : 0;
        for (i = 0; i < lead; i++) fs[flen++] = '0';
        for (i = start; i < nd; i++) fs[flen++] = dg[i];
    }
    while (flen > 0 && fs[flen - 1] == '0') flen--;
    if (flen > 0) {
        out[m++] = '.';
        for (i = 0; i < flen; i++) out[m++] = fs[i];
    }
    return out_copy(buf, cap, out, m);
}
