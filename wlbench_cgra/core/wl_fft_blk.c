/* wl_fft_blk.c —— 8 点 DIF 蝶形块叶核 + host 侧 4096 点按块编排（契约 C-BLK@1）
 *
 * 叶核 wl_fft8_blk 只做 8 点就地 DIF 变换：索引 0..7 全为编译期常量、无循环、
 * 无 restrict、无 i32/i16 数组，可被 cgracc 判为 kernel。DIF 输出为 3 位反转序。
 *
 * 4096 点编排把 radix-2 DIF 的前 9 级（len=4096..16，大跨距蝶形与级间 twiddle）
 * 留在 host，末 3 级（len=8/4/2）恰好落在每个连续的 8 元素块内，交给叶核。
 * 全部 12 级做完后整体输出为 12 位反转序，再经一次位反转置换还原自然序，
 * 与参考实现 wl_phy_fft 的前向 DFT（e^{-j2πnk/N}）一致。
 */
#include "wl_cgra_blk.h"
#include "wl_math.h"

#define WL_FFT_BLK_N     4096
#define WL_FFT_BLK_HALF  (WL_FFT_BLK_N / 2)
#define WL_FFT8_C        0.70710678118654752440 /* sqrt(2)/2 */

/* T17: hw-loop 批量块数。>1 时用转置布局 + 硬件循环把每 run 的块数从 1 提到 K，
 * run 数 256 -> 256/K。默认 1 = 保持 T16 的 2 块/run 旧路径不变。 */
#ifndef WL_FFT_BATCH_K
#define WL_FFT_BATCH_K 1
#endif

/* 下沉叶核 stub 在混合构建下会破坏调用者的 callee-saved 寄存器（VP 侧 ABI 兼容性），
 * 故把数据基址放静态内存，每个 8 点块与位反转都从内存重取，避免 re/im 被踩坏。 */
static double *s_fre, *s_fim;

/* ================================================================ 叶核 */
__attribute__((noipa)) void wl_fft8_blk(double *re, double *im)
{
    double tr, ti;

    /* 第 1 级：len=8，跨距 4，twiddle W8^k (k=0..3) */
    tr = re[0] - re[4]; ti = im[0] - im[4];
    re[0] = re[0] + re[4]; im[0] = im[0] + im[4];
    re[4] = tr; im[4] = ti;

    tr = re[1] - re[5]; ti = im[1] - im[5];
    re[1] = re[1] + re[5]; im[1] = im[1] + im[5];
    re[5] = WL_FFT8_C * (tr + ti);
    im[5] = WL_FFT8_C * (ti - tr);

    tr = re[2] - re[6]; ti = im[2] - im[6];
    re[2] = re[2] + re[6]; im[2] = im[2] + im[6];
    re[6] = ti; im[6] = -tr;

    tr = re[3] - re[7]; ti = im[3] - im[7];
    re[3] = re[3] + re[7]; im[3] = im[3] + im[7];
    re[7] = WL_FFT8_C * (ti - tr);
    im[7] = -WL_FFT8_C * (tr + ti);

    /* 第 2 级：len=4，两个 4 点子块 {0..3}/{4..7}，twiddle W4^0 / W4^1 */
    tr = re[0] - re[2]; ti = im[0] - im[2];
    re[0] = re[0] + re[2]; im[0] = im[0] + im[2];
    re[2] = tr; im[2] = ti;

    tr = re[1] - re[3]; ti = im[1] - im[3];
    re[1] = re[1] + re[3]; im[1] = im[1] + im[3];
    re[3] = ti; im[3] = -tr;

    tr = re[4] - re[6]; ti = im[4] - im[6];
    re[4] = re[4] + re[6]; im[4] = im[4] + im[6];
    re[6] = tr; im[6] = ti;

    tr = re[5] - re[7]; ti = im[5] - im[7];
    re[5] = re[5] + re[7]; im[5] = im[5] + im[7];
    re[7] = ti; im[7] = -tr;

    /* 第 3 级：len=2，四个 2 点子块，twiddle = 1 */
    tr = re[0] - re[1]; ti = im[0] - im[1];
    re[0] = re[0] + re[1]; im[0] = im[0] + im[1];
    re[1] = tr; im[1] = ti;

    tr = re[2] - re[3]; ti = im[2] - im[3];
    re[2] = re[2] + re[3]; im[2] = im[2] + im[3];
    re[3] = tr; im[3] = ti;

    tr = re[4] - re[5]; ti = im[4] - im[5];
    re[4] = re[4] + re[5]; im[4] = im[4] + im[5];
    re[5] = tr; im[5] = ti;

    tr = re[6] - re[7]; ti = im[6] - im[7];
    re[6] = re[6] + re[7]; im[6] = im[6] + im[7];
    re[7] = tr; im[7] = ti;
}

