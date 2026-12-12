/* exp_viterbi.c —— Viterbi 判决级精度实验（契约 C-EXPIO@1）
 *
 * 算法：K=7、码率 1/2 卷积码（生成多项式 0x5B/0x79，与 core/wl_phy_fixed.c
 * 的 fx_trellis/fx_conv_encode/fx_viterbi 一致），64 状态软判决 Viterbi；
 * 度量更新为 ACSU（加-比-选），每步对全状态度量做最小值归一化以防增长。
 *
 * 同一份 LLR 输入分别送入：
 *   - NT_DOUBLE 参考译码器（无量化）；
 *   - 目标类型译码器（LLR 与度量每步经 nt_* 舍入/饱和）。
 * 比较译码输出 bit 一致率与对真信息比特的 BER。
 *
 * 用法：exp_viterbi --dtype <NT_NAME> --n <FRAMES> [--snr <DB>]
 * 输出：metric bit_agree/ber/iters_mean 与 RESULT 行（Viterbi 无迭代，报 0）。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qtypes.h"

#define VT_STATES  64
#define VT_INFO    32
#define VT_TAIL    6
#define VT_NSTEP   (VT_INFO + VT_TAIL)
#define VT_PM_INIT (-30000.0)

typedef struct { uint64_t state, inc; } rng_t;

/* ---- 确定性 PCG32 + Box-Muller（与其他 exp 相同，固定种子） ---- */
static uint32_t rng_u32(rng_t *r)
{
    uint64_t old = r->state;
    uint32_t x, rot;

    r->state = old * 6364136223846793005ULL + r->inc;
    x = (uint32_t)(((old >> 18) ^ old) >> 27);
    rot = (uint32_t)(old >> 59);
    return (x >> rot) | (x << ((-rot) & 31));
}

static double rng_u01(rng_t *r)
{
    return (double)(rng_u32(r) >> 8) * (1.0 / 16777216.0);
}

static void rng_init(rng_t *r, uint64_t seed)
{
    r->state = 0u;
    r->inc = (seed << 1) | 1u;
    rng_u32(r);
    r->state += seed;
    rng_u32(r);
}

static double rng_gauss(rng_t *r)
{
    double u1 = rng_u01(r);
    double u2 = rng_u01(r);

    if (u1 <= 1e-12) u1 = 1e-12;
    return sqrt(-2.0 * log(u1)) * cos(2.0 * NT_PI * u2);
}

static int parse_dtype(const char *name, nt_kind *k)
{
    static const struct { const char *n; nt_kind k; } tab[] = {
        { "double", NT_DOUBLE }, { "f32", NT_F32 }, { "bf16", NT_BF16 },
        { "f16", NT_F16 }, { "q8", NT_Q32_8 }, { "q10", NT_Q32_10 },
        { "q12", NT_Q32_12 }, { "q14", NT_Q32_14 }, { "q16", NT_Q32_16 },
        { "q18", NT_Q64_18 }, { "q20", NT_Q64_20 }, { "q24", NT_Q64_24 },
        { "bfp16", NT_BFP16 },
    };
    size_t i;

    for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        if (strcmp(name, tab[i].n) == 0) {
            *k = tab[i].k;
            return 0;
        }
    }
    return -1;
}

/* ---- trellis：输出位与非奇状态号（与 fx_trellis 生成式一致） ---- */
static uint8_t g_o0[VT_STATES][2], g_o1[VT_STATES][2], g_nx[VT_STATES][2];

static void vt_trellis(void)
{
    int st, b;

    for (st = 0; st < VT_STATES; st++) {
        for (b = 0; b < 2; b++) {
            uint32_t reg = ((uint32_t)b << 6) | (uint32_t)st;
            uint32_t p0 = reg & 0x5Bu;
            uint32_t p1 = reg & 0x79u;
            uint32_t v0 = 0, v1 = 0;
            int i;

            for (i = 0; i < 7; i++) {
                v0 ^= (p0 >> i) & 1u;
                v1 ^= (p1 >> i) & 1u;
            }
            g_o0[st][b] = (uint8_t)v0;
            g_o1[st][b] = (uint8_t)v1;
            g_nx[st][b] = (uint8_t)(((b << 5) | (st >> 1)) & 63);
        }
    }
}

static void vt_encode(const uint8_t *in, uint8_t *out)
{
    int st = 0, i, m = 0;

    for (i = 0; i < VT_NSTEP; i++) {
        int b = i < VT_INFO ? (in[i] & 1) : 0;

        out[m++] = g_o0[st][b];
        out[m++] = g_o1[st][b];
        st = g_nx[st][b];
    }
}

/* 分支度量：输出位 1 取 -l，输出位 0 取 +l（每步 nt_* 舍入）。 */
static double vt_add_branch(nt_kind k, double m, double l, int obit)
{
    return obit ? nt_sub(k, m, l) : nt_add(k, m, l);
}

