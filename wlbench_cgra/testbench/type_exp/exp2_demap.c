/* exp2_demap.c —— 参数化 max-log demap LLR 精度实验
 *
 * QPSK/16QAM/64QAM/256QAM，Gray 映射，unit-power 星座；每轴独立算
 * max-log LLR：v = (min_{b=1} d² - min_{b=0} d²) / (sigma²/2)。
 * LLR 格式：i4llr/i6llr/i8llr（1 LSB = 1/scale）与 i16q14（Q14）。
 * 先乘 llr_scale 再按 llr_clip 限幅（物理单位），然后量化到存储字长；
 * 指标：NMSE（de-scale 后 vs double LLR）、硬判一致率（vs double / vs
 * 发送 bit）、存储饱和率与显式 clip 率。
 */
#include "exp2.h"

#include <time.h>
#include <string.h>

static int qam_mq(int qam)
{
    switch (qam) {
    case 4:   return 1;
    case 16:  return 2;
    case 64:  return 3;
    default:  return 4;
    }
}

static double qam_norm(int mq)
{
    double M = ldexp(1.0, mq);

    return sqrt(2.0 * (M * M - 1.0) / 3.0);
}

static double qam_level(int lv, int mq)
{
    double M = ldexp(1.0, mq);

    return (2.0 * lv - (M - 1.0)) / qam_norm(mq);
}

static int gray_bit(int lv, int mq, int b)
{
    int g = lv ^ (lv >> 1);

    return (g >> (mq - 1 - b)) & 1;
}

/* 目标格式量化：显式 scale/clip 后按存储字长舍入/饱和；返回 de-scale 的
 * 物理值（= q·2^-frac/scale）。 */
static double llr_quant(const it_fmt *f, double v, double scale, double clip,
                        uint64_t *sat, uint64_t *clipcnt, int *was_clipped)
{
    it_fmt qf = *f;
    double sv = v * scale, q;
    int64_t qi;
    int bits = it_bits(f->kind);

    *was_clipped = 0;
    if (clip > 0.0 && fabs(sv) > clip) {
        sv = sv < 0.0 ? -clip : clip;
        if (clipcnt) (*clipcnt)++;
        *was_clipped = 1;
    }
    if (it_is_fixed(f->kind)) {
        qf.llr_scale = 1.0;
        qf.llr_clip = 0.0;
        qi = it_quant_q(&qf, sv, sat, NULL);
        q = it_dequant_q(&qf, qi);
        /* i16q14 也是 LLR 容器：其 Q14 反量化已含 2^-14，scale 在外部。 */
        return q / scale;
    }
    /* 浮点（本实验未用） */
    (void)bits;
    return it_cast(f, sv, sat) / scale;
}

int exp2_run_demap(const exp2_cfg *c, exp2_res *r)
{
    clock_t t0 = clock();
    exp2_rng rng;
    uint64_t sat = 0, clip = 0;
    int mq = qam_mq(c->qam);
    int M = 1 << mq;
    double sigma2 = pow(10.0, -c->snr_db / 10.0);
    double inv = 2.0 / sigma2;          /* LLR = diff · 2/sigma² */
    double lvl[16];
    double sig = 0.0, err = 0.0;
    long nllr = 0, agree_ref = 0, agree_true = 0;
    int s, ax, b, lv;

    memset(r, 0, sizeof(*r));
    exp2_rng_init(&rng, c->seed);
    for (lv = 0; lv < M; lv++) lvl[lv] = qam_level(lv, mq);

    for (s = 0; s < c->n; s++) {
        int k[2];
        int bits[2][4];
        int txlv[2];
        double yv[2];

        for (ax = 0; ax < 2; ax++) {
            k[ax] = 0;
            for (b = 0; b < mq; b++) {
                int bit = (int)(exp2_rng_u32(&rng) & 1u);

                bits[ax][b] = bit;
                k[ax] = (k[ax] << 1) | bit;
            }
            txlv[ax] = k[ax] ^ (k[ax] >> 1);
            yv[ax] = lvl[txlv[ax]] +
                     exp2_rng_gauss(&rng) * sqrt(sigma2 / 2.0);
        }

        for (ax = 0; ax < 2; ax++) {
            for (b = 0; b < mq; b++) {
                double best0 = 1e300, best1 = 1e300, v, got;
                uint64_t lsat = 0, lclip = 0;
                int was_clipped;

                for (lv = 0; lv < M; lv++) {
                    double d = yv[ax] - lvl[lv];
                    double dd = d * d;

                    if (gray_bit(lv, mq, b) == 0) {
                        if (dd < best0) best0 = dd;
                    } else {
                        if (dd < best1) best1 = dd;
                    }
                }
                v = (best1 - best0) * inv;
                got = llr_quant(&c->fmt, v, c->llr_scale, c->llr_clip,
                                &lsat, &lclip, &was_clipped);
                sat += lsat;
                clip += lclip;
                (void)was_clipped;

                sig += v * v;
                err += (got - v) * (got - v);
                if ((v >= 0.0) == (got >= 0.0)) agree_ref++;
                if (((got >= 0.0) ? 0 : 1) == bits[ax][b]) agree_true++;
                nllr++;
            }
        }
    }

    r->nmse = sig > 0.0 ? err / sig : 0.0;
    r->snr_db = err > 0.0 ? 10.0 * log10(sig / err) : 300.0;
    r->evm_rms = sig > 0.0 ? sqrt(err / sig) : 0.0;
    r->bit_agree_ref = nllr ? (double)agree_ref / (double)nllr : 0.0;
    r->bit_agree_true = nllr ? (double)agree_true / (double)nllr : 0.0;
    r->sat_cnt = (long)sat;
    r->clip_cnt = (long)clip;
    r->sat_frac = nllr ? (double)sat / (double)nllr : 0.0;
    r->clip_frac = nllr ? (double)clip / (double)nllr : 0.0;
    r->nsamp = nllr;
    r->nbits = nllr;
    r->elapsed_s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    return 0;
}