/* ================================================================ 分段大 run 块核（T16）
 *
 * 一次 run 处理 2 个连续 8 点块（16 点），把末 3 级的 run 数从 512 降到 256。
 * （4 块/run 版本 cgracc 搜索 580s 不收敛，编译器可达上限是 2 块。）
 * 每级两个输出都乘 0.5（整体 ÷8），配合 host 侧每块 BFP（归一化到 ≤1）保持
 * 16 位 Q14 数据通路不溢出；host 侧再乘回 2^(e+3)。
 */
#define WL_BF(a, b, wr, wi) do { \
        double ur_ = re[(a)], ui_ = im[(a)]; \
        double vr_ = re[(b)], vi_ = im[(b)]; \
        double dr_ = (ur_ - vr_) * 0.5, di_ = (ui_ - vi_) * 0.5; \
        re[(a)] = (ur_ + vr_) * 0.5; im[(a)] = (ui_ + vi_) * 0.5; \
        re[(b)] = dr_ * (wr) - di_ * (wi); \
        im[(b)] = dr_ * (wi) + di_ * (wr); \
    } while (0)

/* 单个 8 点 DIF 块（len=8/4/2，twiddle 常量），输出为 3 位反转序。 */
#define WL_FFT8_BFP(o) do { \
        WL_BF((o) + 0, (o) + 4, 1.0, 0.0); \
        WL_BF((o) + 1, (o) + 5, WL_FFT8_C, -WL_FFT8_C); \
        WL_BF((o) + 2, (o) + 6, 0.0, -1.0); \
        WL_BF((o) + 3, (o) + 7, -WL_FFT8_C, -WL_FFT8_C); \
        WL_BF((o) + 0, (o) + 2, 1.0, 0.0); \
        WL_BF((o) + 1, (o) + 3, 0.0, -1.0); \
        WL_BF((o) + 4, (o) + 6, 1.0, 0.0); \
        WL_BF((o) + 5, (o) + 7, 0.0, -1.0); \
        WL_BF((o) + 0, (o) + 1, 1.0, 0.0); \
        WL_BF((o) + 2, (o) + 3, 1.0, 0.0); \
        WL_BF((o) + 4, (o) + 5, 1.0, 0.0); \
        WL_BF((o) + 6, (o) + 7, 1.0, 0.0); \
    } while (0)

__attribute__((noipa)) void wl_fft8x2_blk(double *re, double *im)
{
    WL_FFT8_BFP(0);
    WL_FFT8_BFP(8);
}

/* ================================================================ hw-loop 批量块核（T17）
 *
 * 一次 run 用硬件循环处理 K 个 16 点块。cgracc 的硬循环每条 ld/st 只按轮次
 * +1 字平移（C-LOOP-REG@1 的 imm[14]+loop_idx），因此数据必须转置存放：
 * 位置 c 的第 b 块元素放在 re[c*K + b]。host 侧 s_fft_batch_bfp 负责转置。
 *
 * #pragma clang loop unroll(disable)：前端固定 -O2 + 强制展开，常数次循环
 * 会被摊平；加此 pragma 后 clang 保留规范计数循环，cgracc 才能 lowering 成
 * 单轮微码 + trip_count=K（一个 run 跑 K 轮）。
 *
 * 数值路径与 wl_fft8x2_blk 逐位相同（仍是 8 点 DIF、twiddle 常量、每级 ×0.5），
 * 仅把两块二进制索引改成「指针=位置、下标=块」的转置形式。
 */
#if defined(WL_FFT_SINK) && WL_FFT_SINK && (WL_FFT_BATCH_K > 1)
#define WL_BRB(c) p##c[b]
#define WL_BIB(c) q##c[b]
#define WL_BBF(a, bb, wr, wi) do { \
        double ur_ = WL_BRB(a), ui_ = WL_BIB(a); \
        double vr_ = WL_BRB(bb), vi_ = WL_BIB(bb); \
        double dr_ = (ur_ - vr_) * 0.5, di_ = (ui_ - vi_) * 0.5; \
        WL_BRB(a) = (ur_ + vr_) * 0.5; WL_BIB(a) = (ui_ + vi_) * 0.5; \
        WL_BRB(bb) = dr_ * (wr) - di_ * (wi); \
        WL_BIB(bb) = dr_ * (wi) + di_ * (wr); \
    } while (0)

