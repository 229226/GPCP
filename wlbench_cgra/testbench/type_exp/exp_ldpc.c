/* exp_ldpc.c —— LDPC 判决级精度实验（契约 C-EXPIO@1）
 *
 * 算法：QC-LDPC（BG2 式双对角核心 + 对角校验），Zc=8，8 行 × 16 列基矩阵，
 * 速率 1/2，块长 128。译码为归一化 min-sum（3/4 因子），flooding 调度，
 * 结构与 core/wl_ldpc.c 的 decode_flooding 一致。
 *
 * 同一份 LLR 输入分别送入：
 *   - NT_DOUBLE 参考译码器（无量化）；
 *   - 目标类型译码器（LLR 输入与 min-sum 内部量每步经 nt_* 舍入/饱和）。
 * 比较译码输出 bit 一致率、对真码字的 BER 与平均迭代次数。
 *
 * 用法：exp_ldpc --dtype <NT_NAME> --n <TRIALS> [--snr <DB>]
 * 输出：metric bit_agree/ber/iters_mean 与 RESULT 行。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "qtypes.h"

#define LDPC_ZC        8
#define LDPC_MB        8
#define LDPC_NB        16
#define LDPC_KB        8
#define LDPC_N         (LDPC_NB * LDPC_ZC)   /* 128 */
#define LDPC_M         (LDPC_MB * LDPC_ZC)   /* 64  */
#define LDPC_E_MAX     320
#define LDPC_MAX_ITER  30
#define LDPC_NORMAL    0.75                  /* 归一化 min-sum 因子 */

typedef struct { uint64_t state, inc; } rng_t;

/* ---- 确定性 PCG32 + Box-Muller（与 exp_mmse/exp_crc 相同，固定种子） ---- */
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

/* ---- 图构建：行 → 边，变量 → 边（-1 为零块） ---- */
static int16_t g_shift[LDPC_MB][LDPC_NB];
static int g_chk_start[LDPC_M + 1];
static int g_edge_var[LDPC_E_MAX];
static int g_var_start[LDPC_N + 1];
static int g_var_edge[LDPC_E_MAX];
static int g_e;

static void ldpc_build(void)
{
    static uint16_t cnt[LDPC_N];
    static uint16_t fill[LDPC_N];
    int r, c, i, e = 0, v;

    for (r = 0; r < LDPC_MB; r++)
        for (c = 0; c < LDPC_NB; c++)
            g_shift[r][c] = -1;
    for (r = 0; r < LDPC_MB; r++) {
        /* 每行 3 个信息块（列度均为 3），右侧为双对角校验结构 */
        int c0 = r, c1 = (r + 3) % LDPC_KB, c2 = (r + 5) % LDPC_KB;

        g_shift[r][c0] = (int16_t)((r * 5 + c0 * 7) % LDPC_ZC);
        g_shift[r][c1] = (int16_t)((r * 5 + c1 * 7 + 2) % LDPC_ZC);
        g_shift[r][c2] = (int16_t)((r * 5 + c2 * 7 + 5) % LDPC_ZC);
        if (r == 0)
            g_shift[r][LDPC_KB + 0] = 1;          /* p0 的移位 1 */
        else {
            g_shift[r][LDPC_KB + r - 1] = 0;
            g_shift[r][LDPC_KB + r] = 0;
        }
    }

    for (r = 0; r < LDPC_MB; r++) {
        for (i = 0; i < LDPC_ZC; i++) {
            int chk = r * LDPC_ZC + i;

            g_chk_start[chk] = e;
            for (c = 0; c < LDPC_NB; c++) {
                int sh = g_shift[r][c];

                if (sh < 0) continue;
                sh %= LDPC_ZC;
                g_edge_var[e++] = c * LDPC_ZC + ((i + sh) % LDPC_ZC);
            }
        }
    }
    g_chk_start[LDPC_M] = e;
    g_e = e;

    for (v = 0; v < LDPC_N; v++) cnt[v] = 0;
    for (e = 0; e < g_e; e++) cnt[g_edge_var[e]]++;
    g_var_start[0] = 0;
    for (v = 0; v < LDPC_N; v++) {
        g_var_start[v + 1] = g_var_start[v] + cnt[v];
        fill[v] = 0;
    }
    for (e = 0; e < g_e; e++) {
        int var = g_edge_var[e];

        g_var_edge[g_var_start[var] + fill[var]++] = e;
    }
}

/* ---- 编码：u_r = A_r·s，p0 由移位 1 求解，p_r = p_{r-1} ^ u_r ---- */
static void ldpc_encode(const uint8_t *info, uint8_t *cw)
{
    uint8_t u[LDPC_MB][LDPC_ZC];
    int r, c, i;

    for (i = 0; i < LDPC_KB * LDPC_ZC; i++)
        cw[i] = (uint8_t)(info[i] & 1u);
    for (i = LDPC_KB * LDPC_ZC; i < LDPC_N; i++)
        cw[i] = 0;

    for (r = 0; r < LDPC_MB; r++) {
        for (i = 0; i < LDPC_ZC; i++)
            u[r][i] = 0;
        for (c = 0; c < LDPC_KB; c++) {
            int sh = g_shift[r][c];

            if (sh < 0) continue;
            for (i = 0; i < LDPC_ZC; i++)
                u[r][i] ^= cw[c * LDPC_ZC + ((i + sh) % LDPC_ZC)];
        }
    }
    for (i = 0; i < LDPC_ZC; i++)
        cw[LDPC_KB * LDPC_ZC + (i + 1) % LDPC_ZC] = u[0][i];
    for (r = 1; r < LDPC_MB; r++)
        for (i = 0; i < LDPC_ZC; i++)
            cw[(LDPC_KB + r) * LDPC_ZC + i] =
                (uint8_t)(u[r][i] ^ cw[(LDPC_KB + r - 1) * LDPC_ZC + i]);
}

