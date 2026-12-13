/* ity pes.h —— S1「真字长」数值类型层（契约 C-ITYPES@1）
 *
 * 与 qtypes.h 的 13 类「宽容器 + 小数位」类型**并存**、互不影响：
 * qtypes 只回答"需要多少小数位"，本层回答"真实存储字长 + 中间位宽"。
 *
 * 类型（it_kind）：
 *   double / f32 / f16 / bf16      —— 浮点参照与真字长浮点（f16=1+10，
 *                                     bf16=1+7；RNE，复用 qtypes 的舍入函数）
 *   bfp16                          —— 16-bit 尾数 Q14 + 块指数（块 API 见下）
 *   i16q14 / i16q15                —— int16 存储，14/15 位小数，±2/±1 量程
 *   i8llr / i6llr / i4llr          —— 有符号总位宽 8/6/4 的 LLR（小数位 0）
 *
 * 定点语义（真字长，而不是宽容器里的小数位）：
 *   - it_cast：按存储位宽饱和量化（sat_cnt++），再反量化回 double；
 *   - it_add/sub：两个已量化值精确相加，再按存储位宽饱和；
 *   - it_mul：int32 中间乘积（Q14×Q14=Q28 / Q15×Q15=Q30），按 rnd
 *     （默认 RNE，可选 half-away-from-zero）右移小数位，再饱和；
 *   - it_div：被除数左移小数位后做整数除法，按 rnd 舍入，再饱和；
 *   - it_acc_*：32-bit 累加器（acc_bits 可配），MAC 输入 Qf×Qf=Q2f，
 *     累加饱和到 2^(acc_bits-1)，输出时右移回 Qf 再按存储字长饱和。
 *   - LLR：it_quant_q 先乘 llr_scale（物理 LLR -> 存储 LSB 的增益），
 *     按 llr_clip（**scale 之后的 LSB 单位**）限幅（clip_cnt++），再量化
 *     到总位宽（sat_cnt++）；反量化时 /llr_scale。
 *   - bfp16：块 = 一组 int16 Q14 尾数 + 一个共享块指数 e，值 = m·2^(e-14)。
 *
 * 纯 static inline，无全局状态；所有计数器由调用方传入。
 */
#ifndef WL_TYPE_EXP_ITYPES_H
#define WL_TYPE_EXP_ITYPES_H

#include <float.h>
#include <math.h>
#include <stdint.h>

#include "qtypes.h"   /* nt_f16_round / nt_bf16_round（IEEE RNE） */

typedef enum {
    IT_DOUBLE = 0,
    IT_F32,
    IT_F16,
    IT_BF16,
    IT_BFP16,
    IT_I16Q14,
    IT_I16Q15,
    IT_I32Q14,     /* 内部工作类型：i16 输入的 i32 中间（消元过程） */
    IT_I32Q15,
    IT_I8LLR,
    IT_I6LLR,
    IT_I4LLR
} it_kind;

typedef enum {
    IT_RNE = 0,        /* round to nearest, ties to even（默认） */
    IT_HALF_AWAY = 1   /* round half away from zero */
} it_round;

typedef struct {
    it_kind kind;
    it_round rnd;
    int acc_bits;      /* 累加器饱和位宽，默认 32；0/64 = 不限 */
    double llr_scale;  /* 仅 LLR：物理 LLR 先乘该增益再存整数 */
    double llr_clip;   /* 仅 LLR：|scaled LLR| 上限（LSB 单位）；<=0 不限 */
} it_fmt;

/* ---------- 元数据 ---------- */

static inline int it_frac(it_kind k)
{
    switch (k) {
    case IT_I16Q14: return 14;
    case IT_I16Q15: return 15;
    case IT_I32Q14: return 14;
    case IT_I32Q15: return 15;
    case IT_BFP16:  return 14;
    default:        return 0;
    }
}

static inline int it_bits(it_kind k)
{
    switch (k) {
    case IT_I16Q14:
    case IT_I16Q15:
    case IT_BFP16:  return 16;
    case IT_I32Q14:
    case IT_I32Q15: return 32;
    case IT_I8LLR:  return 8;
    case IT_I6LLR:  return 6;
    case IT_I4LLR:  return 4;
    default:        return 0;
    }
}

