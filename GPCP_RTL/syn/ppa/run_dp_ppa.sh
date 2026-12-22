#!/usr/bin/env bash
# Data-path PPA matrix: {i32, fp32, i64} x {PE=cgra_pe, ARRAY=cgra_top}.
#
# Same PDK, same ABC delay target and the same STA constraints for every cell
# of the matrix, so the differences come from the data-path width alone:
#
#   i32  -> rtl/cgra        fp32 -> rtl/cgra_f32        i64 -> rtl/cgra_i64
#
# Per (datapath, top) it runs the yosys/slang flow (syn/ppa/syn_dp.tcl) and the
# iEDA pre-layout STA (syn/sta.tcl), then ppa_report.py folds the results into
# syn/ppa/ppa_dp.json and syn/ppa/ppa_dp.md.  A missing RTL directory, a failed
# synthesis or an unparseable timing report is recorded as FAIL:<reason> in
# status.txt - never dropped and never filled with 0.
#
# Usage:  bash GPCP_RTL/syn/ppa/run_dp_ppa.sh
# Optional env: CLK_FREQ_MHZ (default 500, same as syn/Makefile), OUT_ROOT,
# STA_JOBS (default 4; 16 threads OOM the 226k-cell array in 10 GB WSL),
# SPAD_MACRO (default 1: blackbox spad, area added by ppa_report.py),
# FLOW (default hier for ARRAY; synth = historical flat flow),
# STA_TOOL (opensta default, or ieda).
#
# Exit code is non-zero only if all three datapaths fail.

set -u

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "$SCRIPT_DIR/../.." && pwd)
PPA_DIR=$SCRIPT_DIR

CLK_FREQ_MHZ=${CLK_FREQ_MHZ:-500}
ABC_D=$((1000 / CLK_FREQ_MHZ))
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
# iEDA's timing/power graph is memory-hungry; 16 threads on the 226k-cell
# array hit ~9.7 GB RSS and get OOM-killed under the 10 GB WSL limit.
STA_JOBS=${STA_JOBS:-4}
# opensta (default) or ieda.  OpenSTA handles the hier netlist that iEDA's
# link_design panics on; SPAD blackboxes are stripped before OpenSTA.
STA_TOOL=${STA_TOOL:-opensta}
# Project-local OpenSTA 3.2.0 (fetched/built by tools/fetch_eda.sh); fall back
# to PATH for older checkouts that still use the distro package.
OPENSTA=${OPENSTA:-$ROOT/third_party/eda/opensta/bin/sta}
[ -x "$OPENSTA" ] || OPENSTA=sta
OUT_ROOT=${OUT_ROOT:-$ROOT/build/ppa}
# PPA view: spad is a blackbox; area is added separately by ppa_report.py.
SPAD_MACRO=${SPAD_MACRO:-1}
# ARRAY flow: hier (default) maps PE/top separately to avoid the flat 815k-gate
# ABC network; synth keeps the historical flat `synth -flatten` recipe.
# PE always uses synth.
FLOW=${FLOW:-hier}
# Optional filters: DP_FILTER="i32" RUN_ARR=0 runs only the PE cells.
DP_FILTER=${DP_FILTER:-"i32 fp32 i64"}
RUN_PE=${RUN_PE:-1}
RUN_ARR=${RUN_ARR:-1}

PDK=$ROOT/third_party/pdk/nangate45
LIB=$PDK/lib/NangateOpenCellLibrary_typical.lib
MACRO_LIB=$PDK/lib/fakeram45_512x64.lib
YOSYS=$ROOT/third_party/eda/oss-cad-suite/bin/yosys
IEDA=$ROOT/third_party/eda/bin/iEDA


[ -x "$YOSYS" ] || { echo "missing yosys: $YOSYS" >&2; exit 2; }
[ -f "$LIB" ]   || { echo "missing liberty: $LIB" >&2; exit 2; }

mkdir -p "$OUT_ROOT"

rtl_dir_for() {
  case "$1" in
    i32)  echo "$ROOT/rtl/cgra" ;;
    fp32) echo "$ROOT/rtl/cgra_f32" ;;
    i64)  echo "$ROOT/rtl/cgra_i64" ;;
  esac
}

