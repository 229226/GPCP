/* am_sink.h —— 落点路由与行缓冲（host / vp 共用的平台内部件）
 *
 * 职责（不属于 4 原语，是平台的实现细节）：
 *   1. 行缓冲：把 putch/putstr 拼成整行，才能识别 `# am-block` 标签行；
 *   2. 标签路由：标签行被剥离，后续行改写到对应落点；未注册的落点整块丢弃；
 *   3. 落点管理：`--result` / `--heavy-result` / `--json` 三个落点文件的
 *      打开、写入、关闭与错误上报；
 *   4. 参数摘除：把上述三个参数从 argv 就地摘掉，程序只看得到 benchmark 参数。
 *
 * 为什么放在 am/ 而不是 programs/：程序一旦 fopen 就自带文件系统假设，
 * 裸机/仿真器无法复用；"这段文本落到哪"是 I/O 配置，属平台。
 *
 * 约束：本文件只被 am/<platform>/ 使用，programs/ 与 core/ 不得包含它。
 */
#ifndef AM_SINK_H
#define AM_SINK_H

#include <stdio.h>

#include "wl_am.h"

WL_EXTERN_C_BEGIN

/* ---------------------------------------------------------------- 落点编号
 * 编号连续且 >= 0；DISCARD 用 -1 表示（宏，不占数组槽）。
 */
#define WL_SINK_CONSOLE   0     /* 默认 sink：stdout */
#define WL_SINK_RESULT    1     /* --result FILE */
#define WL_SINK_HEAVY     2     /* --heavy-result FILE */
#define WL_SINK_JSON      3     /* --json FILE */
#define WL_SINK_COUNT     4

#define WL_SINK_DISCARD  (-1)

/* 摘除落点参数并打开文件。argv 就地压缩（*argc 递减）。
 *
 * 语义保持：
 *   - `--heavy-result F` 在摘除时把该 token 就地改写为 `--heavy`（更短，
 *     同一块内存可容纳），因此"只给重负载落点也会跑重负载"的旧行为不变；
 *   - `--result F` / `--json F` 只摘除，不留下任何程序可见痕迹；
 *   - 只有"选项后面确实跟了值"才按落点参数处理，否则原样保留让程序报错。
 *
 * 返回 0 = 正常；非 0 = 有落点打不开（诊断已打印，调用方应以 exit_code=1 退出）。
 */
int wl_sink_init_args(int *argc, char ***argv);

/* 4 原语的实际落地（由 am/<platform>/am_*.c 的 wl_am_putch/putstr 调用）。 */
void wl_sink_putch(char c);
void wl_sink_putstr(const char *s);

/* 把行缓冲里未成行的内容刷出去，并 fflush 全部落点。 */
void wl_sink_flush_all(void);

/* 刷净 + 关闭全部落点文件。返回 0 = 正常；非 0 = 至少一个落点写失败。 */
int wl_sink_close_all(void);

/* 落点文件的路径；未注册返回 0。 */
const char *wl_sink_path(int which);

/* 落点是否已打开。 */
int wl_sink_is_open(int which);

/* 诊断镜像（P2-3）：开启后，以 `wlbench: ` 开头的行在落到默认 sink 之外，
 * 额外镜像到 stderr。只有 host 平台会开启（保留改造前的 stderr 体检习惯）；
 * 不开时行为退回"单一 putch 流"。 */
void wl_sink_set_stderr_mirror(int on);

WL_EXTERN_C_END

#endif /* AM_SINK_H */
