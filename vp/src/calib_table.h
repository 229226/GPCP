/* calib_table.h —— CPU 指令数标定表读取器（纯 C，无第三方依赖）
 *
 * 读 vp/calib/cpu_insn_table.json（schema v1，见 docs/calib-table-schema.md），
 * 校验 wlbench 源指纹 digest，按 (preset, seed, n_ue, slots) 查动态 RV64 指令数。
 * 解析器针对本 schema 手写极小实现：只做成员定位与标量提取，不做通用 JSON。
 *
 * 状态语义（架构 §4.4，Q3 拍板）：
 *   CALIB_OK                  命中
 *   CALIB_MISS_NO_TABLE       表文件缺失 / JSON 解析失败
 *   CALIB_MISS_FINGERPRINT    表内 digest ≠ 编译期注入的 WB_CALIB_DIGEST
 *   CALIB_MISS_NO_ENTRY       键 (preset, seed, n_ue) 无表项
 *   CALIB_MISS_LOW_CONFIDENCE 表项 low_confidence=true 且 slots 非锚点
 */
#ifndef GPCP_CALIB_TABLE_H
#define GPCP_CALIB_TABLE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum calib_status {
    CALIB_OK = 0,
    CALIB_MISS_NO_TABLE = 1,
    CALIB_MISS_FINGERPRINT = 2,
    CALIB_MISS_NO_ENTRY = 3,
    CALIB_MISS_LOW_CONFIDENCE = 4
} calib_status;

/* 状态 → dump 行字符串（"ok" / "missing(no-table)" / ...）。 */
const char *calib_status_str(calib_status s);

/* 读表 + 指纹校验。expected_digest 为编译期注入的 WB_CALIB_DIGEST；
 * 为 NULL/空串时跳过指纹比对（仅测试用）。可重复调用（重新加载）。 */
calib_status calib_load(const char *path, const char *expected_digest);

/* 按 (preset, seed, n_ue, slots) 查动态指令数：insn = round(C0 + C1·slots)。
 * low_confidence 表项：非锚点 slots 返回 CALIB_MISS_LOW_CONFIDENCE；
 * 精确锚点命中时回退用实测锚点值（不走拟合线，保精度）。
 * 需先 calib_load 成功；slots 必须 >= 1。 */
calib_status calib_lookup(const char *preset, long seed, long n_ue, long slots,
                          uint64_t *insn);

/* 按 (preset, seed, n_ue, slots) 查"被 CGRA 下沉内核"的 CPU self 指令数之和。
 * names 为空格分隔的内核名（通常来自 CGRACC_WEAK）；表中没有的内核计 0，
 * 并通过 n_matched/n_total 报告命中情况（未命中不静默吞掉，由调用方告警）。
 * 需先 calib_load 成功且同键表项存在，否则返回 0。 */
uint64_t calib_offload_insn(const char *preset, long seed, long n_ue, long slots,
                            const char *names, int *n_matched, int *n_total);

/* 最近一次 calib_load 的表项数（诊断用；未加载/加载失败为 0）。 */
int calib_entry_count(void);

#ifdef __cplusplus
}
#endif

#endif /* GPCP_CALIB_TABLE_H */
