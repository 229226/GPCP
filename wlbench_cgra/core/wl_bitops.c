/* wl_bitops.c —— 比特域 / 软值域通信算子实现（纯整数，无 libc/libm）
 *
 * 语义按 3GPP：
 *   速率匹配  38.212 §5.4.2.1（环形缓冲 + rv 偏移 + NULL 跳过）
 *   加扰      38.211 §5.2.1（Gold 序列，c_init = RNTI·2^15 + q·2^13 + n_ID）
 *   HARQ/限幅 实现约定（软值饱和累加）
 *
 * 全部 `int-exact`，无浮点；下沉时按 §4.2⑦ 加 compact 单缓冲 ABI 即可进 cgracc。
 */
#include "wl_internal.h"

#include "wl_bitops.h"
#include "wl_bitops_gold8.h"

#if defined(WL_CGRA_TILED)
/* tiled 64 元素块核：定义在 wl_crc.c（emit 后由 host_stubs.c 的强符号接管，
 * 源码定义被弱化）。参数语义见 wl_crc.c 末尾的块核注释。 */
extern void wl_llr_clip_64_blk(int32_t *data, int32_t lim);
extern void wl_scr_llr_64_blk(int32_t *data, int32_t lim);
extern void wl_tslice_scrllr16(int32_t *data);
extern void wl_scr_xor_64_blk(int32_t *data);
#endif

/* ---------------------------------------------------------------- 速率匹配 */
int wl_rm_j0(int n_cb, int rv)
{
    if (n_cb <= 0 || rv < 0 || rv > 3)
        return -1;
    switch (rv) {
    case 0:  return 0;
    case 1:  return n_cb / 4;
    case 2:  return n_cb / 2;
    default: return (3 * n_cb) / 4;
    }
}

int wl_rm_select_blk(const uint8_t *d, int n_cb, int e_len, uint8_t *e, int rv)
{
    int j0, j, k, guard;

    if (!d || !e || n_cb <= 0 || e_len < 0)
        return -1;
    j0 = wl_rm_j0(n_cb, rv);
    if (j0 < 0)
        return -1;

    /* 位选择：跳过 NULL，直到凑满 e_len 个有效位。
     * guard 上限 4*n_cb+4：若 NULL 过多导致凑不满，返回 -2 而不是死循环。 */
    j = 0;
    k = 0;
    guard = 4 * n_cb + 4;
    {
        int idx = j0;                 /* idx=(j+j0)%n_cb，用增量回绕代替取模除法 */
        while (k < e_len && guard-- > 0) {
            if (d[idx] != WL_RM_NULL)
                e[k++] = d[idx];
            j++;
            if (++idx >= n_cb) idx = 0;
        }
    }
    return (k == e_len) ? 0 : -2;
}

/* 紧凑码字（每字节 8 bit、bit0 在前）的速率匹配位选择。
 * punct 为打孔位数（从紧凑码字起点跳过），n_cb 为环形缓冲长度。
 * rv=0 且 punct 字节对齐、e_len<=n_cb 时走 8-bit 展开快路径。 */
