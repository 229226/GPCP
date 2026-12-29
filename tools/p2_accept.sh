#!/usr/bin/env bash
# P2 验收入口（FFT 族）。
# 用法：
#   bash tools/p2_accept.sh           # 用已有 profile 日志
#   bash tools/p2_accept.sh --full    # 重跑 tiled profile 后再检查（较慢）
set -u
cd "$(dirname "$0")/.." || exit 2
ROOT="$(pwd)"
TMP="${TMPDIR:-/tmp}/gpcp_p2_accept"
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
        tail -n 3 "$log" | sed 's/^/    /'
    else
        IDS+=("$id"); STATUS+=("FAIL"); LABELS+=("$label")
        echo "[FAIL] $id $label"
        tail -n 20 "$log" | sed 's/^/    /'
    fi
}

if [ "$FULL" -eq 1 ]; then
    run "P2.prof" "tiled profile rerun" bash -c \
        'cd GPCP_RTL/sim/soc && make run-wlbench-cgra-tiled-profile >/dev/null 2>&1 && python3 ../../tools/checks/parse_chain_prof.py build_tiled/wlbench_cgra_tiled_prof_dump.txt > ../../../docs/reports/logs/P2.0-final-profile.log'
fi

run "P2.fft" "FFT gate ([2]+[9] vs baseline)" \
    python3 tools/check_fft_gate.py docs/reports/logs/P2.0-final-profile.log --baseline 351163 --target 160000 --strict-target

check_samebin() {
    python3 -c '
import json, sys
d = json.load(open("docs/reports/data/P1.0c-samebin-ab.json", encoding="utf-8"))
ok = d.get("strict_same_binary") is True and (d.get("speedup_cgra_over_cpu") or 0) >= 2.5
print("strict=%s speedup=%.3fx" % (d.get("strict_same_binary"), d.get("speedup_cgra_over_cpu") or 0))
sys.exit(0 if ok else 1)
'
}
run "P2.samebin" "strict same-binary A/B intact (>=2.5x)" check_samebin

check_status() {
    grep -q "P2.0" docs/history/P2-STATUS.md &&
    grep -q "347,069" docs/history/P2-STATUS.md
}
run "P2.status" "P2 status board" check_status

run "TRUTH" "truth table" python3 tools/check_truth.py
run "LADDER" "bench ladder" python3 tools/check_bench_ladder.py

printf '\n================================================================\n'
p=0; f=0
for i in "${!IDS[@]}"; do
    printf '%-10s %-6s %s\n' "${IDS[$i]}" "${STATUS[$i]}" "${LABELS[$i]}"
    [ "${STATUS[$i]}" = "PASS" ] && p=$((p+1)) || f=$((f+1))
done
if [ "$f" -eq 0 ]; then
    echo
    echo "P2 RESULT: PASS ($p/$p) — 注意：PASS 只表示当前不退化；当前主目标为 R2.2 [2]+[9] <=160k"
    exit 0
fi
echo
echo "P2 RESULT: FAIL ($p PASS, $f FAIL)"
exit 1
