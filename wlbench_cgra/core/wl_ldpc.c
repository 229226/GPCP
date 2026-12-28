/* wl_ldpc —— 3GPP NR LDPC 唯一内核（BG2，Zc 参数化），纯 C11
 *
 * 基矩阵来自 TS 38.212 BG2（i_LS=2），见生成物 include/wl_ldpc_bg2.h。
 * 每个非零块 V_ij 展开成 Zc 条边：校验行 i 连接变量 v = j*Zc + (i+V_ij)%Zc。
 * 编码直接按 BG2 的 4×4 核心 + 对角校验结构求解，无需高斯消元。
 * 译码为归一化 min-sum（3/4 因子），支持 flooding 与 layered 两种调度。
 *
 * 约束：只用 <stdint.h> 与 wl_math.h；工作区全部文件级 static（.bss），
 * 无动态内存、无 libc/libm。
 */
#include "wl_ldpc.h"
#include "wl_ldpc_bg2.h"
#include "wl_math.h"

#ifdef WL_PROFILE
static __attribute__((always_inline)) inline uint64_t ldpc_rdcycle(void)
{
    uint64_t x;
    __asm__ __volatile__("rdcycle %0" : "=r"(x));
    return x;
}
uint64_t g_wl_prof_enc[4];  /* 0 calls, 1 pack, 2 core+rows, 3 unpack */
#endif

#if WL_CGRA_LEAF
#include "wl_ldpc_cgra.h"
/* 原地版声明放在这里（不改公共头，避免扰动 emit 签名）：tiled 路径用它
 * 省掉 4160 字 init 拷贝。 */
extern int wl_ldpc_decode_cgra_inplace(int32_t *llr, int max_iter, uint8_t *cw);
#endif

/* 基矩阵与常量必须自洽，防止生成物漂移后静默算错。 */
WL_STATIC_ASSERT(WL_BG2_ROWS == WL_LDPC_MB, "BG2 行数不一致");
WL_STATIC_ASSERT(WL_BG2_COLS == WL_LDPC_NB, "BG2 列数不一致");
WL_STATIC_ASSERT(WL_BG2_KB == WL_LDPC_KB, "BG2 信息列数不一致");
WL_STATIC_ASSERT(WL_BG2_NONZERO == WL_LDPC_NONZERO, "BG2 非零块数不一致");
WL_STATIC_ASSERT(WL_LDPC_NONZERO * WL_LDPC_Z_MAX == WL_LDPC_E_MAX,
                 "工作区边数上限与基矩阵不一致");
WL_STATIC_ASSERT(WL_LDPC_NB * WL_LDPC_Z_MAX == WL_LDPC_N_MAX,
                 "工作区变量上限与基矩阵不一致");
WL_STATIC_ASSERT(WL_LDPC_MB * WL_LDPC_Z_MAX == WL_LDPC_M_MAX,
                 "工作区校验上限与基矩阵不一致");

/* ---------------------------------------------------------------- 工作区
 * 按 Zc=208（大工作点）定容，主链路 Zc=80 只用到前段。
 * 单线程 benchmark，故用文件级 static；主链路与重负载共享唯一一份。
 */
static int16_t g_edge_var[WL_LDPC_E_MAX];
static int32_t g_chk_start[WL_LDPC_M_MAX + 1];
static int32_t g_var_start[WL_LDPC_N_MAX + 1];
static int32_t g_var_edge[WL_LDPC_E_MAX];
static int32_t g_llr[WL_LDPC_N_MAX];
static int32_t g_vsum[WL_LDPC_N_MAX];
static int32_t g_v2c[WL_LDPC_E_MAX];
static int32_t g_c2v[WL_LDPC_E_MAX];

/* 当前图是按哪个 Zc 建的；0 表示尚未构建。 */
static int g_built_zc;

/* ---------------------------------------------------------------- 确定性 RNG */
void wl_hrng_seed(wl_hrng *r, uint32_t seed)
{
    r->s = seed ? seed : 0x9E3779B9u;
}

