/* exp2.h —— S1 参数化精度实验的公共接口（契约 C-EXP2@1）
 *
 * 一个 cell = (op, 全部参数, fmt, n, seed)；模型内部同时跑 double 参考与
 * 目标类型实现，**在同一组输入样本上**比较，从而把"算法精度"与"链路噪声"
 * 分离：指标只反映数值字长/舍入/饱和带来的偏差。
 */
#ifndef WL_TYPE_EXP2_H
#define WL_TYPE_EXP2_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "itypes.h"

typedef struct { double re, im; } cx;

static inline cx cx_make(double re, double im)
{
    cx z = { re, im };
    return z;
}

static inline cx cx_add(cx a, cx b) { return cx_make(a.re + b.re, a.im + b.im); }
static inline cx cx_sub(cx a, cx b) { return cx_make(a.re - b.re, a.im - b.im); }
static inline cx cx_mul(cx a, cx b)
{
    return cx_make(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static inline cx cx_conj(cx a) { return cx_make(a.re, -a.im); }
static inline cx cx_scale(cx a, double s) { return cx_make(a.re * s, a.im * s); }
static inline double cx_abs2(cx a) { return a.re * a.re + a.im * a.im; }
static inline double cx_abs(cx a) { return hypot(a.re, a.im); }

/* 复数定点运算：实部/虚部各走一次融合舍入（复数乘/除为 int32 中间，
 * 只舍入一次），比逐实部乘法更接近真实数据通路。 */
static inline cx itc_cast(const it_fmt *f, cx a, uint64_t *sat)
{
    return cx_make(it_cast(f, a.re, sat), it_cast(f, a.im, sat));
}

static inline cx itc_add(const it_fmt *f, cx a, cx b, uint64_t *sat)
{
    return cx_make(it_add(f, a.re, b.re, sat), it_add(f, a.im, b.im, sat));
}

static inline cx itc_sub(const it_fmt *f, cx a, cx b, uint64_t *sat)
{
    return cx_make(it_sub(f, a.re, b.re, sat), it_sub(f, a.im, b.im, sat));
}

static inline cx itc_mul(const it_fmt *f, cx a, cx b, uint64_t *sat)
{
    int frac, bits;
    int64_t ar, ai, br, bi, re, im;

    if (!it_is_fixed(f->kind)) {
        return cx_make(it_cast(f, a.re * b.re - a.im * b.im, sat),
                       it_cast(f, a.re * b.im + a.im * b.re, sat));
    }
    ar = it_quant_q(f, a.re, sat, NULL);
    ai = it_quant_q(f, a.im, sat, NULL);
    br = it_quant_q(f, b.re, sat, NULL);
    bi = it_quant_q(f, b.im, sat, NULL);
    frac = it_frac(f->kind);
    bits = it_bits(f->kind);
    re = it_satq(it_rshift(ar * br - ai * bi, frac, f->rnd), bits, sat);
    im = it_satq(it_rshift(ar * bi + ai * br, frac, f->rnd), bits, sat);
    return cx_make(it_dequant_q(f, re), it_dequant_q(f, im));
}

static inline cx itc_div(const it_fmt *f, cx a, cx b, uint64_t *sat)
{    int frac, bits;
    int64_t ar, ai, br, bi, den, nre, nim, qre, qim;

    if (f->kind == IT_DOUBLE)
        return cx_make((a.re * b.re + a.im * b.im) /
                           (b.re * b.re + b.im * b.im + 1e-300),
                       (a.im * b.re - a.re * b.im) /
                           (b.re * b.re + b.im * b.im + 1e-300));
    if (!it_is_fixed(f->kind)) {
        double d = b.re * b.re + b.im * b.im;
        if (d < 1e-300) d = 1e-300;
        return cx_make(it_cast(f, (a.re * b.re + a.im * b.im) / d, sat),
                       it_cast(f, (a.im * b.re - a.re * b.im) / d, sat));
    }
    ar = it_quant_q(f, a.re, sat, NULL);
    ai = it_quant_q(f, a.im, sat, NULL);
    br = it_quant_q(f, b.re, sat, NULL);
    bi = it_quant_q(f, b.im, sat, NULL);
    frac = it_frac(f->kind);
    bits = it_bits(f->kind);
    den = br * br + bi * bi;               /* Q2f */
    nre = (ar * br + ai * bi) << frac;     /* (Q2f << f) / Q2f = Qf */
    nim = (ai * br - ar * bi) << frac;
    qre = it_satq(it_div_round(nre, den, f->rnd), bits, sat);
    qim = it_satq(it_div_round(nim, den, f->rnd), bits, sat);
    return cx_make(it_dequant_q(f, qre), it_dequant_q(f, qim));
}

/* 按输出块定标 s 存储一次，再 /s 还原（s 为 2 的幂，不引入误差）。 */
static inline double it_store_scaled(const it_fmt *f, double x, double s,
                                     uint64_t *sat)
{
    if (s == 1.0) return it_cast(f, x, sat);
    if (it_is_fixed(f->kind))
        return it_dequant_q(f, it_quant_q(f, x * s, sat, NULL)) / s;
    return it_cast(f, x * s, sat) / s;
}

/* 定点存储（i16）对应的工作格式：int32 + 相同小数位。
 * MMSE 的矩阵消元归一化后商可达 ±10，16 位存储无法表示；真实数据通路
 * 用 i32 中间（"i16 输入 + i32 累加/消元 + i16 输出"）。浮点格式不变。 */
static inline it_fmt it_work_fmt(const it_fmt *f)
{
    it_fmt g = *f;

    if (f->kind == IT_I16Q14) g.kind = IT_I32Q14;
    else if (f->kind == IT_I16Q15) g.kind = IT_I32Q15;
    g.llr_scale = 1.0;
    g.llr_clip = 0.0;
    return g;
}

/* LDPC 实验模式（S2） */
enum {
    LDPC_MODE_PREC = 0,      /* 固定 SNR 精度点 */
    LDPC_MODE_CALIB = 1,     /* double 瀑布校准：输出 BLER=10% 的 SNR */
    LDPC_MODE_BLER = 2,      /* 目标格式自适应找 BLER=10%：输出 ΔSNR */
    LDPC_MODE_ITER = 3       /* 迭代数/吞吐研究（按 iter_cap 独立 cell） */
};

typedef struct {
    const char *op;          /* mmse / demap / fft / channel / ldpc */
    it_fmt fmt;
    int n;                   /* ldpc: 最大码块数（Monte Carlo 安全上限） */
    uint64_t seed;
    /* mmse */
    int nant, nlay;
    double snr_db;
    int corr;                /* 0 low, 1 mid, 2 high, -1=na（1x1） */
    int norm;                /* 0 off, 1 on（公共 2 次幂块定标） */
    /* demap */
    int qam;                 /* 4/16/64/256 */
    double llr_scale, llr_clip;
    /* fft */
    int fft_n;
    int arith;               /* 0 unscaled, 1 scaled, 2 bfp */
    double backoff_db;
    /* channel */
    int est;                 /* 0 ls, 1 lmmse */
    int chan;                /* 0 epa, 1 eva, 2 etu */
    int doppler;             /* 0 low(5Hz), 1 high(70Hz) */
    /* ldpc (S2) */
    int ldpc_bg;             /* 1 / 2 */
    int ldpc_zc;             /* 2/20/64/128/384 */
    double ldpc_rate;        /* 1/3, 1/2, 2/3, 3/4, 0.92 */
    int ldpc_chan;           /* 0 awgn, 1 tdlc(块衰落简化) */
    double ldpc_alpha;       /* 0.75 / 0.8125 */
    int ldpc_alpha_num, ldpc_alpha_shift;
    int ldpc_mode;           /* LDPC_MODE_* */
    int ldpc_max_iter;
    int ldpc_early_stop;
    long ldpc_min_errors;
    long ldpc_min_bits;
    long ldpc_max_bits;
    long ldpc_agree_blocks;
    double ldpc_offset_db;   /* 精度点相对 double 瀑布的偏移 */
    double ldpc_ref_snr_db;  /* bler 模式：double 的 SNR10 */
} exp2_cfg;

typedef struct {
    double snr_db;           /* 10log10(Σref² / Σerr²) */
    double evm_rms;          /* sqrt(Σerr² / Σref²) */
    double over2e3_frac;     /* |err| > 2e-3·max(|ref|, 1e-3·rms_ref) */
    double over2e3_strict;   /* |err| > 2e-3·|ref|（只报告，不判定） */
    double median_rel;
    double p99_rel;
    double max_rel;          /* 与 over2e3 同分母（近零点的相对误差被 floor 限住） */
    double nmse;             /* demap: Σ(g-v)² / Σv²（de-scale 后） */
    double bit_agree_ref;    /* demap: 硬判 vs double 参考 */
    double bit_agree_true;   /* demap: 硬判 vs 发送 bit */
    double sat_frac;         /* demap: 存储位宽饱和 / LLR 数 */
    double clip_frac;        /* demap: 显式 clip / LLR 数 */
    long sat_cnt;
    long clip_cnt;
    long nsamp;              /* 推入 relstat/llr 的标量数 */
    long nbits;
    double elapsed_s;
    /* ldpc (S2) */
    long blocks, block_errors;
    long info_bits, code_bits;
    long info_errors, code_errors;
    double bler, bler_ci95;
    double ber_info, ber_code;
    double iters_mean;       /* 早停 cell：首次成功迭代；否则 = max_iter */
    long iters_sum;
    double snr10_db;         /* calib/bler: 找到的 BLER=10% SNR */
    double snr30_db;         /* calib: BLER=30% SNR（瀑布下沿精度点） */
    double snr03_db;         /* calib: BLER=3% SNR（瀑布上沿精度点） */
    double delta_snr_db;     /* bler: 目标格式 SNR10 - double SNR10 */
    double ref_snr_db;
    double ref_bler;         /* 目标 cell 内同样本 double 子样本 BLER */
    long ref_blocks, ref_errors;
    long agree_bits, agree_samples;
    long msg_sat_cnt, msg_samples;
    long llr_sat_cnt, llr_clip_cnt, llr_samples;
    int pass_ok;             /* ldpc 模式内部判定用 */
} exp2_res;

/* ---- 确定性 RNG：PCG32 + Box-Muller（与既有 type_exp 同源） ---- */
typedef struct { uint64_t state, inc; } exp2_rng;

void exp2_rng_init(exp2_rng *r, uint64_t seed);
uint32_t exp2_rng_u32(exp2_rng *r);
double exp2_rng_u01(exp2_rng *r);
double exp2_rng_gauss(exp2_rng *r);

/* ---- 相对误差统计（存储 |ref| 与 |err|，结束后统一算 floor/分位数） ---- */
typedef struct {
    float *refabs;
    float *err;
    size_t n, cap;
    double sig_pow, err_pow;
    size_t over_strict;
} exp2_relstat;

void exp2_relstat_init(exp2_relstat *s);
void exp2_relstat_free(exp2_relstat *s);
void exp2_relstat_push(exp2_relstat *s, double ref, double got);
/* 把统计写进 res 的 snr/evm/over2e3_frac、median/p99/max；nsamp 累加。 */
void exp2_relstat_finish(exp2_relstat *s, exp2_res *r);

/* ---- double 复线性代数（参考实现/滤波器设计用） ---- */
int cx_solve(cx *A, cx *b, int n);                 /* 原地 Gauss-Jordan */
int cx_inv(const cx *A, cx *inv, int n);
void cx_matmul(const cx *A, const cx *B, cx *C, int n); /* C = A·B */

/* ---- 参数解析 / JSON / 判定 ---- */
int exp2_parse_args(int argc, char **argv, exp2_cfg *c, const char **out_path);
int exp2_judge(const exp2_cfg *c, const exp2_res *r, char *why, size_t whysz);
int exp2_write_json(const char *path, const exp2_cfg *c, const exp2_res *r,
                    int pass, const char *why);
const char *exp2_corr_name(int corr);
const char *exp2_arith_name(int arith);
const char *exp2_est_name(int est);
const char *exp2_chan_name(int chan);
const char *exp2_doppler_name(int d);

/* ---- 各算子（彼此独立，可并行进程） ---- */
int exp2_run_mmse(const exp2_cfg *c, exp2_res *r);
int exp2_run_demap(const exp2_cfg *c, exp2_res *r);
int exp2_run_fft(const exp2_cfg *c, exp2_res *r);
int exp2_run_channel(const exp2_cfg *c, exp2_res *r);
int exp2_run_ldpc(const exp2_cfg *c, exp2_res *r);

#endif /* WL_TYPE_EXP2_H */
