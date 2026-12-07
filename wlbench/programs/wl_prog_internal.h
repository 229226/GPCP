/* wl_prog_internal.h —— programs/ 内部共享声明（不对平台暴露）
 *
 * 只放"多个程序 TU 都要用、但对外没有意义"的东西：
 *   - 64 位拆字还原 wl_rd64；
 *   - 把 wl_cli.h / wl_report.h 收在一个入口，widow 主流程只 include 本文件。
 */
#ifndef WL_PROG_INTERNAL_H
#define WL_PROG_INTERNAL_H

#include <stdint.h>

#include "wl_compat.h"

#include "wl_heavy.h"
#include "wlbench.h"

#include "wl_cli.h"
#include "wl_report.h"

WL_EXTERN_C_BEGIN

/* 结果字里 `_LO/_HI` 成对字段的还原：lo | (hi << 32)。 */
uint64_t wl_rd64(const uint32_t *w, int idx);

WL_EXTERN_C_END

#endif /* WL_PROG_INTERNAL_H */
