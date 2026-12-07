/* wl_fmt.h —— 无 libc / libm 的定容格式化（printf 逐字等价）
 *
 * 为什么不用 snprintf：程序层要能被裸机平台提供，裸机没有 stdio；而输出
 * 格式又是契约（testbench/ 与 eval/ 下的 Python 直接解析），必须与改造前
 * 的 printf 逐字一致 —— 包括 round-half-to-even 与 `-0.0` 的负号。
 *
 * 逐字等价的做法（见 wl_fmt.c 的 two_prod）：
 *   浮点不用"字符串移位 + 猜测"，而是用 Dekker TwoProduct 求出 a*b 的**精确**
 *   残留项 e，于是 `p + e` 就是精确乘积；再对 `frac + e` 与 0.5 做**精确**
 *   比较（两个 double 直接比大小即精确），平局按 printf 的取偶规则收尾。
 *   因此 `%.Nf` / `%.Ne` / `%g` 与 glibc 逐字一致，不需要 libm 的 fma/floor。
 *
 * 全部函数写入调用方缓冲并以 '\0' 结尾，返回长度（不含 '\0'）；缓冲不足返回 -1。
 */
#ifndef WL_FMT_H
#define WL_FMT_H

#include <stdint.h>

#include "wl_compat.h"

/* 建议缓冲大小：最长的 `%.9f` 也远小于此 */
#define WL_FMT_BUF 48

WL_EXTERN_C_BEGIN

/* 整数：等价 `%u` / `%llu` / `%d` / `%lld` */
int wl_fmt_u32(char *buf, int cap, uint32_t v);
int wl_fmt_u64(char *buf, int cap, uint64_t v);
int wl_fmt_i32(char *buf, int cap, int32_t v);
int wl_fmt_i64(char *buf, int cap, int64_t v);

/* 十六进制：等价 `%0*x`（zero_pad != 0）或 `%*x`（zero_pad == 0，左补空格） */
int wl_fmt_hex(char *buf, int cap, uint32_t v, int width, int zero_pad);

/* 定点：等价 `%.Nf`（always_sign != 0 时为 `%+.Nf`）。digits ∈ [0, 22]。
 * 定义域：|v| * 10^digits < 1.8e19（可被 uint64 承载），界外返回 -1。
 * 本仓的输出值（Mb/s / 百分比 / dB / 码率 / PRB 均值）全部远在界内。 */
int wl_fmt_fixed(char *buf, int cap, double v, int digits, int always_sign);

/* 科学计数：等价 `%.Ne`。digits ∈ [0, 9]；指数至少两位并带符号（`e+02`）。 */
int wl_fmt_sci(char *buf, int cap, double v, int digits);

/* 通用浮点：等价 `%g`（sig = 有效位数，printf 默认 6）。 */
int wl_fmt_g(char *buf, int cap, double v, int sig);

WL_EXTERN_C_END

#endif /* WL_FMT_H */
