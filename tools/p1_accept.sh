#!/usr/bin/env bash
# P1 验收入口（P1.0a/P1.1/P1.2/P1.3 的可复现检查）。
# 用法：
#   bash tools/p1_accept.sh          # 使用已保存的 dump/日志
#   bash tools/p1_accept.sh --full   # 重跑 E0 + 位域 E2（较慢）
set -u
cd "$(dirname "$0")/.." || exit 2
ROOT="$(pwd)"
TMP="${TMPDIR:-/tmp}/gpcp_p1_accept"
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
        tail -n 20 "$log" | sed 's/^/    /'
    fi
}

# LDPC 内核行常量 vs cgracc emit 布局（构建产物存在时才检查）
check_ldpc_map() {
    [ -f cgracc/build/wb_cgra_tiled/manifest.json ] &&
    [ -f cgracc/build/wb_cgra_tiled/host_stubs.c ] &&
    [ -f cgracc/build/wb_cgra_tiled/kernels.h ] &&
    python3 tools/check_ldpc_kernel_map.py
}
run "P1.map" "LDPC kernel map vs emit layout" check_ldpc_map

# P1.1 profile evidence
check_p11() {
    grep -q "gather" docs/reports/logs/P1.1-ldpc-profile.log &&
    grep -q "89,764" docs/reports/logs/P1.1-ldpc-profile.log
}
run "P1.1" "LDPC profile evidence" check_p11

# P1.2 C1 generator（会生成临时文件并调 cgracc）
run "P1.2" "C1 generator (4 kernels >=0.8x hand)" python3 tools/check_c1_generator.py

# P1.0c strict same-binary A/B evidence
check_p10c() {
    python3 -c '
import json, sys
d = json.load(open("docs/reports/data/P1.0c-samebin-ab.json", encoding="utf-8"))
ok = (d.get("strict_same_binary") is True and d.get("same_results") is True
      and (d.get("speedup_cgra_over_cpu") or 0) >= 2.5)
print("strict=%s same_results=%s speedup=%.3fx" % (
    d.get("strict_same_binary"), d.get("same_results"),
    d.get("speedup_cgra_over_cpu") or 0))
sys.exit(0 if ok else 1)
'
}
run "P1.0c" "strict same-binary A/B (>=2.5x)" check_p10c

# P1.3 LDPC encoder standard vectors (8/8 [OK])
check_stdvec() {
    [ "$(grep -c '\[ OK \]' docs/reports/logs/P1.3-ldpc-stdvectors.log 2>/dev/null)" -ge 8 ]
}
run "P1.3v" "LDPC encoder std vectors (8/8)" check_stdvec

# P1.3 bitdomain A/B（需要既有 dumps）
check_bitdomain() {
    [ -f GPCP_RTL/sim/soc/build_tiled/wlbench_bitdomain_dump.txt ] &&
    [ -f GPCP_RTL/sim/soc/build_tiled/wlbench_bitdomain_cpu_dump.txt ] &&
    python3 tools/bitdomain_ab.py \
        GPCP_RTL/sim/soc/build_tiled/wlbench_bitdomain_dump.txt \
        GPCP_RTL/sim/soc/build_tiled/wlbench_bitdomain_cpu_dump.txt | grep -q "PASS"
}
run "P1.3" "bit-domain E2 A/B" check_bitdomain

# E0 证据
if [ "$FULL" -eq 1 ]; then
    run "E0" "E0 full reproduce" python3 tools/reproduce_level.py --level E0
else
    run "E0" "E0 summary (cached)" python3 tools/check_e0_summary.py
fi

run "TRUTH" "truth table" python3 tools/check_truth.py
run "LADDER" "bench ladder" python3 tools/check_bench_ladder.py

printf '\n================================================================\n'
p=0; f=0
for i in "${!IDS[@]}"; do
    printf '%-7s %-6s %s\n' "${IDS[$i]}" "${STATUS[$i]}" "${LABELS[$i]}"
    [ "${STATUS[$i]}" = "PASS" ] && p=$((p+1)) || f=$((f+1))
done
if [ "$f" -eq 0 ]; then
    echo
    echo "P1 RESULT: PASS ($p/$p)"
    exit 0
fi
echo
echo "P1 RESULT: FAIL ($p PASS, $f FAIL)"
exit 1
