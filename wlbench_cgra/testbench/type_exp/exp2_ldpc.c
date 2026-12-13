/* exp2_ldpc.c —— S2 真实 5G NR LDPC 精度/BLER 实验（契约 C-EXP2@1）
 *
 * 码：TS 38.212 BG1/BG2（Table 5.3.2-2/-3），移位系数取 i_LS=0/1/2，
 *    覆盖 Zc ∈ {2,20,64,128,384}。编码用 4×4 双对角核心闭式解 + 对角
 *    校验回代（与 GPCP_RTL/tools/ldpc_nr.py 同一算法）；每进程首块校验
 *    H·c=0。速率匹配简化：首 2Zc 系统列打孔，circular buffer 从 k0=0
 *    取前缀 E=round(K/rate) 位（rv0，无 HARQ、无 bit interleaving、无
 *    filler/CB CRC/TB 分段）；K=Kb·Zc 固定（BG1 Kb=22，BG2 Kb=10）。
 *
 * 调制/信道：QPSK（±1/√2，Es=1）+ AWGN，或块衰落（每个码块一个
 *    CN(0,1) 复增益，接收端理想 CSI；TDL-C 只取"单位功率 Rayleigh 块
 *    衰落"这一统计简化，时延/多普勒不展开）。
 *
 * 译码：归一化 min-sum，layered（逐校验行、变量和立即更新），
 *    max_iter=30 且精度实验关闭早停；校准/扫描用早停加速。
 *    LLR 与内部消息共用同一真字长格式：i4/i6/i8 为整数 LLR（frac=0），
 *    i16q14 为 Q14（llr_scale 把物理 LLR 映射到 LSB）；VN 和用 int32，
 *    每次 v2c 与 CN 输出按格式位宽饱和，alpha 用整数乘移位（3/4、13/16），
 *    逐级计数饱和；显式 clip 计数来自 it_quant_q。double/f32 为参考。
 *
 * 指标：BLER/BER（信息位与发送码位）、平均迭代、固定 SNR 下与 double
 *    同样本译码的 info bit agree、BLER=10% 的 ΔSNR；Monte Carlo 停止
 *    条件：≥min_errors 个块错误且 ≥min_bits 信息位，或达到 max_bits。
 */
#include "exp2.h"
#include "exp2_ldpc_tables.h"

#include <float.h>
#include <string.h>
#include <time.h>

#define LDPC_PUNCT 2
#define LDPC_MAXD 32
#define LDPC_TRIAL_ERR 60
#define LDPC_TRIAL_BLOCKS 200
#define LDPC_TRIAL_BITS 4000000L

/* 38.212 Table 5.3.2-1 */
static const int ldpc_ils_sets[8][8] = {
    { 2, 4, 8, 16, 32, 64, 128, 256 },
    { 3, 6, 12, 24, 48, 96, 192, 384 },
    { 5, 10, 20, 40, 80, 160, 320, 0 },
    { 7, 14, 28, 56, 112, 224, 0, 0 },
    { 9, 18, 36, 72, 144, 288, 0, 0 },
    { 11, 22, 44, 88, 176, 352, 0, 0 },
    { 13, 26, 52, 104, 208, 0, 0, 0 },
    { 15, 30, 60, 120, 240, 0, 0, 0 },
};

typedef struct {
    int bg, zc, ils;
    int rows, cols, kb;
    int m, n;
    long edges;
    uint32_t *chk_start;   /* m + 1 */
    uint32_t *edge_var;    /* edges */
    const int16_t *shift;  /* rows*cols, -1 = zero block */
    uint16_t nonzero;
} ldpc_graph;

static int ldpc_zc_to_ils(int zc)
{
    int i, j;

    for (i = 0; i < 8; i++)
        for (j = 0; j < 8; j++)
            if (ldpc_ils_sets[i][j] == zc) return i;
    return -1;
}

static void ldpc_graph_free(ldpc_graph *g)
{
    free(g->chk_start);
    free(g->edge_var);
    memset(g, 0, sizeof(*g));
}

