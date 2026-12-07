/* wl_emitf.h —— 自检程序专用的变参输出薄封装（**不参与主程序链接**）
 *
 * 为什么需要它：programs/ 下三个自检程序（phy_selftest / heavy_selftest /
 * perf_probe）原本用 printf 打印约 30 处定宽数值表格，若逐处改写成
 * wl_emit_* 调用，既冲淡了可读性，也把"自检数值排版"与"契约文本"混在一起。
 * 这里提供一个只支持自检实际用到的那一小撮转换的变参封装：
 *
 *     %[-+ 0][width][.prec]{d,i,u,x,X,s,c,e,E,f,g,G,%%}，长度修饰 l / ll / z 忽略
 *
 * 数值格式化全部委托 wl_fmt（printf 等价），因此输出与改造前的 printf
 * 逐字一致；唯一的代价是本文件必须用 <stdarg.h>（编译器头，非 libc 运行时）。
 *
 * **边界**：本模块只被 host 侧自检程序链接，不进 libwlbench.a、不进
 * programs 主程序（wlbench_<PLATFORM>）、不被 am/ 引用。跨平台强制的
 * 程序层（wl_run/wl_cli/wl_report/wl_emit）不含任何变参格式化。
 */
#ifndef WL_EMITF_H
#define WL_EMITF_H

#include "wl_compat.h"

WL_EXTERN_C_BEGIN

void wl_emitf(const char *fmt, ...);

WL_EXTERN_C_END

#endif /* WL_EMITF_H */
