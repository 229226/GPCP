/* wl_emit.h —— 程序层唯一的输出通道（全部落到 wl_am_putstr / wl_am_putch）
 *
 * 规则：programs/ 下**禁止**出现 printf/snprintf/puts/putchar，
 * 任何文本都必须经过本模块。这样"程序到底写了哪些字节"只有一个出入口，
 * 换平台（host / vp / 裸机）时无需改程序。
 *
 * 数值一律先经 wl_fmt 转成定容字符串（无 libc/libm），再整段 putstr，
 * 因此不会出现"半个数字被平台缓冲切开"的情况。
 */
#ifndef WL_EMIT_H
#define WL_EMIT_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

/* ---- 原样文本 ---- */
void wl_emit_str(const char *s);
void wl_emit_nl(void);

/* ---- 整数 ---- */
void wl_emit_u32(uint32_t v);
void wl_emit_u64(uint64_t v);
void wl_emit_i32(int32_t v);
void wl_emit_i64(int64_t v);

/* `%0*x`（zero_pad != 0）或 `%*x`（zero_pad == 0，左补空格） */
void wl_emit_hex(uint32_t v, int width, int zero_pad);

/* ---- 浮点（printf 等价，见 wl_fmt.h） ---- */
void wl_emit_fixed(double v, int digits);                    /* %.Nf  */
void wl_emit_fixed_sign(double v, int digits);               /* %+.Nf */
void wl_emit_sci(double v, int digits);                      /* %.Ne  */
void wl_emit_g(double v, int sig);                           /* %g    */

/* ---- 定宽版本：width > 0 右对齐（左补空格），width < 0 左对齐（右补空格） ---- */
void wl_emit_str_w(const char *s, int width);
void wl_emit_i32_w(int32_t v, int width);
void wl_emit_fixed_w(double v, int digits, int width, int always_sign);
void wl_emit_sci_w(double v, int digits, int width);

/* ---- 文档块标签（平台协议，见 wl_am.h） ---- */
void wl_doc_begin(const char *name);
void wl_doc_end(void);

WL_EXTERN_C_END

#endif /* WL_EMIT_H */