uint32_t wl_hrng_u32(wl_hrng *r)
{
    r->s = r->s * 1664525u + 1013904223u;
    return r->s;
}

double wl_hrng_uni(wl_hrng *r)
{
    return ((double)(wl_hrng_u32(r) >> 8) + 0.5) / 16777216.0;
}

/* Box-Muller，确定性；不依赖 libm。 */
double wl_hrng_gauss(wl_hrng *r)
{
    double u1 = wl_hrng_uni(r);
    double u2 = wl_hrng_uni(r);
    return wl_sqrt(-2.0 * wl_log(u1)) * wl_cos(2.0 * WL_PI * u2);
}

uint32_t wl_fnv_bits(const uint8_t *p, int n)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i < n; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

/* ---------------------------------------------------------------- 长度查询 */
int wl_ldpc_k(int zc)     { return WL_LDPC_KB * zc; }
int wl_ldpc_n(int zc)     { return WL_LDPC_NB * zc; }
int wl_ldpc_m(int zc)     { return WL_LDPC_MB * zc; }
int wl_ldpc_e(int zc)     { return WL_LDPC_NONZERO * zc; }
int wl_ldpc_punct(int zc) { return 2 * zc; }

/* zc 合法性：必须为正，且扩展后不超工作区上限。 */
static int zc_ok(int zc)
{
    return zc > 0 && zc <= WL_LDPC_Z_MAX &&
           WL_LDPC_NB * zc <= WL_LDPC_N_MAX &&
           WL_LDPC_NONZERO * zc <= WL_LDPC_E_MAX;
}

/* ---------------------------------------------------------------- 图构建 */
int wl_ldpc_build(int zc)
{
    /* 变量度远小于 65535，用 uint16 省一半临时 bss */
    static uint16_t cnt[WL_LDPC_N_MAX];
    static uint16_t fill[WL_LDPC_N_MAX];
    int rb, r, cb, e = 0, v;
    const int n = WL_LDPC_NB * zc;
    const int m = WL_LDPC_MB * zc;
    const int e_max = WL_LDPC_NONZERO * zc;

    if (!zc_ok(zc))
        return -1;
    if (g_built_zc == zc)
        return 0;

    /* 按非零块遍历：BG2 每行只有 3~10 个非零块（197/2184），旧写法对每个
     * (rb, r) 都扫 52 列（42*80*52 = 175k 次迭代）大部分在做 sh<0 判断；
     * 改为每行先收集非零块，再对 r=0..zc-1 只遍历这些块（197*80 = 15.7k）。 */
    for (rb = 0; rb < WL_LDPC_MB; rb++) {
        int nz_cb[WL_LDPC_NB], nz_sh[WL_LDPC_NB];
        int nnz = 0, k;
        for (cb = 0; cb < WL_LDPC_NB; cb++) {
            int sh = wl_bg2_shift[rb][cb];
            if (sh >= 0) {
                nz_cb[nnz] = cb;
                nz_sh[nnz] = sh % zc;
                nnz++;
            }
        }
        for (r = 0; r < zc; r++) {
            g_chk_start[rb * zc + r] = e;
            for (k = 0; k < nnz; k++) {
                int idx = r + nz_sh[k];
                if (idx >= zc)
                    idx -= zc;      /* r<zc、sh<zc：一次减法代替 % zc */
                g_edge_var[e++] = (int16_t)(nz_cb[k] * zc + idx);
            }
        }
    }
    g_chk_start[m] = e;

    for (v = 0; v < n; v++) cnt[v] = 0;
    for (e = 0; e < e_max; e++) cnt[g_edge_var[e]]++;
    g_var_start[0] = 0;
    for (v = 0; v < n; v++) {
        g_var_start[v + 1] = g_var_start[v] + cnt[v];
        fill[v] = 0;
    }
    for (e = 0; e < e_max; e++) {
        int var = g_edge_var[e];
        g_var_edge[g_var_start[var] + fill[var]++] = e;
    }
    g_built_zc = zc;
    return 0;
}

