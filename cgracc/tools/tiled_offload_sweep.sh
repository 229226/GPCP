#!/usr/bin/env bash
# 私有 tile 阵列的 wlbench 下沉扫描：逐文件统计每个内核能否编出 tiled 微码。
#
# 用法：bash cgracc/tools/tiled_offload_sweep.sh [源目录或单个 .c，默认 wlbench/core]
# 输出：每个文件 ok / host / fail 计数 + 总计。
#
# 说明：私有 per-tile SPAD（128 字）没有共享信箱，所以必须同时打开
#   --spad-addressing replicate  每 tile 全量副本，空间调度不绑 PE
#   --route                      两阶段路由（粗映射 + 插入路由节点）
#   CGRA_ROUTE_LINK_ONLY=1       跨 PE 走 link 逐跳 mov，不走 spad 信箱
#   CGRA_LINK_ROUTE_CAP=16        路由区只留本地 spill 的最少槽位
#   CGRA_CUT_FINE=1              段间区吃紧时允许极细切分（cut 到 2 / 1）
set -u
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
SRC=${1:-$ROOT/wlbench/core}
WLB=$(cd "$(dirname "$SRC")" && pwd)     # wlbench 或 wlbench_cgra

TARGETS=$ROOT/GPCP_RTL/compiler/targets
EMIT=${TILED_SWEEP_EMIT:-/tmp/tiled_sweep}
mkdir -p "$EMIT"

run_one() {
  local f=$1
  cd "$ROOT/cgracc" || return 1
  CGRA_ROUTE_LINK_ONLY=1 CGRA_LINK_ROUTE_CAP=16 CGRA_CUT_FINE=1 \
  CGRA_CUT_FAST=1 CGRA_UNROLL_THRESHOLD=8000 \
  python3 -m cgracc compile-c --auto --src "$f" \
    --arch gpcp_4x4_tiled --target-path "$TARGETS" \
    --spad-addressing replicate --route --max-prog-words 16384 \
    -I "$WLB/include" -I "$SRC" \
    --emit-host "$EMIT" --emit-build "$EMIT" 2>&1
}

total_ok=0; total_host=0; total_fail=0
for f in "$SRC"/*.c; do
  out=$(run_one "$f")
  ok=$(echo "$out" | grep -c "拍.*微码")   # 只数成功的内核行（不含汇总行）
  host=$(echo "$out" | grep -c "保留主机")
  fail=$(echo "$out" | grep -c "调度失败")
  total_ok=$((total_ok + ok)); total_host=$((total_host + host)); total_fail=$((total_fail + fail))
  printf "%-16s ok=%-3s host=%-3s fail=%-3s\n" "$(basename "$f")" "$ok" "$host" "$fail"
done
echo "总计: ok=$total_ok host=$total_host fail=$total_fail"