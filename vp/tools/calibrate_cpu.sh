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
# offload-aware 口径：只排除真正被 CGRA 下沉的叶核，保留 host 侧编排/调度的 CPU 指令。
# 与 -DWL_CGRA_LEAF=1 + 叶核空桩一起，使 dynamic insn 回到 CPU 侧编排量级。
# 仅在 cgra 变体（wb 含 decode42 等）启用；主仓 wlbench 保持原样。
# T19：由"整文件排除"改为"函数级排除"——wl_fft_blk.c 不再整文件跳过，改为编译后
# 仅排除三个下沉 FFT 叶核（wl_fft8_blk/wl_fft8x2_blk/wl_fft_batch_blk），从而把
# wl_fft4096_blk 的 host 编排（前 9 级蝶形/位反转/叶核调度）计入 CPU 标定。
# wl_ldpc_encode 与各 CGRA 下沉块核（wl_scalar_blk.c/wl_map_blk.c/wl_crc.c）仍排除。
# wl_phy.c 仍整文件排除：其含 LDPC host 编解码等非 offload 且 qemu 真实执行极慢的
# 路径，整文件计入会失真；FFT host CPU 主体在 wl_fft_blk.c 的 wl_fft4096_blk，
# wl_phy 侧仅剩薄拷贝 glue（量级远小于 1.15M/FFT），故此处取"计入主体、舍薄 glue"。
CALIB_EXCLUDE_FILES="${CALIB_EXCLUDE_FILES:-core/wl_phy.c}"
CALIB_EXCLUDE_FUNCS="${CALIB_EXCLUDE_FUNCS:-wl_ldpc_encode wl_fft8_blk wl_fft8x2_blk wl_fft_batch_blk}"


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

# ---- offload-aware 检测（需在 --wb 解析后）：cgra 变体启用 LDPC 空桩 ----
OFFLOAD_AWARE=0
LEAF_FLAG=""
EXCLUDE_ARGS=()
if [ -f "$WB/core/wl_ldpc_cgra_decode42.c" ]; then
  OFFLOAD_AWARE=1
  LEAF_FLAG="-DWL_CGRA_LEAF=1"
  # 多函数名单须作为单个参数传递（argparse 单值），故用数组而非裸字符串。
  EXCLUDE_ARGS=(--exclude-files "$CALIB_EXCLUDE_FILES"
                --exclude-functions "$CALIB_EXCLUDE_FUNCS")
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
  if [ "$OFFLOAD_AWARE" -eq 1 ]; then
    # wl_fft_blk.c 不再整文件跳过（T19）：编译它以计入 wl_fft4096_blk 的 host 编排，
    # 叶核由 --exclude-functions 在统计侧排除；其符号与 offload_leaf_stub.c 的 FFT
    # 桩重复，链接时用 -Wl,--allow-multiple-definition 且 core 目标在前取真实实现。
    case "$(basename "$f")" in
      wl_ldpc_cgra.c|wl_scalar_blk.c|wl_map_blk.c|wl_crc.c) continue ;;
    esac
  fi
  SRCS="$SRCS $f"
done
if [ "$OFFLOAD_AWARE" -eq 1 ]; then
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
# 下沉内核名单：默认取 cgracc 产出的 CGRACC_WEAK（与真实混合构建一致）。
if [ -z "$KERNEL_NAMES" ]; then
  PMK="$VP_ROOT/../cgracc/build/wb_mixed/partition.mk"
  if [ -f "$PMK" ]; then
    KERNEL_NAMES="$(grep -m1 '^CGRACC_WEAK[[:space:]]*:=' "$PMK" \
      | sed 's/^[^:]*:=[[:space:]]*//' | tr -d '\r' | xargs)"
  fi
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