/* acc[i] ^= cw[blk*Zc + (i+sh)%Zc] */
static void xor_shifted(uint8_t *acc, const uint8_t *cw, int blk, int sh, int zc)
{
    int i;
    const uint8_t *src = cw + blk * zc;
    sh %= zc;
    for (i = 0; i < zc; i++) {
        int j = i + sh;
        if (j >= zc)
            j -= zc;
        acc[i] ^= src[j];
    }
}

/* ---------------------------------------------------------------- 编码
 * BG2 前 4 行构成双对角核心，其余每行只有一个未知校验块（对角结构），
 * 因此可顺序求解：只需 4×Zc 的临时空间。
 *
 * 标量版按字节（每个字节存 1 bit）做移位异或；CVA6 + -fno-inline 下
 * 逐字节循环成为整链最大单项（实测 1.06M 拍）。主链路固定 Zc=80，
 * 这里补一条 80-bit 位打包快路径：每个块用 (lo,hi) 两个 64 位字表示，
 * 循环移位/xorin 都是少量 64 位字运算，末了再拆回 0/1 字节。输出与
 * 标量版逐位相同；非 Zc=80 仍走标量版（保通用性）。
 */
static void ldpc_encode_scalar(int zc, const uint8_t *info, uint8_t *cw)
{
    uint8_t t[4][WL_LDPC_Z_MAX];
    uint8_t acc[WL_LDPC_Z_MAX];
    const int kb = WL_LDPC_KB;
    const int k = kb * zc;
    const int n = WL_LDPC_NB * zc;
    int r, c, i;

    if (!zc_ok(zc))
        return;

    for (i = 0; i < k; i++)
        cw[i] = info[i];
    for (i = k; i < n; i++)
        cw[i] = 0;

    /* 4×4 核心：先求 t[r] = A_r · s（仅信息列），再解 p0..p3 */
    for (r = 0; r < 4; r++) {
        for (i = 0; i < zc; i++)
            t[r][i] = 0;
        for (c = 0; c < kb; c++) {
            int sh = wl_bg2_shift[r][c];
            if (sh >= 0)
                xor_shifted(t[r], cw, c, sh, zc);
        }
    }
    /* 第 0 个校验块：u[(i-1) mod Zc]，u = t0^t1^t2^t3（唯一移位 1 的项） */
    for (i = 0; i < zc; i++) {
        int q = (i + zc - 1) % zc;
        cw[(kb + 0) * zc + i] =
            (uint8_t)(t[0][q] ^ t[1][q] ^ t[2][q] ^ t[3][q]);
    }
    for (i = 0; i < zc; i++)    /* p1 = t0 ^ p0 */
        cw[(kb + 1) * zc + i] = (uint8_t)(t[0][i] ^ cw[(kb + 0) * zc + i]);
    for (i = 0; i < zc; i++)    /* p2 = t1 ^ p1 */
        cw[(kb + 2) * zc + i] = (uint8_t)(t[1][i] ^ cw[(kb + 1) * zc + i]);
    for (i = 0; i < zc; i++)    /* p3 = t3 ^ p0 */
        cw[(kb + 3) * zc + i] = (uint8_t)(t[3][i] ^ cw[(kb + 0) * zc + i]);

    /* 其余校验行：每条行只有一个未知校验块（对角），其余块已知 */
    for (r = 4; r < WL_LDPC_MB; r++) {
        int out = r + kb;
        for (i = 0; i < zc; i++)
            acc[i] = 0;
        for (c = 0; c < kb; c++) {
            int sh = wl_bg2_shift[r][c];
            if (sh >= 0)
                xor_shifted(acc, cw, c, sh, zc);
        }
        for (c = kb; c < out; c++) {
            int sh = wl_bg2_shift[r][c];
            if (sh >= 0)
                xor_shifted(acc, cw, c, sh, zc);
        }
        for (i = 0; i < zc; i++)
            cw[out * zc + i] = acc[i];
    }
}

typedef struct {
    uint64_t lo;            /* bits 0..63 */
    uint64_t hi;            /* bits 64..79（只用低 16 位） */
} ldpc_b80;

