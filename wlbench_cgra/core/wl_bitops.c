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

int wl_scr_bits_blk(uint8_t *bits, int n, uint32_t c_init)
{
    uint32_t x1 = 1u;
    uint32_t x2 = c_init & 0x7FFFFFFFu;
    uint8_t c;
    int i;

    if (!bits || n < 0)
        return -1;

    x1 = WL_GOLD_X1_1600;          /* 38.211：预热 1600 拍（线性跳转，逐位一致） */
    x2 = wl_gold_x2_1600(c_init);

    for (i = 0; i < n; i++) {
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
    int i;

    if (!bits || n < 0)
        return -1;

    x1 = WL_GOLD_X1_1600;
    x2 = wl_gold_x2_1600(c_init);

    if (mask) {
        for (i = 0; i < n; i++) {
            gold_step(&x1, &x2, &c);
            bits[i] ^= c;
            mask[i] = c;
        }
    } else {
        for (i = 0; i < n; i++) {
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