static int ldpc_graph_init(ldpc_graph *g, int bg, int zc)
{
    int rows, cols, kb, r, c, i;
    uint32_t e = 0;

    memset(g, 0, sizeof(*g));
    if (bg != 1 && bg != 2) return -1;
    if (bg == 1) {
        rows = EXP2_BG1_ROWS;
        cols = EXP2_BG1_COLS;
        kb = EXP2_BG1_KB;
    } else {
        rows = EXP2_BG2_ROWS;
        cols = EXP2_BG2_COLS;
        kb = EXP2_BG2_KB;
    }
    g->ils = ldpc_zc_to_ils(zc);
    if (g->ils < 0 || g->ils >= EXP2_LDPC_ILS_COUNT) return -1;
    g->bg = bg;
    g->zc = zc;
    g->rows = rows;
    g->cols = cols;
    g->kb = kb;
    g->m = rows * zc;
    g->n = cols * zc;
    g->shift = bg == 1 ? exp2_bg1_shift[g->ils] : exp2_bg2_shift[g->ils];
    g->nonzero = bg == 1 ? exp2_bg1_nonzero[g->ils] : exp2_bg2_nonzero[g->ils];
    g->edges = (long)g->nonzero * zc;
    g->chk_start = (uint32_t *)calloc((size_t)g->m + 1, sizeof(uint32_t));
    g->edge_var = (uint32_t *)malloc((size_t)g->edges * sizeof(uint32_t));
    if (!g->chk_start || !g->edge_var) {
        ldpc_graph_free(g);
        return -1;
    }
    for (r = 0; r < rows; r++) {
        for (i = 0; i < zc; i++) {
            int chk = r * zc + i;

            g->chk_start[chk] = e;
            for (c = 0; c < cols; c++) {
                int v = g->shift[r * cols + c];

                if (v < 0) continue;
                g->edge_var[e++] = (uint32_t)(c * zc + (i + v % zc) % zc);
            }
        }
    }
    g->chk_start[g->m] = e;
    return e == (uint32_t)g->edges ? 0 : -1;
}

/* ---------------------------------------------------------------- 编码 */

static void acc_info(const ldpc_graph *g, const uint8_t *cw, int r,
                     int upto_cols, uint8_t *acc)
{
    int c, i;

    for (i = 0; i < g->zc; i++) acc[i] = 0;
    for (c = 0; c < upto_cols; c++) {
        int v = g->shift[r * g->cols + c];
        int sh, base;

        if (v < 0) continue;
        sh = v % g->zc;
        base = c * g->zc;
        for (i = 0; i < g->zc; i++)
            acc[i] ^= cw[base + (i + sh) % g->zc];
    }
}

static int ldpc_encode(const ldpc_graph *g, const uint8_t *info, uint8_t *cw)
{
    int k = g->kb * g->zc;
    int i, r, c;
    uint8_t acc[384], u[384], t0[384], t1[384], t2[384], t3[384];
    int a, b, rb;

    memset(cw, 0, (size_t)g->n);
    memcpy(cw, info, (size_t)k);

    {
        int16_t core[4][4];
        int nz;

        for (r = 0; r < 4; r++)
            for (c = 0; c < 4; c++)
                core[r][c] = g->shift[r * g->cols + g->kb + c];
        if (core[0][0] < 0) return -1;
        a = core[0][0] % g->zc;
        rb = -1;
        for (r = 1; r <= 2; r++) {
            nz = 0;
            for (c = 0; c < 4; c++)
                if (core[r][c] >= 0) nz++;
            if (core[r][0] >= 0 && nz >= 3) {
                rb = r;
                break;
            }
        }
        if (rb < 0 || core[rb][0] < 0) return -1;
        b = core[rb][0] % g->zc;
    }
    acc_info(g, cw, 0, g->kb, t0);
    acc_info(g, cw, 1, g->kb, t1);
    acc_info(g, cw, 2, g->kb, t2);
    acc_info(g, cw, 3, g->kb, t3);
    for (i = 0; i < g->zc; i++)
        u[i] = (uint8_t)(t0[i] ^ t1[i] ^ t2[i] ^ t3[i]);
    for (i = 0; i < g->zc; i++)
        cw[(g->kb + 0) * g->zc + i] = u[(i - b + g->zc) % g->zc];
    for (i = 0; i < g->zc; i++) {
        int p0 = cw[(g->kb + 0) * g->zc + (i + a) % g->zc];

        cw[(g->kb + 1) * g->zc + i] = (uint8_t)(t0[i] ^ p0);
        cw[(g->kb + 3) * g->zc + i] = (uint8_t)(t3[i] ^ p0);
    }
    for (i = 0; i < g->zc; i++) {
        int p0b = cw[(g->kb + 0) * g->zc + (i + b) % g->zc];
        int p1 = cw[(g->kb + 1) * g->zc + i];

        cw[(g->kb + 2) * g->zc + i] =
            (uint8_t)(t1[i] ^ p1 ^ (rb == 1 ? p0b : 0));
    }
    for (r = 4; r < g->rows; r++) {
        int unknown = g->kb + r;

        if (unknown >= g->cols) return -1;
        if (g->shift[r * g->cols + unknown] < 0) return -1;
        acc_info(g, cw, r, g->kb, acc);
        for (c = g->kb; c < g->cols; c++) {
            int v = g->shift[r * g->cols + c];
            int sh, base;

            if (v < 0 || c == unknown) continue;
            if (c > unknown) return -1;
            sh = v % g->zc;
            base = c * g->zc;
            for (i = 0; i < g->zc; i++)
                acc[i] ^= cw[base + (i + sh) % g->zc];
        }
        {
            int sh = g->shift[r * g->cols + unknown] % g->zc;

            for (i = 0; i < g->zc; i++)
                cw[unknown * g->zc + i] = acc[(i - sh + g->zc) % g->zc];
        }
    }
    return 0;
}

