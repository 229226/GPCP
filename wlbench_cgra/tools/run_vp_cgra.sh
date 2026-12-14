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
#   bash tools/run_vp_cgra.sh --lite [slots] [seed]   等价于 LITE=1（快速工作点）
#   bash tools/run_vp_cgra.sh --smoke [slots] [seed]  等价于 SMOKE=1（冒烟工作点，优先于 --lite）
#
# --lite（或环境 LITE=1）：host 与 $VPCGRA 都追加 --lite（C-LITE@1：6 PRB/1 UE/
# 2 slot/1cc/1cell/simplified），VP 以 offload 口径运行（WL_LDPC_CGRA_COMPACT=1）；
# 产物默认落 vp/<BUILD>/cgra-vp-lite，避免覆盖 default 产物。
#
# --smoke（或环境 SMOKE=1）：host 与 $VPCGRA 都追加 --smoke（C-SMOKE@1：1 PRB/1 UE/
# 1 slot/1cc/1cell/simplified/ldpc_iter=1），同样 offload 口径；
# 产物默认落 vp/<BUILD>/cgra-vp-smoke。
#
# 可覆盖：SMOKE / LITE / ARCH / BUILD / OUT / GOLDEN / KERNEL_JSON / PYTHON / CALIB_TABLE / CONFIG_MK。
#
# 前置/后置守卫：
#   - 混合构建前调 vp/tools/preflight_cgra.sh（架构一致 / calib 指纹 / 干净重建），非 0 即终止；
#   - 构建时以 CGRACC_STRICT_FALLBACK=1 调 gen_mixed.sh（下沉内核未产出桩则硬失败）；
#   - VP 跑完后校验账本 calib_status 为 ok，否则 exit 3。
set -euo pipefail

WB=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
ROOT=$(cd "$WB/.." && pwd)
VP=$ROOT/vp
BUILD=${BUILD:-build}
ARCH=${ARCH:-gpcp_4x4}
PY=${PYTHON:-python3}

# 参数：--smoke/--lite 可与位置参数混排（slots seed），亦可用 SMOKE=1/LITE=1 从环境开启。
SMOKE=${SMOKE:-0}
LITE=${LITE:-0}
SLOTS=
SEED=
for arg in "$@"; do
  case "$arg" in
    --smoke) SMOKE=1 ;;
    --lite) LITE=1 ;;
    *)
      if [ -z "$SLOTS" ]; then
        SLOTS=$arg
      elif [ -z "$SEED" ]; then
        SEED=$arg
      else
        echo "run_vp_cgra: 多余的参数 '$arg'（用法: --smoke|--lite [slots] [seed]）" >&2
        exit 2
      fi
      ;;
  esac
done
if [ "$SMOKE" = "1" ]; then
  SLOTS=${SLOTS:-1}
  SEED=${SEED:-1}
  OUT=${OUT:-$VP/$BUILD/cgra-vp-smoke}
  # offload 口径：smoke 的 LDPC 同样走 CGRA 紧凑下沉路径。
  run_env=(WL_LDPC_CGRA_COMPACT=1)
  preset_args=(--smoke)
elif [ "$LITE" = "1" ]; then
  SLOTS=${SLOTS:-2}
  SEED=${SEED:-1}
  OUT=${OUT:-$VP/$BUILD/cgra-vp-lite}
  # offload 口径：与 run_vp_pipe.sh 一致，lite 的 LDPC 走 CGRA 紧凑下沉路径。
  run_env=(WL_LDPC_CGRA_COMPACT=1)
  preset_args=(--lite)
else
  SLOTS=${SLOTS:-200}
  SEED=${SEED:-1}
  run_env=()
  preset_args=(--preset default)
fi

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

# 前置自检（R1）：架构一致 / calib 指纹 / 干净重建。失败不进入构建，避免跑出错误结果。
CONFIG_MK=${CONFIG_MK:-}
preflight_args=(--wb "$WB" --arch "$ARCH" --calib "$CALIB_TABLE" --build "$VP/$BUILD" --root "$ROOT")
if [ -n "$CONFIG_MK" ]; then
  preflight_args+=(--config-mk "$CONFIG_MK")
fi
echo "[run_vp_cgra]    preflight: arch=$ARCH config_mk=${CONFIG_MK:-<none>}"
bash "$VP/tools/preflight_cgra.sh" "${preflight_args[@]}" || {
  pre_rc=$?
  echo "run_vp_cgra: FAIL preflight 未通过（rc=$pre_rc），未进入混合构建" >&2
  exit "$pre_rc"
}

# 严格回退（R2）：请求下沉但 cgracc 未产出桩时 gen_mixed 直接失败，而非静默退回纯 C。
gen_env=(WB="$WB" ROOT="$ROOT" BUILD="$BUILD" ARCH="$ARCH" \
         CALIB_TABLE="$CALIB_TABLE" \
         WB_DEFS="${WB_DEFS:--DWL_CGRA_LEAF=1}" \
         CGRACC_STRICT_FALLBACK=1)
if [ -n "$CONFIG_MK" ]; then
  gen_env+=(CONFIG_MK="$CONFIG_MK")
fi
if [ -n "$KERNEL_JSON" ]; then
  gen_env+=(KERNEL_JSON="$KERNEL_JSON")
  echo "[run_vp_cgra]     KERNEL_JSON=$KERNEL_JSON"
fi
env "${gen_env[@]}" bash "$VP/tools/gen_mixed.sh"
[ -x "$VPCGRA" ] || { echo "run_vp_cgra: 混合构建未产出 $VPCGRA" >&2; exit 2; }

if [ "$SMOKE" = "1" ]; then
  echo "[run_vp_cgra] 3/4 运行（--smoke，固定 1PRB/1UE/1slot/1cc/1cell/ldpc_iter=1，offload 口径）"
elif [ "$LITE" = "1" ]; then
  echo "[run_vp_cgra] 3/4 运行（--lite，固定 6PRB/1UE/2slot/1cc/1cell，offload 口径）"
else
  echo "[run_vp_cgra] 3/4 运行（preset=default slots=$SLOTS seed=$SEED）"
fi
env "${run_env[@]}" "$HOST" "${preset_args[@]}" --slots "$SLOTS" --seed "$SEED" --quiet \
  --result "$OUT/base.txt"
env "${run_env[@]}" "$VPCGRA" "${preset_args[@]}" --slots "$SLOTS" --seed "$SEED" --quiet \
  --result "$OUT/vp_result.txt" --cycles "$OUT/vp_cycles.txt"

# 后置校验（R3）：calib 未命中时 CPU 周期项为 0（账本显式标 missing(...)），禁止静默继续。
calib_line=$(grep -m 1 '^calib_status ' "$OUT/vp_cycles.txt" || true)
if [ "${calib_line#calib_status }" != "ok" ]; then
  echo "run_vp_cgra: FAIL 标定未命中：${calib_line:-<vp_cycles.txt 缺少 calib_status 行>}" >&2
  echo "run_vp_cgra:    修复：重新标定并确保 CALIB_TABLE 与 wlbench_cgra 源指纹一致" >&2
  echo "run_vp_cgra:    make -C \"$VP\" calibrate PRESET=default CALIB_TABLE=\"$CALIB_TABLE\"" >&2
  exit 3
fi

echo "[run_vp_cgra] 4/4 容差对账与利用率"
set +e
"$PY" "$VP/tools/mixed_check.py" --kind float --tol-rel 0.002 \
  --spec "$WB/testbench/contract.gen.py" \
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