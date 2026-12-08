#!/usr/bin/env bash
# calibrate_cpu.sh —— CPU 指令周期标定一键脚本（架构 docs/architecture-cpu-cycle.md §2.3）
#
# 流程：RV64 --coverage 交叉编译 wlbench（编译规则自包含，wlbench 仓零改动）
#   → qemu-riscv64 跑锚点 slots {1,4,16} + 验证 slot {8}
#   → GCOV_PREFIX 重定向 .gcda → 逐 slot 导出 .gcov
#   → tools/gcda2insn.py merge 合并/拟合/出表（按 key 合并进表 JSON）
#
# 用法：
#   tools/calibrate_cpu.sh --preset default --seed 1 [--ues N]
#                          [--out vp/calib/cpu_insn_table.json]
#                          [--extra-args "--traffic mix --channel tdl-c --phy-interference 0.5"]
#                          [--slots-list "1 4"] [--extra-cflags "-DWL_CGRA_LEAF=1"]
#                          [--kernel-names "crc24_parity crc24_step crc24_tail"]
#                          [--keep-workdir] [--wb DIR] [--skip-build-wlbench-host]
#   --kernel-names 缺省时自动取 cgracc/build/wb_mixed/partition.mk 的 CGRACC_WEAK
#   （若存在），表中据此产出 per_kernel_insn（VP offload 扣减用）。
#
# 幂等性：workdir 存在则先删再建；同 key 表项整体替换，其余表项不动。
# 失败语义：set -e，任一步失败即非零退出（PRD P0-1）。
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VP_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

PRESET=""
SEED=1
UES=""
OUT="$VP_ROOT/calib/cpu_insn_table.json"
WB="${WB:-/mnt/d/Data/GPCP/wlbench}"
KEEP_WORKDIR=0
EXTRA_ARGS="${EXTRA_ARGS:-}"
SLOTS_LIST="${SLOTS_LIST:-}"
CUSTOM_SLOTS=0
EXTRA_CFLAGS="${EXTRA_CFLAGS:-}"
KERNEL_NAMES="${KERNEL_NAMES:-}"
OPERATOR_SPEC="${OPERATOR_SPEC:-}"
OPERATOR_OUT="${OPERATOR_OUT:-}"
# offload-aware 口径（T25 修正）：只排除**真正被 CGRA 下沉**的内核，其余一律计入 CPU。
# 默认 CGRA 变体只下沉 LDPC 译码层核（selected_kernels.json = 42 个
# wl_ldpc_layer_*_compact），其实现文件在编译期被跳过（见下方 SRCS 过滤），执行计数
# 天然为 0，故默认不需要任何文件/函数级排除。
#
# 历史缺陷（T19）：曾整文件排除 core/wl_phy.c、并排除 wl_ldpc_encode /
# wl_fft8_blk / wl_fft8x2_blk / wl_fft_batch_blk。但默认配置下这些代码全部在 CPU
# 真实执行（FFT/CRC/MMSE/demap/map 均未下沉），导致其指令被静默漏计 —— 与当年
# "FFT 运行没进性能计数器"是同型问题。现默认不排除；仅在显式 opt-in 下沉
# （如 FFT_SINK>=1）时按配置追加对应叶核排除，并由 gcda2insn.py 的
# offload-audit 门禁兜底：被排除却仍有执行的代码会硬失败。
CALIB_EXCLUDE_FILES="${CALIB_EXCLUDE_FILES:-}"
CALIB_EXCLUDE_FUNCS="${CALIB_EXCLUDE_FUNCS:-}"
ALLOW_EXCLUDED_EXEC="${ALLOW_EXCLUDED_EXEC:-0}"
# A 口径（默认）：0 = 计入主机侧 LDPC 译码真实 CPU（默认运行是 host 路径）；
# 1 = 跳过 LDPC 译码叶核并空桩（模拟"已下沉"口径，供 compact 下沉场景，B 用）。
CALIB_STUB_LDPC="${CALIB_STUB_LDPC:-0}"


