#!/usr/bin/env bash
# run_vp_pipe.sh —— 流水开关下的 slots=1/4 运行、逐字/容差对账与账本入口（R4 门禁）
#
# 复用 run_vp_cgra.sh 的混合构建/运行/对账流程，但强制启用流水开关：
#   WL_LDPC_PIPE=1       T1 层桩双页异步 + T2 A/B 层交错与 submit/finish 后台化
#   WL_PHY_CGRA_PIPE=1   T3 PHY 双码块流水接入
# 依次跑 --slots 1 与 --slots 4（各自 OUT 目录），对账由 run_vp_cgra.sh 内的
# mixed_check.py 完成、利用率由 report_cgra_util.py 输出；随后从 vp_cycles.txt
# 打印账本字段：cycles / array_busy / state_dma / state_cpu / overlap_saved / runs。
#
# 用法：
#   bash tools/run_vp_pipe.sh [seed]
#
# 可覆盖：ARCH / BUILD / OUT / KERNEL_JSON / PYTHON。
set -euo pipefail

TOOLS=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
SEED=${1:-1}
PY=${PYTHON:-python3}
BASE_OUT=${OUT:-}

run_slots() {
  local slots=$1
  local out=$2
  echo "[run_vp_pipe] === slots=$slots seed=$SEED ==="
  OUT="$out" WL_LDPC_CGRA_COMPACT=1 WL_LDPC_PIPE=1 WL_PHY_CGRA_PIPE=1 \
    bash "$TOOLS/run_vp_cgra.sh" "$slots" "$SEED"
  [ -f "$out/vp_cycles.txt" ] || { echo "run_vp_pipe: 缺少账本 $out/vp_cycles.txt" >&2; exit 2; }
}

ledger() {
  "$PY" - "$1" <<'PY'
import sys

path = sys.argv[1]
cycles = 0
npes = 16
perf, perf_ext = {}, {}
overlap = 0
for line in open(path, encoding="utf-8", errors="replace"):
    p = line.split()
    if not p:
        continue
    if p[0] == "cycles" and len(p) >= 2:
        cycles = int(p[1])
    elif p[0] == "overlap_saved" and len(p) >= 2:
        overlap = int(p[1])
    elif p[0] == "perf_npes" and len(p) >= 2:
        npes = int(p[1])
    elif p[0] == "perf_ext" and len(p) >= 3:
        perf_ext[int(p[1])] = int(p[2])
    elif p[0] == "perf" and len(p) >= 3:
        perf[int(p[1])] = int(p[2])

data = perf_ext if perf_ext else perf
# 派生索引与 vp/include/vp_config.h 一致：state_dma = 22 + 2*NPES，其后 dma_wait、cpu。
base = 22 + 2 * npes
print(f"  cycles         {cycles:,}")
print(f"  array_busy     {data.get(1, 0):,}")
print(f"  state_dma      {data.get(base, 0):,}")
print(f"  state_cpu      {data.get(base + 2, 0):,}")
print(f"  overlap_saved  {overlap:,}")
print(f"  runs           {data.get(2, 0):,}")
PY
}

echo "[run_vp_pipe] 构建/运行 slots=1 与 slots=4（流水开关 WL_LDPC_PIPE=1 WL_PHY_CGRA_PIPE=1）"
if [ -n "$BASE_OUT" ]; then
  OUT1=$BASE_OUT/slots1
  OUT4=$BASE_OUT/slots4
else
  OUT1=$TOOLS/../build/pipe/slots1
  OUT4=$TOOLS/../build/pipe/slots4
fi

run_slots 1 "$OUT1"
run_slots 4 "$OUT4"

echo "[run_vp_pipe] 账本"
echo "slots=1  ($OUT1/vp_cycles.txt)"
ledger "$OUT1/vp_cycles.txt"
echo "slots=4  ($OUT4/vp_cycles.txt)"
ledger "$OUT4/vp_cycles.txt"

echo "[run_vp_pipe] PASS（流水对账一致：见 $OUT1/mixed_check.txt、$OUT4/mixed_check.txt）"