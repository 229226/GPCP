/* wl_am.h —— AM（Abstract Machine）契约：程序与平台之间唯一允许的通道。
 *
 * 设计原则（一生一芯 AM 风格）：
 *   1. 程序只调下面 4 个原语，不感知"落到终端还是文件"，不感知平台是否有 OS；
 *   2. 每个平台在 am/<platform>/ 实现这 4 个原语 + 一个 main，换平台只换目录；
 *   3. 平台不得把任何 libc/libm/OS 依赖泄漏给 programs/ 或 core/；
 *   4. 本头文件同时是纯 C11 与 C++17 头（见 wl_compat.h），不含任何实现。
 */
#ifndef WL_AM_H
#define WL_AM_H

#include <stdint.h>

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

/* ---------------------------------------------------------------- 4 个原语 */

/* 输出单个字符。语义约束：
 *   - 无返回值、无失败上报（平台侧失败由 wl_am_cleanup() 汇报）；
 *   - 允许平台内部行缓冲（宿主平台的落点路由需要行缓冲），但 wl_am_cleanup()
 *     必须把所有缓冲刷净，因此程序不必、也不得自行 flush；
 *   - 逐字符顺序必须与调用顺序一致。 */
void wl_am_putch(char c);

/* 输出以 '\0' 结尾的字符串（不含结尾 '\0'）。等价于逐字符 wl_am_putch，
 * 平台可整体优化（fputs/块写），但输出字节序列必须完全等价。 */
void wl_am_putstr(const char *s);

/* 终止本程序，不返回。code 语义与进程退出码一致：0 = 成功。
 * 只允许平台在 main 末尾调用；程序层通过 wl_program_main 的返回值表达结果
 * （唯一例外：P2 裸机骨架内部的死循环实现）。 */
WL_NORETURN void wl_am_halt(int code);

/* 单调不减的微秒计时（用于 --bench-rx / perf_probe 的自测耗时）。
 *   - 单位固定为微秒；分辨率为 1 µs；
 *   - 平台不建模时间时返回 0（此时耗时类输出无意义，必须在 docs/am.md 声明）；
 *   - 与墙钟无关，不得回绕（uint64 可以覆盖 58 万年，不需要处理回绕）。 */
uint64_t wl_am_uptime_us(void);

/* ------------------------------------------------------- 平台生命周期（平台实现） */

/* 平台初始化：**从 argv 摘除平台自己的参数**（含三个落点参数），并完成平台侧准备。
 * 返回 0：正常，请继续调用 wl_program_main(argc, argv)（argv 已被就地压缩）；
 * 返回 1：平台已自行处理完毕（如 --am-help），调用方应立即 wl_am_halt(*exit_code)；
 * exit_code：仅当返回 1 时有意义，语义同进程退出码。
 * 约定：平台只能摘除自己认识的参数，未知参数一律留给程序去报错
 *       （否则 "--result 被吞掉" 这类回归不会暴露）。 */
int wl_am_init(int *argc, char ***argv, int *exit_code);

/* 平台清理：刷净缓冲、关闭落点文件、dump 平台统计。
 * 返回 0 = 正常；非 0 = 平台侧有错误（落点写失败 / 平台自检计数非零）。
 * 必须在 wl_program_main 返回之后、wl_am_halt 之间调用，且只调一次。 */
int wl_am_cleanup(void);

/* ------------------------------------------------- 文档块标签约定（非函数、非原语）
 *
 * 程序要在"可落盘文档"（结果字块 / heavy 块 / JSON）前后各打印一行标签：
 *     # am-block <name>\n      ... 文档内容 ...      # am-block end\n
 * 标签行是**平台协议**，由平台在行缓冲中被识别并**剥离**（不写进任何落点）；
 * 平台据 <name> 选择落点（--result / --heavy-result / --json）；未注册的落点
 * 对应的文档块整体丢弃。标签不属于任何文件内容，因此落点文件与改造前逐字一致。
 * 这样程序只表达"这段文本是什么"，平台只表达"这类文本落哪里"，
 * 二者都不需要知道对方的实现，也不需要第 5 个原语。
 *
 * 注意：标签是**可选**协议。最简程序（如 programs/wl_run.c 的单流模式）不
 * 打印任何标签，它的全部输出都进默认 sink，行为与"没有本协议"完全一致。
 */
#define WL_AM_BLOCK_PREFIX  "# am-block "
#define WL_AM_BLOCK_END     "# am-block end"

#define WL_AM_DOC_RESULT    "result"   /* → --result FILE      */
#define WL_AM_DOC_HEAVY     "heavy"    /* → --heavy-result FILE */
#define WL_AM_DOC_JSON      "json"     /* → --json FILE        */

WL_EXTERN_C_END

#endif /* WL_AM_H */