static long ldpc_syndrome(const ldpc_graph *g, const uint8_t *bits)
{
    int chk;
    long w = 0;

    for (chk = 0; chk < g->m; chk++) {
        uint32_t e = g->chk_start[chk], e1 = g->chk_start[chk + 1];
        int par = 0;

        for (; e < e1; e++) par ^= bits[g->edge_var[e]];
        w += par;
    }
    return w;
}

/* ------------------------------------------------------------ 定点消息 */

static int32_t ldpc_msg_sat(int64_t v, int bits, long *sat)
{
    int64_t hi = ((int64_t)1 << (bits - 1)) - 1;
    int64_t lo = -((int64_t)1 << (bits - 1));

    if (v > hi) {
        (*sat)++;
        return (int32_t)hi;
    }
    if (v < lo) {
        (*sat)++;
        return (int32_t)lo;
    }
    return (int32_t)v;
}

/* --------------------------------------------------------- layered 译码 */

static void ldpc_decode_fixed(const ldpc_graph *g, const int32_t *chan,
                              int bits, int alpha_num, int alpha_shift,
                              it_round rnd, int max_iter, int early_stop,
                              uint8_t *bits_out, long *msg_sat,
                              long *first_ok_iter)
{
    int32_t *c2v = (int32_t *)calloc((size_t)g->edges, sizeof(int32_t));
    int32_t *vsum = (int32_t *)malloc((size_t)g->n * sizeof(int32_t));
    int chk, iter, v;

    if (!c2v || !vsum) {
        fprintf(stderr, "ldpc: oom\n");
        exit(2);
    }
    for (v = 0; v < g->n; v++) vsum[v] = chan[v];
    if (first_ok_iter) *first_ok_iter = 0;
    for (iter = 1; iter <= max_iter; iter++) {
        for (chk = 0; chk < g->m; chk++) {
            uint32_t e0 = g->chk_start[chk], e1 = g->chk_start[chk + 1];
            uint32_t e;
            int32_t v2c[LDPC_MAXD];
            int32_t min1 = INT32_MAX, min2 = INT32_MAX;
            int idx1 = -1, sign = 0, k = 0, n = (int)(e1 - e0), j;

            for (e = e0; e < e1; e++, k++) {
                int var = (int)g->edge_var[e];
                int32_t q = ldpc_msg_sat((int64_t)vsum[var] - c2v[e], bits,
                                         msg_sat);
                int32_t a;

                v2c[k] = q;
                if (q < 0) sign ^= 1;
                a = q < 0 ? -q : q;
                if (a < min1) {
                    min2 = min1;
                    min1 = a;
                    idx1 = k;
                } else if (a < min2) {
                    min2 = a;
                }
            }
            for (j = 0; j < n; j++) {
                int var;
                int64_t mag, out;
                int32_t msg, delta;

                e = e0 + (uint32_t)j;
                var = (int)g->edge_var[e];
                mag = (j == idx1) ? min2 : min1;
                out = it_rshift(mag * alpha_num, alpha_shift, rnd);
                if ((sign ^ (v2c[j] < 0)) != 0) out = -out;
                msg = ldpc_msg_sat(out, bits, msg_sat);
                delta = msg - c2v[e];
                vsum[var] += delta;
                c2v[e] = msg;
            }
        }
        if (early_stop || first_ok_iter) {
            int ok = 1;

            for (v = 0; v < g->n; v++) bits_out[v] = vsum[v] < 0;
            for (chk = 0; chk < g->m && ok; chk++) {
                uint32_t e = g->chk_start[chk], e1 = g->chk_start[chk + 1];
                int par = 0;

                for (; e < e1; e++) par ^= bits_out[g->edge_var[e]];
                if (par) ok = 0;
            }
            if (ok) {
                if (first_ok_iter) *first_ok_iter = iter;
                if (early_stop) break;
            }
        }
    }
    for (v = 0; v < g->n; v++) bits_out[v] = vsum[v] < 0;
    free(c2v);
    free(vsum);
}