write_pe_sdc() {
  local sdc=$1
  cat > "$sdc" <<EOF
set clk_port_name clk
set CLK_FREQ_MHZ $CLK_FREQ_MHZ
set clk_port [get_ports \$clk_port_name]
create_clock -name core_clock -period [expr 1000.0 / \$CLK_FREQ_MHZ] \$clk_port
EOF
}

run_one() {
  local dp=$1 top_key=$2 top=$3 macrolib=$4 imem=$5 spad=${6:-0} flow=${7:-synth} pe_bb=${8:-0} pe_once_pe=${9:-0}
  local rtl
  rtl=$(rtl_dir_for "$dp")
  local out=$OUT_ROOT/${dp}_${top_key}

  rm -rf "$out"
  mkdir -p "$out"

  if [ ! -d "$rtl" ]; then
    echo "FAIL:rtl dir missing: ${rtl#$ROOT/}" > "$out/status.txt"
    echo "== [$dp/$top] FAIL: ${rtl#$ROOT/} not found =="
    return 1
  fi

  echo "== [$dp/$top] synth (${rtl#$ROOT/}) =="
  if ! env -u LD_LIBRARY_PATH DESIGN="$top" RTL="$rtl" LIB="$LIB" OUT="$out" \
        ABC_D="$ABC_D" MACRO_LIB="$macrolib" IMEM_MACRO="$imem" \
        SPAD_MACRO="$spad" FLOW="$flow" PE_BLACKBOX="$pe_bb" \
        PE_ONCE_PE="$pe_once_pe" \
        "$YOSYS" -m slang -c "$PPA_DIR/syn_dp.tcl" -l "$out/yosys.log"; then
    echo "FAIL:synth (see yosys.log)" > "$out/status.txt"
    echo "== [$dp/$top] FAIL: synthesis =="
    return 1
  fi

  local netlist=$out/$top.netlist.syn.v
  if [ ! -f "$netlist" ]; then
    echo "FAIL:synth produced no netlist" > "$out/status.txt"
    echo "== [$dp/$top] FAIL: no netlist =="
    return 1
  fi

  if [ "$flow" = "peonce" ] && [ "$top" = "cgra_top" ]; then
    local pe_net=$OUT_ROOT/${dp}_pe/cgra_pe.netlist.syn.v
    if [ ! -f "$pe_net" ]; then
      echo "FAIL:peonce missing PE netlist ($pe_net)" > "$out/status.txt"
      echo "== [$dp/$top] FAIL: missing PE netlist =="
      return 1
    fi
    if ! python3 "$PPA_DIR/merge_pe.py" --pe "$pe_net" --top "$netlist" \
          --out "$out/cgra_top.merged.v"; then
      echo "FAIL:merge_pe (see merge.log)" > "$out/status.txt"
      echo "== [$dp/$top] FAIL: merge_pe =="
      return 1
    fi
    if ! env -u LD_LIBRARY_PATH LIB="$LIB" MACRO_LIB="$macrolib" \
          SPAD_BB="$ROOT/rtl/cgra/spad_bank_bb.sv" \
          MERGED="$out/cgra_top.merged.v" OUT="$out" TOP="$top" \
          "$YOSYS" -c "$PPA_DIR/merge_pe.tcl" -l "$out/merge.log"; then
      echo "FAIL:merge_pe stat/write (see merge.log)" > "$out/status.txt"
      echo "== [$dp/$top] FAIL: merge_pe stat =="
      return 1
    fi
  fi

  local sdc
  if [ "$top" = "cgra_pe" ]; then
    sdc=$out/pe.sdc
    write_pe_sdc "$sdc"
  else
    sdc=$ROOT/syn/cgra_top.sdc
  fi

  if [ ! -x "$IEDA" ]; then
    echo "FAIL:missing iEDA ($IEDA)" > "$out/status.txt"
    echo "== [$dp/$top] FAIL: iEDA not found =="
    return 1
  fi

  echo "== [$dp/$top] sta (${sdc#$ROOT/}) =="
  if [ "$STA_TOOL" = "opensta" ]; then
    if ! command -v "$OPENSTA" >/dev/null 2>&1; then
      echo "FAIL:missing OpenSTA ($OPENSTA)" > "$out/status.txt"
      echo "== [$dp/$top] FAIL: OpenSTA not found =="
      return 1
    fi
    # iEDA/OpenSTA cannot link the SPAD blackbox; timing excludes it.
    if [ "$spad" = "1" ]; then
      python3 "$PPA_DIR/strip_spad_bb.py" "$netlist"
    fi
    # Legacy OpenSTA builds need LHS concat assigns expanded and escaped-name
    # bit-selects without a space; the transform is harmless for 3.x.
    python3 "$PPA_DIR/fix_netlist_concat.py" "$netlist"
    PERIOD=$(awk "BEGIN{printf \"%.6f\", 1000.0/$CLK_FREQ_MHZ}")
    # The tiled netlist historically segfaulted with -threads >1; keep the
    # experiment single-threaded unless explicitly overridden.
    sta_jobs=$STA_JOBS
    if [ "$top" = "cgra_top_tiled" ]; then sta_jobs=1; fi
    if ! env -u LD_LIBRARY_PATH NETLIST="$netlist" TOP="$top" LIB="$LIB" \
          MACRO_LIB="$macrolib" PERIOD="$PERIOD" \
          "$OPENSTA" -no_splash -threads "$sta_jobs" -exit "$PPA_DIR/sta_opensta.tcl" \
          > "$out/sta.log" 2>&1; then
      echo "FAIL:opensta (see sta.log)" > "$out/status.txt"
      echo "== [$dp/$top] FAIL: OpenSTA =="
      return 1
    fi
  else
    if [ ! -x "$IEDA" ]; then
      echo "FAIL:missing iEDA ($IEDA)" > "$out/status.txt"
      echo "== [$dp/$top] FAIL: iEDA not found =="
      return 1
    fi
    if ! env -u LD_LIBRARY_PATH CLK_FREQ_MHZ="$CLK_FREQ_MHZ" \
          OMP_NUM_THREADS="$STA_JOBS" \
          "$IEDA" -thread_number "$STA_JOBS" -script "$ROOT/syn/sta.tcl" \
          "$sdc" "$netlist" "$top" "$LIB" "$macrolib" \
          > "$out/sta.log" 2>&1; then
      echo "FAIL:sta (see sta.log)" > "$out/status.txt"
      echo "== [$dp/$top] FAIL: STA =="
      return 1
    fi
  fi

  echo "OK" > "$out/status.txt"
  echo "== [$dp/$top] OK =="
  return 0
}

