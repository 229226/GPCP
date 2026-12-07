#!/usr/bin/env bash
# gen_golden.sh —— 变体 golden 重算（确定性：--slots 200 --seed 1）
#
# 产物：wlbench_cgra/testbench/golden/default_s200_seed1.txt
# 结果字布局保持 schema 5 / 309 字不变（R5），只是 golden 属于变体自有。
#
# 可覆盖变量：BIN / OUT / SLOTS / SEED
#   BIN=build/wlbench_cgra_host bash tools/gen_golden.sh
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
BIN=${BIN:-$ROOT/build/wlbench_cgra_host}
OUT=${OUT:-$ROOT/testbench/golden/default_s200_seed1.txt}
SLOTS=${SLOTS:-200}
SEED=${SEED:-1}

[ -x "$BIN" ] || { echo "gen_golden: 缺少 host 可执行 $BIN（先 make）" >&2; exit 2; }
mkdir -p "$(dirname "$OUT")"

"$BIN" --preset default --slots "$SLOTS" --seed "$SEED" --result "$OUT" --quiet

[ -s "$OUT" ] || { echo "gen_golden: 结果文件为空 $OUT" >&2; exit 2; }
echo "gen_golden: $OUT（slots=$SLOTS seed=$SEED）"