__attribute__((noipa)) void wl_fft_batch_blk(double *re, double *im)
{
    int b;
    double *p0  = re + 0  * WL_FFT_BATCH_K, *p1  = re + 1  * WL_FFT_BATCH_K;
    double *p2  = re + 2  * WL_FFT_BATCH_K, *p3  = re + 3  * WL_FFT_BATCH_K;
    double *p4  = re + 4  * WL_FFT_BATCH_K, *p5  = re + 5  * WL_FFT_BATCH_K;
    double *p6  = re + 6  * WL_FFT_BATCH_K, *p7  = re + 7  * WL_FFT_BATCH_K;
    double *p8  = re + 8  * WL_FFT_BATCH_K, *p9  = re + 9  * WL_FFT_BATCH_K;
    double *p10 = re + 10 * WL_FFT_BATCH_K, *p11 = re + 11 * WL_FFT_BATCH_K;
    double *p12 = re + 12 * WL_FFT_BATCH_K, *p13 = re + 13 * WL_FFT_BATCH_K;
    double *p14 = re + 14 * WL_FFT_BATCH_K, *p15 = re + 15 * WL_FFT_BATCH_K;
    double *q0  = im + 0  * WL_FFT_BATCH_K, *q1  = im + 1  * WL_FFT_BATCH_K;
    double *q2  = im + 2  * WL_FFT_BATCH_K, *q3  = im + 3  * WL_FFT_BATCH_K;
    double *q4  = im + 4  * WL_FFT_BATCH_K, *q5  = im + 5  * WL_FFT_BATCH_K;
    double *q6  = im + 6  * WL_FFT_BATCH_K, *q7  = im + 7  * WL_FFT_BATCH_K;
    double *q8  = im + 8  * WL_FFT_BATCH_K, *q9  = im + 9  * WL_FFT_BATCH_K;
    double *q10 = im + 10 * WL_FFT_BATCH_K, *q11 = im + 11 * WL_FFT_BATCH_K;
    double *q12 = im + 12 * WL_FFT_BATCH_K, *q13 = im + 13 * WL_FFT_BATCH_K;
    double *q14 = im + 14 * WL_FFT_BATCH_K, *q15 = im + 15 * WL_FFT_BATCH_K;

#pragma clang loop unroll(disable)
    for (b = 0; b < WL_FFT_BATCH_K; b++) {
        /* 子块 0..7 */
        WL_BBF(0, 4, 1.0, 0.0); WL_BBF(1, 5, WL_FFT8_C, -WL_FFT8_C);
        WL_BBF(2, 6, 0.0, -1.0); WL_BBF(3, 7, -WL_FFT8_C, -WL_FFT8_C);
        WL_BBF(0, 2, 1.0, 0.0); WL_BBF(1, 3, 0.0, -1.0);
        WL_BBF(4, 6, 1.0, 0.0); WL_BBF(5, 7, 0.0, -1.0);
        WL_BBF(0, 1, 1.0, 0.0); WL_BBF(2, 3, 1.0, 0.0);
        WL_BBF(4, 5, 1.0, 0.0); WL_BBF(6, 7, 1.0, 0.0);
        /* 子块 8..15 */
        WL_BBF(8, 12, 1.0, 0.0); WL_BBF(9, 13, WL_FFT8_C, -WL_FFT8_C);
        WL_BBF(10, 14, 0.0, -1.0); WL_BBF(11, 15, -WL_FFT8_C, -WL_FFT8_C);
        WL_BBF(8, 10, 1.0, 0.0); WL_BBF(9, 11, 0.0, -1.0);
        WL_BBF(12, 14, 1.0, 0.0); WL_BBF(13, 15, 0.0, -1.0);
        WL_BBF(8, 9, 1.0, 0.0); WL_BBF(10, 11, 1.0, 0.0);
        WL_BBF(12, 13, 1.0, 0.0); WL_BBF(14, 15, 1.0, 0.0);
    }
}
#undef WL_BRB
#undef WL_BIB
#undef WL_BBF
#endif /* FFT_SINK && WL_FFT_BATCH_K > 1 */

/* ================================================================ host 编排 */
static double s_tw_re[WL_FFT_BLK_HALF];
static double s_tw_im[WL_FFT_BLK_HALF];
static int    s_tw_ready = 0;

/* W_4096^k = cos(-2πk/4096) + j sin(-2πk/4096)，一次性建表后复用。 */
static void s_tw_init(void)
{
    int k;
    if (s_tw_ready) return;
    for (k = 0; k < WL_FFT_BLK_HALF; k++) {
        double s, c;
        wl_sin_cos(-2.0 * WL_PI * (double)k / (double)WL_FFT_BLK_N, &s, &c);
        s_tw_re[k] = c;
        s_tw_im[k] = s;
    }
    s_tw_ready = 1;
}

static int s_bitrev12(int x)
{
    int r = 0, b;
    for (b = 0; b < 12; b++) {
        r = (r << 1) | (x & 1);
        x >>= 1;
    }
    return r;
}

#if defined(WL_FFT_SINK) && WL_FFT_SINK
/* ---- 每 8 点块 BFP：归一化输入并把块核的整体 ÷8 还原 ---- */
static double s_bq_re[16], s_bq_im[16];

static double s_bq_pow2(int k)
{
    union { double d; uint64_t u; } c;
    c.u = (uint64_t)(1023 + k) << 52;
    return c.d;
}

/* m>0：返回 e 使 m·2^-e ∈ [0.5,1)；m≤0 返回 0。 */
static int s_bq_exp(double m)
{
    union { double d; uint64_t u; } c;
    int e;
    if (m <= 0.0) return 0;
    c.d = m;
    e = (int)((c.u >> 52) & 0x7FFu) - 1022;
    return e < 0 ? 0 : e;
}

