#ifndef WL_DEMAP_CGRA_H
#define WL_DEMAP_CGRA_H

/* wl_demap_cgra.h —— 逐符号 max-log 解映射叶核（C-DEMAP@1）
 *
 * 三个入口分别对应 QPSK/16QAM/64QAM，每次只解一个符号并写固定个数的
 * int16 LLR（2/4/6）。星座电平与 wl_phy.c 的 ph_axis_amp 使用同一套
 * 归一化常量（sqrt(2)/sqrt(10)/sqrt(42)），量化到 Q16 静态表。
 *
 * LLR 口径与浮点版 wl_phy_demap 一致：bit=1 与 bit=0 的最近点平方距离
 * 之差乘 1/sigma2，限幅到 ±64，再以 ×64 定标写入 int16。
 *
 * 叶函数约束：单符号、无外部状态、循环上界为编译期常量、只调用
 * wl_fixed.h 的 Q16 原语。
 */
#include <stdint.h>

#include "wl_compat.h"
#include "wl_fixed.h"

#define WL_DEMAP_QPSK_LLR  2
#define WL_DEMAP_QAM16_LLR 4
#define WL_DEMAP_QAM64_LLR 6

WL_EXTERN_C_BEGIN

void wl_demap_qpsk_sym_cgra(wl_q16 yr, wl_q16 yi, wl_q16 sigma2,
                            int16_t *llr2);
void wl_demap_qam16_sym_cgra(wl_q16 yr, wl_q16 yi, wl_q16 sigma2,
                             int16_t *llr4);
void wl_demap_qam64_sym_cgra(wl_q16 yr, wl_q16 yi, wl_q16 sigma2,
                             int16_t *llr6);

WL_EXTERN_C_END

#endif /* WL_DEMAP_CGRA_H */