ok_dp=0
for dp in $DP_FILTER; do
  dp_ok=0
  # PE: a bare datapath, no IMEM macro library and no spad; flat synth flow.
  if [ "$RUN_PE" = 1 ] && run_one "$dp" pe cgra_pe "" 0 0 synth; then dp_ok=1; fi
  # PE-once array needs a bus-port PE netlist; regenerate it without
  # splitnets so the top can instantiate cgra_pe by vector ports.
  if [ "$RUN_ARR" = 1 ] && [ "$FLOW" = "peonce" ]; then
    run_one "$dp" pe cgra_pe "" 0 0 synth 0 1 || true
  fi
  pe_bb=0
  [ "$FLOW" = "peonce" ] && pe_bb=1
  # ARRAY: cgra_top with explicit fakeram45 IMEM/L1 macros and a blackboxed spad.
  arr_top=${DP_TOP:-cgra_top}
  if [ "$RUN_ARR" = 1 ] && run_one "$dp" arr "$arr_top" "$MACRO_LIB" 1 "$SPAD_MACRO" "$FLOW" "$pe_bb"; then dp_ok=1; fi
  if [ "$dp_ok" -eq 1 ]; then ok_dp=$((ok_dp + 1)); fi
done

echo "== report =="
python3 "$PPA_DIR/ppa_report.py" \
  --out-root "$OUT_ROOT" \
  --json "$PPA_DIR/ppa_dp.json" \
  --md "$PPA_DIR/ppa_dp.md" \
  --clk-mhz "$CLK_FREQ_MHZ" \
  --abc-d "$ABC_D" \
  --lib "$LIB" \
  --flow "$FLOW" \
  --abc-fast "$([ "$FLOW" = "lean" ] && echo 1 || echo 0)" \
  --sta-tool "$STA_TOOL"

# Non-zero only when all three datapaths have no usable result at all.
[ "$ok_dp" -gt 0 ]