static void s_fft8x2_bfp(int base)
{
    double g[2];
    int b, i;

    for (b = 0; b < 2; b++) {
        double m = 0.0, s;
        int e;
        for (i = 0; i < 8; i++) {
            double a = s_fre[base + b * 8 + i];
            double c = s_fim[base + b * 8 + i];
            if (a < 0.0) a = -a;
            if (c < 0.0) c = -c;
            if (a > m) m = a;
            if (c > m) m = c;
        }
        e = s_bq_exp(m);
        s = s_bq_pow2(-e);
        for (i = 0; i < 8; i++) {
            s_bq_re[b * 8 + i] = s_fre[base + b * 8 + i] * s;
            s_bq_im[b * 8 + i] = s_fim[base + b * 8 + i] * s;
        }
        g[b] = s_bq_pow2(e + 3);
    }
    wl_fft8x2_blk(s_bq_re, s_bq_im);
    for (b = 0; b < 2; b++)
        for (i = 0; i < 8; i++) {
            s_fre[base + b * 8 + i] = s_bq_re[b * 8 + i] * g[b];
            s_fim[base + b * 8 + i] = s_bq_im[b * 8 + i] * g[b];
        }
}

#if WL_FFT_BATCH_K > 1
/* 批量 BFP：把 base 起的 16*K 点按 8 点块归一化，转置写入 s_tp_*，
 * 一次 wl_fft_batch_blk 跑完 K 个 16 点块，再乘回每块 2^(e+3) 并还原布局。 */
static double s_tp_re[16 * WL_FFT_BATCH_K];
static double s_tp_im[16 * WL_FFT_BATCH_K];
static double s_tp_g[2 * WL_FFT_BATCH_K];

static void s_fft_batch_bfp(int base)
{
    int b, sb, i;

    for (b = 0; b < WL_FFT_BATCH_K; b++) {
        for (sb = 0; sb < 2; sb++) {
            int blk = b * 2 + sb;      /* 本 run 内的 8 点子块号 */
            double m = 0.0, s;
            int e;
            for (i = 0; i < 8; i++) {
                double a = s_fre[base + blk * 8 + i];
                double c = s_fim[base + blk * 8 + i];
                if (a < 0.0) a = -a;
                if (c < 0.0) c = -c;
                if (a > m) m = a;
                if (c > m) m = c;
            }
            e = s_bq_exp(m);
            s = s_bq_pow2(-e);
            for (i = 0; i < 8; i++) {
                int pos = sb * 8 + i;   /* 块内位置 0..15 */
                s_tp_re[pos * WL_FFT_BATCH_K + b] =
                    s_fre[base + blk * 8 + i] * s;
                s_tp_im[pos * WL_FFT_BATCH_K + b] =
                    s_fim[base + blk * 8 + i] * s;
            }
            s_tp_g[blk] = s_bq_pow2(e + 3);
        }
    }
    wl_fft_batch_blk(s_tp_re, s_tp_im);
    for (b = 0; b < WL_FFT_BATCH_K; b++)
        for (sb = 0; sb < 2; sb++) {
            int blk = b * 2 + sb;
            double g = s_tp_g[blk];
            for (i = 0; i < 8; i++) {
                int pos = sb * 8 + i;
                s_fre[base + blk * 8 + i] =
                    s_tp_re[pos * WL_FFT_BATCH_K + b] * g;
                s_fim[base + blk * 8 + i] =
                    s_tp_im[pos * WL_FFT_BATCH_K + b] * g;
            }
        }
}
#endif
#endif

/* ================================================================ 全段 16 点编排（T21）
 *
 * 4096 = 16³，用三点 radix-16 DIF 把全部 12 级都下沉到 16 点子核：
 *   len=4096（256 组，跨距 256）→ len=256（256 组，跨距 16）→ len=16（256 组，连续）
 * 每趟 256 个 16 点 DFT，合计 768 run/FFT。子核本体是 radix-2 DIF（每级 ×0.5，共 ÷16），
 * 输出为 4 位反转序；host 侧按位反转表还原自然序后再乘旋转因子 W_len^{k·t}。
 * 每 16 点组单独做 BFP 归一化到 [0.5,1)（允许放大），子核返回后乘回 2^(s+4)，
 * 保证 16 位 Q14 数据通路不溢出（与 T15/T16 的 BFP + 分级缩放同族）。
 * 三点做完输出为 16 进制数字反转序，一次自逆置换还原自然序。
 */
