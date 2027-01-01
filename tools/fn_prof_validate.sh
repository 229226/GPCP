#!/usr/bin/env bash
# C-FNPROF@1 零扰动校验脚本（原 tmp/c14/run_validate.sh 迁入 tools/）。
#
# 对三链门禁固件各跑两遍同一仿真器（无 --fn-prof / 有 --fn-prof）：
#   - 比较两份 dump 是否逐字节一致（零扰动证据）
#   - 比较 cycles 行
# 可选：--baseline-bin <旧仿真器>，额外与旧二进制无 flag 的 NR dump 比对。
#
# 用法（仓库根执行；需先构建过仿真器 sim/soc/build_tiled/Vgpcp_soc 与三链门禁固件）：
#   bash tools/fn_prof_validate.sh [--workdir DIR] [--baseline-bin PATH]
#   环境变量可覆盖固件路径：NR_BIN / LTE_BIN / WIFI_BIN 与对应 NR_ELF / LTE_ELF / WIFI_ELF
# 退出码：0 = 全部一致；1 = 有差异或运行失败。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SIM="$ROOT/GPCP_RTL/sim/soc/build_tiled/Vgpcp_soc"
B="$ROOT/GPCP_RTL/build"
WORK="$ROOT/tmp/fnprof_validate"
BASE_BIN=""

while [ $# -gt 0 ]; do
  case "$1" in
    --workdir) WORK="$2"; shift 2;;
    --baseline-bin) BASE_BIN="$2"; shift 2;;
    *) echo "usage: $0 [--workdir DIR] [--baseline-bin PATH]" >&2; exit 2;;
  esac
done
mkdir -p "$WORK"

NR_BIN="${NR_BIN:-$B/sw_cgra_tiled_smoke/wlbench_cgra_bm.bin}"
NR_ELF="${NR_ELF:-$B/sw_cgra_tiled_smoke/wlbench_cgra_bm.elf}"
LTE_BIN="${LTE_BIN:-$B/sw_cgra_tiled_smoke/wlbench_lte_pdsch_cgra.bin}"
LTE_ELF="${LTE_ELF:-$B/sw_cgra_tiled_smoke/wlbench_lte_pdsch_cgra.elf}"
WIFI_BIN="${WIFI_BIN:-$B/sw_wifi_tiled/wlbench_wifi_11be.bin}"
WIFI_ELF="${WIFI_ELF:-$B/sw_wifi_tiled/wlbench_wifi_11be.elf}"

NR_ARGS=(--load "$NR_BIN@0x80000000" --results 0x81E00000 --nwords 192 --max-cycles 30000000)
LTE_ARGS=(--load "$LTE_BIN@0x80000000"
          --load "$B/proto/lte_pdsch/stimulus.bin@0x80400000"
          --load "$B/proto/lte_pdsch/stimulus.bin@0x80600000"
          --load "$B/fft/twiddle.bin@0x80100000"
          --load "$B/fft/fft4096_tw.bin@0x80700000"
          --results 0x80070000 --nwords 65 --max-cycles 40000000)
WIFI_ARGS=(--load "$WIFI_BIN@0x80000000"
           --load "$B/proto/wifi_11be/stimulus.bin@0x80400000"
           --load "$B/fft/fft256_tw.bin@0x80800000"
           --results 0x80070000 --nwords 65 --max-cycles 30000000)

run_sim() {  # run_sim <name> <bin> <args...>
  local name=$1 bin=$2; shift 2
  env -u LD_LIBRARY_PATH "$bin" "$@" > "$WORK/$name.out" 2> "$WORK/$name.log"
  echo "[$name] $(head -1 "$WORK/$name.txt" 2>/dev/null || true)"
}

check_pair() {  # check_pair <chain> <a> <b>
  local chain=$1 a=$2 b=$3
  if cmp -s "$WORK/$a.txt" "$WORK/$b.txt"; then
    echo "OK   $chain dump identical ($(wc -l < "$WORK/$a.txt") lines)"
    return 0
  else
    echo "FAIL $chain dump differs: $a vs $b"
    return 1
  fi
}

rc=0
python3 "$ROOT/tools/fn_prof_syms.py" "$NR_ELF"   -o "$WORK/nr.syms"   2>/dev/null
python3 "$ROOT/tools/fn_prof_syms.py" "$LTE_ELF"  -o "$WORK/lte.syms"  2>/dev/null
python3 "$ROOT/tools/fn_prof_syms.py" "$WIFI_ELF" -o "$WORK/wifi.syms" 2>/dev/null

run_sim nr_plain "$SIM" "${NR_ARGS[@]}" --dump "$WORK/nr_plain.txt"
run_sim nr_prof  "$SIM" "${NR_ARGS[@]}" --dump "$WORK/nr_prof.txt" --fn-prof --fn-syms "$WORK/nr.syms" --fn-prof-out "$WORK/nr.fnprof.csv"
check_pair NR nr_plain nr_prof || rc=1

run_sim lte_plain "$SIM" "${LTE_ARGS[@]}" --dump "$WORK/lte_plain.txt"
run_sim lte_prof  "$SIM" "${LTE_ARGS[@]}" --dump "$WORK/lte_prof.txt" --fn-prof --fn-syms "$WORK/lte.syms" --fn-prof-out "$WORK/lte.fnprof.csv"
check_pair LTE lte_plain lte_prof || rc=1

run_sim wifi_plain "$SIM" "${WIFI_ARGS[@]}" --dump "$WORK/wifi_plain.txt"
run_sim wifi_prof  "$SIM" "${WIFI_ARGS[@]}" --dump "$WORK/wifi_prof.txt" --fn-prof --fn-syms "$WORK/wifi.syms" --fn-prof-out "$WORK/wifi.fnprof.csv"
check_pair WiFi wifi_plain wifi_prof || rc=1

if [ -n "$BASE_BIN" ]; then
  run_sim nr_base "$BASE_BIN" "${NR_ARGS[@]}" --dump "$WORK/nr_base.txt"
  check_pair "NR(old-bin vs new-bin)" nr_base nr_plain || rc=1
fi

[ $rc -eq 0 ] && echo "fn_prof_validate: PASS" || echo "fn_prof_validate: FAIL"
exit $rc