/* out[i] = x[(i + sh) mod 80]，sh ∈ [0,80) 由调用方保证。 */
static __attribute__((always_inline)) inline ldpc_b80
ldpc_rot80(ldpc_b80 x, int sh)
{
    uint64_t lo = x.lo, hi = x.hi & 0xFFFFu;
    uint64_t rl, rh, sl, shh;
    ldpc_b80 y;

    if (sh == 0) {
        y.lo = lo;
        y.hi = hi;
        return y;
    }
    if (sh < 64) {
        rl = (lo >> sh) | (hi << (64 - sh));
        rh = (sh < 16) ? (hi >> sh) : 0;
    } else {
        rl = hi >> (sh - 64);
        rh = 0;
    }
    {
        int k = 80 - sh;        /* 1..79 */
        if (k < 64) {
            sl = lo << k;
            shh = (lo >> (64 - k)) | (hi << k);
        } else if (k == 64) {
            sl = 0;
            shh = lo;
        } else {
            sl = 0;
            shh = lo << (k - 64);
        }
    }
    y.lo = rl | sl;
    y.hi = (rh | shh) & 0xFFFFu;
    return y;
}

static __attribute__((always_inline)) inline void
ldpc_xor_rot80(ldpc_b80 *acc, ldpc_b80 x, int sh)
{
    ldpc_b80 r = ldpc_rot80(x, sh);
    acc->lo ^= r.lo;
    acc->hi ^= r.hi;
}

static __attribute__((always_inline)) inline ldpc_b80
ldpc_xor2(ldpc_b80 a, ldpc_b80 b)
{
    ldpc_b80 z;
    z.lo = a.lo ^ b.lo;
    z.hi = (a.hi ^ b.hi) & 0xFFFFu;
    return z;
}

/* Zc=80 位打包编码：52 块 × 80 bit，与标量版逐位一致。
 * packed=1 时输出 52×10 字节的紧凑码字（每字节 8 bit，bit0 在前），
 * 供速率匹配直接展开；packed=0 保持历史 0/1 字节码字。 */