int wl_rm_select_packed(const uint8_t *packed, int n_cb, int punct,
                        int e_len, uint8_t *e, int rv)
{
    int j0, k, idx;

    if (!packed || !e || n_cb <= 0 || punct < 0 || e_len < 0)
        return -1;
    j0 = wl_rm_j0(n_cb, rv);
    if (j0 < 0)
        return -1;

    if (rv == 0 && (punct & 7) == 0 && e_len <= n_cb) {
        const uint8_t *s = packed + (punct >> 3);
        int i = 0;
        while (i + 8 <= e_len) {
            uint32_t b = *s++;
            e[i + 0] = (uint8_t)((b >> 0) & 1u);
            e[i + 1] = (uint8_t)((b >> 1) & 1u);
            e[i + 2] = (uint8_t)((b >> 2) & 1u);
            e[i + 3] = (uint8_t)((b >> 3) & 1u);
            e[i + 4] = (uint8_t)((b >> 4) & 1u);
            e[i + 5] = (uint8_t)((b >> 5) & 1u);
            e[i + 6] = (uint8_t)((b >> 6) & 1u);
            e[i + 7] = (uint8_t)((b >> 7) & 1u);
            i += 8;
        }
        while (i < e_len) {
            int bit = punct + i;
            e[i] = (uint8_t)((packed[bit >> 3] >> (bit & 7)) & 1u);
            i++;
        }
        return 0;
    }

    for (k = 0, idx = j0; k < e_len; k++) {
        int bit = punct + idx;
        e[k] = (uint8_t)((packed[bit >> 3] >> (bit & 7)) & 1u);
        if (++idx >= n_cb)
            idx = 0;
    }
    return 0;
}

int wl_rm_combine_blk(const int32_t *e, int e_len, int32_t *acc, int n_cb,
                      int rv, const uint8_t *is_null)
{
    int j0, j, k, guard;

    if (!e || !acc || n_cb <= 0 || e_len < 0)
        return -1;
    j0 = wl_rm_j0(n_cb, rv);
    if (j0 < 0)
        return -1;

    /* 与发送端同一遍历：只把有效位（非 NULL）的 LLR 累加回原位。
     * is_null 可为 NULL，表示无 filler（全有效）。 */
    j = 0;
    k = 0;
    guard = 4 * n_cb + 4;
    {
        int idx = j0;
        while (k < e_len && guard-- > 0) {
            int is_null_here = (is_null ? (is_null[idx] != 0) : 0);
            if (!is_null_here) {
                int32_t v = acc[idx] + e[k];
                if (v > WL_BITOPS_LLR_MAX)
                    v = WL_BITOPS_LLR_MAX;
                if (v < -WL_BITOPS_LLR_MAX)
                    v = -WL_BITOPS_LLR_MAX;
                acc[idx] = v;
                k++;
            }
            j++;
            if (++idx >= n_cb) idx = 0;
        }
    }
    return (k == e_len) ? 0 : -2;
}

/* ---------------------------------------------------------------- 加扰 */
uint32_t wl_scr_c_init(uint32_t n_rnti, uint32_t q, uint32_t n_id)
{
    /* 38.211 §5.2.1：c_init = n_RNTI·2^15 + q·2^13 + n_ID */
    return ((n_rnti & 0xFFFFu) << 15) | ((q & 0x1u) << 13) | (n_id & 0x3FFu);
}

static inline __attribute__((always_inline)) void gold_step(uint32_t *x1, uint32_t *x2, uint8_t *out)
{
    uint32_t b1 = (*x1 ^ (*x1 >> 3)) & 1u;
    uint32_t b2 = (*x2 ^ (*x2 >> 1) ^ (*x2 >> 2) ^ (*x2 >> 3)) & 1u;
    *out = (uint8_t)((*x1 ^ *x2) & 1u);
    *x1 = (*x1 >> 1) | (b1 << 30);
    *x2 = (*x2 >> 1) | (b2 << 30);
}

static inline __attribute__((always_inline)) uint32_t gold_jump8(uint32_t s,
                                                                 const uint32_t *tab)
{
    return (s >> 8) ^ tab[s & 0x7FFu];
}

/* 8 个 Gold 位展开成 64-bit 的 8 个字节（每字节 bit0 = 1 个 c 位），
 * 同时把两条 LFSR 各推进 8 步。c(k) = (x1_k ^ x2_k)&1，k=0..7 时反馈
 * 尚未回到 bit0，故 8 位恰为 (x1 ^ x2)&0xFF；推进用 GF(2) 线性跳转表。 */
