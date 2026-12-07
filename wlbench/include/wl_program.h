/* wl_program.h —— 程序入口契约（程序层与平台层之间唯一的函数边界）。
 *
 * 平台 main 只做四件事：摘自己的参数 -> 调 wl_program_main -> wl_am_cleanup
 * -> wl_am_halt(返回值)。程序层不感知平台、不开文件、不取时间。
 *
 * 约定：
 *   - 返回 0 = 成功，非 0 = 失败（语义同进程退出码）；
 *   - 程序不得自行退出（不调 exit/abort），一律通过返回值表达结果，
 *     使同一个程序可被"宿主进程"与"裸机死循环"两种平台复用；
 *   - argv 中的落点参数（--result/--heavy-result/--json）与平台参数
 *     （--cycles/--host-cpr/--am-help 等）已由平台在调用前摘除。
 */
#ifndef WL_PROGRAM_H
#define WL_PROGRAM_H

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

int wl_program_main(int argc, char **argv);

WL_EXTERN_C_END

#endif /* WL_PROGRAM_H */
