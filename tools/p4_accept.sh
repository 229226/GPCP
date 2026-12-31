#!/usr/bin/env bash
# P4 验收入口（P4.0–P4.6 收口；离线证据 + 校验器；--full 重跑 P4 门）。
# 用法：
#   bash tools/p4_accept.sh          # 读已保存证据 + 校验器（秒级）
#   bash tools/p4_accept.sh --full   # 重跑较快的 P4 门（soc-suite/BG1 tiled/LTE/WiFi）
set -u
cd "$(dirname "$0")/.." || exit 2
ROOT="$(pwd)"
TMP="${TMPDIR:-/tmp}/gpcp_p4_accept"
mkdir -p "$TMP"
FULL=0
[ "${1:-}" = "--full" ] && FULL=1
declare -a IDS=() STATUS=() LABELS=()

run() {
    local id="$1" label="$2"
    shift 2
    local log="$TMP/${id}.log"
    printf '\n[%s] %s\n' "$id" "$label"
    if "$@" >"$log" 2>&1; then
        IDS+=("$id"); STATUS+=("PASS"); LABELS+=("$label")
        echo "[PASS] $id $label"
        tail -n 2 "$log" | sed 's/^/    /'
    else
        IDS+=("$id"); STATUS+=("FAIL"); LABELS+=("$label")
        echo "[FAIL] $id $label"
        tail -n 12 "$log" | sed 's/^/    /'
    fi
}

# ---- offline evidence checks ----
check_socs() {
    grep -q "RESULT: PASS (5 gates + 14 cases)" \
        docs/history/logs/E4-soc-suite-2026-12-26.log
}
check_bg1_cpu() {
    [ "$(grep -c '^\[ OK \] BG1 zc=' docs/history/logs/P4.1-bg1-soc.log)" -ge 4 ]
}
check_bg1_tiled() {
    [ "$(grep -c '^\[ OK \] BG1 tiled hybrid' docs/history/logs/P4.1b-bg1-tiled.log)" -ge 2 ]
}
check_lte() {
    grep -q "LTE Turbo K=104.*hard bits bit-exact" docs/history/logs/P4.2-lte-turbo.log
}
check_wifi() {
    grep -q "\[PASS\]" docs/history/logs/P4.3-wifi-11be.log &&
    grep -q "931698" docs/history/logs/P4.3-wifi-11be.log
}
check_lte_fft() {
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=2659645" docs/history/logs/P4.5-lte-fft.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=2083873" docs/history/logs/P4.12-lte-final.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1953441" docs/history/logs/P4.14-lte.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1930155" docs/history/logs/P4.15-lte.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1917168" docs/history/logs/P4.16-lte.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1895312" docs/history/logs/P4.17-lte.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1890280" docs/history/logs/P4.18-lte.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1886381" docs/history/logs/P4.19-lte.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1881623" docs/history/logs/P4.20-lte.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1876324" docs/history/logs/P4.23-lte.log &&
    grep -q "crc_ok=1 tb_ok=1 stub_err=0 cycles=1762951" docs/history/logs/P4.26-lte.log &&
    grep -q "max_abs=2" docs/history/logs/P4.26-fft4096-probe.log
}
check_wifi_tiled() {
    grep -q "\[PASS\]" docs/history/logs/P4.25-wifi.log &&
    grep -q "h_nz=234/234" docs/history/logs/P4.25-wifi.log &&
    grep -q "sig_cpu_diff=0/42" docs/history/logs/P4.25-wifi.log &&
    grep -q "181232" docs/history/logs/P4.25-wifi.log && grep -q "44762" docs/history/logs/P4.25-wifi.log
}
check_matrix() {
    python3 tools/coverage_matrix.py --strict >/dev/null || return 1
    python3 -c 'import json,sys; d=json.load(open("docs/coverage_matrix.yaml")); n=sum(1 for r in d["rows"] if r["status"]=="✅"); print("OK cells",n); sys.exit(0 if n>=23 else 1)'
}

run "P4.0-socs" "E4 run-soc-suite PASS (5 gates + 14 cases)" check_socs
run "P4.1-bg1-cpu" "BG1 CPU ref 4 Zc bit-exact evidence" check_bg1_cpu
run "P4.1b-bg1-tiled" "BG1 tiled 46/46 rows (deg19 two-phase chains) evidence" check_bg1_tiled
run "P4.2-lte" "LTE Turbo K=104 CPU ref evidence" check_lte
run "P4.3-wifi" "WiFi 11be full PHY PASS evidence" check_wifi
run "P4.5-lte-fft" "LTE FFT4096 tiled + PDSCH full chain PASS evidence" check_lte_fft
run "P4.6-wifi-tiled" "WiFi 11be tiled FFT256+Viterbi PASS evidence (h_nz/llr guard)" check_wifi_tiled
run "P4.matrix" "coverage matrix 31 cells / >=23 OK" check_matrix
run "P4.ladder" "bench ladder P0.2 PASS" python3 tools/check_bench_ladder.py
run "P4.truth" "TRUTH P0.4 PASS" python3 tools/check_truth.py
run "P4.ledger" "coverage ledger P0.1 PASS" python3 tools/check_coverage_ledger.py

if [ "$FULL" -eq 1 ]; then
    run "P4.full.socs" "rerun run-soc-suite" \
        make -C GPCP_RTL/sim/soc run-soc-suite
    run "P4.full.bg1t" "rerun run-wlbench-ldpc-bg1-tiled" \
        make -C GPCP_RTL/sim/soc run-wlbench-ldpc-bg1-tiled
    run "P4.full.lte" "rerun run-wlbench-lte-turbo" \
        make -C GPCP_RTL/sim/soc run-wlbench-lte-turbo
    run "P4.full.wifi" "rerun run-wlbench-wifi-11be" \
        make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be
fi

echo
echo "==== P4 acceptance summary ===="
for i in "${!IDS[@]}"; do
    printf '%-4s %-18s %s\n' "${STATUS[$i]}" "${IDS[$i]}" "${LABELS[$i]}"
done
if printf '%s\n' "${STATUS[@]}" | grep -q FAIL; then
    echo "RESULT: FAIL"
    exit 1
fi
echo "RESULT: PASS (${#IDS[@]} checks; 剩余 gap 见 docs/history/reports/P4-FINAL-REPORT.md)"
exit 0