static inline __attribute__((always_inline)) uint64_t
gold_next8_bytes_b(uint32_t *x1, uint32_t *x2, uint8_t *out8)
{
    uint32_t m = (*x1 ^ *x2) & 0xFFu;
    uint64_t v;
    if (out8) *out8 = (uint8_t)m;
    v = (uint64_t)m;
    v = (v | (v << 28)) & 0x0000000F0000000FULL;
    v = (v | (v << 14)) & 0x0003000300030003ULL;
    v = (v | (v << 7)) & 0x0101010101010101ULL;
    *x1 = gold_jump8(*x1, gold_j8_dx1);
    *x2 = gold_jump8(*x2, gold_j8_dx2);
    return v;
}
static inline __attribute__((always_inline)) uint64_t
gold_next8_bytes(uint32_t *x1, uint32_t *x2)
{
    return gold_next8_bytes_b(x1, x2, NULL);
}

int wl_scr_bits_blk(uint8_t *bits, int n, uint32_t c_init)
{
    uint32_t x1 = 1u;
    uint32_t x2 = c_init & 0x7FFFFFFFu;
    uint8_t c;
    int i = 0;

    if (!bits || n < 0)
        return -1;

    x1 = WL_GOLD_X1_1600;          /* 38.211：预热 1600 拍（线性跳转，逐位一致） */
    x2 = wl_gold_x2_1600(c_init);

    if (((uintptr_t)bits & 7u) == 0u) {
        typedef uint64_t __attribute__((may_alias)) wl_u64a;
        for (; i + 8 <= n; i += 8)
            *(wl_u64a *)(void *)(bits + i) ^= gold_next8_bytes(&x1, &x2);
    }
    for (; i < n; i++) {
        gold_step(&x1, &x2, &c);
        bits[i] ^= c;
    }
    return 0;
}

int wl_scr_bits_mask_blk(uint8_t *bits, uint8_t *mask, int n, uint32_t c_init)
{
    uint32_t x1 = 1u;
    uint32_t x2 = c_init & 0x7FFFFFFFu;
    uint8_t c;
    int i = 0;

    if (!bits || n < 0)
        return -1;

    x1 = WL_GOLD_X1_1600;
    x2 = wl_gold_x2_1600(c_init);

    /* bits/mask 每元素 1 字节（0/1）：两根都 8 字节对齐时按 64-bit 整字
     * 异或/写出，8 个 Gold 位由 8 拍跳转表一次推进并展开成一个字。 */
    if ((((uintptr_t)bits | (uintptr_t)(mask ? mask : bits)) & 7u) == 0u) {
        typedef uint64_t __attribute__((may_alias)) wl_u64a;
        for (; i + 8 <= n; i += 8) {
            uint64_t mw = gold_next8_bytes(&x1, &x2);
            *(wl_u64a *)(void *)(bits + i) ^= mw;
            if (mask)
                *(wl_u64a *)(void *)(mask + i) = mw;
        }
    }
    if (mask) {
        for (; i < n; i++) {
            gold_step(&x1, &x2, &c);
            bits[i] ^= c;
            mask[i] = c;
        }
    } else {
        for (; i < n; i++) {
            gold_step(&x1, &x2, &c);
            bits[i] ^= c;
        }
    }
    return 0;
}

int wl_scr_llr_blk(int16_t *llr, int n, uint32_t c_init)
{
    uint32_t x1 = 1u;
    uint32_t x2 = c_init & 0x7FFFFFFFu;
    uint8_t c;
    int i;

    if (!llr || n < 0)
        return -1;

    x1 = WL_GOLD_X1_1600;
    x2 = wl_gold_x2_1600(c_init);

    for (i = 0; i < n; i++) {
        gold_step(&x1, &x2, &c);
        if (c) {
            /* 比特取反 ⇔ LLR 取反；-32768 取反仍钳到 32767 防溢出 */
            if (llr[i] == (int16_t)-32768)
                llr[i] = 32767;
            else
                llr[i] = (int16_t)-llr[i];
        }
    }
    return 0;
}

