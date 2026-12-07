/* fmt_selftest.c —— 自写格式化与 snprintf 的逐字对拍（make fmt-selftest）
 *
 * 这是**唯一**允许链接 libc 格式化功能的程序：它的职责就是拿 glibc 当裁判，
 * 证明 programs/wl_fmt.c 的 `%.Nf` / `%.Ne` / `%g` / 整数族与 printf 逐字节一致。
 * 正式程序（wlbench_<PLATFORM>）绝不链接本文件，也绝不调用 snprintf。
 *
 * 覆盖：
 *   1. 定点 %.Nf（N = 0..6）：随机量级 + 经典陷阱值 + "ppm/10000" 这类
 *      会产生**精确 0.5 平局**的结构化取值（printf 取偶，最容易写错的地方）；
 *   2. 科学计数 %.Ne（N = 0..4）：BER 口径 ppm/1e6；
 *   3. %g（有效位 1..6）：--slots × --slot_ms 口径；
 *   4. 整数：%u/%llu/%d/%lld/%0*x 的边界值。
 */
#include <stdio.h>
#include <string.h>

#include "wl_fmt.h"

#define CAP 64

static int g_fail;
static int g_cases;

static void fail(const char *what, const char *expect, const char *got,
                 double v, int arg)
{
    g_fail++;
    if (g_fail <= 20) {
        printf("FAIL %-12s v=%.17g arg=%d  expect=[%s] got=[%s]\n",
               what, v, arg, expect, got);
    }
}

/* 适用范围守卫：wl_fmt_fixed 的精确路径要求 |v| * 10^digits 能用 uint64 承载
 * （< 1.8e19），否则返回 -1。这是文档化的定义域，不是缺陷：
 * 本仓所有输出（Mb/s、百分比、dB、码率、PRB 均值）都远在界内。 */
static int in_domain(double v, int digits)
{
    static const double p10[] = { 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6,
                                  1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14 };
    double a = (v < 0.0) ? -v : v;
    if (digits < 0 || digits > 14) return 0;
    return a * p10[digits] < 1.6e19;
}

static void cmp_fixed(double v, int digits, int plus)
{
    char exp[CAP], got[CAP];
    const char *fmt = plus ? "%+.*f" : "%.*f";
    if (!in_domain(v, digits)) return;          /* 定义域外：不参与对拍 */
    snprintf(exp, sizeof exp, fmt, digits, v);
    if (wl_fmt_fixed(got, (int)sizeof got, v, digits, plus) < 0) {
        strcpy(got, "<err>");
    }
    g_cases++;
    if (strcmp(exp, got) != 0) fail("fixed", exp, got, v, digits);
}

static void cmp_sci(double v, int digits)
{
    char exp[CAP], got[CAP];
    snprintf(exp, sizeof exp, "%.*e", digits, v);
    if (wl_fmt_sci(got, (int)sizeof got, v, digits) < 0) strcpy(got, "<err>");
    g_cases++;
    if (strcmp(exp, got) != 0) fail("sci", exp, got, v, digits);
}

static void cmp_g(double v, int sig)
{
    char exp[CAP], got[CAP];
    snprintf(exp, sizeof exp, "%.*g", sig, v);
    if (wl_fmt_g(got, (int)sizeof got, v, sig) < 0) strcpy(got, "<err>");
    g_cases++;
    if (strcmp(exp, got) != 0) fail("g", exp, got, v, sig);
}

static void cmp_u64(unsigned long long v)
{
    char exp[CAP], got[CAP];
    snprintf(exp, sizeof exp, "%llu", v);
    if (wl_fmt_u64(got, (int)sizeof got, (uint64_t)v) < 0) strcpy(got, "<err>");
    g_cases++;
    if (strcmp(exp, got) != 0) fail("u64", exp, got, (double)v, 0);
}

static void cmp_i64(long long v)
{
    char exp[CAP], got[CAP];
    snprintf(exp, sizeof exp, "%lld", v);
    if (wl_fmt_i64(got, (int)sizeof got, (int64_t)v) < 0) strcpy(got, "<err>");
    g_cases++;
    if (strcmp(exp, got) != 0) fail("i64", exp, got, (double)v, 0);
}

static void cmp_hex(unsigned v)
{
    char exp[CAP], got[CAP];
    snprintf(exp, sizeof exp, "%08x", v);
    if (wl_fmt_hex(got, (int)sizeof got, (uint32_t)v, 8, 1) < 0) strcpy(got, "<err>");
    g_cases++;
    if (strcmp(exp, got) != 0) fail("hex", exp, got, (double)v, 8);
}

/* 确定性伪随机（自检可复现；不用 libc rand） */
static uint32_t g_s = 20240501u;
static uint32_t rnd32(void)
{
    g_s = g_s * 1664525u + 1013904223u;
    return g_s;
}