static void ldpc_decode_double(const ldpc_graph *g, const double *chan,
                               double alpha, int max_iter, int early_stop,
                               uint8_t *bits_out, long *first_ok_iter)
{
    double *c2v = (double *)calloc((size_t)g->edges, sizeof(double));
    double *vsum = (double *)malloc((size_t)g->n * sizeof(double));
    int chk, iter, v;

    if (!c2v || !vsum) {
        fprintf(stderr, "ldpc: oom\n");
        exit(2);
    }
    for (v = 0; v < g->n; v++) vsum[v] = chan[v];
    if (first_ok_iter) *first_ok_iter = 0;
    for (iter = 1; iter <= max_iter; iter++) {
        for (chk = 0; chk < g->m; chk++) {
            uint32_t e0 = g->chk_start[chk], e1 = g->chk_start[chk + 1];
            uint32_t e;
            double v2c[LDPC_MAXD];
            double min1 = DBL_MAX, min2 = DBL_MAX;
            int idx1 = -1, sign = 0, k = 0, n = (int)(e1 - e0), j;

            for (e = e0; e < e1; e++, k++) {
                int var = (int)g->edge_var[e];
                double x = vsum[var] - c2v[e];
                double a;

                v2c[k] = x;
                if (x < 0.0) sign ^= 1;
                a = fabs(x);
                if (a < min1) {
                    min2 = min1;
                    min1 = a;
                    idx1 = k;
                } else if (a < min2) {
                    min2 = a;
                }
            }
            for (j = 0; j < n; j++) {
                int var;
                double mag, msg;
                uint32_t ee = e0 + (uint32_t)j;

                var = (int)g->edge_var[ee];
                mag = (j == idx1) ? min2 : min1;
                msg = alpha * mag;
                if (sign ^ (v2c[j] < 0.0)) msg = -msg;
                vsum[var] += msg - c2v[ee];
                c2v[ee] = msg;
            }
        }
        if (early_stop || first_ok_iter) {
            int ok = 1;

            for (v = 0; v < g->n; v++) bits_out[v] = vsum[v] < 0.0;
            for (chk = 0; chk < g->m && ok; chk++) {
                uint32_t e = g->chk_start[chk], e1 = g->chk_start[chk + 1];
                int par = 0;

                for (; e < e1; e++) par ^= bits_out[g->edge_var[e]];
                if (par) ok = 0;
            }
            if (ok) {
                if (first_ok_iter) *first_ok_iter = iter;
                if (early_stop) break;
            }
        }
    }
    for (v = 0; v < g->n; v++) bits_out[v] = vsum[v] < 0.0;
    free(c2v);
    free(vsum);
}

static void ldpc_decode_f32(const ldpc_graph *g, const float *chan,
                            float alpha, int max_iter, int early_stop,
                            uint8_t *bits_out)
{
    float *c2v = (float *)calloc((size_t)g->edges, sizeof(float));
    float *vsum = (float *)malloc((size_t)g->n * sizeof(float));
    int chk, iter, v;

    if (!c2v || !vsum) {
        fprintf(stderr, "ldpc: oom\n");
        exit(2);
    }
    for (v = 0; v < g->n; v++) vsum[v] = chan[v];
    for (iter = 1; iter <= max_iter; iter++) {
        for (chk = 0; chk < g->m; chk++) {
            uint32_t e0 = g->chk_start[chk], e1 = g->chk_start[chk + 1];
            uint32_t e;
            float v2c[LDPC_MAXD];
            float min1 = FLT_MAX, min2 = FLT_MAX;
            int idx1 = -1, sign = 0, k = 0, n = (int)(e1 - e0), j;

            for (e = e0; e < e1; e++, k++) {
                int var = (int)g->edge_var[e];
                float x = vsum[var] - c2v[e];
                float a;

                v2c[k] = x;
                if (x < 0.0f) sign ^= 1;
                a = fabsf(x);
                if (a < min1) {
                    min2 = min1;
                    min1 = a;
                    idx1 = k;
                } else if (a < min2) {
                    min2 = a;
                }
            }
            for (j = 0; j < n; j++) {
                int var;
                float mag, msg;
                uint32_t ee = e0 + (uint32_t)j;

                var = (int)g->edge_var[ee];
                mag = (j == idx1) ? min2 : min1;
                msg = alpha * mag;
                if (sign ^ (v2c[j] < 0.0f)) msg = -msg;
                vsum[var] += msg - c2v[ee];
                c2v[ee] = msg;
            }
        }
        if (early_stop) {
            int ok = 1;

            for (v = 0; v < g->n; v++) bits_out[v] = vsum[v] < 0.0f;
            for (chk = 0; chk < g->m && ok; chk++) {
                uint32_t e = g->chk_start[chk], e1 = g->chk_start[chk + 1];
                int par = 0;

                for (; e < e1; e++) par ^= bits_out[g->edge_var[e]];
                if (par) ok = 0;
            }
            if (ok) break;
        }
    }
    for (v = 0; v < g->n; v++) bits_out[v] = vsum[v] < 0.0f;
    free(c2v);
    free(vsum);
}