static int ldpc_syndrome_ok(const uint8_t *cw)
{
    int c, e;

    for (c = 0; c < LDPC_M; c++) {
        int par = 0;

        for (e = g_chk_start[c]; e < g_chk_start[c + 1]; e++)
            par ^= cw[g_edge_var[e]];
        if (par)
            return 0;
    }
    return 1;
}

/* ---- 归一化 min-sum 译码；NT_DOUBLE 即无量化参考基线 ---- */
static int ldpc_decode(nt_kind k, const double *llr_in, uint8_t *cw)
{
    double llr[LDPC_N], vsum[LDPC_N], c2v[LDPC_E_MAX], v2c[LDPC_E_MAX];
    int v, e, c, iter;

    for (v = 0; v < LDPC_N; v++)
        llr[v] = nt_cast(k, llr_in[v]);
    for (e = 0; e < g_e; e++)
        c2v[e] = nt_cast(k, 0.0);

    for (iter = 1; iter <= LDPC_MAX_ITER; iter++) {
        for (v = 0; v < LDPC_N; v++) {
            double t = llr[v];

            for (e = g_var_start[v]; e < g_var_start[v + 1]; e++)
                t = nt_add(k, t, c2v[g_var_edge[e]]);
            vsum[v] = t;
        }
        for (v = 0; v < LDPC_N; v++)
            for (e = g_var_start[v]; e < g_var_start[v + 1]; e++)
                v2c[g_var_edge[e]] = nt_sub(k, vsum[v], c2v[g_var_edge[e]]);
        for (c = 0; c < LDPC_M; c++) {
            double min1 = 1e30, min2 = 1e30;
            int idx1 = -1, sign = 1;

            for (e = g_chk_start[c]; e < g_chk_start[c + 1]; e++) {
                double x = v2c[e], a = fabs(x);

                if (x < 0.0) sign = -sign;
                if (a < min1) { min2 = min1; min1 = a; idx1 = e; }
                else if (a < min2) min2 = a;
            }
            for (e = g_chk_start[c]; e < g_chk_start[c + 1]; e++) {
                double a = (e == idx1) ? min2 : min1;
                double sgn = (double)(sign * (v2c[e] < 0.0 ? -1 : 1));

                c2v[e] = nt_mul(k, sgn, nt_mul(k, a, LDPC_NORMAL));
            }
        }
        for (v = 0; v < LDPC_N; v++) {
            double t = llr[v];

            for (e = g_var_start[v]; e < g_var_start[v + 1]; e++)
                t = nt_add(k, t, c2v[g_var_edge[e]]);
            cw[v] = (uint8_t)(t < 0.0);
        }
        if (ldpc_syndrome_ok(cw))
            return iter;
    }
    return LDPC_MAX_ITER;
}

/* ---- 信道：BPSK + AWGN，LLR = 2y/σ²（每样本 SNR = 1/σ²） ---- */
static double ldpc_chan_llr(rng_t *r, double snr_db, int bit)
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
    double snr_db = 3.5;
    rng_t rng;
    long t;
    double agree = 0.0, err = 0.0, iters = 0.0;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dtype") == 0 && i + 1 < argc) {
            dname = argv[++i];
        } else if (strcmp(argv[i], "--n") == 0 && i + 1 < argc) {
            n = atol(argv[++i]);
        } else if (strcmp(argv[i], "--snr") == 0 && i + 1 < argc) {
            snr_db = atof(argv[++i]);
        } else {
            fprintf(stderr, "usage: %s --dtype <NT_NAME> --n <TRIALS> [--snr <DB>]\n",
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

    ldpc_build();
    rng_init(&rng, 12345u);
    for (t = 0; t < n; t++) {
        uint8_t info[LDPC_KB * LDPC_ZC], cw_true[LDPC_N];
        uint8_t ref_bits[LDPC_N], got_bits[LDPC_N];
        double llr[LDPC_N];
        int v;

        for (v = 0; v < LDPC_KB * LDPC_ZC; v++)
            info[v] = (uint8_t)(rng_u32(&rng) & 1u);
        ldpc_encode(info, cw_true);
        for (v = 0; v < LDPC_N; v++)
            llr[v] = ldpc_chan_llr(&rng, snr_db, cw_true[v]);

        ldpc_decode(NT_DOUBLE, llr, ref_bits);
        iters += (double)ldpc_decode(kind, llr, got_bits);

        for (v = 0; v < LDPC_N; v++) {
            agree += (ref_bits[v] == got_bits[v]) ? 1.0 : 0.0;
            err += (got_bits[v] != cw_true[v]) ? 1.0 : 0.0;
        }
    }

    printf("metric bit_agree %.6f\n", agree / ((double)n * LDPC_N));
    printf("metric ber %.6f\n", err / ((double)n * LDPC_N));
    printf("metric iters_mean %.6f\n", iters / (double)n);
    printf("RESULT op=ldpc dtype=%s\n", nt_name(kind));
    return 0;
}