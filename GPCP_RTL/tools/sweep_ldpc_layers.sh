#!/usr/bin/env bash
# sweep_ldpc_layers.sh —— 逐层跑 WLLB@1 通道，给出"哪些层在现有 RTL 上真能跑"的全表。
#
# 目的：回答"LDPC 42 层里到底有几层已经能在 SoC RTL 上真下沉并逐字正确"，
# 而不是只验一层就宣布打通。每层独立构建 + 独立仿真 + 独立判定，互不污染。
#
# 用法：
#   bash GPCP_RTL/tools/sweep_ldpc_layers.sh              # 全部 42 层
#   LAYERS="18 19 25" bash .../sweep_ldpc_layers.sh      # 指定层
#
# 三类结果：
#   PASS  —— 48/48 逐字一致
#   SKIP  —— 本层 spad 需求 > 单页 1024 字（bench 报 RC=-2），需扩容
#   FAIL  —— 其余（含 spad 读口冲突导致的 RTL 断言 core dump）
#
# 日志落在 build/ldpc_sweep/（每层 build/golden/sim/check 各一份）。
set -uo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
SOC_SW=$ROOT/sw/soc
SOC_SIM=$ROOT/sim/soc
OUT=$ROOT/build/ldpc_sweep
GOLD=$ROOT/sw/soc/bench/golden/wl_ldpc_kb.txt
mkdir -p "$OUT"

LAYERS=${LAYERS:-$(seq 0 41)}
MAXC=${MAXC:-4000000}

pass=0; fail=0; skip=0
pass_list=""; fail_list=""; skip_list=""

for L in $LAYERS; do
    B=../../build/sw_ldpc_L$L
    BDIR=$ROOT/build/sw_ldpc_L$L
    mkdir -p "$BDIR"

    # 1) SoC 镜像。先删 host 参考与 golden：两者路径固定/按层编译，但文件已存在
    #    且比源新时 make 会跳过重编/重算 ⇒ golden 会停在上一层（实测：L19 的
    #    golden 首行写 layer=19、内容却是 layer=18 的字）。
    rm -f "$BDIR/wl_ldpc_kbm_host" "$BDIR/wl_ldpc_kbm_host.o" "$GOLD"
    if ! env -u LD_LIBRARY_PATH make -C "$SOC_SW" BUILD=$B WLLB_LAYER=$L wl_ldpc_kbm \
            > "$OUT/build_L$L.log" 2>&1; then
        echo "[L$L] BUILD-FAIL（见 $OUT/build_L$L.log）"
        fail=$((fail+1)); fail_list="$fail_list $L"; continue
    fi

    # 2) 该层 golden（host 参考，真实 C 核），并快照成独立文件
    if ! env -u LD_LIBRARY_PATH make -C "$SOC_SW" BUILD=$B WLLB_LAYER=$L wl_ldpc_kb_golden \
            > "$OUT/golden_L$L.log" 2>&1; then
        echo "[L$L] GOLDEN-FAIL"
        fail=$((fail+1)); fail_list="$fail_list $L"; continue
    fi
    cp "$GOLD" "$OUT/golden_L$L.txt" || {
        echo "[L$L] GOLDEN-SNAPSHOT-FAIL"; fail=$((fail+1)); fail_list="$fail_list $L"; continue; }

    # 3) 仿真。先删旧 dump：仿真可能在断言处 core dump、写不出新 dump，
    #    若保留上次的 dump，判定器会读到 stale 结果误报（实测把"冲突崩溃"读成 SKIP）。
    rm -f "$OUT/dump_L$L.txt"
    env -u LD_LIBRARY_PATH "$SOC_SIM/build/Vgpcp_soc" \
        --load "$BDIR/wl_ldpc_kbm.bin@0x80000000" \
        --results 0x81E00000 --nwords 34 --max-cycles "$MAXC" \
        --dump "$OUT/dump_L$L.txt" > "$OUT/sim_L$L.log" 2>&1

    # 4) 判定
    if python3 "$ROOT/tools/checks/check_wl_ldpc_kb.py" \
            "$OUT/dump_L$L.txt" --golden "$OUT/golden_L$L.txt" \
            --max-cycles "$MAXC" --json "$OUT/check_L$L.json" \
            > "$OUT/check_L$L.log" 2>&1; then
        verdict=$(python3 -c "
import json
d = json.load(open('$OUT/check_L$L.json'))
print(('SKIP' if d.get('skip') else 'PASS'), d.get('cycles', 0))" 2>/dev/null || echo "PASS ?")
        case "$verdict" in
            SKIP*)
                echo "[L$L] SKIP  spad 需求超总容量 2048 字"
                skip=$((skip+1)); skip_list="$skip_list $L" ;;
            *)
                echo "[L$L] PASS  cycles=$(echo "$verdict" | cut -d' ' -f2)"
                pass=$((pass+1)); pass_list="$pass_list $L" ;;
        esac
    else
        if grep -q "Assertion failed" "$OUT/sim_L$L.log" 2>/dev/null; then
            why=$(grep -oE "\[cgra\][^:]*" "$OUT/sim_L$L.log" | head -1)
            echo "[L$L] FAIL  RTL 断言：${why:-未知}（见 sim_L$L.log）"
        else
            echo "[L$L] FAIL  数值不一致（见 check_L$L.log）"
        fi
        fail=$((fail+1)); fail_list="$fail_list $L"
    fi
done

echo
echo "==================== 汇总 ===================="
echo "PASS : $pass  :$pass_list"
echo "SKIP : $skip  （spad > 1024 字，需扩容）:$skip_list"
echo "FAIL : $fail  :$fail_list"
echo "日志 : $OUT"
[ "$fail" -eq 0 ]