while [ $# -gt 0 ]; do
  case "$1" in
    --preset) PRESET="$2"; shift 2 ;;
    --seed) SEED="$2"; shift 2 ;;
    --ues) UES="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --wb) WB="$2"; shift 2 ;;
    --extra-args) EXTRA_ARGS="$2"; shift 2 ;;
    --slots-list) SLOTS_LIST="$2"; CUSTOM_SLOTS=1; shift 2 ;;
    --extra-cflags) EXTRA_CFLAGS="$2"; shift 2 ;;
    --kernel-names) KERNEL_NAMES="$2"; shift 2 ;;
    --operator-spec) OPERATOR_SPEC="$2"; shift 2 ;;
    --operator-out) OPERATOR_OUT="$2"; shift 2 ;;
    --exclude-files) CALIB_EXCLUDE_FILES="$2"; shift 2 ;;
    --exclude-functions) CALIB_EXCLUDE_FUNCS="$2"; shift 2 ;;
    --allow-excluded-exec) ALLOW_EXCLUDED_EXEC=1; shift ;;
    --keep-workdir) KEEP_WORKDIR=1; shift ;;
    *) echo "unknown option: $1" >&2; exit 1 ;;
  esac
done

if [ -z "$PRESET" ]; then
  echo "usage: $0 --preset NAME [--seed S] [--ues N] [--out FILE] [--wb DIR] [--extra-args ARGS] [--slots-list SLOTS] [--extra-cflags FLAGS] [--keep-workdir]" >&2
  exit 1
fi

CC="riscv64-linux-gnu-gcc"
GCOV_TOOL="riscv64-linux-gnu-gcov"
QEMU="qemu-riscv64"
for t in "$CC" "$GCOV_TOOL" "$QEMU" python3; do
  command -v "$t" >/dev/null 2>&1 || { echo "missing tool: $t" >&2; exit 1; }
done
[ -d "$WB" ] || { echo "wlbench root not found: $WB" >&2; exit 1; }

# ---- 有效 n_ue（与 wl_cli.c apply_preset 的 preset 隐含值一致；显式 --ues 覆盖） ----
preset_n_ue() {
  case "$1" in
    overload) echo 16 ;;
    nr-full)  echo 1  ;;
    *)        echo 8  ;;
  esac
}
if [ -n "$UES" ]; then N_UE="$UES"; else N_UE="$(preset_n_ue "$PRESET")"; fi

# ---- FFT opt-in 下沉联动：FFT_SINK>=1 时末段 8 点叶核在 CGRA，需排除，且把同一宏
#      传给标定编译，保证被测分支与实际混合构建一致；默认 FFT_SINK=0 不排除 ----
if [ -n "${FFT_SINK:-}" ] && [ "${FFT_SINK}" != "0" ]; then
  case " $EXTRA_CFLAGS " in
    *" -DWL_FFT_SINK="*) ;;
    *) EXTRA_CFLAGS="$EXTRA_CFLAGS -DWL_FFT_SINK=$FFT_SINK" ;;
  esac
  if [ -z "$CALIB_EXCLUDE_FUNCS" ]; then
    CALIB_EXCLUDE_FUNCS="wl_fft8_blk wl_fft8x2_blk wl_fft_batch_blk"
  fi
fi

# ---- offload-aware 检测（需在 --wb 解析后）：cgra 变体启用 LDPC 空桩 ----
OFFLOAD_AWARE=0
LEAF_FLAG=""
EXCLUDE_ARGS=()
if [ -f "$WB/core/wl_ldpc_cgra_decode42.c" ]; then
  OFFLOAD_AWARE=1
  LEAF_FLAG="-DWL_CGRA_LEAF=1"
  # 仅在确有排除项时传参；默认不排除，offload-audit 门禁据此判定口径自洽。
  [ -n "$CALIB_EXCLUDE_FILES" ] && EXCLUDE_ARGS+=(--exclude-files "$CALIB_EXCLUDE_FILES")
  [ -n "$CALIB_EXCLUDE_FUNCS" ] && EXCLUDE_ARGS+=(--exclude-functions "$CALIB_EXCLUDE_FUNCS")
  [ "$ALLOW_EXCLUDED_EXEC" = "1" ] && EXCLUDE_ARGS+=(--allow-excluded-exec)
fi

# ---- 规范化 argv 模板（入表元数据；{slots} 由 qemu 运行时替换） ----
if [ -n "$UES" ]; then
  ARGV_TEMPLATE="--preset {preset} --seed {seed} --ues ${N_UE} --slots {slots}"