#if defined(WL_FFT_SINK) && WL_FFT_SINK >= 2
__attribute__((noipa)) void wl_fft16_blk(double *re, double *im)
{
    double ur, ui, vr, vi, dr, di;
    /* len=16 */
    ur = re[0]; ui = im[0]; vr = re[8]; vi = im[8];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[0] = (ur + vr) * 0.5; im[0] = (ui + vi) * 0.5;
    re[8] = dr * 1.0 - di * 0.0;
    im[8] = dr * 0.0 + di * 1.0;
    ur = re[1]; ui = im[1]; vr = re[9]; vi = im[9];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[1] = (ur + vr) * 0.5; im[1] = (ui + vi) * 0.5;
    re[9] = dr * 0.92387953251128674 - di * -0.38268343236508978;
    im[9] = dr * -0.38268343236508978 + di * 0.92387953251128674;
    ur = re[2]; ui = im[2]; vr = re[10]; vi = im[10];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[2] = (ur + vr) * 0.5; im[2] = (ui + vi) * 0.5;
    re[10] = dr * 0.70710678118654757 - di * -0.70710678118654746;
    im[10] = dr * -0.70710678118654746 + di * 0.70710678118654757;
    ur = re[3]; ui = im[3]; vr = re[11]; vi = im[11];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[3] = (ur + vr) * 0.5; im[3] = (ui + vi) * 0.5;
    re[11] = dr * 0.38268343236508984 - di * -0.92387953251128674;
    im[11] = dr * -0.92387953251128674 + di * 0.38268343236508984;
    ur = re[4]; ui = im[4]; vr = re[12]; vi = im[12];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[4] = (ur + vr) * 0.5; im[4] = (ui + vi) * 0.5;
    re[12] = dr * 6.123233995736766e-17 - di * -1.0;
    im[12] = dr * -1.0 + di * 6.123233995736766e-17;
    ur = re[5]; ui = im[5]; vr = re[13]; vi = im[13];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[5] = (ur + vr) * 0.5; im[5] = (ui + vi) * 0.5;
    re[13] = dr * -0.38268343236508973 - di * -0.92387953251128674;
    im[13] = dr * -0.92387953251128674 + di * -0.38268343236508973;
    ur = re[6]; ui = im[6]; vr = re[14]; vi = im[14];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[6] = (ur + vr) * 0.5; im[6] = (ui + vi) * 0.5;
    re[14] = dr * -0.70710678118654746 - di * -0.70710678118654757;
    im[14] = dr * -0.70710678118654757 + di * -0.70710678118654746;
    ur = re[7]; ui = im[7]; vr = re[15]; vi = im[15];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[7] = (ur + vr) * 0.5; im[7] = (ui + vi) * 0.5;
    re[15] = dr * -0.92387953251128674 - di * -0.38268343236508989;
    im[15] = dr * -0.38268343236508989 + di * -0.92387953251128674;
    /* len=8 */
    ur = re[0]; ui = im[0]; vr = re[4]; vi = im[4];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[0] = (ur + vr) * 0.5; im[0] = (ui + vi) * 0.5;
    re[4] = dr * 1.0 - di * 0.0;
    im[4] = dr * 0.0 + di * 1.0;
    ur = re[1]; ui = im[1]; vr = re[5]; vi = im[5];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[1] = (ur + vr) * 0.5; im[1] = (ui + vi) * 0.5;
    re[5] = dr * 0.70710678118654757 - di * -0.70710678118654746;
    im[5] = dr * -0.70710678118654746 + di * 0.70710678118654757;
    ur = re[2]; ui = im[2]; vr = re[6]; vi = im[6];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[2] = (ur + vr) * 0.5; im[2] = (ui + vi) * 0.5;
    re[6] = dr * 6.123233995736766e-17 - di * -1.0;
    im[6] = dr * -1.0 + di * 6.123233995736766e-17;
    ur = re[3]; ui = im[3]; vr = re[7]; vi = im[7];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[3] = (ur + vr) * 0.5; im[3] = (ui + vi) * 0.5;
    re[7] = dr * -0.70710678118654746 - di * -0.70710678118654757;
    im[7] = dr * -0.70710678118654757 + di * -0.70710678118654746;
    ur = re[8]; ui = im[8]; vr = re[12]; vi = im[12];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[8] = (ur + vr) * 0.5; im[8] = (ui + vi) * 0.5;
    re[12] = dr * 1.0 - di * 0.0;
    im[12] = dr * 0.0 + di * 1.0;
    ur = re[9]; ui = im[9]; vr = re[13]; vi = im[13];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[9] = (ur + vr) * 0.5; im[9] = (ui + vi) * 0.5;
    re[13] = dr * 0.70710678118654757 - di * -0.70710678118654746;
    im[13] = dr * -0.70710678118654746 + di * 0.70710678118654757;
    ur = re[10]; ui = im[10]; vr = re[14]; vi = im[14];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[10] = (ur + vr) * 0.5; im[10] = (ui + vi) * 0.5;
    re[14] = dr * 6.123233995736766e-17 - di * -1.0;
    im[14] = dr * -1.0 + di * 6.123233995736766e-17;
    ur = re[11]; ui = im[11]; vr = re[15]; vi = im[15];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[11] = (ur + vr) * 0.5; im[11] = (ui + vi) * 0.5;
    re[15] = dr * -0.70710678118654746 - di * -0.70710678118654757;
    im[15] = dr * -0.70710678118654757 + di * -0.70710678118654746;
    /* len=4 */
    ur = re[0]; ui = im[0]; vr = re[2]; vi = im[2];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[0] = (ur + vr) * 0.5; im[0] = (ui + vi) * 0.5;
    re[2] = dr * 1.0 - di * 0.0;
    im[2] = dr * 0.0 + di * 1.0;
    ur = re[1]; ui = im[1]; vr = re[3]; vi = im[3];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[1] = (ur + vr) * 0.5; im[1] = (ui + vi) * 0.5;
    re[3] = dr * 6.123233995736766e-17 - di * -1.0;
    im[3] = dr * -1.0 + di * 6.123233995736766e-17;
    ur = re[4]; ui = im[4]; vr = re[6]; vi = im[6];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[4] = (ur + vr) * 0.5; im[4] = (ui + vi) * 0.5;
    re[6] = dr * 1.0 - di * 0.0;
    im[6] = dr * 0.0 + di * 1.0;
    ur = re[5]; ui = im[5]; vr = re[7]; vi = im[7];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[5] = (ur + vr) * 0.5; im[5] = (ui + vi) * 0.5;
    re[7] = dr * 6.123233995736766e-17 - di * -1.0;
    im[7] = dr * -1.0 + di * 6.123233995736766e-17;
    ur = re[8]; ui = im[8]; vr = re[10]; vi = im[10];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[8] = (ur + vr) * 0.5; im[8] = (ui + vi) * 0.5;
    re[10] = dr * 1.0 - di * 0.0;
    im[10] = dr * 0.0 + di * 1.0;
    ur = re[9]; ui = im[9]; vr = re[11]; vi = im[11];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[9] = (ur + vr) * 0.5; im[9] = (ui + vi) * 0.5;
    re[11] = dr * 6.123233995736766e-17 - di * -1.0;
    im[11] = dr * -1.0 + di * 6.123233995736766e-17;
    ur = re[12]; ui = im[12]; vr = re[14]; vi = im[14];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[12] = (ur + vr) * 0.5; im[12] = (ui + vi) * 0.5;
    re[14] = dr * 1.0 - di * 0.0;
    im[14] = dr * 0.0 + di * 1.0;
    ur = re[13]; ui = im[13]; vr = re[15]; vi = im[15];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[13] = (ur + vr) * 0.5; im[13] = (ui + vi) * 0.5;
    re[15] = dr * 6.123233995736766e-17 - di * -1.0;
    im[15] = dr * -1.0 + di * 6.123233995736766e-17;
    /* len=2 */
    ur = re[0]; ui = im[0]; vr = re[1]; vi = im[1];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[0] = (ur + vr) * 0.5; im[0] = (ui + vi) * 0.5;
    re[1] = dr * 1.0 - di * 0.0;
    im[1] = dr * 0.0 + di * 1.0;
    ur = re[2]; ui = im[2]; vr = re[3]; vi = im[3];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[2] = (ur + vr) * 0.5; im[2] = (ui + vi) * 0.5;
    re[3] = dr * 1.0 - di * 0.0;
    im[3] = dr * 0.0 + di * 1.0;
    ur = re[4]; ui = im[4]; vr = re[5]; vi = im[5];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[4] = (ur + vr) * 0.5; im[4] = (ui + vi) * 0.5;
    re[5] = dr * 1.0 - di * 0.0;
    im[5] = dr * 0.0 + di * 1.0;
    ur = re[6]; ui = im[6]; vr = re[7]; vi = im[7];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[6] = (ur + vr) * 0.5; im[6] = (ui + vi) * 0.5;
    re[7] = dr * 1.0 - di * 0.0;
    im[7] = dr * 0.0 + di * 1.0;
    ur = re[8]; ui = im[8]; vr = re[9]; vi = im[9];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[8] = (ur + vr) * 0.5; im[8] = (ui + vi) * 0.5;
    re[9] = dr * 1.0 - di * 0.0;
    im[9] = dr * 0.0 + di * 1.0;
    ur = re[10]; ui = im[10]; vr = re[11]; vi = im[11];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[10] = (ur + vr) * 0.5; im[10] = (ui + vi) * 0.5;
    re[11] = dr * 1.0 - di * 0.0;
    im[11] = dr * 0.0 + di * 1.0;
    ur = re[12]; ui = im[12]; vr = re[13]; vi = im[13];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[12] = (ur + vr) * 0.5; im[12] = (ui + vi) * 0.5;
    re[13] = dr * 1.0 - di * 0.0;
    im[13] = dr * 0.0 + di * 1.0;
    ur = re[14]; ui = im[14]; vr = re[15]; vi = im[15];
    dr = (ur - vr) * 0.5; di = (ui - vi) * 0.5;
    re[14] = (ur + vr) * 0.5; im[14] = (ui + vi) * 0.5;
    re[15] = dr * 1.0 - di * 0.0;
    im[15] = dr * 0.0 + di * 1.0;
}

