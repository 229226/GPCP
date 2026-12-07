#ifndef WL_FIXED_H
#define WL_FIXED_H

/* wl_fixed.h —— Q16.16 定点原语契约（cgracc 可下沉叶函数）
 *
 * 全仓唯一的定点实现（core/wl_fixed.c）：host 构建与 CGRA 下沉构建链接同一份
 * C 代码，因此结果逐位一致（R4）。消费方只通过本头的原语做定点运算，
 * 不自建移位宏，避免两套数值语义漂移。
 *
 * 叶函数约束（cgracc 必需）：无结构体参数、无动态下标、无不定长循环；
 * sqrt 的 Newton 迭代固定展开 2 次；不调用本头之外的函数。
 *
 * 饱和语义：from_d / mul / div 的结果一律 clip 到 [INT32_MIN, INT32_MAX]。
 */
#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

/* Q16.16 有符号；值域 [-32768.0, 32768.0)，精度 2^-16 */
typedef int32_t wl_q16;

wl_q16 wl_q16_from_d(double v);         /* round(v*65536)，饱和 */
double wl_q16_to_d(wl_q16 v);           /* v / 65536.0 */
wl_q16 wl_q16_mul(wl_q16 a, wl_q16 b);  /* (int64)a*b >> 16，饱和 */
wl_q16 wl_q16_div(wl_q16 a, wl_q16 b);  /* b==0 -> 饱和(符号同 a)；否则 (a<<16)/b */
wl_q16 wl_q16_sqrt(wl_q16 x);           /* x<0 -> 0；查表初值 + 2 次 Newton，固定展开 */
wl_q16 wl_q16_exp_neg(wl_q16 x);        /* x<0 -> 1.0；否则 e^-x，查表 + 一阶修正 */

WL_EXTERN_C_END

#endif /* WL_FIXED_H */