int main(void)
{
    static const double traps[] = {
        0.0, -0.0, 0.5, -0.5, 1.5, 2.5, 3.5, 0.05, 0.15, 0.25, 0.35, 0.45,
        0.75, 2.675, 1.005, 4096.455, 999999.995, 12.345, 123.456, 0.145,
        1.0, 10.0, 100.0, 1e-9, 1e-6, 1e6, 273.0 * 0.5, 200 * 0.5, 5 * 0.5,
        1.0 / 3.0, 2.0 / 3.0, 1e15 + 0.5, 0.0 - 1e-18
    };
    static const int digs[] = { 0, 1, 2, 3, 4, 5, 6 };
    int i, k;

    /* 1. 陷阱值 × 位数 × ± */
    for (i = 0; i < (int)(sizeof traps / sizeof traps[0]); i++) {
        for (k = 0; k < (int)(sizeof digs / sizeof digs[0]); k++) {
            cmp_fixed(traps[i], digs[k], 0);
            cmp_fixed(traps[i], digs[k], 1);
            if (traps[i] != 0.0) cmp_fixed(-traps[i], digs[k], 0);
            cmp_fixed(-traps[i], digs[k], 0);
            cmp_fixed(-traps[i], digs[k], 1);
        }
    }

    /* 2. ppm/10000 与 mdb/1000：契约里最常见的两类定点来源，
     *    其中 k×500 会命中**精确 0.5 平局**（printf 取偶），必须逐字一致。 */
    for (i = 0; i <= 40000; i++) {
        double v = (double)i / 10000.0;
        cmp_fixed(v, 1, 0);
        if ((i % 500) == 0) cmp_fixed(v, 2, 0);   /* 平局高发点，加倍覆盖 */
    }
    for (i = -20000; i <= 20000; i += 3) {
        cmp_fixed((double)i / 1000.0, 2, 1);
        cmp_fixed((double)i / 1000.0, 3, 0);
    }

    /* 3. 随机量级（±[0,1e6) 与 [0,1)），验证一般路径 */
    for (i = 0; i < 200000; i++) {
        uint32_t r = rnd32();
        double frac = (double)(r >> 8) / 16777216.0;
        double v;
        switch (r & 3u) {
        case 0: v = frac; break;
        case 1: v = frac * 1e3; break;
        case 2: v = frac * 1e6; break;
        default: v = -frac * 1e3; break;
        }
        cmp_fixed(v, (int)(r % 7u), 0);
    }

    /* 4. 科学计数（BER 口径：ppm/1e6） */
    for (i = 0; i <= 1000000; i += 977) {
        double v = (double)i / 1e6;
        cmp_sci(v, 2);
        if ((i % 30) == 0) cmp_sci(v, (i / 977) % 5);
    }
    for (i = 0; i < 20000; i++) {
        uint32_t r = rnd32();
        double v = (double)(r >> 8) / 16777216.0;
        cmp_sci(v, (int)(r % 5u));
        if (r & 1u) cmp_sci(v * 1e-3, (int)(r % 4u));
    }
    cmp_sci(0.0, 2);
    cmp_sci(-0.0, 2);
    cmp_sci(1.0, 3);
    cmp_sci(9.9999, 2);         /* 进位到 1.00e+01 */
    cmp_sci(0.99999, 2);

    /* 5. %g（slots × slot_ms 口径） */
    {
        static const double slot_ms[] = { 0.5, 0.25, 1.0, 0.125, 0.75 };
        static const int slots[] = { 1, 2, 5, 7, 50, 200, 500 };
        int a, b, c;
        for (a = 0; a < 5; a++)
            for (b = 0; b < 7; b++)
                for (c = 1; c <= 6; c++)
                    cmp_g((double)slots[b] * slot_ms[a], c);
    }
    for (i = 0; i < 20000; i++) {
        uint32_t r = rnd32();
        double v = (double)(r >> 8) / 16777216.0 * (double)(1 + (r % 1000));
        cmp_g(v, 6);
    }

    /* 6. 整数边界 */
    {
        static const unsigned long long uv[] = {
            0ull, 1ull, 9ull, 10ull, 99ull, 100ull, 4294967295ull,
            4294967296ull, 18446744073709551615ull, 1000000ull, 123456789ull
        };
        static const long long sv[] = {
            0ll, 1ll, -1ll, 9ll, -9ll, 2147483647ll, -2147483648ll,
            9223372036854775807ll, (-9223372036854775807ll - 1ll), 62056ll
        };
        for (i = 0; i < (int)(sizeof uv / sizeof uv[0]); i++) cmp_u64(uv[i]);
        for (i = 0; i < (int)(sizeof sv / sizeof sv[0]); i++) cmp_i64(sv[i]);
        cmp_hex(0u);
        cmp_hex(0x574c4243u);
        cmp_hex(0xffffffffu);
        for (i = 0; i < 2000; i++) cmp_hex(rnd32());
    }

    printf("fmt-selftest: %d 例, %d 处不一致\n", g_cases, g_fail);
    printf("%s\n", g_fail ? "FMT SELFTEST FAIL" : "FMT SELFTEST PASS");
    return g_fail ? 1 : 0;
}
