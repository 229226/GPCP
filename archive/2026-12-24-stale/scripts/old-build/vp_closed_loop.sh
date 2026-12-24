#!/usr/bin/env bash
# VP 闭环验证：重建变体 lib + 纯C gpcp-vp，跑 A1+A2+A3 组合 profile，对账 host vs VP。
set -u
WB=/mnt/d/Data/GPCP/wlbench_cgra
VP=/mnt/d/Data/GPCP/vp
ARGS="--preset default --slots 20 --seed 1 --traffic mix --channel tdl-c --phy-interference 0.5 --quiet"

cd "$WB" || exit 2
echo "== 1 rebuild variant lib =="
make lib prog-lib 2>&1 | tail -6
echo "== 2 build gpcp-vp (纯C, WB=variant) =="
make -C "$VP" WB="$WB" WBBUILD=build all 2>&1 | tail -8
echo "== 3 host result (variant host) =="
./build/wlbench_cgra_host $ARGS --result /tmp/host_mixch.txt; echo "host rc=$?"
echo "== 4 VP result + cycles =="
( cd "$VP" && ./build/gpcp-vp $ARGS --result /tmp/vp_mixch.txt --cycles /tmp/vp_mixch_cyc.txt ); echo "vp rc=$?"
echo "== 5 determinism: VP 再跑一次 =="
( cd "$VP" && ./build/gpcp-vp $ARGS --result /tmp/vp_mixch2.txt ); cmp -s /tmp/vp_mixch.txt /tmp/vp_mixch2.txt && echo "VP deterministic: SAME" || echo "VP deterministic: DIFF"
echo "== 6 对账 host vs VP 结果字(hex 值) =="
paste <(grep -oE '0x[0-9a-fA-F]+' /tmp/host_mixch.txt) <(grep -oE '0x[0-9a-fA-F]+' /tmp/vp_mixch.txt) | awk '{if($1!=$2) d++} END{print "mismatched words:", (d+0)}'
echo "== 7 VP cycles 摘要 =="
grep -aE "cycles|calib_status|total|cpu" /tmp/vp_mixch_cyc.txt | head -12
echo "== DONE =="