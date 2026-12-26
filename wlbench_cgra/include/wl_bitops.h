/* wl_bitops.h —— 比特域 / 软值域通信算子（3GPP 语义）
 *
 * 补齐 smoke 链路原先缺失的段：
 *   TX：编码后 → 速率匹配 → 加扰 → 调制
 *   RX：解调 → 解扰 → 解速率匹配/软合并 → LLR 限幅 → 译码
 *
 * 全部为**整数运算**（无浮点），按 README §4.2 的适用精度属 `int-exact`，
 * 是 int32 通路可直接下沉的对象。
 *
 * 位表示：1 bit / 1 byte（uint8_t）。速率匹配输入以 **值 2 表示 NULL**（38.212
 * 的 filler/punctured 位），{0,1} 为有效位；输出 e 只含 {0,1}。
 * 软值表示：int32_t LLR（正→bit0，负→bit1）。
 */
#ifndef WL_BITOPS_H
#define WL_BITOPS_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

/* ---------------- 速率匹配（38.212 §5.4.2.1，完整环形缓冲） ----------------
 * 位选择：
 *   j0 = 0 / floor(N_cb/4) / floor(N_cb/2) / floor(3*N_cb/4)  对应 rv=0..3
 *   k=0, j=0；while k<E：idx=(j+j0) mod N_cb；
 *       若 d[idx] == NULL(2) 则 j++ 跳过；否则 e[k]=d[idx], k++, j++
 * 若有效位不足（全 NULL），返回 -2 以避免死循环。
 */
#define WL_RM_NULL 2u

int wl_rm_select_blk(const uint8_t *d, int n_cb, int e_len, uint8_t *e, int rv);

/* 紧凑码字（每字节 8 bit、bit0 在前）的位选择；punct 为起始打孔位数。 */
int wl_rm_select_packed(const uint8_t *packed, int n_cb, int punct,
                        int e_len, uint8_t *e, int rv);

/* 解速率匹配 + 软合并（位选择的逆）：把 e[0..e_len) 的 LLR 累加回
 * acc[0..n_cb) 的对应位置；is_null[idx]!=0 的位置跳过（与发送端一致）。
 * 未命中的位置保持调用方清零后的值。 */
int wl_rm_combine_blk(const int32_t *e, int e_len, int32_t *acc, int n_cb,
                      int rv, const uint8_t *is_null);

/* 同上，但输入为 int16 软值（链路里 p->llr 的存储类型）。 */
int wl_rm_combine_i16_blk(const int16_t *e, int e_len, int32_t *acc, int n_cb,
                          int rv, const uint8_t *is_null);

/* 返回本次位选择要用到的 j0（供 host/自检交叉验证）。 */
int wl_rm_j0(int n_cb, int rv);

/* Gold 序列 1600 拍预热（38.211 §5.2.1）的线性跳转：
 * x1 初值恒 1，1600 步后为常量；x2 的 1600 步推进是 GF(2) 线性映射，
 * 用 31 列预计算矩阵逐位异或即可得到与逐拍 LFSR 完全相同的状态。 */
static inline __attribute__((always_inline)) uint32_t wl_gold_x2_1600(uint32_t c_init)
{
    static const uint32_t col[31] = {
        0x70889900u, 0x1199ab01u, 0x53bbcf03u, 0x57ff0707u,
        0x2ffe0e0eu, 0x5ffc1c1cu, 0x3ff83838u, 0x7ff07070u,
        0x7fe0e0e1u, 0x7fc1c1c2u, 0x7f838384u, 0x7f070708u,
        0x7e0e0e11u, 0x7c1c1c22u, 0x78383844u, 0x70707088u,
        0x60e0e111u, 0x41c1c222u, 0x03838444u, 0x07070889u,
        0x0e0e1113u, 0x1c1c2226u, 0x3838444cu, 0x70708899u,
        0x60e11132u, 0x41c22264u, 0x038444c8u, 0x07088990u,
        0x0e111320u, 0x1c222640u, 0x38444c80u
    };
    uint32_t s = c_init & 0x7FFFFFFFu;
    uint32_t r = 0;
    int j;
    for (j = 0; j < 31; j++)
        if ((s >> j) & 1u) r ^= col[j];
    return r;
}
#define WL_GOLD_X1_1600 0x5e485840u

/* ---------------- 加扰 / 解扰（38.211 §5.2.1） ----------------
 * c_init = n_RNTI·2^15 + q·2^13 + n_ID（PDSCH/PUSCH 数据信道）。
 * q 为码字序号（0/1），n_ID 为数据加扰标识（未配置时取小区 ID）。
 * 该助手单独暴露，便于 host 与 RTL 共用同一份公式。
 */
uint32_t wl_scr_c_init(uint32_t n_rnti, uint32_t q, uint32_t n_id);

/* 同一位异或序列，收发同一函数；c_init 由 wl_scr_c_init 得到。 */
int wl_scr_bits_blk(uint8_t *bits, int n, uint32_t c_init);

/* 加扰并输出扰码位：bits[i] ^= c(i)，mask[i] = c(i)（mask 可为 NULL）。 */
int wl_scr_bits_mask_blk(uint8_t *bits, uint8_t *mask, int n, uint32_t c_init);

/* 软值域解扰：c(n)=1 时翻转 LLR 符号（等价于比特取反后映射回 LLR）。 */
int wl_scr_llr_blk(int16_t *llr, int n, uint32_t c_init);

/* 用扰码位掩码解扰（TX 已缓存 mask 时用，省一次 LFSR 重生成）。 */
int wl_scr_llr_mask_blk(int16_t *llr, const uint8_t *mask, int n);

/* P3.2 位打包版：mask[i>>6] 的第 (i&63) 位 = c(i)，TX 加扰时直接生成，
 * 省去每比特 1 字节的存储/加载；语义与 wl_scr_llr_mask_blk 逐位一致。 */
int wl_scr_bits_mask_packed_blk(uint8_t *bits, uint64_t *mask, int n, uint32_t c_init);
int wl_scr_llr_mask_packed_blk(int16_t *llr, const uint64_t *mask, int n);

/* ---------------- HARQ 软合并 ---------------- */
#define WL_BITOPS_LLR_MAX 0x3FFFFF   /* 4M，留出多次重传的累加余量 */

int wl_harq_combine_blk(int32_t *acc, const int32_t *in, int n);

/* ---------------- LLR 限幅 ---------------- */
int wl_llr_clip_blk(int32_t *llr, int n, int32_t lim);

WL_EXTERN_C_END

#endif /* WL_BITOPS_H */
