#!/usr/bin/env bash
# 纯 CPU 基线（wlbench_cgra 变体）：重新标定 CPU 指令表 → 构建纯 C gpcp-vp → 跑 nr-full/5/seed1
set -u
VP=/mnt/d/Data/GPCP/vp
WB=/mnt/d/Data/GPCP/wlbench_cgra
TABREL=calib/cpu_insn_table_cgra.json

echo "=== 1/3 calibrate wlbench_cgra (nr-full seed1) ==="
bash "$VP/tools/calibrate_cpu.sh" --preset nr-full --seed 1 --wb "$WB" --out "$VP/$TABREL" 2>&1 | tail -25
echo "calibrate rc=${PIPESTATUS[0]:-?}  table=$VP/$TABREL"
ls -la "$VP/$TABREL" 2>/dev/null

echo "=== 2/3 build gpcp-vp (纯C, WB=wlbench_cgra, LEAF=1 lib, cgra calib 表) ==="
make -C "$VP" WB="$WB" WBBUILD=build CALIB_TABLE="$TABREL" all 2>&1 | tail -12
echo "build rc=$?"

echo "=== 3/3 run 纯CPU基线 (nr-full, slots=5, seed=1) ==="
"$VP/build/gpcp-vp" --preset nr-full --slots 5 --seed 1 --quiet \
    --result /tmp/base_cpu_result.txt --cycles /tmp/base_cpu_cycles.txt
echo "run rc=$?"

echo "=== 产物摘要 ==="
echo "result 行数:"; wc -l /tmp/base_cpu_result.txt 2>/dev/null
echo "cycles 头部:"; head -14 /tmp/base_cpu_cycles.txt 2>/dev/null
echo "=== DONE ==="