/* ------------------------------------------------------------ 链路生成 */

typedef struct {
    ldpc_graph g;
    int K;
    long E;
    long n_avail;
    uint32_t *tx_var;
    double sigma2;
    int tdlc;
    it_fmt fmt;
    int fixed;
    int bits;
} ldpc_ctx;

static int ctx_init(ldpc_ctx *x, const exp2_cfg *c)
{
    double rate = c->ldpc_rate;

    memset(x, 0, sizeof(*x));
    if (ldpc_graph_init(&x->g, c->ldpc_bg, c->ldpc_zc) != 0) {
        fprintf(stderr, "ldpc: bad BG/Zc (%d/%d)\n", c->ldpc_bg, c->ldpc_zc);
        return -1;
    }
    x->K = x->g.kb * x->g.zc;
    x->n_avail = (long)(x->g.cols - LDPC_PUNCT) * x->g.zc;
    x->E = (long)floor((double)x->K / rate + 0.5);
    if (x->E > x->n_avail) x->E = x->n_avail;
    if (x->E < 2) x->E = 2;
    x->tx_var = (uint32_t *)malloc((size_t)x->E * sizeof(uint32_t));
    if (!x->tx_var) {
        ldpc_graph_free(&x->g);
        return -1;
    }
    {
        long k;

        for (k = 0; k < x->E; k++)
            x->tx_var[k] = (uint32_t)(LDPC_PUNCT * x->g.zc + k);
    }
    x->sigma2 = pow(10.0, -c->snr_db / 10.0);
    x->tdlc = c->ldpc_chan == 1;
    x->fmt = c->fmt;
    x->bits = it_bits(c->fmt.kind);
    x->fixed = it_is_llr(c->fmt.kind) || c->fmt.kind == IT_I16Q14;
    return 0;
}

static void ctx_free(ldpc_ctx *x)
{
    ldpc_graph_free(&x->g);
    free(x->tx_var);
    memset(x, 0, sizeof(*x));
}

static void gen_block(ldpc_ctx *x, exp2_rng *rng, uint8_t *info, uint8_t *cw,
                      double *llr)
{
    int i, k, v;
    cx h = cx_make(1.0, 0.0);
    double sigma2 = x->sigma2;

    for (i = 0; i < x->K; i++) info[i] = (uint8_t)(exp2_rng_u32(rng) & 1u);
    if (ldpc_encode(&x->g, info, cw) != 0) {
        fprintf(stderr, "ldpc: encode failed\n");
        exit(2);
    }
    if (x->tdlc) {
        double re = exp2_rng_gauss(rng), im = exp2_rng_gauss(rng);

        h = cx_make(re * 0.7071067811865476, im * 0.7071067811865476);
    }
    for (v = 0; v < x->g.n; v++) llr[v] = 0.0;
    for (k = 0; k < x->E; k += 2) {
        double sr = 0.7071067811865476, si = 0.7071067811865476;
        double nr, ni, yr, yi, proj_r, proj_i;
        long k2 = k + 1;
        int b0 = cw[x->tx_var[k]];
        int b1 = (k2 < x->E) ? cw[x->tx_var[k2]] : 0;

        sr *= (b0 ? -1.0 : 1.0);
        si *= (b1 ? -1.0 : 1.0);
        nr = exp2_rng_gauss(rng) * sqrt(sigma2 / 2.0);
        ni = exp2_rng_gauss(rng) * sqrt(sigma2 / 2.0);
        yr = h.re * sr - h.im * si + nr;
        yi = h.re * si + h.im * sr + ni;
        proj_r = h.re * yr + h.im * yi;   /* Re(conj(h)·y) */
        proj_i = h.re * yi - h.im * yr;   /* Im(conj(h)·y) */
        llr[x->tx_var[k]] = 2.0 * 1.4142135623730951 * proj_r / sigma2;
        if (k2 < x->E)
            llr[x->tx_var[k2]] = 2.0 * 1.4142135623730951 * proj_i / sigma2;
    }
}

