/* am/vp/am_vp.c —— VP（架构级虚拟原型）平台实现
 *
 * 只依赖 wl_am.h / wl_program.h 与 VP 侧导出的 **C 链接符号**；
 * 刻意不 include gpcp_vp.h（那是 C++ 头），因此本文件能被 C 编译器编译，
 * 也让"平台可插拔"这件事在源码层面可验证：换 am/host → am/vp 只换目录。
 *
 * VP 专有参数（由本平台从 argv 摘除，程序看不到）：
 *   --cycles FILE     周期账本落点（gpcp_vp_dump）
 *   --host-cpr F      每次阵列 run 折算的主机 C 代码周期（0 = 不建模，默认）
 *   --am-help         平台帮助
 * 落点参数（--result/--heavy-result/--json）由 am/common/am_sink 统一摘除。
 *
 * 时间语义：VP 只有"阵列周期"这一个时间源，纯 CPU 执行不推进周期，
 * 因此 wl_am_uptime_us() 默认返回 0（显式声明"该平台不建模墙钟"），
 * --bench-rx 的耗时数值在 VP 上无意义（见 docs/am.md）。开 --host-cpr 后
 * 周期会随阵列 run 推进，uptime 才有非零值。
 */
#include <stdlib.h>
#include <string.h>

#include "wl_am.h"
#include "wl_program.h"

#include "am_sink.h"

/* ---- VP 侧 C 链接接口（gpcp_vp.h 中已 extern "C"） ---- */
extern void     gpcp_vp_reset(void);
extern uint64_t gpcp_vp_cycles(void);
extern uint32_t gpcp_vp_errors(void);
extern uint32_t gpcp_vp_run_count(void);
extern void     gpcp_vp_dump(const char *path);
extern void     gpcp_vp_set_host_cycles_per_run(double c);

/* 声明时钟：与 make CLOCK=500 一致。置 0 表示"该平台不建模时间"。 */
#ifndef WL_VP_CLOCK_MHZ
#define WL_VP_CLOCK_MHZ 500u
#endif

static const char *g_cycles_path;   /* --cycles 落点（平台自己的账本，不是文本流） */
static double      g_host_cpr;      /* --host-cpr */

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
#if WL_VP_CLOCK_MHZ
    /* 周期 -> 微秒：cycles * 1e6 / (MHz * 1e6) * 1e6 = cycles * 1e6 / MHz */
    return gpcp_vp_cycles() * 1000000ull / (uint64_t)WL_VP_CLOCK_MHZ;
#else
    return 0u;      /* 显式声明：该平台不提供时间 */
#endif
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
        "wlbench am/vp —— GPCP 虚拟原型平台层帮助（4 原语同 host）\n"
        "用法: gpcp-vp [benchmark 选项] [平台选项]\n\n"
        "[平台选项]（由 am/vp 从 argv 摘除，程序层看不到）\n"
        "  --result FILE         结果字块落点\n"
        "  --heavy-result FILE   重负载结果块落点（同时等价于 --heavy）\n"
        "  --json FILE           JSON 摘要落点\n"
        "  --cycles FILE         周期账本落点（64 计数器 + 逐 run 周期）\n"
        "  --host-cpr F          每次阵列 run 的主机周期折算（0 = 不建模，默认）\n"
        "  --am-help             打印本帮助并退出 0\n\n"
        "benchmark 选项见 --help。VP 不建模墙钟：--bench-rx 的耗时无意义。\n");
}

/* 摘除 VP 专有参数（就地压缩 argv）。返回 0 = 正常；1 = 参数错误。 */
static int vp_args(int *argc, char ***argv)
{
    char **a;
    int n, i, keep = 1, bad = 0;

    if (argc == 0 || argv == 0 || *argv == 0) return 0;
    n = *argc;
    a = *argv;

    for (i = 1; i < n; ) {
        const char *k = a[i];
        if (strcmp(k, "--cycles") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            g_cycles_path = a[i + 1];
            i += 2;
        } else if (strcmp(k, "--host-cpr") == 0) {
            if (i + 1 >= n) { a[keep++] = a[i]; i++; continue; }
            g_host_cpr = strtod(a[i + 1], 0);
            i += 2;
        } else {
            a[keep++] = a[i];
            i++;
        }
    }
    a[keep] = 0;
    *argc = keep;
    return bad;
}

int wl_am_init(int *argc, char ***argv, int *exit_code)
{
    int i, n;

    g_cycles_path = 0;
    g_host_cpr = 0.0;

    gpcp_vp_reset();
    gpcp_vp_set_host_cycles_per_run(0.0);

    if (wl_sink_init_args(argc, argv) != 0) {   /* 落点参数 */
        *exit_code = 1;
        return 1;
    }
    if (vp_args(argc, argv) != 0) {             /* 平台专有参数 */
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
    gpcp_vp_set_host_cycles_per_run(g_host_cpr);
    return 0;
}

int wl_am_cleanup(void)
{
    int bad = wl_sink_close_all();
    if (g_cycles_path != 0) gpcp_vp_dump(g_cycles_path);
    return bad;
}

#ifndef WL_AM_NO_MAIN
int main(int argc, char **argv)
{
    int rc, code = 0;

    if (wl_am_init(&argc, &argv, &code) != 0) wl_am_halt(code);
    rc = wl_program_main(argc, argv);
    if (wl_am_cleanup() != 0 && rc == 0) rc = 1;
    if (gpcp_vp_errors() != 0 && rc == 0) rc = 2;   /* 保留旧语义：VP 内部错误 -> 2 */
    wl_am_halt(rc);
    return rc;      /* 不可达 */
}
#endif /* WL_AM_NO_MAIN */