/* 4 位反转：位置 p ↔ 频率 bitrev4(p)（子核输出为位反转序）。 */
static const int s_br4[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};

/* 返回 s 使 m·2^-s ∈ [0.5,1)（m>0；允许 s<0 即放大，保持相对精度）。 */
static int s_fft16_loglevel(double m)
{
    union { double d; uint64_t u; } c;
    int e;
    if (m <= 0.0) return 0;
    c.d = m;
    e = (int)((c.u >> 52) & 0x7FFu) - 1023;   /* floor(log2 m) */
    return e + 1;
}

/* 每个待收敛 group 的输入/输出按页（page 0/1）各一份：两组可在不同页上
 * 同时在飞——本页输入被编好上传，另一页的结果下载后由 finish 读回。 */
static double s_g16_re[2][16], s_g16_im[2][16];
static double s_g16_gain[2];
static int    s_g16_md[2][4];

/* T23：由 cgracc hostgen 生成的通用异步双页叶核。upload=常量/IMEM/输入搬运，
 * run=非阻塞启动阵列，wait=array_wait+dma_wait，fetch=DMA 下载并回写。仅混合
 * FFT_SINK 构建提供。 */
int wl_fft16_blk_async_upload(double *p0, double *p1, int page);
int wl_fft16_blk_async_run(int page);
int wl_fft16_blk_async_wait(int page);
int wl_fft16_blk_async_fetch(double *p0, double *p1, int page);