/* ---- 软判决 Viterbi；NT_DOUBLE 即无量化参考基线 ---- */
static void vt_decode(nt_kind k, const double *llr, uint8_t *out)
{
    double pm[VT_STATES], npm[VT_STATES];
    int val[VT_STATES], nval[VT_STATES];
    uint64_t dec[VT_NSTEP];
    int t, st;

    for (t = 0; t < VT_NSTEP; t++)
        dec[t] = 0;
    for (st = 0; st < VT_STATES; st++) {
        pm[st] = (st == 0) ? 0.0 : nt_cast(k, VT_PM_INIT);
        val[st] = (st == 0);
    }

    for (t = 0; t < VT_NSTEP; t++) {
        double l0 = nt_cast(k, llr[2 * t]);
        double l1 = nt_cast(k, llr[2 * t + 1]);
        double mn = 1e300;

        for (st = 0; st < VT_STATES; st++) {
            int b = (st >> 5) & 1;
            int p0 = (st & 31) << 1;
            int p1 = p0 | 1;
            int ok0 = val[p0], ok1 = val[p1];
            double m0 = 0.0, m1 = 0.0;

            nval[st] = 0;
            if (ok0)
                m0 = vt_add_branch(k,
                                   vt_add_branch(k, pm[p0], l0, g_o0[p0][b]),
                                   l1, g_o1[p0][b]);
            if (ok1)
                m1 = vt_add_branch(k,
                                   vt_add_branch(k, pm[p1], l0, g_o0[p1][b]),
                                   l1, g_o1[p1][b]);
            if (ok0 && ok1) {
                if (m1 > m0) {
                    npm[st] = m1;
                    dec[t] |= (uint64_t)1 << st;
                } else {
                    npm[st] = m0;
                }
                nval[st] = 1;
            } else if (ok0 || ok1) {
                npm[st] = ok0 ? m0 : m1;
                if (ok1)
                    dec[t] |= (uint64_t)1 << st;
                nval[st] = 1;
            } else {
                npm[st] = nt_cast(k, 0.0);
            }
        }

        /* ACSU 归一化：减去最小有效度量，避免定点量随长度增长而饱和 */
        for (st = 0; st < VT_STATES; st++)
            if (nval[st] && npm[st] < mn) mn = npm[st];
        if (mn < 1e299)
            for (st = 0; st < VT_STATES; st++)
                if (nval[st])
                    npm[st] = nt_sub(k, npm[st], mn);

        for (st = 0; st < VT_STATES; st++) {
            pm[st] = npm[st];
            val[st] = nval[st];
        }
    }

    {
        int cur = 0;

        for (t = VT_NSTEP - 1; t >= 0; t--) {
            int bit = (cur >> 5) & 1;
            int prev = ((cur & 31) << 1) | (int)((dec[t] >> cur) & 1u);

            out[t] = (uint8_t)bit;
            cur = prev;
        }
    }
}

/* ---- 信道：BPSK + AWGN，LLR = 2y/σ²（每样本 SNR = 1/σ²） ---- */
static double vt_chan_llr(rng_t *r, double snr_db, int bit)
{
    double sigma2 = pow(10.0, -snr_db / 10.0);
    double sigma = sqrt(sigma2);
    double x = bit ? -1.0 : 1.0;
    double y = x + sigma * rng_gauss(r);
    double l = 2.0 * y / sigma2;

    if (l > 32000.0) l = 32000.0;
    if (l < -32000.0) l = -32000.0;
    return l;
}

int main(int argc, char **argv)
{
    const char *dname = "double";
    nt_kind kind;
    long n = 20000;
    double snr_db = 2.0;
    rng_t rng;
    long t;
    double agree = 0.0, err = 0.0;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dtype") == 0 && i + 1 < argc) {
            dname = argv[++i];
        } else if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
            n = atol(argv[++i]);
        } else if (strcmp(argv[i], "--snr") == 0 && i + 1 < argc) {
            snr_db = atof(argv[++i]);
        } else {
            fprintf(stderr, "usage: %s --dtype <NT_NAME> --n <FRAMES> [--snr <DB>]\n",
                    argv[0]);
            return 2;
        }
    }
    if (parse_dtype(dname, &kind) != 0) {
        fprintf(stderr, "unknown dtype: %s\n", dname);
        return 2;
    }
    if (n <= 0) {
        fprintf(stderr, "bad --n: %ld\n", n);
        return 2;
    }

    vt_trellis();
    rng_init(&rng, 12345u);
    for (t = 0; t < n; t++) {
        uint8_t info[VT_INFO];
        uint8_t coded[VT_NSTEP * 2];
        uint8_t ref_bits[VT_NSTEP], got_bits[VT_NSTEP];
        double llr[VT_NSTEP * 2];
        int b;

        for (b = 0; b < VT_INFO; b++)
            info[b] = (uint8_t)(rng_u32(&rng) & 1u);
        vt_encode(info, coded);
        for (b = 0; b < VT_NSTEP * 2; b++)
            llr[b] = vt_chan_llr(&rng, snr_db, coded[b]);

        vt_decode(NT_DOUBLE, llr, ref_bits);
        vt_decode(kind, llr, got_bits);

        for (b = 0; b < VT_INFO; b++) {
            agree += (ref_bits[b] == got_bits[b]) ? 1.0 : 0.0;
            err += (got_bits[b] != info[b]) ? 1.0 : 0.0;
        }
    }

    printf("metric bit_agree %.6f\n", agree / ((double)n * VT_INFO));
    printf("metric ber %.6f\n", err / ((double)n * VT_INFO));
    printf("metric iters_mean 0.000000\n");
    printf("RESULT op=viterbi dtype=%s\n", nt_name(kind));
    return 0;
}