#!/usr/bin/env bash
# am_audit.sh —— 分层静态审计（A1 / A8 / N3 的可复现证据）
#
# 判据（任何一条不满足即以非 0 退出）：
#   1. libwlbench.a 里没有 main 符号
#   2. core/ 没有 main、没有任何 stdio / 文件 / 时间 / 进程退出调用
#   3. core/ 与 include/ 没有 <stdio.h>、没有动态内存
#   4. programs/ 主程序（不含 selftests/ 与 fmt 自检）没有 stdio、没有 fopen、
#      没有 clock_gettime、没有 printf 族
#   5. am/ 只允许 stdio（它是平台层，本来就负责 I/O），但不得出现 malloc 族
#   6. 全仓（core/programs/am）无动态内存
#
# 用法: bash tools/am_audit.sh [BUILD_DIR]
set -u
cd "$(dirname "$0")/.." || exit 9
BUILD="${1:-build}"
LIB="$BUILD/libwlbench.a"
fail=0

hr() { printf '%s\n' "------------------------------------------------------------"; }
ok() { printf '  OK   %s\n' "$1"; }
ng() { printf '  FAIL %s\n' "$1"; fail=1; }

hr; printf 'AM 分层审计（审计对象：%s）\n' "$(pwd)"; hr

# 1) 核心库无 main -----------------------------------------------------------
printf '[1] nm %s 无 main 符号\n' "$LIB"
if [ ! -f "$LIB" ]; then
  ng "缺少 $LIB（先 make lib）"
else
  out="$(nm "$LIB" 2>/dev/null | grep -w main || true)"
  if [ -n "$out" ]; then ng "libwlbench.a 含 main: $out"; else ok "libwlbench.a 无 main"; fi
fi

# 2) core/ 零 I/O -----------------------------------------------------------
printf '[2] core/ 零 main / 零 I-O / 零时间\n'
pat_main='(^|[^A-Za-z0-9_])(int|void)[[:space:]]+main[[:space:]]*\('
pat_io='(printf|fprintf|sprintf|snprintf|puts|putchar|fputs|fputc|fwrite|fopen|fclose|fflush|fread|clock_gettime|gettimeofday|time)\('
pat_exit='(^|[^A-Za-z0-9_])(exit|abort|atexit)[[:space:]]*\('
if grep -rnE "$pat_main" core/ >/dev/null 2>&1; then
  ng "core/ 含 main 定义"; grep -rnE "$pat_main" core/ | head -5
else ok "core/ 无 main 定义"; fi
if grep -rnE "$pat_io" core/ >/dev/null 2>&1; then
  ng "core/ 含 I-O 调用"; grep -rnE "$pat_io" core/ | head -10
else ok "core/ 无 printf/fopen/clock_gettime"; fi
if grep -rnE "$pat_exit" core/ >/dev/null 2>&1; then
  ng "core/ 含进程退出调用"; grep -rnE "$pat_exit" core/ | head -5
else ok "core/ 无 exit/abort"; fi

# 3) 契约与核心不引 stdio、不用动态内存 -------------------------------------
printf '[3] include/ 与 core/ 无 <stdio.h>、无动态内存\n'
if grep -rn 'stdio\.h' include/ core/ >/dev/null 2>&1; then
  ng "include/ 或 core/ 引用 <stdio.h>"; grep -rn 'stdio\.h' include/ core/ | head -5
else ok "include/ 与 core/ 无 <stdio.h>"; fi
pat_alloc='(^|[^A-Za-z0-9_])(malloc|calloc|realloc|free)[[:space:]]*\('
if grep -rnE "$pat_alloc" include/ core/ >/dev/null 2>&1; then
  ng "include/ 或 core/ 使用动态内存"; grep -rnE "$pat_alloc" include/ core/ | head -5
else ok "include/ 与 core/ 无 malloc/calloc/realloc/free"; fi

# 4) 程序层主流程零 stdio ---------------------------------------------------
printf '[4] programs/ 主流程（wl_run/wl_cli/wl_report/wl_emit/wl_fmt）零 stdio\n'
MAINFLOW="programs/wl_run.c programs/wl_cli.c programs/wl_report.c programs/wl_emit.c programs/wl_fmt.c"
if grep -nE 'stdio\.h|fopen|fclose|clock_gettime|printf[[:space:]]*\(|snprintf' $MAINFLOW >/dev/null 2>&1; then
  ng "程序主流程出现 stdio/fopen/clock_gettime/printf"
  grep -nE 'stdio\.h|fopen|fclose|clock_gettime|printf[[:space:]]*\(|snprintf' $MAINFLOW | head -10
else ok "程序主流程无 printf/fopen/clock_gettime/<stdio.h>"; fi
if grep -nE "$pat_alloc" $MAINFLOW programs/wl_prog_internal.h >/dev/null 2>&1; then
  ng "程序主流程使用动态内存"
else ok "程序主流程无动态内存"; fi

# 5) 平台层只用 stdio（允许），不用动态内存 ---------------------------------
printf '[5] am/ 允许 stdio，但不得使用动态内存\n'
if grep -rnE "$pat_alloc" am/ >/dev/null 2>&1; then
  ng "am/ 使用动态内存"; grep -rnE "$pat_alloc" am/ | head -5
else ok "am/ 无 malloc 族"; fi
if grep -rn 'clock_gettime' am/ | grep -v 'am/host/' >/dev/null 2>&1; then
  ng "非 host 平台引用了 clock_gettime"
else ok "clock_gettime 仅出现在 am/host/（POSIX 只在这里）"; fi

# 6) 全仓无动态内存 ---------------------------------------------------------
printf '[6] core + programs + am 无动态内存\n'
if grep -rnE "$pat_alloc" core/ programs/ am/ >/dev/null 2>&1; then
  ng "全仓出现动态内存调用"; grep -rnE "$pat_alloc" core/ programs/ am/ | head -10
else ok "全仓无 malloc/calloc/realloc/free"; fi

hr
if [ "$fail" -eq 0 ]; then
  printf 'AM-AUDIT PASS\n'
else
  printf 'AM-AUDIT FAIL\n'
fi
exit "$fail"