static inline int it_is_fixed(it_kind k)
{
    return k == IT_BFP16 || (k >= IT_I16Q14);
}

static inline int it_is_llr(it_kind k)
{
    return k == IT_I8LLR || k == IT_I6LLR || k == IT_I4LLR;
}

static inline double it_max_phys(it_kind k)
{
    switch (k) {
    case IT_DOUBLE: return 0.0;            /* 0 = 无界（不统计饱和） */
    case IT_F32:    return (double)FLT_MAX;
    case IT_F16:    return 65504.0;
    case IT_BF16:   return 3.3895313892515355e38;
    case IT_BFP16:
    case IT_I16Q14: return 32767.0 / 16384.0;
    case IT_I16Q15: return 32767.0 / 32768.0;
    case IT_I32Q14: return 2147483647.0 / 16384.0;
    case IT_I32Q15: return 2147483647.0 / 32768.0;
    case IT_I8LLR:  return 127.0;
    case IT_I6LLR:  return 31.0;
    case IT_I4LLR:  return 7.0;
    }
    return 0.0;
}

static inline const char *it_name(it_kind k)
{
    switch (k) {
    case IT_DOUBLE: return "double";
    case IT_F32:    return "f32";
    case IT_F16:    return "f16";
    case IT_BF16:   return "bf16";
    case IT_BFP16:  return "bfp16";
    case IT_I16Q14: return "i16q14";
    case IT_I16Q15: return "i16q15";
    case IT_I32Q14: return "i32q14";
    case IT_I32Q15: return "i32q15";
    case IT_I8LLR:  return "i8llr";
    case IT_I6LLR:  return "i6llr";
    case IT_I4LLR:  return "i4llr";
    }
    return "?";
}

static inline it_fmt it_make_fmt(it_kind k, it_round r, int acc_bits)
{
    it_fmt f;

    f.kind = k;
    f.rnd = r;
    f.acc_bits = acc_bits > 0 ? acc_bits : 32;
    f.llr_scale = 1.0;
    f.llr_clip = 0.0;
    return f;
}

/* ---------- 舍入 / 饱和 ---------- */

/* x -> 最近整数；RNE 或 half-away-from-zero。非有限/超大值钳到安全区。 */
static inline int64_t it_round_to_int(double x, it_round rnd)
{
    double fl, d;
    int64_t q;

    if (isnan(x)) return 0;
    if (!isfinite(x)) return x > 0.0 ? INT64_MAX / 4 : INT64_MIN / 4;
    if (x >= 4.0e18) return INT64_MAX / 4;
    if (x <= -4.0e18) return INT64_MIN / 4;
    if (rnd == IT_HALF_AWAY)
        return (int64_t)(x >= 0.0 ? floor(x + 0.5) : ceil(x - 0.5));
    fl = floor(x);
    d = x - fl;
    if (d > 0.5) {
        fl += 1.0;
    } else if (d == 0.5) {
        q = (int64_t)fl;
        if (q & 1) fl += 1.0;      /* 平局取偶 */
    }
    return (int64_t)fl;
}

/* v / 2^sh，按 rnd 舍入（sh>0）。 */
static inline int64_t it_rshift(int64_t v, int sh, it_round rnd)
{
    uint64_t mag, q, rem, half, mask;
    int neg;

    if (sh <= 0) return v;
    if (sh >= 63) return 0;
    neg = v < 0;
    mag = neg ? (uint64_t)(-(v + 1)) + 1u : (uint64_t)v;
    q = mag >> sh;
    mask = ((uint64_t)1 << sh) - 1u;
    rem = mag & mask;
    half = (uint64_t)1 << (sh - 1);
    if (rnd == IT_HALF_AWAY) {
        if (rem >= half) q++;
    } else {
        if (rem > half || (rem == half && (q & 1u))) q++;
    }
    return neg ? -(int64_t)q : (int64_t)q;
}

