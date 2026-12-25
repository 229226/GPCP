/* wl_map_blk.c —— QAM 映射的间接查表块核（C-BLK@1 + C-ISA-IND@1）
 *
 * 星座电平按 qm 分成三张一维运行期表（int，Q15 原始整数）：
 *   s_ax_qpsk_q15[2] / s_ax_qam16_q15[4] / s_ax_qam64_q15[8]
 * 主机在首次调用前按 Gray 逆映射 + 1/sqrt(norm) 预置（wl_map_table_init）；
 * 主机桩每次内核调用前把表上传到 spad，叶核用 imm[13] 间接 LD（base 常量、
 * 索引运行期）读出电平，取代按 bit 分层 select 的展开链。
 *
 * 叶核只吃 int/double，单符号固定形状；host 侧 wl_map_run_blk 按符号循环。
 * 与 wl_phy.c 的 wl_phy_map 口径一致：电平 (2k-(2^m-1))/sqrt(norm[m])，
 * Gray 映射为 k = v ^ (v>>1)（表按 v 索引，主机预置时取逆）。
 */
#include <stdint.h>

#include "wl_cgra_blk.h"

/* __builtin_assume 只在 clang（cgracc 前端）里生效；GCC 主机/裸机构建
 * 没有这个内建，定义成空宏，保证同一份源码两套工具链都能编。 */
#if !defined(__clang__)
#define __builtin_assume(cond) ((void)0)
#endif

int s_ax_qpsk_q15[2];
int s_ax_qam16_q15[4];
int s_ax_qam64_q15[8];

#define WL_MAP_Q15_SCALE 3.0517578125e-05   /* 2^-15 */

/* Q15 表：索引 = 原始 bits 组合 v，值 = axis(m, gray_inv(v)) / sqrt(norm[m])。
 * QPSK m=1：gray 恒等，电平 ±1/sqrt2。
 * 16QAM m=2：gray^-1 = {0,1,3,2}，电平 (2k-3)/sqrt10。
 * 64QAM m=3：gray^-1 = {0,1,3,2,6,7,5,4}，电平 (2k-7)/sqrt42。 */
void wl_map_table_init(void)
{
    static int ready;
    static const int qpsk[2] = { -23170, 23170 };
    static const int qam16[4] = { -31086, -10362, 31086, 10362 };
    static const int qam64[8] = { -35393, -25286, -5057, -15171,
                                  25286, 35393, 15171, 5057 };
    int i;

    if (ready) return;
    for (i = 0; i < 2; i++) s_ax_qpsk_q15[i] = qpsk[i];
    for (i = 0; i < 4; i++) s_ax_qam16_q15[i] = qam16[i];
    for (i = 0; i < 8; i++) s_ax_qam64_q15[i] = qam64[i];
    ready = 1;
}

__attribute__((noipa)) void wl_map_qpsk_blk(int b0, int b1, double *out)
{
    /* P2.G1a：位域调用方保证 b0/b1 ∈ [0,1]，给表下标一个可证明的区间。 */
    __builtin_assume(b0 >= 0 && b0 < 2);
    __builtin_assume(b1 >= 0 && b1 < 2);
    out[0] = (double)s_ax_qpsk_q15[b0] * WL_MAP_Q15_SCALE;
    out[1] = (double)s_ax_qpsk_q15[b1] * WL_MAP_Q15_SCALE;
}

__attribute__((noipa)) void wl_map_qam16_blk(int b0, int b1, int b2, int b3,
                                             double *out)
{
    /* P2.G1a：b0..b3 ∈ [0,1] → k1/k2 ∈ [0,3]。 */
    __builtin_assume(b0 >= 0 && b0 < 2);
    __builtin_assume(b1 >= 0 && b1 < 2);
    __builtin_assume(b2 >= 0 && b2 < 2);
    __builtin_assume(b3 >= 0 && b3 < 2);
    int k1 = (b0 << 1) | b1;
    int k2 = (b2 << 1) | b3;
    __builtin_assume(k1 >= 0 && k1 < 4);
    __builtin_assume(k2 >= 0 && k2 < 4);

    out[0] = (double)s_ax_qam16_q15[k1] * WL_MAP_Q15_SCALE;
    out[1] = (double)s_ax_qam16_q15[k2] * WL_MAP_Q15_SCALE;
}

__attribute__((noipa)) void wl_map_qam64_blk(int b0, int b1, int b2,
                                             int b3, int b4, int b5, double *out)
{
    /* P2.G1a：b0..b5 ∈ [0,1] → k1/k2 ∈ [0,7]。 */
    __builtin_assume(b0 >= 0 && b0 < 2);
    __builtin_assume(b1 >= 0 && b1 < 2);
    __builtin_assume(b2 >= 0 && b2 < 2);
    __builtin_assume(b3 >= 0 && b3 < 2);
    __builtin_assume(b4 >= 0 && b4 < 2);
    __builtin_assume(b5 >= 0 && b5 < 2);
    int k1 = (b0 << 2) | (b1 << 1) | b2;
    int k2 = (b3 << 2) | (b4 << 1) | b5;
    __builtin_assume(k1 >= 0 && k1 < 8);
    __builtin_assume(k2 >= 0 && k2 < 8);

    out[0] = (double)s_ax_qam64_q15[k1] * WL_MAP_Q15_SCALE;
    out[1] = (double)s_ax_qam64_q15[k2] * WL_MAP_Q15_SCALE;
}

/* host 侧按符号循环（不参与下沉）：bits 已按 qm 对齐，逐符号调对应叶核。 */
void wl_map_run_blk(const uint8_t *bits, int nbits, int qm,
                    double *ore, double *oim)
{
    int ns = nbits / qm;
    int i;
    double t[2];

    wl_map_table_init();
    for (i = 0; i < ns; i++) {
        const uint8_t *b = bits + i * qm;
        if (qm == 2) {
            wl_map_qpsk_blk(b[0] & 1, b[1] & 1, t);
        } else if (qm == 4) {
            wl_map_qam16_blk(b[0] & 1, b[1] & 1, b[2] & 1, b[3] & 1, t);
        } else {
            wl_map_qam64_blk(b[0] & 1, b[1] & 1, b[2] & 1,
                             b[3] & 1, b[4] & 1, b[5] & 1, t);
        }
        ore[i] = t[0];
        oim[i] = t[1];
    }
}