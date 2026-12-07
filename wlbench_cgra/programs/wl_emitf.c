/* wl_emitf.c —— 自检专用变参输出（见 wl_emitf.h 的边界说明）
 *
 * 支持自检实际用到的子集：宽度 / 左对齐 / 补零 / 正号 / 精度，转换
 * d i u x X s c e E f g G %%；长度修饰 l / ll / z 按 64 位取值。
 * 不支持的转换按原样输出（可见即可，不会静默丢内容）。
 */
#include "wl_emitf.h"

#include <stdarg.h>

#include "wl_am.h"
#include "wl_emit.h"
#include "wl_fmt.h"

#define WL_EMITF_BUF WL_FMT_BUF

/* 单个字段：先格式化到 s，再按 width / '-' / '0' 决定补齐方式 */
static void emit_field(const char *s, int width, int left, int zero)
{
    int len = 0, i;
    while (s[len] != '\0') len++;
    if (width <= len) { wl_emit_str(s); return; }
    if (left) {
        wl_emit_str(s);
        for (i = len; i < width; i++) wl_am_putch(' ');
        return;
    }
    if (zero && (s[0] == '-' || s[0] == '+')) {
        wl_am_putch(s[0]);
        for (i = len; i < width; i++) wl_am_putch('0');
        wl_emit_str(s + 1);
        return;
    }
    for (i = len; i < width; i++) wl_am_putch(zero ? '0' : ' ');
    wl_emit_str(s);
}

static void emitf_va(const char *fmt, va_list ap)
{
    int i = 0;

    while (fmt != 0 && fmt[i] != '\0') {
        int left = 0, zero = 0, plus = 0, width = 0, prec = -1;
        int has_prec = 0, wide = 0;
        char conv;
        char buf[WL_EMITF_BUF];

        if (fmt[i] != '%') { wl_am_putch(fmt[i]); i++; continue; }
        i++;
        if (fmt[i] == '%') { wl_am_putch('%'); i++; continue; }

        for (;; i++) {                       /* flags */
            if (fmt[i] == '-') left = 1;
            else if (fmt[i] == '0') zero = 1;
            else if (fmt[i] == '+') plus = 1;
            else if (fmt[i] == ' ') { /* 自检未用，忽略 */ }
            else break;
        }
        while (fmt[i] >= '0' && fmt[i] <= '9') {     /* width */
            width = width * 10 + (fmt[i] - '0');
            i++;
        }
        if (fmt[i] == '.') {                          /* precision */
            i++;
            prec = 0;
            has_prec = 1;
            while (fmt[i] >= '0' && fmt[i] <= '9') {
                prec = prec * 10 + (fmt[i] - '0');
                i++;
            }
        }
        if (fmt[i] == 'z' || fmt[i] == 'l') {         /* length */
            wide = 1;
            i++;
            if (fmt[i] == 'l') i++;
        } else if (fmt[i] == 'h') {
            i++;
            if (fmt[i] == 'h') i++;
        }
        conv = fmt[i];
        if (conv == '\0') { wl_am_putch('%'); break; }
        i++;

        switch (conv) {
        case 'd':
        case 'i': {
            int64_t v = wide ? (int64_t)va_arg(ap, long long)
                             : (int64_t)va_arg(ap, int);
            if (wl_fmt_i64(buf, (int)sizeof buf, v) > 0)
                emit_field(buf, width, left, zero);
            break;
        }
        case 'u': {
            uint64_t v = wide ? (uint64_t)va_arg(ap, unsigned long long)
                              : (uint64_t)va_arg(ap, unsigned int);
            if (wl_fmt_u64(buf, (int)sizeof buf, v) > 0)
                emit_field(buf, width, left, zero);
            break;
        }
        case 'x':
        case 'X': {
            uint32_t v = wide ? (uint32_t)va_arg(ap, unsigned long long)
                              : va_arg(ap, unsigned int);
            if (wl_fmt_hex(buf, (int)sizeof buf, v, width, zero) > 0) {
                if (conv == 'X') {              /* %X 用大写数字 */
                    int k = 0;
                    while (buf[k] != '\0') {
                        if (buf[k] >= 'a' && buf[k] <= 'f')
                            buf[k] = (char)(buf[k] - 'a' + 'A');
                        k++;
                    }
                }
                emit_field(buf, 0, left, 0);
            }
            break;
        }
        case 'c': {
            int c = va_arg(ap, int);
            buf[0] = (char)c;
            buf[1] = '\0';
            emit_field(buf, width, left, 0);
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            emit_field(s != 0 ? s : "(null)", width, left, 0);
            break;
        }
        case 'f': {
            double v = va_arg(ap, double);
            if (wl_fmt_fixed(buf, (int)sizeof buf, v,
                             has_prec ? prec : 6, plus) > 0)
                emit_field(buf, width, left, zero);
            break;
        }
        case 'e':
        case 'E': {
            double v = va_arg(ap, double);
            if (wl_fmt_sci(buf, (int)sizeof buf, v, has_prec ? prec : 6) > 0) {
                if (conv == 'E') {
                    int k = 0;
                    while (buf[k] != '\0') {
                        if (buf[k] == 'e') buf[k] = 'E';
                        k++;
                    }
                }
                emit_field(buf, width, left, zero);
            }
            break;
        }
        case 'g':
        case 'G': {
            double v = va_arg(ap, double);
            if (wl_fmt_g(buf, (int)sizeof buf, v, has_prec ? prec : 6) > 0)
                emit_field(buf, width, left, zero);
            break;
        }
        default:
            wl_am_putch('%');
            wl_am_putch(conv);
            break;
        }
    }
}

void wl_emitf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    emitf_va(fmt, ap);
    va_end(ap);
}