static void ldpc_encode_z80(const uint8_t *info, uint8_t *cw, int packed)
{
    enum { ZC = 80, KB = WL_LDPC_KB, NB = WL_LDPC_NB, MB = WL_LDPC_MB };
    ldpc_b80 blk[NB];
    ldpc_b80 t[4];
    int r, c, i;
#ifdef WL_PROFILE
    uint64_t _pt;
#endif

#ifdef WL_PROFILE
    g_wl_prof_enc[0]++;
    _pt = ldpc_rdcycle();
#endif
    for (c = 0; c < KB; c++) {
        uint64_t lo = 0, hi = 0;
        const uint8_t *s = info + c * ZC;
        /* 每 8 个 0/1 字节压成一个字节：b = Σ bit_k·2^(8k)，乘以
         * Σ 2^(56-7k) 后取最高字节，正好把 8 个 bit 收到 bit0..7。 */
        for (i = 0; i < 8; i++) {
            const uint8_t *p = s + (i << 3);
            uint64_t v = (uint64_t)(p[0] & 1u) |
                         ((uint64_t)(p[1] & 1u) << 8) |
                         ((uint64_t)(p[2] & 1u) << 16) |
                         ((uint64_t)(p[3] & 1u) << 24) |
                         ((uint64_t)(p[4] & 1u) << 32) |
                         ((uint64_t)(p[5] & 1u) << 40) |
                         ((uint64_t)(p[6] & 1u) << 48) |
                         ((uint64_t)(p[7] & 1u) << 56);
            uint32_t b8 = (uint32_t)((v * 0x0102040810204080ULL) >> 56) & 0xFFu;
            lo |= (uint64_t)b8 << (i << 3);
        }
        {
            const uint8_t *p = s + 64;
            uint64_t v = (uint64_t)(p[0] & 1u) |
                         ((uint64_t)(p[1] & 1u) << 8) |
                         ((uint64_t)(p[2] & 1u) << 16) |
                         ((uint64_t)(p[3] & 1u) << 24) |
                         ((uint64_t)(p[4] & 1u) << 32) |
                         ((uint64_t)(p[5] & 1u) << 40) |
                         ((uint64_t)(p[6] & 1u) << 48) |
                         ((uint64_t)(p[7] & 1u) << 56);
            hi = ((uint64_t)((v * 0x0102040810204080ULL) >> 56) & 0xFFu);
            p = s + 72;
            v = (uint64_t)(p[0] & 1u) |
                ((uint64_t)(p[1] & 1u) << 8) |
                ((uint64_t)(p[2] & 1u) << 16) |
                ((uint64_t)(p[3] & 1u) << 24) |
                ((uint64_t)(p[4] & 1u) << 32) |
                ((uint64_t)(p[5] & 1u) << 40) |
                ((uint64_t)(p[6] & 1u) << 48) |
                ((uint64_t)(p[7] & 1u) << 56);
            hi |= ((uint64_t)((v * 0x0102040810204080ULL) >> 56) & 0xFFu) << 8;
        }
        blk[c].lo = lo;
        blk[c].hi = hi;
    }
#ifdef WL_PROFILE
    g_wl_prof_enc[1] += ldpc_rdcycle() - _pt;
    _pt = ldpc_rdcycle();
#endif
    /* 稀疏行压缩表（生成器保证 sh<80、只含实际参与异或的块）：
     * r<4 只有信息列；r>=4 含 c<r+KB 且剔除待求对角块。 */
    for (r = 0; r < 4; r++) {
        int k;
        t[r].lo = 0;
        t[r].hi = 0;
        for (k = (int)wl_bg2_enc_off[r]; k < (int)wl_bg2_enc_off[r + 1]; k++) {
            uint32_t e = wl_bg2_enc_ent[k];
            ldpc_xor_rot80(&t[r], blk[e >> 8], (int)(e & 0xFFu));
        }
    }
    {
        ldpc_b80 u = ldpc_xor2(ldpc_xor2(t[0], t[1]), ldpc_xor2(t[2], t[3]));
        blk[KB + 0] = ldpc_rot80(u, ZC - 1);
        blk[KB + 1] = ldpc_xor2(t[0], blk[KB + 0]);
        blk[KB + 2] = ldpc_xor2(t[1], blk[KB + 1]);
        blk[KB + 3] = ldpc_xor2(t[3], blk[KB + 0]);
    }
    for (r = 4; r < MB; r++) {
        int out = r + KB;
        ldpc_b80 acc = { 0, 0 };
        int k;
        for (k = (int)wl_bg2_enc_off[r]; k < (int)wl_bg2_enc_off[r + 1]; k++) {
            uint32_t e = wl_bg2_enc_ent[k];
            ldpc_xor_rot80(&acc, blk[e >> 8], (int)(e & 0xFFu));
        }
        blk[out] = acc;
    }
#ifdef WL_PROFILE
    g_wl_prof_enc[2] += ldpc_rdcycle() - _pt;
    _pt = ldpc_rdcycle();
#endif
    if (packed) {
        for (c = 0; c < NB; c++) {
            uint64_t lo = blk[c].lo;
            uint64_t hi = blk[c].hi & 0xFFFFu;
            uint8_t *d = cw + c * 10;
            /* P4.46：10 字节打包写改 5 次 16-bit 写（cw 2 字节对齐），
             * 写事务减半（原 10 次 8-bit 写/块 ×52 块，写穿 D$ 代价高）。 */
            uint16_t *d2 = (uint16_t *)(void *)d;
            d2[0] = (uint16_t)(lo & 0xFFFFu);
            d2[1] = (uint16_t)((lo >> 16) & 0xFFFFu);
            d2[2] = (uint16_t)((lo >> 32) & 0xFFFFu);
            d2[3] = (uint16_t)((lo >> 48) & 0xFFFFu);
            d2[4] = (uint16_t)(hi & 0xFFFFu);
        }
#ifdef WL_PROFILE
        g_wl_prof_enc[3] += ldpc_rdcycle() - _pt;
#endif
        return;
    }
    for (c = 0; c < NB; c++) {
        uint64_t lo = blk[c].lo;
        uint64_t hi = blk[c].hi & 0xFFFFu;
        uint8_t *d = cw + c * ZC;
        /* 8 bit 一组展开写（逐 bit 循环的 1/3 指令量）：bit k 写 d[i+k]，
         * 每个 8-bit 值只做一次 shift，再逐字节取位。 */
        for (i = 0; i < 64; i += 8) {
            uint32_t b = (uint32_t)((lo >> i) & 0xFFu);
            d[i + 0] = (uint8_t)((b >> 0) & 1u);
            d[i + 1] = (uint8_t)((b >> 1) & 1u);
            d[i + 2] = (uint8_t)((b >> 2) & 1u);
            d[i + 3] = (uint8_t)((b >> 3) & 1u);
            d[i + 4] = (uint8_t)((b >> 4) & 1u);
            d[i + 5] = (uint8_t)((b >> 5) & 1u);
            d[i + 6] = (uint8_t)((b >> 6) & 1u);
            d[i + 7] = (uint8_t)((b >> 7) & 1u);
        }
        {
            uint32_t b = (uint32_t)(hi & 0xFFFFu);
            d[64] = (uint8_t)((b >> 0) & 1u);
            d[65] = (uint8_t)((b >> 1) & 1u);
            d[66] = (uint8_t)((b >> 2) & 1u);
            d[67] = (uint8_t)((b >> 3) & 1u);
            d[68] = (uint8_t)((b >> 4) & 1u);
            d[69] = (uint8_t)((b >> 5) & 1u);
            d[70] = (uint8_t)((b >> 6) & 1u);
            d[71] = (uint8_t)((b >> 7) & 1u);
            d[72] = (uint8_t)((b >> 8) & 1u);
            d[73] = (uint8_t)((b >> 9) & 1u);
            d[74] = (uint8_t)((b >> 10) & 1u);
            d[75] = (uint8_t)((b >> 11) & 1u);
            d[76] = (uint8_t)((b >> 12) & 1u);
            d[77] = (uint8_t)((b >> 13) & 1u);
            d[78] = (uint8_t)((b >> 14) & 1u);
            d[79] = (uint8_t)((b >> 15) & 1u);
        }
    }
#ifdef WL_PROFILE
    g_wl_prof_enc[3] += ldpc_rdcycle() - _pt;
#endif
}