/* 一组 16 点：gather（跨距 sub）→ BFP 归一化，结果留在 s_g16_*，增益按页存。 */
static void s_fft16_prepare(double *re, double *im, int start, int k, int sub,
                            int len, int page)
{
    int t;
    double m = 0.0, s, sc;

    for (t = 0; t < 16; t++) {
        int p = start + k + t * sub;
        double a, c;
        s_g16_re[page][t] = re[p];
        s_g16_im[page][t] = im[p];
        a = s_g16_re[page][t] < 0.0 ? -s_g16_re[page][t] : s_g16_re[page][t];
        c = s_g16_im[page][t] < 0.0 ? -s_g16_im[page][t] : s_g16_im[page][t];
        if (a > m) m = a;
        if (c > m) m = c;
    }
    s = s_fft16_loglevel(m);
    sc = s_bq_pow2(-s);
    for (t = 0; t < 16; t++) {
        s_g16_re[page][t] *= sc;
        s_g16_im[page][t] *= sc;
    }
    s_g16_gain[page] = s_bq_pow2(s + 4); /* 子核总 ÷16，乘回 2^(s+4) */
    s_g16_md[page][0] = start;
    s_g16_md[page][1] = k;
    s_g16_md[page][2] = sub;
    s_g16_md[page][3] = len;
}

/* 收敛后：还原自然序、乘旋转因子、scatter 回原位。s_g16_* 中已是子核输出。 */
static void s_fft16_finish(double *re, double *im, int page)
{
    int t, ti, neg, step, start, k, sub, len;
    double g, wr, wi, yr, yi;

    start = s_g16_md[page][0];
    k = s_g16_md[page][1];
    sub = s_g16_md[page][2];
    len = s_g16_md[page][3];
    g = s_g16_gain[page];
    step = WL_FFT_BLK_N / len;    /* 4096/len */
    for (t = 0; t < 16; t++) {
        int p = start + k + t * sub;
        yr = s_g16_re[page][s_br4[t]] * g;   /* 位反转序 → 自然序 */
        yi = s_g16_im[page][s_br4[t]] * g;
        ti = (k * t * step) & (WL_FFT_BLK_N - 1);
        if (ti >= WL_FFT_BLK_HALF) { ti -= WL_FFT_BLK_HALF; neg = -1; }
        else neg = 1;
        wr = neg * s_tw_re[ti];
        wi = neg * s_tw_im[ti];
        re[p] = yr * wr - yi * wi;
        im[p] = yr * wi + yi * wr;
    }
}

/* 三点 radix-16 DIF：自然输入 → 16 进制数字反转输出 → 自逆置换还原自然序。
 *
 * T23：跨 group 双页 ping-pong。每个 group g 用页 g&1；流水顺序为
 *   upload(g+1) → wait(g) → run(g+1) → fetch(g) → finish(g)
 * 即下一组的输入上传与当前组的输出下载都落在相邻组的阵列忙碌窗口内
 * （upload/run 与 wait/fetch 由 cgracc 通用异步桩提供）。这样 DMA 上传、
 * DMA 下载都与阵列计算重叠，且不依赖单页顺序语义。数值与同步叶核逐位一致。
 * 每一级 len 的 last group 在进入下一级前收敛（下一级依赖本级全部输出）。 */