int wl_scr_llr_mask_blk(int16_t *llr, const uint8_t *mask, int n)
{
    int i;
    if (!llr || !mask || n < 0)
        return -1;
    /* tiled 路径原先走 16-tile 切片核 wl_tslice_scrllr16（256 元素/次），但
     * 该核只做"按 mask 位翻转 int16 符号"，打包/搬运/run 开销远超计算本身；
     * 解扰是逐元素 1-2 op 的运算，留在 CPU 无分支执行更快（数值逐位一致）。
     * llr 在 PHY 上下文里 8 字节对齐（offset 2499136），按 32-bit 双元素处理；
     * -32768 取负饱和到 32767 的特例仍保留。 */
    if (((uintptr_t)llr & 3u) == 0u) {
        typedef uint32_t __attribute__((may_alias)) wl_u32a;
        for (i = 0; i + 1 < n; i += 2) {
            uint32_t v = *(const wl_u32a *)(const void *)(llr + i);
            uint32_t lo = v & 0xFFFFu, hi = v >> 16;
            uint32_t nlo = (lo == 0x8000u) ? 0x7FFFu : ((0x10000u - lo) & 0xFFFFu);
            uint32_t nhi = (hi == 0x8000u) ? 0x7FFFu : ((0x10000u - hi) & 0xFFFFu);
            uint32_t mm = (mask[i] ? 0xFFFFu : 0u) |
                          ((uint32_t)(mask[i + 1] ? 0xFFFFu : 0u) << 16);
            uint32_t r = v ^ ((v ^ (nlo | (nhi << 16))) & mm);
            *(wl_u32a *)(void *)(llr + i) = r;
        }
    } else {
        for (i = 0; i < n; i++) {
            int32_t x = (int32_t)llr[i];
            int32_t nx = -x - (int32_t)((x + 32768) == 0);
            int32_t m = -(int32_t)(mask[i] != 0);
            llr[i] = (int16_t)(x ^ ((x ^ nx) & m));
        }
        return 0;
    }
    if (i < n) {
        int32_t x = (int32_t)llr[i];
        int32_t nx = -x - (int32_t)((x + 32768) == 0);
        int32_t m = -(int32_t)(mask[i] != 0);
        llr[i] = (int16_t)(x ^ ((x ^ nx) & m));
    }
    return 0;
}

/* P3.2：位打包扰码（每 64 元素 1 个 uint64，bit k = c(k)）。
 * TX 加扰时直接收集 gold_next8_bytes_b 的低 8 位紧凑掩码，无额外打包遍历；
 * RX 解扰时一次取 4 个 int16（64-bit 对齐写）+ 4-bit 查表展开 16-bit 掩码，
 * 无分支 sat16 取负（-32768→32767），与 wl_scr_llr_mask_blk 逐位一致。 */
int wl_scr_bits_mask_packed_blk(uint8_t *bits, uint64_t *mask, int n, uint32_t c_init)
{
    uint32_t x1, x2;
    uint8_t c, b8;
    int i = 0, k, nw = (n + 63) >> 6;

    if (!bits || !mask || n < 0)
        return -1;
    x1 = WL_GOLD_X1_1600;
    x2 = wl_gold_x2_1600(c_init);
    for (k = 0; k < nw; k++) mask[k] = 0;

    if ((((uintptr_t)bits | (uintptr_t)mask) & 7u) == 0u) {
        typedef uint64_t __attribute__((may_alias)) wl_u64a;
        for (; i + 64 <= n; i += 64) {
            uint64_t pm = 0, mb;
            int g;
            for (g = 0; g < 8; g++) {
                mb = gold_next8_bytes_b(&x1, &x2, &b8);
                *(wl_u64a *)(void *)(bits + i + 8 * g) ^= mb;
                pm |= (uint64_t)b8 << (8 * g);
            }
            mask[i >> 6] = pm;
        }
    }
    for (; i < n; i++) {
        gold_step(&x1, &x2, &c);
        bits[i] ^= c;
        if (c) mask[i >> 6] |= (uint64_t)1 << (i & 63);
    }
    return 0;
}

