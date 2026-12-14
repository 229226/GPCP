#!/usr/bin/env bash
# sweep_ldpc_layers_par.sh —— sweep_ldpc_layers.sh 的并行版（按层并行）
#
# 为什么可以并行：每层用独立 BUILD 目录（build/sw_ldpc_L$L）、独立日志/dump/check。
# 唯一共享的是 golden 的固定输出路径（sw/soc/bench/golden/wl_ldpc_kb.txt），
# 所以把「生成 golden + 快照」这一段用 flock 串行化（只需几秒），
# 真正耗时的 RTL 仿真并行跑。
#
# 用法：
#   PAR=8 bash GPCP_RTL/tools/sweep_ldpc_layers_par.sh
#   PAR=6 LAYERS="0 1 2 3 4 5" bash ...
set -uo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
SOC_SW=$ROOT/sw/soc
SOC_SIM=$ROOT/sim/soc
OUT=$ROOT/build/ldpc_sweep
GOLD=$ROOT/sw/soc/bench/golden/wl_ldpc_kb.txt
LOCK=$OUT/.golden.lock
mkdir -p "$OUT"

LAYERS=${LAYERS:-$(seq 0 41)}
MAXC=${MAXC:-4000000}
# 实测（16 核机器，42 层全量）：串行 47m28s / PAR=10 10m03s / PAR=14 11m39s。
# 超过核数的 60% 后 gcc+cache+IO 争用反超，PAR=10 是本机最优点。
PAR=${PAR:-10}

run_layer() {
    local L=$1
    local B=../../build/sw_ldpc_L$L
    local BDIR=$ROOT/build/sw_ldpc_L$L
    local V=$OUT/verdict_L$L.txt
    mkdir -p "$BDIR"
    : > "$V"

    if ! env -u LD_LIBRARY_PATH make -C "$SOC_SW" BUILD=$B WLLB_LAYER=$L wl_ldpc_kbm \
            > "$OUT/build_L$L.log" 2>&1; then
        echo "FAIL BUILD" > "$V"; return
    fi

    # golden 段：共享 $GOLD，串行化
    (
        flock 9
        rm -f "$GOLD"
        if ! env -u LD_LIBRARY_PATH make -C "$SOC_SW" BUILD=$B WLLB_LAYER=$L wl_ldpc_kb_golden \
                > "$OUT/golden_L$L.log" 2>&1; then
            echo "FAIL GOLDEN" > "$V"; exit 0
        fi
        cp "$GOLD" "$OUT/golden_L$L.txt" 2>/dev/null || echo "FAIL GOLDCAP" > "$V"
    ) 9>"$LOCK"
    [ -s "$V" ] && return

    rm -f "$OUT/dump_L$L.txt"
    env -u LD_LIBRARY_PATH "$SOC_SIM/build/Vgpcp_soc" \
        --load "$BDIR/wl_ldpc_kbm.bin@0x80000000" \
        --results 0x81E00000 --nwords 34 --max-cycles "$MAXC" \
        --dump "$OUT/dump_L$L.txt" > "$OUT/sim_L$L.log" 2>&1

    if python3 "$ROOT/tools/checks/check_wl_ldpc_kb.py" \
            "$OUT/dump_L$L.txt" --golden "$OUT/golden_L$L.txt" \
            --max-cycles "$MAXC" --json "$OUT/check_L$L.json" \
            > "$OUT/check_L$L.log" 2>&1; then
        local cyc
        cyc=$(python3 -c "
import json
d=json.load(open('$OUT/check_L$L.json'))
print(('SKIP' if d.get('skip') else 'PASS'), d.get('cycles',0))" 2>/dev/null || echo "PASS ?")
        echo "$cyc" > "$V"
    else
        if grep -q "Assertion failed" "$OUT/sim_L$L.log" 2>/dev/null; then
            echo "FAIL RTL-ASSERT" > "$V"
        else
            echo "FAIL NUMERIC" > "$V"
        fi
    fi
}

running=0
for L in $LAYERS; do
    rm -f "$OUT/verdict_L$L.txt"
    run_layer "$L" &
    running=$((running+1))
    if [ "$running" -ge "$PAR" ]; then
        wait -n
        running=$((running-1))
    fi
done
wait

pass=0; fail=0; skip=0; pass_list=""; fail_list=""; skip_list=""
for L in $LAYERS; do
    v=$(cat "$OUT/verdict_L$L.txt" 2>/dev/null || echo "FAIL MISSING")
    case "$v" in
        PASS*) pass=$((pass+1)); pass_list="$pass_list $L" ;;
        SKIP*) skip=$((skip+1)); skip_list="$skip_list $L" ;;
        *)     fail=$((fail+1)); fail_list="$fail_list $L($v)" ;;
    esac
done

echo
echo "==================== 汇总（PAR=$PAR） ===================="
echo "PASS : $pass  :$pass_list"
echo "SKIP : $skip  :$skip_list"
echo "FAIL : $fail  :$fail_list"
echo "日志 : $OUT"
[ "$fail" -eq 0 ]
