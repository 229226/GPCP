#!/bin/sh
# run_exp2.sh —— S1「真字长」精度实验一键入口（契约 C-EXP2@1）
#
# 用法（必须在 WSL 内，需要 gcc + python3）：
#   sh run_exp2.sh sanity          # 默认：S1 ~1/8 网格小样本
#   JOBS=8 REPEAT=2 sh run_exp2.sh sanity
#   sh run_exp2.sh full            # S1 全网格
#   sh run_exp2.sh ldpc-sanity     # S2 LDPC 子集（17 cells，带 --accept）
#   sh run_exp2.sh ldpc-full       # S2 LDPC 全网格（3206 cells）
#
# 实测（16 并行）：ldpc-full ≈ 7580 s（calib+BLER 805 s + 精度 6773 s）。
# CI 墙钟受限时可拆两批：先 grid_ldpc_core.json（206 cells），再
# grid_ldpc_prec.json（3000 cells）；两批用同一 --out，第二批会从该目录
# 读取 calib JSON 作为 ref。注意 driver 每次都会重写 manifest.json，需自行
# 保存/合并各批 manifest。
#
# 可覆盖环境变量：JOBS / REPEAT / OUT / PYTHON
set -eu

DIR=$(cd "$(dirname "$0")" && pwd)
MODE=${1:-sanity}
OUT=${OUT:-"$DIR/results2"}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
PY=${PYTHON:-python3}

case "$MODE" in
  sanity|full)             FULL_MODE=full ;;
  ldpc-sanity|ldpc-full)   FULL_MODE=ldpc-full ;;
  *) echo "unknown mode: $MODE" >&2; exit 2 ;;
esac
if [ -z "${REPEAT:-}" ]; then
  case "$MODE" in
    ldpc-full) REPEAT=1 ;;
    *)         REPEAT=2 ;;
  esac
fi

mkdir -p "$OUT"
cd "$DIR"

# 全网格（用于规模/时间估计；full 模式下它同时就是运行网格）
"$PY" grid_exp2.py --mode "$FULL_MODE" --out "$OUT/grid_$FULL_MODE.json"
"$PY" grid_exp2.py --mode "$MODE"      --out "$OUT/grid_$MODE.json"

if [ "$MODE" = "$FULL_MODE" ]; then
    FULL_GRID="$OUT/grid_$MODE.json"
else
    FULL_GRID="$OUT/grid_$FULL_MODE.json"
fi

"$PY" driver_exp2.py \
    --grid "$OUT/grid_$MODE.json" \
    --full-grid "$FULL_GRID" \
    --out "$OUT/$MODE" \
    --jobs "$JOBS" \
    --repeat "$REPEAT"
