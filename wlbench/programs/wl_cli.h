/* wl_cli.h —— benchmark 参数解析（契约层，跨平台一字不改）
 *
 * 为什么 CLI 属于程序而不属于平台：参数语义是契约（docs/cli.md），
 * 必须 host / vp / 裸机完全一致；只有"参数解析结果的文本落在哪"才是平台的事。
 */
#ifndef WL_CLI_H
#define WL_CLI_H

#include "wl_compat.h"

#include "wl_heavy.h"
#include "wlbench.h"

WL_EXTERN_C_BEGIN

/* wl_cli_parse 的返回码 */
#define WL_CLI_OK    0      /* 解析成功，继续跑 */
#define WL_CLI_HELP  1      /* 已打印用法，主流程应返回 0 */
#define WL_CLI_ERR   2      /* 已打印诊断，主流程应返回 1 */

typedef struct {
    wl_config    cfg;
    wl_heavy_cfg hc;
    int quiet;          /* 抑制人类摘要（不影响文档块与 BENCH-RX） */
    int repeat;         /* 重复跑并把结果字逐值比对 */
    int bench_rx;       /* 单链路 prepare+RX 计时次数，0 = 不测 */
    int heavy;          /* 是否跑重负载算子 */
} wl_cli;

/* 解析 argv（平台已摘除落点参数与平台参数）。返回 WL_CLI_*。 */
int wl_cli_parse(int argc, char **argv, wl_cli *o);

/* 打印用法（文本属程序语义，与改造前逐字一致）。 */
void wl_cli_usage(void);

WL_EXTERN_C_END

#endif /* WL_CLI_H */
