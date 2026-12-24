#!/usr/bin/env bash
# 纯 CPU 基线（wlbench_cgra, default/1）：为 cgra 变体 calibrate(小工作点) → 强制重编 am_vp_cpu.o → 构建纯C gpcp-vp → 跑 default/1
set -u
VP=/mnt/d/Data/GPCP/vp
WB=/mnt/d/Data/GPCP/wlbench_cgra
TABREL=calib/cpu_insn_table_cgra.json

echo "=== 1/3 calibrate wlbench_cgra (default seed1，小工作点) ==="
bash "$VP/tools/calibrate_cpu.sh" --preset default --seed 1 --wb "$WB" --out "$VP/$TABREL" 2>&1 | tail -20
echo "calibrate rc=${PIPESTATUS[0]:-?}"
ls -la "$VP/$TABREL" 2>/dev/null

echo "=== 2/3 构建 gpcp-vp（纯C, WB=wlbench_cgra, cgra 标定表；强制重编 am_vp_cpu.o 使 CALIB_TABLE 生效） ==="
rm -f "$VP/build/am_vp_cpu.o"
make -C "$VP" WB="$WB" WBBUILD=build CALIB_TABLE="$TABREL" all 2>&1 | tail -12
echo "build rc=$?"

echo "=== 3/3 跑纯CPU基线 (default, slots=1, seed=1) ==="
"$VP/build/gpcp-vp" --preset default --slots 1 --seed 1 --quiet \
    --result /tmp/base_cpu_result.txt --cycles /tmp/base_cpu_cycles.txt
echo "run rc=$?"
echo "=== 摘要 ==="
wc -l /tmp/base_cpu_result.txt 2>/dev/null
grep -E "cycles|cpu_insn|cpu_cycles|calib_status" /tmp/base_cpu_cycles.txt 2>/dev/null | head
echo "=== DONE ==="