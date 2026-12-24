#!/usr/bin/env bash
# P0 总验收：串行调用 P0.1–P0.7 检查，统一输出 PASS/FAIL 表。
#
# 用法：
#   bash tools/p0_accept.sh          # 快速：P0.5 校验已保存的 E0 摘要（默认）
#   bash tools/p0_accept.sh --full   # 完整：重跑 E0（约 5 分钟）
#
# 退出码：全部 PASS 为 0，否则非 0。
set -u
cd "$(dirname "$0")/.." || exit 2
ROOT="$(pwd)"
TMP="${TMPDIR:-/tmp}/gpcp_p0_accept"
mkdir -p "$TMP"

FULL=0
[ "${1:-}" = "--full" ] && FULL=1

declare -a IDS=()
declare -a LABELS=()
declare -a STATUS=()

run_check() {
    local id="$1" label="$2"
    shift 2
    local log="$TMP/${id}.log"
    printf '\n----------------------------------------------------------------\n[%s] %s\n' "$id" "$label"
    if "$@" >"$log" 2>&1; then
        IDS+=("$id"); LABELS+=("$label"); STATUS+=("PASS")
        echo "[PASS] $id $label"
        tail -n 3 "$log" | sed 's/^/    /'
    else
        IDS+=("$id"); LABELS+=("$label"); STATUS+=("FAIL")
        echo "[FAIL] $id $label"
        tail -n 25 "$log" | sed 's/^/    /'
    fi
}

run_check "P0.1" "coverage ledger" python3 tools/check_coverage_ledger.py
run_check "P0.2" "bench ladder" python3 tools/check_bench_ladder.py
run_check "P0.3" "contracts" python3 tools/check_contracts.py
run_check "P0.4" "TRUTH" python3 tools/check_truth.py
if [ "$FULL" -eq 1 ]; then
    run_check "P0.5" "E0 reproduce (full)" python3 tools/reproduce_level.py --level E0
else
    run_check "P0.5" "E0 summary (cached, use --full to re-run)" python3 tools/check_e0_summary.py
fi
run_check "P0.6" "three-track" python3 tools/check_three_track.py

check_p07() {
    local ok=1
    if ! git rev-parse -q --verify refs/tags/baseline-2026-12-24 >/dev/null 2>&1; then
        echo "[FAIL] 缺少 tag baseline-2026-12-24"
        ok=0
    else
        echo "[ OK ] tag baseline-2026-12-24 -> $(git rev-list -n1 baseline-2026-12-24 | cut -c1-12)"
    fi
    local dirty
    dirty="$(git status --porcelain)"
    if [ -n "$dirty" ]; then
        echo "[FAIL] 工作区不干净："
        echo "$dirty" | head -20
        ok=0
    else
        echo "[ OK ] git status 干净"
    fi
    local rtl_diff
    rtl_diff="$(git diff --stat HEAD -- GPCP_RTL/rtl GPCP_RTL/sw/soc/gen 2>/dev/null)"
    if [ -n "$rtl_diff" ]; then
        echo "[FAIL] RTL/微码有改动："
        echo "$rtl_diff"
        ok=0
    else
        echo "[ OK ] 无 RTL/微码改动（GPCP_RTL/rtl、GPCP_RTL/sw/soc/gen）"
    fi
    [ "$ok" -eq 1 ]
}
run_check "P0.7" "baseline tag / clean tree / no RTL diff" check_p07

printf '\n================================================================\n'
printf '%-6s %-6s %s\n' "ID" "STATE" "CHECK"
for i in "${!IDS[@]}"; do
    printf '%-6s %-6s %s\n' "${IDS[$i]}" "${STATUS[$i]}" "${LABELS[$i]}"
done
p=0; f=0
for s in "${STATUS[@]}"; do
    [ "$s" = "PASS" ] && p=$((p+1)) || f=$((f+1))
done
if [ "$f" -eq 0 ] && [ "$p" -eq 7 ]; then
    echo
    echo "P0 RESULT: PASS (7/7)"
    exit 0
fi
echo
echo "P0 RESULT: FAIL ($p/7 PASS, $f FAIL)"
exit 1