static void decode_fixed_counts(const ldpc_ctx *x, const exp2_cfg *c,
                                const double *llr, uint8_t *bits_out,
                                long *msg_sat, long *first_ok,
                                long *llr_sat, long *llr_clip)
{
    int32_t *q = (int32_t *)malloc((size_t)x->g.n * sizeof(int32_t));
    uint64_t qs = 0, qc = 0;
    int v;

    if (!q) exit(2);
    for (v = 0; v < x->g.n; v++) {
        int64_t qv;

        if (x->fmt.kind == IT_I16Q14) {
            /* i16q14 在 ity pes 中是存储格式而非 LLR 类型，llr_scale 由
             * 本层显式施加（物理 LLR -> Q14 输入），再按存储 LSB clip。 */
            qv = it_quant_q(&x->fmt, llr[v] * x->fmt.llr_scale, &qs, NULL);
            if (x->fmt.llr_clip > 0.0) {
                int64_t lim = (int64_t)x->fmt.llr_clip;

                if (qv > lim) {
                    qv = lim;
                    qc++;
                } else if (qv < -lim) {
                    qv = -lim;
                    qc++;
                }
            }
        } else {
            qv = it_quant_q(&x->fmt, llr[v], &qs, &qc);
        }
        q[v] = (int32_t)qv;
    }
    ldpc_decode_fixed(&x->g, q, x->bits, c->ldpc_alpha_num,
                      c->ldpc_alpha_shift, c->fmt.rnd, c->ldpc_max_iter,
                      c->ldpc_early_stop, bits_out, msg_sat, first_ok);
    *llr_sat += (long)qs;
    *llr_clip += (long)qc;
    free(q);
}

static void decode_block_any(const ldpc_ctx *x, const exp2_cfg *c,
                             const double *llr, uint8_t *bits_out,
                             long *msg_sat, long *first_ok,
                             long *llr_sat, long *llr_clip)
{
    if (x->fixed) {
        decode_fixed_counts(x, c, llr, bits_out, msg_sat, first_ok,
                            llr_sat, llr_clip);
    } else if (c->fmt.kind == IT_F32) {
        float *fl = (float *)malloc((size_t)x->g.n * sizeof(float));
        int v;

        if (!fl) exit(2);
        for (v = 0; v < x->g.n; v++) fl[v] = (float)llr[v];
        ldpc_decode_f32(&x->g, fl, (float)c->ldpc_alpha, c->ldpc_max_iter,
                        c->ldpc_early_stop, bits_out);
        free(fl);
    } else {
        ldpc_decode_double(&x->g, llr, c->ldpc_alpha, c->ldpc_max_iter,
                           c->ldpc_early_stop, bits_out, first_ok);
    }
}

/* 小样本 BLER 探针（校准/二分用，double 早停）。 */
static double trial_bler(const exp2_cfg *c, double snr_db, long max_blocks,
                         long max_err, long max_bits, long *out_blocks,
                         long *out_err)
{
    exp2_cfg cc = *c;
    exp2_rng rng;
    ldpc_ctx x;
    uint8_t *info = NULL, *cw = NULL, *bits = NULL;
    double *llr = NULL;
    long b, err = 0, blocks = 0, bits_n = 0;

    cc.snr_db = snr_db;
    cc.ldpc_early_stop = 1;          /* 探针只用于定位瀑布，允许早停 */
    if (ctx_init(&x, &cc) != 0) return NAN;
    info = (uint8_t *)malloc((size_t)x.K);
    cw = (uint8_t *)malloc((size_t)x.g.n);
    bits = (uint8_t *)malloc((size_t)x.g.n);
    llr = (double *)malloc((size_t)x.g.n * sizeof(double));
    if (!info || !cw || !bits || !llr) exit(2);
    exp2_rng_init(&rng, c->seed);
    for (b = 0; b < max_blocks; b++) {
        long ie = 0, dummy = 0;
        int i;

        gen_block(&x, &rng, info, cw, llr);
        decode_block_any(&x, &cc, llr, bits, &dummy, NULL, &dummy, &dummy);
        for (i = 0; i < x.K; i++) ie += bits[i] != cw[i];
        err += ie != 0;
        blocks++;
        bits_n += x.K;
        if (err >= max_err || bits_n >= max_bits) break;
    }
    if (out_blocks) *out_blocks = blocks;
    if (out_err) *out_err = err;
    free(info);
    free(cw);
    free(bits);
    free(llr);
    ctx_free(&x);
    return blocks ? (double)err / (double)blocks : NAN;
}