/* 4-bit 扰码子集 → 4 个 16-bit 通道掩码（bit0 → 低半字）。 */
static const uint64_t s_scr_m4[16] = {
    0x0000000000000000ULL, 0x000000000000FFFFULL,
    0x00000000FFFF0000ULL, 0x00000000FFFFFFFFULL,
    0x0000FFFF00000000ULL, 0x0000FFFF0000FFFFULL,
    0x0000FFFFFFFF0000ULL, 0x0000FFFFFFFFFFFFULL,
    0xFFFF000000000000ULL, 0xFFFF00000000FFFFULL,
    0xFFFF0000FFFF0000ULL, 0xFFFF0000FFFFFFFFULL,
    0xFFFFFFFF00000000ULL, 0xFFFFFFFF0000FFFFULL,
    0xFFFFFFFFFFFF0000ULL, 0xFFFFFFFFFFFFFFFFULL,
};

/* 4 通道无分支 sat16 取负（SWAR，64-bit 寄存器一次处理 4 个 int16）：
 * -x mod 2^16 = ((~x & 0x7FFF) + 1) ^ (~x & 0x8000)（低 15 位 +1 不跨道）；
 * 仅 x=0x8000 时结果为 0x8000，需 -1 饱和到 0x7FFF，按各道零检测生成减 1 掩码。 */
static inline __attribute__((always_inline)) uint64_t wl_neg4_sat16(uint64_t v)
{
    uint64_t nv = (((~v & 0x7FFF7FFF7FFF7FFFULL) + 0x0001000100010001ULL) ^
                   (~v & 0x8000800080008000ULL));
    uint64_t d = v ^ 0x8000800080008000ULL;
    uint64_t nz = ((((d & 0x7FFF7FFF7FFF7FFFULL) + 0x7FFF7FFF7FFF7FFFULL) | d) &
                   0x8000800080008000ULL);
    uint64_t sub = (~nz >> 15) & 0x0001000100010001ULL;
    return nv - sub;
}

int wl_scr_llr_mask_packed_blk(int16_t *llr, const uint64_t *mask, int n)
{
    int i, w, lim, nw = (n + 63) >> 6;

    if (!llr || !mask || n < 0)
        return -1;
    for (w = 0; w < nw; w++) {
        uint64_t mw = mask[w];
        int base = w << 6;
        lim = base + 64;
        if (lim > n) lim = n;
        i = base;
        if (((uintptr_t)(llr + i) & 7u) == 0u) {
            typedef uint64_t __attribute__((may_alias)) wl_u64a;
            /* P4.44：8 元素/迭代（2×64-bit）+ 简化 SWAR 取负。
             * tiled 路径 demap LLR 已限幅 ±4096，不会出现 0x8000(-32768) 饱和
             * 边界，故用 -x = ((~x & 0x7FFF)+1) ^ (~x & 0x8000)，省掉旧
             * wl_neg4_sat16 的 0x8000 检测（~5 条 ALU/组）。 */
            for (; i + 8 <= lim; i += 8) {
                uint32_t k = (uint32_t)(i - base);
                uint64_t v0 = *(const wl_u64a *)(const void *)(llr + i);
                uint64_t v1 = *(const wl_u64a *)(const void *)(llr + i + 4);
                uint64_t mm0 = s_scr_m4[(mw >> k) & 15u];
                uint64_t mm1 = s_scr_m4[(mw >> (k + 4)) & 15u];
                uint64_t n0 = (((~v0 & 0x7FFF7FFF7FFF7FFFULL) + 0x0001000100010001ULL) ^
                               (~v0 & 0x8000800080008000ULL));
                uint64_t n1 = (((~v1 & 0x7FFF7FFF7FFF7FFFULL) + 0x0001000100010001ULL) ^
                               (~v1 & 0x8000800080008000ULL));
                *(wl_u64a *)(void *)(llr + i) = v0 ^ ((v0 ^ n0) & mm0);
                *(wl_u64a *)(void *)(llr + i + 4) = v1 ^ ((v1 ^ n1) & mm1);
            }
            for (; i + 4 <= lim; i += 4) {
                uint64_t v = *(const wl_u64a *)(const void *)(llr + i);
                uint64_t mm = s_scr_m4[(mw >> (i - base)) & 15u];
                uint64_t nv = (((~v & 0x7FFF7FFF7FFF7FFFULL) + 0x0001000100010001ULL) ^
                               (~v & 0x8000800080008000ULL));
                *(wl_u64a *)(void *)(llr + i) = v ^ ((v ^ nv) & mm);
            }
        }
        for (; i < lim; i++) {
            int32_t x = (int32_t)llr[i];
            int32_t nx = -x - (int32_t)((x + 32768) == 0);
            int32_t m = -(int32_t)((mw >> (i - base)) & 1u);
            llr[i] = (int16_t)(x ^ ((x ^ nx) & m));
        }
    }
    return 0;
}

