/* am/host/am_host.c —— host 平台：4 原语 + 平台生命周期 + main
 *
 * 这是"唯一允许碰 OS/POSIX"的文件：
 *   - putch/putstr -> am/common 的行缓冲与落点路由（最终 fwrite 到 stdout/文件）
 *   - halt         -> 刷净缓冲后 exit(code)
 *   - uptime_us    -> clock_gettime(CLOCK_MONOTONIC)，微秒单调
 *   - init         -> 摘落点参数（--result/--heavy-result/--json）、处理 --am-help
 *   - main         -> init -> wl_program_main -> cleanup -> halt
 *
 * _POSIX_C_SOURCE 只在这里定义：核心库与程序层永远看不到它。
 */
#if !defined(_POSIX_C_SOURCE) || (_POSIX_C_SOURCE < 200809L)
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "wl_am.h"
#include "wl_program.h"

#include "am_sink.h"

/* ---------------------------------------------------------------- 4 原语 */
void wl_am_putch(char c)
{
    wl_sink_putch(c);
}

void wl_am_putstr(const char *s)
{
    wl_sink_putstr(s);
}

uint64_t wl_am_uptime_us(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0u;
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)(ts.tv_nsec / 1000);
}

WL_NORETURN void wl_am_halt(int code)
{
    wl_sink_flush_all();
    exit(code);
}

/* ---------------------------------------------------------------- 平台生命周期 */
static void am_usage(void)
{
    wl_am_putstr(
        "wlbench am/host —— host 平台层帮助（4 原语：putch/putstr/halt/uptime_us）\n"
        "用法: wlbench_host [benchmark 选项] [平台选项]\n\n"
        "[平台选项]（由 am/host 从 argv 摘除，程序层看不到）\n"
        "  --result FILE         结果字块落点\n"
        "  --heavy-result FILE   重负载结果块落点（同时等价于 --heavy）\n"
        "  --json FILE           JSON 摘要落点\n"
        "  --am-help             打印本帮助并退出 0\n\n"
        "benchmark 选项见 --help。落点未给出时，对应文档块整体丢弃。\n");
}

int wl_am_init(int *argc, char ***argv, int *exit_code)
{
    int i, n;

    /* host 保留改造前的诊断习惯：`wlbench: ` 前缀行额外镜像到 stderr。 */
    wl_sink_set_stderr_mirror(1);

    if (wl_sink_init_args(argc, argv) != 0) {
        *exit_code = 1;
        return 1;
    }
    n = *argc;
    for (i = 1; i < n; i++) {
        if (strcmp((*argv)[i], "--am-help") == 0) {
            am_usage();
            *exit_code = 0;
            return 1;
        }
    }
    return 0;
}

int wl_am_cleanup(void)
{
    return wl_sink_close_all();
}

/* 自检程序（phy_selftest / heavy_selftest / perf_probe）自己有 main，
 * 因此它们链接 am_host.c 的 `-DWL_AM_NO_MAIN` 变体对象：原语实现完全同一份，
 * 只是不重复定义 main。 */
#ifndef WL_AM_NO_MAIN
int main(int argc, char **argv)
{
    int rc, code = 0;

    if (wl_am_init(&argc, &argv, &code) != 0) wl_am_halt(code);
    rc = wl_program_main(argc, argv);
    if (wl_am_cleanup() != 0 && rc == 0) rc = 1;
    wl_am_halt(rc);
    return rc;      /* 不可达（wl_am_halt 不返回） */
}
#endif /* WL_AM_NO_MAIN */