/* 编码只读 wl_bg2_shift 移位表，不依赖 wl_ldpc_build 的 CSR 图：
 * 旧调用只是为了 zc 合法性检查，却触发首帧 ~86 万拍的全图构建（且实际
 * 编码从未用到它）。改为直接检查 zc_ok；解码/伴随式各自按需调用 build。 */
void wl_ldpc_encode(int zc, const uint8_t *info, uint8_t *cw)
{
    if (!zc_ok(zc))
        return;
    if (zc == 80) {
        ldpc_encode_z80(info, cw, 0);
        return;
    }
    ldpc_encode_scalar(zc, info, cw);
}

/* Zc=80 专用：输出 52×10 字节紧凑码字（不展开为 0/1 字节）。
 * 调用方保证 cw 至少 WL_LDPC_N_HOST/8 = 520 字节。 */
void wl_ldpc_encode_packed(int zc, const uint8_t *info, uint8_t *cw)
{
    if (zc != WL_LDPC_Z_HOST || !info || !cw)
        return;
    ldpc_encode_z80(info, cw, 1);
}

/* ---------------------------------------------------------------- 信道模型 */
void wl_ldpc_channel(int zc, const uint8_t *cw, double snr_db,
                     uint32_t seed, int32_t *llr)
{
    double snr = wl_pow10(snr_db / 10.0);
    double sigma2 = 1.0 / snr;
    double sigma = wl_sqrt(sigma2);
    double scale = 2.0 / sigma2;
    const int n = WL_LDPC_NB * zc;
    const int punct = 2 * zc;
    wl_hrng rng;
    int v;

    wl_hrng_seed(&rng, seed);
    /* 前 2*Zc 个系统比特按标准打孔：不给信道观测（LLR=0 即擦除） */
    for (v = 0; v < punct; v++)
        llr[v] = 0;
    for (; v < n; v++) {
        double x = cw[v] ? -1.0 : 1.0;     /* bit 0 -> +1 */
        double y = x + sigma * wl_hrng_gauss(&rng);
        double l = y * scale;
        if (l > 32000.0) l = 32000.0;
        if (l < -32000.0) l = -32000.0;
        llr[v] = (int32_t)wl_round_i(l);
    }
}

