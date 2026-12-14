/* SoC 基本功能测试集共用的结果上报/退出约定。
 *
 * 结果区（0x80010000，32-bit words）：
 *   [0]                    marker 0x53554954 ("SUIT")
 *   [1]                    n（结果字数）
 *   [2]                    cgracc_stub_err（搬运/装载/启动失败次数）
 *   [3 .. 3+n)             内核实际输出
 *   [3+n .. 3+2n)          本 bench 内置的预计算期望值
 *   [3+2n]                 PERF_ARRAY_RUNS（本 bench 的 CGRA 启动次数）
 *   [3+2n+1]               结尾字 0x600D
 *
 * 期望值同时写进结果区，方便与 Python 检查器里的独立期望三方对照；
 * 真正判 PASS 的是 check_suite.py 里手算的常量与实际读回值。
 * array_runs 由 check_suite.py 逐 case 断言（== 该 case 预期启动次数）：
 * 防"start 被丢弃但数值碰巧对"这类假阳性（errata-cgra-run-boundary.md 的
 * 教训之一：只对数值不对执行次数的门，覆盖不到执行路径类缺陷）。
 */
#ifndef SUITE_COMMON_H
#define SUITE_COMMON_H

#include <stdint.h>

#include "perf.h"                       /* PERF_ARRAY_RUNS / perf_read */

#define SUITE_RESULT_BASE 0x80010000u
#define SUITE_EXIT_ADDR   0x40010000u
#define SUITE_MARKER      0x53554954u
#define SUITE_EXIT_MAGIC  0x600Du

extern uint32_t cgracc_stub_err;

static inline void suite_report(unsigned n, const int *actual, const int *expected)
{
    volatile uint32_t *r = (volatile uint32_t *)SUITE_RESULT_BASE;
    unsigned i;

    r[0] = SUITE_MARKER;
    r[1] = n;
    r[2] = cgracc_stub_err;
    for (i = 0; i < n; i++)
        r[3 + i] = (uint32_t)actual[i];
    for (i = 0; i < n; i++)
        r[3 + n + i] = (uint32_t)expected[i];
    r[3 + 2 * n] = perf_read(PERF_ARRAY_RUNS);
    r[3 + 2 * n + 1] = SUITE_EXIT_MAGIC;

    __asm__ __volatile__("fence iorw, iorw" ::: "memory");
    *(volatile uint32_t *)SUITE_EXIT_ADDR = SUITE_EXIT_MAGIC;
}

#endif /* SUITE_COMMON_H */