static void s_fft_radix16(double *re, double *im)
{
    int len, sub, start, k, page, prev_pg, have_prev;

    for (len = WL_FFT_BLK_N; len >= 16; len /= 16) {
        sub = len / 16;
        have_prev = 0;
        prev_pg = 0;
        for (start = 0; start < WL_FFT_BLK_N; start += len) {
            for (k = 0; k < sub; k++) {
                /* 与上一组交替使用页 0/1；页 g&1 早在 g-2 已收敛，可安全复用 */
                page = have_prev ? (prev_pg ^ 1) : 0;
                s_fft16_prepare(re, im, start, k, sub, len, page);
                wl_fft16_blk_async_upload(s_g16_re[page], s_g16_im[page], page);
                if (have_prev) {
                    /* 上一组阵列仍在飞：先收敛它（此时本组 run 尚未发起，
                     * array_wait 只认上一组），再启动本组阵列，最后在本组
                     * 阵列忙碌期间下载/回写上一组输出。 */
                    wl_fft16_blk_async_wait(prev_pg);
                    wl_fft16_blk_async_run(page);
                    wl_fft16_blk_async_fetch(s_g16_re[prev_pg],
                                             s_g16_im[prev_pg], prev_pg);
                    s_fft16_finish(re, im, prev_pg);
                } else {
                    wl_fft16_blk_async_run(page);
                }
                prev_pg = page;
                have_prev = 1;
            }
        }
        /* 本级最后在飞组：收敛后才进入下一级 */
        if (have_prev) {
            wl_fft16_blk_async_wait(prev_pg);
            wl_fft16_blk_async_fetch(s_g16_re[prev_pg], s_g16_im[prev_pg],
                                     prev_pg);
            s_fft16_finish(re, im, prev_pg);
        }
    }
    for (k = 0; k < WL_FFT_BLK_N; k++) {
        int p = (k & 15) * 256 + ((k >> 4) & 15) * 16 + ((k >> 8) & 15);
        if (k < p) {
            double t1;
            t1 = re[k]; re[k] = re[p]; re[p] = t1;
            t1 = im[k]; im[k] = im[p]; im[p] = t1;
        }
    }
}
#endif /* WL_FFT_SINK >= 2 */

void wl_fft4096_blk(double *re, double *im)
{
#if defined(WL_FFT_SINK) && WL_FFT_SINK >= 2
    s_tw_init();
    s_fre = re; s_fim = im;
    s_fft_radix16(re, im);
    return;
#else
    int ln, start, k, i, j, half, step;

    s_tw_init();
    s_fre = re; s_fim = im;

    /* 前 9 级大跨距 DIF 蝶形 + 级间 twiddle：W_len^k = W_4096^{k·4096/len} */
    for (ln = WL_FFT_BLK_N; ln >= 16; ln >>= 1) {
        half = ln >> 1;
        step = WL_FFT_BLK_N / ln;
        for (start = 0; start < WL_FFT_BLK_N; start += ln) {
            for (k = 0; k < half; k++) {
                int ti = k * step;
                double wr = s_tw_re[ti], wi = s_tw_im[ti];
                double ur = re[start + k], ui = im[start + k];
                double vr = re[start + k + half], vi = im[start + k + half];
                double dr, di;

                re[start + k] = ur + vr;
                im[start + k] = ui + vi;
                dr = ur - vr;
                di = ui - vi;
                re[start + k + half] = dr * wr - di * wi;
                im[start + k + half] = dr * wi + di * wr;
            }
        }
    }

    /* 末 3 级（len=8/4/2）由叶核在每个连续 8 元素块内完成；从静态基址重取地址。
     * FFT_SINK 构建用 4 块一 run（32 点）的 BFP 块核，run 数 512 -> 256。 */
#if defined(WL_FFT_SINK) && WL_FFT_SINK
#if WL_FFT_BATCH_K > 1
    for (j = 0; j < WL_FFT_BLK_N; j += 16 * WL_FFT_BATCH_K)
        s_fft_batch_bfp(j);
#else
    for (j = 0; j < WL_FFT_BLK_N; j += 16)
        s_fft8x2_bfp(j);
#endif
#else
    for (j = 0; j < WL_FFT_BLK_N; j += 8)
        wl_fft8_blk(s_fre + j, s_fim + j);
#endif

    /* DIF 自然输入 -> 12 位反转输出，置换回自然序 */
    for (i = 0; i < WL_FFT_BLK_N; i++) {
        j = s_bitrev12(i);
        if (i < j) {
            double t;
            t = s_fre[i]; s_fre[i] = s_fre[j]; s_fre[j] = t;
            t = s_fim[i]; s_fim[i] = s_fim[j]; s_fim[j] = t;
        }
    }
#endif /* WL_FFT_SINK >= 2 */
}

void wl_ifft4096_blk(double *re, double *im)
{
    int i;

    /* IFFT(x) = (1/N)·conj(FFT(conj(x))) */
    for (i = 0; i < WL_FFT_BLK_N; i++)
        im[i] = -im[i];
    wl_fft4096_blk(re, im);
    for (i = 0; i < WL_FFT_BLK_N; i++) {
        s_fre[i] = s_fre[i] / (double)WL_FFT_BLK_N;
        s_fim[i] = -s_fim[i] / (double)WL_FFT_BLK_N;
    }
}