/* 按存储位宽饱和（bits<=0 不动作）。 */
static inline int64_t it_satq(int64_t q, int bits, uint64_t *sat)
{
    int64_t hi, lo;

    if (bits <= 0 || bits >= 64) return q;
    hi = (int64_t)((1ULL << (bits - 1)) - 1u);
    lo = -(int64_t)(1ULL << (bits - 1));
    if (q > hi) {
        if (sat) (*sat)++;
        return hi;
    }
    if (q < lo) {
        if (sat) (*sat)++;
        return lo;
    }
    return q;
}

/* ---------- 量化 / 反量化 ---------- */

/* 物理值 -> 存储整数（按 fmt 的小数位/总位宽/LLR scale+clip）。 */
static inline int64_t it_quant_q(const it_fmt *f, double x, uint64_t *sat,
                                 uint64_t *clip)
{
    int bits = it_bits(f->kind);
    int frac = it_frac(f->kind);
    double v = x;

    if (bits <= 0) return 0;
    if (it_is_llr(f->kind)) {
        v *= f->llr_scale;
        if (f->llr_clip > 0.0 && fabs(v) > f->llr_clip) {
            v = (v < 0.0) ? -f->llr_clip : f->llr_clip;
            if (clip) (*clip)++;
        }
    }
    if (!isfinite(v) || fabs(v) > 1.0e18)
        return it_satq(v > 0.0 ? INT64_MAX / 4 : INT64_MIN / 4, bits, sat);
    return it_satq(it_round_to_int(ldexp(v, frac), f->rnd), bits, sat);
}

/* 存储整数 -> 物理值（LLR 去掉 scale）。 */
static inline double it_dequant_q(const it_fmt *f, int64_t q)
{
    double v = ldexp((double)q, -it_frac(f->kind));

    if (it_is_llr(f->kind))
        v /= f->llr_scale;
    return v;
}

/* 浮点类：按真字长舍入（f16/bf16 复用 qtypes 的 RNE）。 */
static inline double it_cast(const it_fmt *f, double x, uint64_t *sat)
{
    it_fmt g = *f;

    switch (f->kind) {
    case IT_DOUBLE:
        return x;
    case IT_F32:
        return (double)(float)x;
    case IT_F16:
        if (sat && fabs(x) > 65504.0) (*sat)++;
        return nt_f16_round(x);
    case IT_BF16:
        return nt_bf16_round(x);
    case IT_BFP16:
        g.rnd = f->rnd;
        return it_dequant_q(&g, it_quant_q(&g, x, sat, NULL));
    default:
        return it_dequant_q(f, it_quant_q(f, x, sat, NULL));
    }
}

/* ---------- 定点标量运算（每步按目标类型舍入/饱和） ---------- */

static inline double it_add(const it_fmt *f, double a, double b, uint64_t *sat)
{
    int64_t qa, qb;

    if (!it_is_fixed(f->kind)) return it_cast(f, a + b, sat);
    qa = it_quant_q(f, a, sat, NULL);
    qb = it_quant_q(f, b, sat, NULL);
    return it_dequant_q(f, it_satq(qa + qb, it_bits(f->kind), sat));
}

static inline double it_sub(const it_fmt *f, double a, double b, uint64_t *sat)
{
    int64_t qa, qb;

    if (!it_is_fixed(f->kind)) return it_cast(f, a - b, sat);
    qa = it_quant_q(f, a, sat, NULL);
    qb = it_quant_q(f, b, sat, NULL);
    return it_dequant_q(f, it_satq(qa - qb, it_bits(f->kind), sat));
}

/* 乘：int32 中间（Q14×Q14=Q28 / Q15×Q15=Q30），舍入回 Qf 后饱和。 */
static inline double it_mul(const it_fmt *f, double a, double b, uint64_t *sat)
{
    int64_t qa, qb, prod;

    if (!it_is_fixed(f->kind)) return it_cast(f, a * b, sat);
    qa = it_quant_q(f, a, sat, NULL);
    qb = it_quant_q(f, b, sat, NULL);
    prod = qa * qb;
    return it_dequant_q(f,
                        it_satq(it_rshift(prod, it_frac(f->kind), f->rnd),
                                it_bits(f->kind), sat));
}