/* 在 [lo,hi] 找 BLER 首次 ≤ target 的 SNR（粗扫 2 dB + 二分 0.1 dB）。 */
static double find_snr10(const exp2_cfg *c, double lo, double hi,
                         double target, int *found)
{
    double prev_s = lo, prev_b = 1.0;
    int i;
    long tb, te;

    *found = 0;
    for (i = 0; i < 40; i++) {
        double s = lo + 2.0 * i;
        double bl;
        int j;

        if (s > hi) break;
        bl = trial_bler(c, s, LDPC_TRIAL_BLOCKS, LDPC_TRIAL_ERR,
                        LDPC_TRIAL_BITS, &tb, &te);
        if (!isfinite(bl)) return NAN;
        if (bl <= target) {
            double a = prev_s, b = s;

            if (prev_b <= target) {
                *found = 1;
                return a;
            }
            for (j = 0; j < 14 && b - a > 0.1; j++) {
                double m = 0.5 * (a + b);
                double bm = trial_bler(c, m, 300, 80, 8000000L, &tb, &te);

                if (!isfinite(bm)) return NAN;
                if (bm > target) a = m;
                else b = m;
            }
            *found = 1;
            return 0.5 * (a + b);
        }
        prev_s = s;
        prev_b = bl;
    }
    return NAN;
}

static double wilson_ci95(double p, long n)
{
    double z = 1.959963984540054, den, half;

    if (n <= 0) return 0.0;
    den = 1.0 + z * z / n;
    half = z * sqrt(p * (1.0 - p) / n + z * z / (4.0 * n * n)) / den;
    return half;
}

/* --------------------------------------------------------------- 主入口 */

