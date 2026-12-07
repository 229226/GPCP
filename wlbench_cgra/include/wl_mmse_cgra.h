#ifndef WL_MMSE_CGRA_H
#define WL_MMSE_CGRA_H

/* wl_mmse_cgra.h —— 单抽头 MMSE 均衡固定形状叶核（C-MMSE@1）
 *
 * 固定 3276 个 SC（273 PRB × 12），逐 SC 计算 y * conj(h) / (|h|^2 + sigma2)。
 * 入参/出参 Q16 分离 re/im，全部裸指针 + 编译期常量上界，供 cgracc 下沉。
 */
#include <stdint.h>

#include "wl_compat.h"
#include "wl_fixed.h"

WL_EXTERN_C_BEGIN

#define WL_MMSE_CGRA_NSC 3276 /* 273 PRB × 12 */

/* 三组数组（yr/yi/hr/hi）长度均须 ≥ WL_MMSE_CGRA_NSC；or_/oi 同长写入。 */
void wl_mmse_eq_cgra(const wl_q16 *yr, const wl_q16 *yi,
                     const wl_q16 *hr, const wl_q16 *hi,
                     wl_q16 sigma2, wl_q16 *or_, wl_q16 *oi);

WL_EXTERN_C_END

#endif /* WL_MMSE_CGRA_H */