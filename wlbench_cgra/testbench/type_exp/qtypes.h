/* qtypes.h —— 运行时数值类型模拟层（契约 C-NTYPES@1）
 *
 * 唯一权威：所有 exp_*.c 通过 nt_cast/nt_add/... 在每步运算后按目标类型
 * 舍入/饱和，从而复现"输入与中间量都被量化"的真实定点/低精度行为。
 *
 * 纯函数、无全局状态；语义：
 *   nt_xxx(k,a,b) = cast(a) op cast(b)，再把结果 cast(k)。
 *   float 类通过 double 中转模拟舍入；int-Q 类 = round(x·2^q)，
 *   按 int32/int64 范围饱和后 /2^q。
 *   NT_BFP16 的 nt_cast 为 16-bit 有符号尾数（Q14 幅度），其 add/mul
 *   暂按 f16 语义（块指数由 exp_fft 内部处理）。
 */
#ifndef WL_TYPE_EXP_QTYPES_H
#define WL_TYPE_EXP_QTYPES_H

#include <math.h>
#include <stdint.h>

typedef enum {
    NT_DOUBLE, NT_F32, NT_BF16, NT_F16,
    NT_Q32_8, NT_Q32_10, NT_Q32_12, NT_Q32_14, NT_Q32_16,
    NT_Q64_18, NT_Q64_20, NT_Q64_24, NT_BFP16
} nt_kind;

#define NT_PI 3.14159265358979323846

/* 有符号定点量化：round-half-away-from-zero 后按整数范围饱和。 */
static inline double nt_q_quant(double x, int q, double imax, double imin)
{
    double s = ldexp(1.0, q);
    double v = x * s;

    v = (v >= 0.0) ? floor(v + 0.5) : ceil(v - 0.5);
    if (v > imax) v = imax;
    else if (v < imin) v = imin;
    return v / s;
}

/* float32→bf16：尾数取 1+7 有效位，RNE。 */
static inline double nt_bf16_round(double x)
{
    union { float f; uint32_t u; } c;

    c.f = (float)x;
    if ((c.u & 0x7F800000u) == 0x7F800000u)  /* inf / nan 原样保留 */
        return (double)c.f;
    c.u += 0x7FFFu + ((c.u >> 16) & 1u);
    c.u &= 0xFFFF0000u;
    return (double)c.f;
}

/* float→f16：尾数 1+10，RNE，含次正规与溢出到 inf。 */
static inline double nt_f16_round(double x)
{
    double af = fabs(x);
    double v;
    int e;
    double m2, qv;

    if (isinf(af)) return x < 0.0 ? -INFINITY : INFINITY;
    if (isnan(af)) return x;
    if (af == 0.0) return x;
    if (af < ldexp(1.0, -14)) {
        /* 次正规：步进 2^-24，最大 1023·2^-24 */
        v = floor(af * ldexp(1.0, 24) + 0.5) * ldexp(1.0, -24);
        if (v > 1023.0 * ldexp(1.0, -24)) v = 1023.0 * ldexp(1.0, -24);
        return x < 0.0 ? -v : v;
    }
    frexp(af, &e);                 /* af = m·2^e, m ∈ [0.5,1) */
    e -= 1;                        /* af = m2·2^e, m2 ∈ [1,2) */
    m2 = ldexp(af, -e);
    qv = floor(ldexp(m2, 10) + 0.5);
    if (qv >= 2048.0) { qv = 1024.0; e += 1; }
    v = ldexp(qv, e - 10);
    return x < 0.0 ? -v : v;
}

static inline double nt_cast(const nt_kind k, double x)
{
    switch (k) {
    case NT_DOUBLE:  return x;
    case NT_F32:     return (double)(float)x;
    case NT_BF16:    return nt_bf16_round(x);
    case NT_F16:     return nt_f16_round(x);
    case NT_Q32_8:   return nt_q_quant(x, 8, 2147483647.0, -2147483648.0);
    case NT_Q32_10:  return nt_q_quant(x, 10, 2147483647.0, -2147483648.0);
    case NT_Q32_12:  return nt_q_quant(x, 12, 2147483647.0, -2147483648.0);
    case NT_Q32_14:  return nt_q_quant(x, 14, 2147483647.0, -2147483648.0);
    case NT_Q32_16:  return nt_q_quant(x, 16, 2147483647.0, -2147483648.0);
    case NT_Q64_18:  return nt_q_quant(x, 18, 9.2233720368547758e18, -9.2233720368547758e18);
    case NT_Q64_20:  return nt_q_quant(x, 20, 9.2233720368547758e18, -9.2233720368547758e18);
    case NT_Q64_24:  return nt_q_quant(x, 24, 9.2233720368547758e18, -9.2233720368547758e18);
    case NT_BFP16:   return nt_q_quant(x, 14, 32767.0, -32768.0);
    }
    return x;
}

static inline double nt_add(nt_kind k, double a, double b)
{
    double x, y;

    if (k == NT_BFP16) return nt_add(NT_F16, a, b);
    x = nt_cast(k, a);
    y = nt_cast(k, b);
    if (k == NT_F32) return (double)((float)x + (float)y);
    return nt_cast(k, x + y);
}

static inline double nt_sub(nt_kind k, double a, double b)
{
    double x, y;

    if (k == NT_BFP16) return nt_sub(NT_F16, a, b);
    x = nt_cast(k, a);
    y = nt_cast(k, b);
    if (k == NT_F32) return (double)((float)x - (float)y);
    return nt_cast(k, x - y);
}

static inline double nt_mul(nt_kind k, double a, double b)
{
    double x, y;

    if (k == NT_BFP16) return nt_mul(NT_F16, a, b);
    x = nt_cast(k, a);
    y = nt_cast(k, b);
    if (k == NT_F32) return (double)((float)x * (float)y);
    return nt_cast(k, x * y);
}

static inline double nt_div(nt_kind k, double a, double b)
{
    double x, y;

    if (k == NT_BFP16) return nt_div(NT_F16, a, b);
    x = nt_cast(k, a);
    y = nt_cast(k, b);
    if (y == 0.0) y = (k == NT_DOUBLE) ? 1e-30 : nt_cast(k, 1e-30);
    if (k == NT_F32) return (double)((float)x / (float)y);
    return nt_cast(k, x / y);
}

static inline const char *nt_name(nt_kind k)
{
    switch (k) {
    case NT_DOUBLE:  return "double";
    case NT_F32:     return "f32";
    case NT_BF16:    return "bf16";
    case NT_F16:     return "f16";
    case NT_Q32_8:   return "q8";
    case NT_Q32_10:  return "q10";
    case NT_Q32_12:  return "q12";
    case NT_Q32_14:  return "q14";
    case NT_Q32_16:  return "q16";
    case NT_Q64_18:  return "q18";
    case NT_Q64_20:  return "q20";
    case NT_Q64_24:  return "q24";
    case NT_BFP16:   return "bfp16";
    }
    return "?";
}

#endif /* WL_TYPE_EXP_QTYPES_H */