static inline int64_t it_div_round(int64_t num, int64_t den, it_round rnd)
{
    int neg;
    uint64_t n, d, q, r;

    if (den == 0) return num >= 0 ? INT64_MAX / 4 : INT64_MIN / 4;
    neg = (num < 0) != (den < 0);
    n = num < 0 ? (uint64_t)(-(num + 1)) + 1u : (uint64_t)num;
    d = den < 0 ? (uint64_t)(-(den + 1)) + 1u : (uint64_t)den;
    q = n / d;
    r = n % d;
    if (rnd == IT_HALF_AWAY) {
        if (r >= (d + 1u) / 2u) q++;
    } else {
        if (2u * r > d || (2u * r == d && (q & 1u))) q++;
    }
    return neg ? -(int64_t)q : (int64_t)q;
}

static inline double it_div(const it_fmt *f, double a, double b, uint64_t *sat)
{
    int64_t qa, qb, num;

    if (f->kind == IT_DOUBLE) return a / b;
    if (!it_is_fixed(f->kind)) return it_cast(f, a / b, sat);
    qa = it_quant_q(f, a, sat, NULL);
    qb = it_quant_q(f, b, sat, NULL);
    num = qa << it_frac(f->kind);
    return it_dequant_q(f,
                        it_satq(it_div_round(num, qb, f->rnd),
                                it_bits(f->kind), sat));
}

/* ---------- 32-bit 累加器 ---------- */

typedef struct {
    int64_t q;         /* 累加值，Q2f（MAC 项 = Qf×Qf） */
    int acc_bits;      /* 32 默认 */
    uint64_t *sat;
} it_acc;

static inline void it_acc_init(it_acc *a, int acc_bits, uint64_t *sat)
{
    a->q = 0;
    a->acc_bits = acc_bits > 0 ? acc_bits : 32;
    a->sat = sat;
}

static inline void it_acc_addq(it_acc *a, int64_t term)
{
    int64_t v = a->q + term;
    int64_t hi, lo;

    if (a->acc_bits >= 64) {
        a->q = v;
        return;
    }
    hi = (int64_t)((1ULL << (a->acc_bits - 1)) - 1u);
    lo = -(int64_t)(1ULL << (a->acc_bits - 1));
    if (v > hi) {
        v = hi;
        if (a->sat) (*a->sat)++;
    } else if (v < lo) {
        v = lo;
        if (a->sat) (*a->sat)++;
    }
    a->q = v;
}

/* term = qa*qb（Q2f），输入应为 it_quant_q 的结果。 */
static inline void it_acc_macq(it_acc *a, int64_t qa, int64_t qb)
{
    it_acc_addq(a, qa * qb);
}

/* 累加器 -> 目标格式（右移 f 位，舍入，按存储位宽饱和）。 */
static inline int64_t it_acc_result(const it_fmt *f, const it_acc *a)
{
    return it_satq(it_rshift(a->q, it_frac(f->kind), f->rnd),
                   it_bits(f->kind), a->sat);
}

/* ---------- bfp16 块（16-bit Q14 尾数 + 共享指数） ---------- */

static inline double it_bfp_value(int16_t m, int e)
{
    return ldexp((double)m, e - 14);
}

/* 把 x[0..n) 量化成 int16 Q14 尾数；返回块指数 e（值 = m·2^(e-14)）。 */
static inline int it_bfp_quantize(const double *x, int n, int16_t *m,
                                  uint64_t *sat)
{
    double mx = 0.0, sc;
    int i, e = 0, e0 = 0;

    for (i = 0; i < n; i++) {
        double a = fabs(x[i]);
        if (a > mx) mx = a;
    }
    if (mx > 0.0) {
        frexp(mx, &e0);
        e = e0 - 1;                 /* |x|/2^e < 2，Q14 尾数可容纳 */
    }
    sc = ldexp(1.0, 14 - e);
    for (i = 0; i < n; i++) {
        int64_t q = it_round_to_int(x[i] * sc, IT_RNE);
        if (q > 32767) {
            q = 32767;
            if (sat) (*sat)++;
        } else if (q < -32768) {
            q = -32768;
            if (sat) (*sat)++;
        }
        m[i] = (int16_t)q;
    }
    return e;
}

#endif /* WL_TYPE_EXP_ITYPES_H */