/* ---------------------------------------------------------------- 校验
 * 直接按 BG2 移位表逐校验行求异或，不依赖 wl_ldpc_build 生成的 CSR 图
 * （与 build 后按 g_chk_start/g_edge_var 的扫描逐位等价）。这样 CGRA 叶核
 * 路径完全不需要构建图（省掉首帧 ~86 万拍的 CPU 构建）。
 */
int wl_ldpc_syndrome_ok(int zc, const uint8_t *cw)
{
    int rb, c, r, k;

    if (zc <= 0 || zc > WL_LDPC_Z_MAX)
        return 0;
    for (rb = 0; rb < WL_BG2_ROWS; rb++) {
        int base[WL_BG2_COLS];
        int sh[WL_BG2_COLS];
        int nnz = 0;
        for (c = 0; c < WL_BG2_COLS; c++) {
            int s = wl_bg2_shift[rb][c];
            if (s >= 0) {
                base[nnz] = c * zc;
                sh[nnz] = s % zc;
                nnz++;
            }
        }
        for (r = 0; r < zc; r++) {
            int par = 0;
            for (k = 0; k < nnz; k++) {
                int idx = r + sh[k];
                if (idx >= zc)
                    idx -= zc;
                par ^= cw[base[k] + idx];
            }
            if (par)
                return 0;
        }
    }
    return 1;
}

/* ---------------------------------------------------------------- 译码
 * 归一化 min-sum，flooding 调度。返回实际迭代次数。
 */
static int decode_flooding(int zc, const int32_t *llr, int max_iter, uint8_t *cw)
{
    const int n = WL_LDPC_NB * zc;
    const int m = WL_LDPC_MB * zc;
    const int e_max = WL_LDPC_NONZERO * zc;
    int iter, v, e, c, ok = 0;

    for (v = 0; v < n; v++)
        g_llr[v] = llr[v];
    for (e = 0; e < e_max; e++)
        g_c2v[e] = 0;

    for (iter = 0; iter < max_iter; iter++) {
        for (v = 0; v < n; v++) {
            int32_t t = g_llr[v];
            for (e = g_var_start[v]; e < g_var_start[v + 1]; e++)
                t += g_c2v[g_var_edge[e]];
            g_vsum[v] = t;
        }
        for (v = 0; v < n; v++) {
            for (e = g_var_start[v]; e < g_var_start[v + 1]; e++) {
                int32_t x = g_vsum[v] - g_c2v[g_var_edge[e]];
                if (x > 32000) x = 32000;
                if (x < -32000) x = -32000;
                g_v2c[g_var_edge[e]] = x;
            }
        }
        for (c = 0; c < m; c++) {
            int32_t min1 = 0x7fffffff, min2 = 0x7fffffff;
            int idx1 = -1, sign = 1;
            for (e = g_chk_start[c]; e < g_chk_start[c + 1]; e++) {
                int32_t x = g_v2c[e];
                int32_t a = x < 0 ? -x : x;
                if (x < 0) sign = -sign;
                if (a < min1) { min2 = min1; min1 = a; idx1 = e; }
                else if (a < min2) { min2 = a; }
            }
            for (e = g_chk_start[c]; e < g_chk_start[c + 1]; e++) {
                int32_t a = (e == idx1) ? min2 : min1;
                int sg = (g_v2c[e] < 0) ? -1 : 1;
                g_c2v[e] = (sign * sg) * ((a * 3) / 4);
            }
        }
        for (v = 0; v < n; v++) {
            int32_t t = g_llr[v];
            for (e = g_var_start[v]; e < g_var_start[v + 1]; e++)
                t += g_c2v[g_var_edge[e]];
            cw[v] = (uint8_t)(t < 0);
        }
        if (wl_ldpc_syndrome_ok(zc, cw)) { ok = 1; iter++; break; }
    }
    return ok ? iter : max_iter;
}

