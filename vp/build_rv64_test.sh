#!/usr/bin/env bash
# 交叉编译 wlbench 为 RV64 静态可执行（供 qemu 用户态运行测速/数指令）
set -euo pipefail
ROOT=/mnt/d/Data/GPCP
WB=$ROOT/wlbench
OUT=$WB/build/rv64
mkdir -p "$OUT"

CC="riscv64-linux-gnu-gcc -O2 -std=c11 -static -ffp-contract=off -march=rv64gc -I$WB/include -I$WB/core -I$WB/programs -I$WB/am/common"

FILES=""
for f in "$WB"/core/*.c; do FILES="$FILES $f"; done
FILES="$FILES $WB/programs/wl_run.c $WB/programs/wl_cli.c $WB/programs/wl_report.c $WB/programs/wl_emit.c $WB/programs/wl_fmt.c $WB/am/common/am_sink.c $WB/am/host/am_host.c"

$CC $FILES -o "$OUT/wlbench_rv64"
echo "built: $OUT/wlbench_rv64"
file "$OUT/wlbench_rv64" | head -1
