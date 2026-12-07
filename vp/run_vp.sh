#!/usr/bin/env bash
# 用 GPCP 虚拟原型跑 wlbench：构建 + 与纯 CPU golden 逐字对账 + 周期报告。
#
# 用法（WSL）：
#   vp/run_vp.sh [slots] [seed]
#
# 前置：wlbench 已 `make`（产出 build/wlbench_host），VP 侧 `make`（产出 build/gpcp-vp）。
# 说明：AM 化之后 VP 与 host 是**同一份程序**，只换了 am/<platform>/，
# 因此两边参数完全一致，不再需要"VP 只认 4 个参数"的降级路径。
set -euo pipefail

SLOTS=${1:-5}
SEED=${2:-1}
ROOT=${ROOT:-/mnt/d/Data/GPCP}
VP=$ROOT/vp
WB=$ROOT/wlbench
BUILD=$VP/build

make -C "$WB" all
make -C "$VP" BUILD="$BUILD" all

mkdir -p "$BUILD"
GOLDEN=$WB/build/wlbench_host
if [ ! -x "$GOLDEN" ]; then
    echo "缺少纯 CPU golden：make -C $WB" >&2
    exit 1
fi

# 两边同参：nr-full 满带宽工作点（273 PRB / 4096 FFT / LDPC BG2）
ARGS=(--preset nr-full --seed "$SEED" --slots "$SLOTS")

"$GOLDEN" "${ARGS[@]}" --quiet --result "$BUILD/base.txt"
"$BUILD/gpcp-vp" "${ARGS[@]}" --quiet \
    --result "$BUILD/vp_result.txt" --cycles "$BUILD/vp_cycles.txt"

if diff -u "$BUILD/base.txt" "$BUILD/vp_result.txt" > "$BUILD/vp_diff.txt"; then
    echo "PASS: 虚拟原型与纯 CPU 结果逐字一致（$SLOTS slots, seed $SEED, $(wc -l < "$BUILD/base.txt") 行）"
else
    echo "FAIL: 结果不一致，见 $BUILD/vp_diff.txt" >&2
    head -40 "$BUILD/vp_diff.txt" >&2
    exit 1
fi

python3 "$VP/tools/cycle_report.py" "$BUILD/vp_cycles.txt" "$SLOTS"
