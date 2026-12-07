/* wl_emit.c —— 输出原语封装（全部经 AM 4 原语，零 libc I/O） */
#include "wl_emit.h"

#include "wl_am.h"
#include "wl_fmt.h"

/* ---------------------------------------------------------------- 原样文本 */
void wl_emit_str(const char *s)
{
    if (s == 0) return;
    wl_am_putstr(s);
}

void wl_emit_nl(void)
{
    wl_am_putch('\n');
}

/* ---------------------------------------------------------------- 整数 */
void wl_emit_u32(uint32_t v)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_u32(b, (int)sizeof b, v) > 0) wl_am_putstr(b);
}

void wl_emit_u64(uint64_t v)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_u64(b, (int)sizeof b, v) > 0) wl_am_putstr(b);
}

void wl_emit_i32(int32_t v)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_i32(b, (int)sizeof b, v) > 0) wl_am_putstr(b);
}

void wl_emit_i64(int64_t v)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_i64(b, (int)sizeof b, v) > 0) wl_am_putstr(b);
}

void wl_emit_hex(uint32_t v, int width, int zero_pad)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_hex(b, (int)sizeof b, v, width, zero_pad) > 0) wl_am_putstr(b);
}

/* ---------------------------------------------------------------- 浮点 */
void wl_emit_fixed(double v, int digits)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_fixed(b, (int)sizeof b, v, digits, 0) > 0) wl_am_putstr(b);
}

void wl_emit_fixed_sign(double v, int digits)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_fixed(b, (int)sizeof b, v, digits, 1) > 0) wl_am_putstr(b);
}

void wl_emit_sci(double v, int digits)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_sci(b, (int)sizeof b, v, digits) > 0) wl_am_putstr(b);
}

void wl_emit_g(double v, int sig)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_g(b, (int)sizeof b, v, sig) > 0) wl_am_putstr(b);
}

/* ---------------------------------------------------------------- 定宽 */
static void emit_padded(const char *s, int width)
{
    int n = 0, i;
    while (s[n] != '\0') n++;
    if (width > 0) {
        for (i = n; i < width; i++) wl_am_putch(' ');
        wl_am_putstr(s);
    } else if (width < 0) {
        wl_am_putstr(s);
        for (i = n; i < -width; i++) wl_am_putch(' ');
    } else {
        wl_am_putstr(s);
    }
}

void wl_emit_str_w(const char *s, int width)
{
    if (s == 0) s = "";
    emit_padded(s, width);
}

void wl_emit_i32_w(int32_t v, int width)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_i32(b, (int)sizeof b, v) > 0) emit_padded(b, width);
}

void wl_emit_fixed_w(double v, int digits, int width, int always_sign)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_fixed(b, (int)sizeof b, v, digits, always_sign) > 0)
        emit_padded(b, width);
}

void wl_emit_sci_w(double v, int digits, int width)
{
    char b[WL_FMT_BUF];
    if (wl_fmt_sci(b, (int)sizeof b, v, digits) > 0) emit_padded(b, width);
}

/* ---------------------------------------------------------------- 文档块标签 */
void wl_doc_begin(const char *name)
{
    wl_emit_str(WL_AM_BLOCK_PREFIX);
    wl_emit_str(name);
    wl_emit_nl();
}

void wl_doc_end(void)
{
    wl_emit_str(WL_AM_BLOCK_END);
    wl_emit_nl();
}