int exp2_run_ldpc(const exp2_cfg *c, exp2_res *r)
{
    clock_t t0 = clock();
    ldpc_ctx x;
    exp2_rng rng;
    long msg_sat = 0, llr_sat = 0, llr_clip = 0;
    long blocks = 0, blk_err = 0, info_bits = 0, code_bits = 0;
    long info_err = 0, code_err = 0;
    long agree_bits = 0, agree_samples = 0;
    long ref_err = 0, ref_blocks = 0;
    long iters_sum = 0;
    uint8_t *info = NULL, *cw = NULL, *bits = NULL, *ref_bits = NULL;
    double *llr = NULL;
    double snr_use = c->snr_db;
    int early = c->ldpc_early_stop;

    memset(r, 0, sizeof(*r));
    r->snr10_db = NAN;
    r->snr30_db = NAN;
    r->snr03_db = NAN;
    r->delta_snr_db = NAN;
    r->ref_bler = NAN;
    r->bler = NAN;
    r->ber_info = NAN;
    r->ber_code = NAN;
    r->bit_agree_ref = 1.0;
    r->ref_snr_db = c->ldpc_ref_snr_db;

    if (c->ldpc_mode == LDPC_MODE_CALIB) {
        int f30 = 0, f10 = 0, f03 = 0;
        double s30 = find_snr10(c, -8.0, 26.0, 0.30, &f30);
        double s10 = find_snr10(c, -8.0, 26.0, 0.10, &f10);
        double s03 = find_snr10(c, -8.0, 26.0, 0.03, &f03);

        r->snr30_db = f30 ? s30 : NAN;
        r->snr10_db = f10 ? s10 : NAN;
        r->snr03_db = f03 ? s03 : NAN;
        r->snr_db = r->snr10_db;
        r->pass_ok = f30 && f10 && f03;
        r->elapsed_s = (double)(clock() - t0) / CLOCKS_PER_SEC;
        return 0;
    }
    if (c->ldpc_mode == LDPC_MODE_BLER) {
        int found = 0;
        double lo = c->ldpc_ref_snr_db - 3.0;
        double hi = c->ldpc_ref_snr_db + 12.0;
        long tb = 0, te = 0;
        double bl = trial_bler(c, lo, 200, LDPC_TRIAL_ERR,
                               LDPC_TRIAL_BITS, &tb, &te);
        double s10;

        while (isfinite(bl) && bl <= 0.1 && lo > -12.0) {
            lo -= 2.0;
            bl = trial_bler(c, lo, 200, LDPC_TRIAL_ERR, LDPC_TRIAL_BITS,
                            &tb, &te);
        }
        s10 = find_snr10(c, lo, hi, 0.1, &found);
        if (!found && hi < 26.0)
            s10 = find_snr10(c, hi, 26.0, 0.1, &found);
        r->snr10_db = found ? s10 : NAN;
        r->delta_snr_db = found ? s10 - c->ldpc_ref_snr_db : NAN;
        r->ref_snr_db = c->ldpc_ref_snr_db;
        r->pass_ok = found != 0;
        if (!found) {
            r->snr_db = NAN;
            r->elapsed_s = (double)(clock() - t0) / CLOCKS_PER_SEC;
            return 0;
        }
        snr_use = s10;
    }

    {
        exp2_cfg cc = *c;

        cc.snr_db = snr_use;
        if (ctx_init(&x, &cc) != 0) return 2;
    }
    info = (uint8_t *)malloc((size_t)x.K);
    cw = (uint8_t *)malloc((size_t)x.g.n);
    bits = (uint8_t *)malloc((size_t)x.g.n);
    ref_bits = (uint8_t *)malloc((size_t)x.g.n);
    llr = (double *)malloc((size_t)x.g.n * sizeof(double));
    if (!info || !cw || !bits || !ref_bits || !llr) exit(2);
    exp2_rng_init(&rng, c->seed);

    for (;;) {
        long ie = 0, ce = 0, k;
        long first_ok = 0;
        int v, do_agree;

        gen_block(&x, &rng, info, cw, llr);
        if (blocks == 0 && ldpc_syndrome(&x.g, cw) != 0) {
            fprintf(stderr, "ldpc: encoder syndrome check failed\n");
            return 2;
        }
        decode_block_any(&x, c, llr, bits, &msg_sat, &first_ok,
                         &llr_sat, &llr_clip);
        iters_sum += (early && first_ok > 0) ? first_ok : c->ldpc_max_iter;
        for (v = 0; v < x.K; v++) ie += bits[v] != cw[v];
        for (k = 0; k < x.E; k++) ce += bits[x.tx_var[k]] != cw[x.tx_var[k]];
        blk_err += ie != 0;
        blocks++;
        info_err += ie;
        info_bits += x.K;
        code_err += ce;
        code_bits += x.E;

        do_agree = x.fixed && agree_samples < c->ldpc_agree_blocks * x.K;
        if (do_agree) {
            ldpc_decode_double(&x.g, llr, c->ldpc_alpha, c->ldpc_max_iter, 0,
                               ref_bits, NULL);
            for (v = 0; v < x.K; v++) agree_bits += bits[v] == ref_bits[v];
            agree_samples += x.K;
            {
                long re = 0;

                for (v = 0; v < x.K; v++) re += ref_bits[v] != cw[v];
                ref_err += re != 0;
                ref_blocks++;
            }
        }
        if (info_bits >= c->ldpc_max_bits) break;
        if (blocks >= c->n) break;
        if (blk_err >= c->ldpc_min_errors &&
            info_bits >= c->ldpc_min_bits) break;
    }

    r->snr_db = snr_use;
    r->blocks = blocks;
    r->block_errors = blk_err;
    r->info_bits = info_bits;
    r->code_bits = code_bits;
    r->info_errors = info_err;
    r->code_errors = code_err;
    r->bler = blocks ? (double)blk_err / (double)blocks : NAN;
    r->bler_ci95 = wilson_ci95(r->bler, blocks);
    r->ber_info = info_bits ? (double)info_err / (double)info_bits : NAN;
    r->ber_code = code_bits ? (double)code_err / (double)code_bits : NAN;
    r->iters_mean = blocks ? (double)iters_sum / (double)blocks : NAN;
    r->nbits = info_bits;
    r->bit_agree_ref = agree_samples
                            ? (double)agree_bits / (double)agree_samples
                            : 1.0;
    r->bit_agree_true = isfinite(r->ber_info) ? 1.0 - r->ber_info : NAN;
    r->agree_bits = agree_bits;
    r->agree_samples = agree_samples;
    r->ref_bler = ref_blocks ? (double)ref_err / (double)ref_blocks : NAN;
    r->ref_blocks = ref_blocks;
    r->ref_errors = ref_err;
    r->msg_sat_cnt = msg_sat;
    r->msg_samples = blocks * x.g.edges * c->ldpc_max_iter * 2;
    r->llr_sat_cnt = llr_sat;
    r->llr_clip_cnt = llr_clip;
    r->llr_samples = blocks * x.g.n;
    r->pass_ok = isfinite(r->bler) && isfinite(r->bit_agree_ref);
    if (c->ldpc_mode == LDPC_MODE_BLER)
        r->pass_ok = r->pass_ok && isfinite(r->delta_snr_db);
    r->elapsed_s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    free(info);
    free(cw);
    free(bits);
    free(ref_bits);
    free(llr);
    ctx_free(&x);
    return 0;
}
