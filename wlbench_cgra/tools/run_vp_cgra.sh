#!/usr/bin/env bash
# run_vp_cgra.sh —— 变体 CGRA 混合构建、VP 运行、逐字对账与利用率/周期报告（R6）
#
# 步骤：
#   1) 构建 host 参考运行器（build/wlbench_cgra_host）；
#   2) WB=<变体> ARCH=gpcp_4x4 调 vp/tools/gen_mixed.sh，产出 vp/build/gpcp-vp-cgra；
#   3) 用同一组参数分别跑 host 与混合可执行（default preset）；
#   4) vp/tools/mixed_check.py --kind float --tol-rel 0.002 对账 + vp/tools/report_cgra_util.py 出利用率。
#      （下沉的 PHY 核经 CGRA Q 定标近似，误差 ~1e-3；整数核逐字，见 design.md R4）
#
# 用法：
#   bash tools/run_vp_cgra.sh [slots] [seed]
#
# 可覆盖：ARCH / BUILD / OUT / GOLDEN / KERNEL_JSON / PYTHON。
set -euo pipefail

WB=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
ROOT=$(cd "$WB/.." && pwd)
VP=$ROOT/vp
BUILD=${BUILD:-build}
ARCH=${ARCH:-gpcp_4x4}
SLOTS=${1:-200}
SEED=${2:-1}
PY=${PYTHON:-python3}

OUT=${OUT:-$VP/$BUILD/cgra-vp}
HOST=$WB/build/wlbench_cgra_host
VPCGRA=$VP/$BUILD/gpcp-vp-cgra

# 变体自有 C-SELECT 清单优先；缺省交给 gen_mixed.sh 使用 vp 既有清单。
KERNEL_JSON=${KERNEL_JSON:-}
if [ -z "$KERNEL_JSON" ] && [ -f "$WB/build/cgra-gen/selected_kernels.json" ]; then
  KERNEL_JSON=$WB/build/cgra-gen/selected_kernels.json
fi

mkdir -p "$OUT"

echo "[run_vp_cgra] 1/4 host 参考构建"
make -C "$WB" >/dev/null
[ -x "$HOST" ] || { echo "run_vp_cgra: 缺少 host 可执行 $HOST" >&2; exit 2; }

echo "[run_vp_cgra] 2/4 混合构建（WB=$WB ARCH=$ARCH）"
# 标定表：cgra 变体必须用 wlbench_cgra 口径的表（与 WB_CALIB_DIGEST 指纹一致），
# 否则 VP 运行期 calib miss → cpu_cycles=0（历史"FFT 没进性能计数"的直接原因之一）。
# 默认指向 cgra 表，可用 CALIB_TABLE 覆盖。
CALIB_TABLE="${CALIB_TABLE:-$VP/calib/cpu_insn_table_cgra.json}"
if [ ! -f "$CALIB_TABLE" ]; then
  echo "run_vp_cgra: WARN 未找到标定表 $CALIB_TABLE（cpu 周期项将 calib miss）" >&2
fi
echo "[run_vp_cgra]    CALIB_TABLE=$CALIB_TABLE"
gen_env=(WB="$WB" ROOT="$ROOT" BUILD="$BUILD" ARCH="$ARCH" \
         CALIB_TABLE="$CALIB_TABLE" \
         WB_DEFS="${WB_DEFS:--DWL_CGRA_LEAF=1}")
if [ -n "$KERNEL_JSON" ]; then
  gen_env+=(KERNEL_JSON="$KERNEL_JSON")
  echo "[run_vp_cgra]     KERNEL_JSON=$KERNEL_JSON"
fi
env "${gen_env[@]}" bash "$VP/tools/gen_mixed.sh"
[ -x "$VPCGRA" ] || { echo "run_vp_cgra: 混合构建未产出 $VPCGRA" >&2; exit 2; }

echo "[run_vp_cgra] 3/4 运行（preset=default slots=$SLOTS seed=$SEED）"
"$HOST" --preset default --slots "$SLOTS" --seed "$SEED" --quiet \
  --result "$OUT/base.txt"
"$VPCGRA" --preset default --slots "$SLOTS" --seed "$SEED" --quiet \
  --result "$OUT/vp_result.txt" --cycles "$OUT/vp_cycles.txt"

echo "[run_vp_cgra] 4/4 容差对账与利用率"
set +e
"$PY" "$VP/tools/mixed_check.py" --kind float --tol-rel 0.002 \
  --golden "$OUT/base.txt" --mixed "$OUT/vp_result.txt" | tee "$OUT/mixed_check.txt"
check_rc=${PIPESTATUS[0]}
"$PY" "$VP/tools/report_cgra_util.py" --cycles "$OUT/vp_cycles.txt" | tee "$OUT/util.txt"
util_rc=${PIPESTATUS[0]}
set -e

echo "[run_vp_cgra] 产物目录 $OUT（base.txt / vp_result.txt / vp_cycles.txt / util.txt）"
if [ "$check_rc" -ne 0 ]; then
  echo "run_vp_cgra: FAIL 混合构建结果与 host 参考不一致（见 $OUT/mixed_check.txt）" >&2
  exit "$check_rc"
fi
[ "$util_rc" -eq 0 ] || { echo "run_vp_cgra: 利用率报告失败（rc=$util_rc）" >&2; exit "$util_rc"; }
echo "run_vp_cgra: PASS（float 容差 2e-3 一致）"