/* 分层（layered）归一化 min-sum：每校验行更新后立刻把差值写回变量和，
 * 收敛比 flooding 快，也更接近实际译码器的一次扫描。 */
static int decode_layered(int zc, const int32_t *llr, int max_iter, uint8_t *cw)
{
    const int n = WL_LDPC_NB * zc;
    const int m = WL_LDPC_MB * zc;
    const int e_max = WL_LDPC_NONZERO * zc;
    int iter, v, e, c, ok = 0;

    for (v = 0; v < n; v++)
        g_vsum[v] = llr[v];
    for (e = 0; e < e_max; e++)
        g_c2v[e] = 0;

    for (iter = 0; iter < max_iter; iter++) {
        for (c = 0; c < m; c++) {
            int32_t min1 = 0x7fffffff, min2 = 0x7fffffff;
            int idx1 = -1, sign = 1;
            for (e = g_chk_start[c]; e < g_chk_start[c + 1]; e++) {
                int32_t x = g_vsum[g_edge_var[e]] - g_c2v[e];
                int32_t a;
                if (x > 32000) x = 32000;
                if (x < -32000) x = -32000;
                g_v2c[e] = x;
                a = x < 0 ? -x : x;
                if (x < 0) sign = -sign;
                if (a < min1) { min2 = min1; min1 = a; idx1 = e; }
                else if (a < min2) { min2 = a; }
            }
            for (e = g_chk_start[c]; e < g_chk_start[c + 1]; e++) {
                int32_t a = (e == idx1) ? min2 : min1;
                int sg = (g_v2c[e] < 0) ? -1 : 1;
                int32_t msg = (int32_t)((sign * sg) * ((a * 3) / 4));
                int var = g_edge_var[e];
                g_vsum[var] += msg - g_c2v[e];
                g_c2v[e] = msg;
            }
        }
        for (v = 0; v < n; v++)
            cw[v] = (uint8_t)(g_vsum[v] < 0);
        if (wl_ldpc_syndrome_ok(zc, cw)) { ok = 1; iter++; break; }
    }
    return ok ? iter : max_iter;
}

extern uint32_t g_wl_rt_cgra_off;   /* P1.0c 运行期开关（bit1=LDPC CPU） */

int wl_ldpc_decode(int zc, const int32_t *llr, int max_iter, int layered,
                   uint8_t *cw)
{
    if (max_iter < 1)
        max_iter = 1;
#if WL_CGRA_LEAF && !defined(WL_LDPC_CPU_ONLY)
    if (g_wl_rt_cgra_off & 2u)
        goto ldpc_cpu_path;
    /* 主链路 Zc=80 + layered 正好是叶核的固定形状（C-LDPC@1）；
     * 其它工作点（Zc=208 重负载、flooding）保留参考实现。
     * 叶核路径的伴随式校验直接读 BG2 移位表，不需要 wl_ldpc_build，
     * 所以把 build 放到叶核分派之后。 */
    if (zc == WL_LDPC_CGRA_ZC && layered) {
#ifdef WL_CGRA_TILED
        /* tiled：llr 直接作 post 工作区（省 4160 字拷贝）；调用方必须传可写
         * 的 LLR 缓冲（PHY 的 llr_cb 与基准的 static llr 都可写）。 */
        return wl_ldpc_decode_cgra_inplace((int32_t *)(uintptr_t)llr,
                                           max_iter, cw);
#else
        return wl_ldpc_decode_cgra(llr, max_iter, cw);
#endif
    }
#endif
ldpc_cpu_path:
    if (wl_ldpc_build(zc) != 0)
        return 0;
    if (layered)
        return decode_layered(zc, llr, max_iter, cw);
    return decode_flooding(zc, llr, max_iter, cw);
}