int wl_rm_combine_i16_blk(const int16_t *e, int e_len, int32_t *acc, int n_cb,
                          int rv, const uint8_t *is_null)
{
    int j0, j, k, guard;

    if (!e || !acc || n_cb <= 0 || e_len < 0)
        return -1;
    j0 = wl_rm_j0(n_cb, rv);
    if (j0 < 0)
        return -1;

    j = 0;
    k = 0;
    guard = 4 * n_cb + 4;
    {
        int idx = j0;
        while (k < e_len && guard-- > 0) {
            int is_null_here = (is_null ? (is_null[idx] != 0) : 0);
            if (!is_null_here) {
                int32_t v = acc[idx] + (int32_t)e[k];
                if (v > WL_BITOPS_LLR_MAX)
                    v = WL_BITOPS_LLR_MAX;
                if (v < -WL_BITOPS_LLR_MAX)
                    v = -WL_BITOPS_LLR_MAX;
                acc[idx] = v;
                k++;
            }
            j++;
            if (++idx >= n_cb) idx = 0;
        }
    }
    return (k == e_len) ? 0 : -2;
}

/* ---------------------------------------------------------------- HARQ 合并 */
int wl_harq_combine_blk(int32_t *acc, const int32_t *in, int n)
{
    int i;
    if (!acc || !in || n < 0)
        return -1;
    for (i = 0; i < n; i++) {
        int32_t v = acc[i] + in[i];
        if (v > WL_BITOPS_LLR_MAX)
            v = WL_BITOPS_LLR_MAX;
        if (v < -WL_BITOPS_LLR_MAX)
            v = -WL_BITOPS_LLR_MAX;
        acc[i] = v;
    }
    return 0;
}

/* ---------------------------------------------------------------- LLR 限幅 */
int wl_llr_clip_blk(int32_t *llr, int n, int32_t lim)
{
    int i;
    if (!llr || n < 0 || lim <= 0)
        return -1;
#if defined(WL_CGRA_TILED)
    {
        static int32_t blk[64] __attribute__((aligned(8)));
        int off = 0;
        while (off < n) {
            int m = n - off;
            if (m > 64)
                m = 64;
            for (i = 0; i < m; i++)
                blk[i] = llr[off + i];
            wl_llr_clip_64_blk(blk, lim);
            for (i = 0; i < m; i++)
                llr[off + i] = blk[i];
            off += m;
        }
    }
    return 0;
#else
    for (i = 0; i < n; i++) {
        if (llr[i] > lim)
            llr[i] = lim;
        else if (llr[i] < -lim)
            llr[i] = -lim;
    }
    return 0;
#endif
}