else
  ARGV_TEMPLATE="--preset {preset} --seed {seed} --slots {slots}  # n_ue 取 preset 隐含值 ${N_UE}"
fi
if [ -n "$EXTRA_ARGS" ]; then
  ARGV_TEMPLATE="$ARGV_TEMPLATE ${EXTRA_ARGS}"
fi

WORK="$VP_ROOT/build/calib-work/$PRESET"
OBJ="$WORK/obj"
GCDA="$WORK/gcda"
GCOV_OUT="$WORK/gcov_out"
rm -rf "$WORK"
mkdir -p "$OBJ" "$GCDA" "$GCOV_OUT"

echo "== calibrate: preset=$PRESET seed=$SEED n_ue=$N_UE wb=$WB"
echo "== slots=${SLOTS_LIST:-1 4 8 16} extra_args=${EXTRA_ARGS:-<none>} extra_cflags=${EXTRA_CFLAGS:-<none>}"
echo "== workdir: $WORK"

# ---- 1. RV64 --coverage 编译（build_rv64_test.sh 同款 flags + --coverage -g）----
CFLAGS="-O2 -std=c11 -static -ffp-contract=off -march=rv64gc --coverage -g $LEAF_FLAG $EXTRA_CFLAGS"
INC="-I$WB/include -I$WB/core -I$WB/programs -I$WB/am/common"

