/* wl_report.h —— 结果文本产出（结果字块 / heavy 块 / JSON / 人类摘要）
 *
 * 输出格式是契约（testbench/ 与 eval/ 下的 Python 直接解析），因此本模块的
 * 每个字节都必须与改造前 host_main.c 的 printf 逐字一致；数值排版全部
 * 委托 wl_fmt（printf 等价，见 wl_fmt.c 的 TwoProduct 说明）。
 *
 * 三个"可落盘文档"用 `# am-block <name>` 标签包起来：
 *   - 标签行由平台剥离，永不出现在任何落点文件里，因此文件内容逐字不变；
 *   - 未注册的落点对应的块被平台整块丢弃（--quiet 且无 --result 时零输出）。
 */
#ifndef WL_REPORT_H
#define WL_REPORT_H

#include <stdint.h>

#include "wl_compat.h"

#include "wl_heavy.h"
#include "wlbench.h"

WL_EXTERN_C_BEGIN

/* `# wlbench result v%u: index value` + WL_RESULT_WORDS 行 `索引 值` */
void wl_report_result_block(const uint32_t *words);

/* `# wlbench heavy result v%u` + WL_HEAVY_RESULT_WORDS 行 `索引 值` */
void wl_report_heavy_block(const wl_heavy_cfg *hc, const wl_heavy_stats *hs,
                           const uint32_t *heavy_words);

/* 人类摘要（控制台，--quiet 时由主流程跳过） */
void wl_report_summary(const wl_config *c, const uint32_t *words);
void wl_report_heavy_summary(const wl_heavy_cfg *hc, const wl_heavy_stats *hs);

/* JSON 摘要文档（含 cfg 与 309 字 v5 字段值） */
void wl_report_json(const wl_config *c, const uint32_t *words);

WL_EXTERN_C_END

#endif /* WL_REPORT_H */
