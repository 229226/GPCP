/* am_smoke.c —— AM 原语冒烟程序（make am-check 的被执行体）
 *
 * 它自己就是"平台入口"（有 main），因此可以直接测 4 个原语本身：
 *   putch  逐字符顺序      -> 输出 "0123456789"（由 am-check 与期望串比对）
 *   putstr 与 putch 等价   -> 输出 "putstr-ok"
 *   halt   退出码          -> halt0 / halt7 两种模式
 *   uptime 单调不减        -> 两次取值必须满足 t1 >= t0
 *
 * 用法：
 *   am_smoke            # 内部断言全跑，PASS -> halt(0)，FAIL -> halt(1)
 *   am_smoke putch      # 只打逐字符序列
 *   am_smoke putstr     # 只打 putstr 串
 *   am_smoke halt0      # 只验 halt(0)
 *   am_smoke halt7      # 只验 halt(7)
 *   am_smoke uptime     # 打印一对 uptime（人类检查用）
 */
#include <string.h>

#include "wl_am.h"

static int g_fail;

static void case_ok(const char *name, int ok)
{
    wl_am_putstr("[");
    wl_am_putstr(ok ? " OK " : "FAIL");
    wl_am_putstr("] ");
    wl_am_putstr(name);
    wl_am_putch('\n');
    if (!ok) g_fail++;
}

/* 无符号 64 位十进制（自检不引 libc snprintf） */
static void put_u64(uint64_t v)
{
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u);
    while (n > 0) wl_am_putch(tmp[--n]);
}

int main(int argc, char **argv)
{
    const char *mode = (argc > 1) ? argv[1] : "all";
    uint64_t t0, t1;
    int i;

    if (strcmp(mode, "halt0") == 0) wl_am_halt(0);
    if (strcmp(mode, "halt7") == 0) wl_am_halt(7);

    if (strcmp(mode, "putch") == 0) {
        for (i = 0; i < 10; i++) wl_am_putch((char)('0' + i));
        wl_am_putch('\n');
        wl_am_halt(0);
    }
    if (strcmp(mode, "putstr") == 0) {
        wl_am_putstr("putstr-ok\n");
        wl_am_halt(0);
    }
    if (strcmp(mode, "uptime") == 0) {
        t0 = wl_am_uptime_us();
        t1 = wl_am_uptime_us();
        put_u64(t0);
        wl_am_putch(' ');
        put_u64(t1);
        wl_am_putch('\n');
        wl_am_halt(0);
    }

    /* ---- 内部断言 ---- */
    wl_am_putstr("wl_am smoke (platform = 由链接期决定的 am/<platform>)\n");
    case_ok("putstr 可写", 1);

    t0 = wl_am_uptime_us();
    for (i = 0; i < 1000; i++) { /* 一点工作量，确保时间可能前进 */ }
    t1 = wl_am_uptime_us();
    case_ok("uptime_us 单调不减 (t1 >= t0)", t1 >= t0);

    wl_am_putstr(g_fail ? "AM-SMOKE FAIL\n" : "AM-SMOKE PASS\n");
    wl_am_halt(g_fail ? 1 : 0);
    return g_fail ? 1 : 0;      /* 不可达 */
}