SRCS=""
for f in "$WB"/core/*.c; do
  case "$(basename "$f")" in
    wl_ldpc_cgra_compact.c|wl_ldpc_cgra_compact42.c|wl_ldpc_cgra_compact42_host.c|wl_ldpc_cgra_decode42.c) continue ;;
  esac
  if [ "$OFFLOAD_AWARE" -eq 1 ] && [ "$CALIB_STUB_LDPC" = "1" ]; then
    # 仅当显式按"已下沉口径"标定（CALIB_STUB_LDPC=1）时，才跳过 LDPC 译码叶核实现
    # 并用空桩把其 CPU 计为 0（供 compact 下沉场景 A/B 对比用）。
    case "$(basename "$f")" in
      wl_ldpc_cgra.c) continue ;;
    esac
  fi
  SRCS="$SRCS $f"
done
# 默认（CALIB_STUB_LDPC=0）：编译 wl_ldpc_cgra.c 真实实现，计入主机侧 LDPC 译码。
# 默认运行就是 host(D42_HOST/纯 C) 路径，译码确实在 CPU 执行，必须计入，
# 否则与"FFT 漏计"同型（只是方向相反）。
if [ "$OFFLOAD_AWARE" -eq 1 ] && [ "$CALIB_STUB_LDPC" = "1" ]; then
  SRCS="$SRCS $VP_ROOT/tools/offload_leaf_stub.c"
fi
SRCS="$SRCS $WB/programs/wl_run.c $WB/programs/wl_cli.c $WB/programs/wl_report.c \
$WB/programs/wl_emit.c $WB/programs/wl_fmt.c \
$WB/am/common/am_sink.c $WB/am/host/am_host.c"

echo "== compiling $(echo $SRCS | wc -w) sources with --coverage"
OBJS=""
for src in $SRCS; do
  o="$OBJ/$(basename "$src" .c).o"
  "$CC" $CFLAGS $INC -c "$src" -o "$o"
  OBJS="$OBJS $o"
done
ELF="$OBJ/wlbench_rv64_cov"
# offload-aware 下 wl_fft_blk.o 的 FFT 符号与叶核空桩重复定义：允许重复并以 core
# 目标（真实实现，含 host 编排）在先者为准，保证 wl_fft4096_blk host 真实执行。
LD_EXTRA=""
[ "$OFFLOAD_AWARE" -eq 1 ] && LD_EXTRA="-Wl,--allow-multiple-definition"
"$CC" $CFLAGS $INC $OBJS $LD_EXTRA -o "$ELF"
echo "== linked: $ELF"

# ---- 2. qemu 跑锚点 + 验证 slot，逐 slot 收集 .gcda → .gcov ----
# GCOV_PREFIX 把编译期嵌入的绝对路径重定向到 $GCDA（libgcov 会在既有 .gcda 上
# 合并计数，因此每次运行前必须清空，保证单 slot 单次运行的纯净计数）。
run_slot() {
  local S="$1"
  rm -rf "$GCDA"; mkdir -p "$GCDA"
  local out="$WORK/run_slots$S.log"
  GCOV_PREFIX="$GCDA" GCOV_PREFIX_STRIP=0 \
    "$QEMU" "$ELF" --preset "$PRESET" --seed "$SEED" --slots "$S" \
    $EXTRA_ARGS --result /dev/null >"$out" 2>&1
  # 把 .gcda 拷回 objdir（gcov 只在 .gcno 同目录找 .gcda）
  local n=0
  while IFS= read -r g; do
    cp "$g" "$OBJ/$(basename "$g")"
    n=$((n + 1))
  done < <(find "$GCDA" -name '*.gcda')
  [ "$n" -gt 0 ] || { echo "FATAL: no .gcda produced for slots=$S
（若 -static+coverage 落盘失败，请改用非静态链接方案，见架构 §9 R2）" >&2; exit 1; }

  mkdir -p "$GCOV_OUT/slots$S"
  local gcwd
  gcwd="$(pwd)"
  ( cd "$OBJ" && for src in $SRCS; do
      "$GCOV_TOOL" -o . "$src" >"$WORK/gcov_slots$S.log" 2>&1
    done )
  mv "$OBJ"/*.gcov "$GCOV_OUT/slots$S/"
  local cnt
  cnt="$(find "$GCOV_OUT/slots$S" -name '*.gcov' | wc -l)"
  [ "$cnt" -gt 0 ] || { echo "FATAL: gcov exported no .gcov for slots=$S" >&2; exit 1; }
  echo "== slots=$S: $n .gcda -> $cnt .gcov"
}

for S in ${SLOTS_LIST:-1 4 8 16}; do
  run_slot "$S"
done

# ---- 3. 合并 + 拟合 + 出表（单一实现：tools/gcda2insn.py）----
QEMU_VER="$("$QEMU" --version | head -1)"
# 默认 per-kernel 名单：当未显式 --kernel-names 且 selected_kernels.json 存在时，
# 取其 kernels[].name，把子串 _compact 替换为 _cgra，再追加 wl_ldpc_decode_cgra，
# 作为 --kernel-names 产出 per_kernel_insn（供 VP compact 下沉时扣减）。
# 文件缺失或解析失败 → 保持空（不产 per_kernel）。
if [ -z "$KERNEL_NAMES" ] && [ -f "$VP_ROOT/build/cgra-gen/selected_kernels.json" ]; then
  KERNEL_NAMES="$(python3 - "$VP_ROOT/build/cgra-gen/selected_kernels.json" <<'PY'
import json, sys
try:
    with open(sys.argv[1], "r", encoding="utf-8") as f:
        data = json.load(f)
    names = [str(k.get("name", "")).replace("_compact", "_cgra")
             for k in data.get("kernels", []) if k.get("name")]
except Exception:
    names = []
if names:
    names.append("wl_ldpc_decode_cgra")
    sys.stdout.write(" ".join(names))
PY
)"
fi
echo "== per-kernel self insn: ${KERNEL_NAMES:-<none>}"
# 仅显式 --slots-list 时覆盖锚点/验证划分；否则沿用 gcda2insn 的默认常量
# （锚点 {1,4,16} + 验证 {8}），保持旧行为不变。
MERGE_SLOT_ARGS=""
if [ "$CUSTOM_SLOTS" -eq 1 ]; then
  MERGE_SLOT_ARGS="--anchor-slots $SLOTS_LIST --validation-slots"
fi
python3 "$VP_ROOT/tools/gcda2insn.py" merge \
  --wb "$WB" --elf "$ELF" --gcov-root "$GCOV_OUT" --out "$OUT" \
  $MERGE_SLOT_ARGS \
  --preset "$PRESET" --seed "$SEED" --n-ue "$N_UE" \
  --kernel-names "$KERNEL_NAMES" \
  "${EXCLUDE_ARGS[@]}" \
  --operator-spec "$OPERATOR_SPEC" --operator-out "$OPERATOR_OUT" \
  --argv-template "$ARGV_TEMPLATE" --qemu-version "$QEMU_VER"

if [ "$KEEP_WORKDIR" -eq 0 ]; then
  rm -rf "$WORK"
  echo "== workdir cleaned (use --keep-workdir to inspect)"
else
  echo "== workdir kept: $WORK"
fi
echo "== done: $OUT"
