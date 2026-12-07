#!/usr/bin/env bash
# 组装"CRC 内核下沉到 CGRA"的 VP 可执行：
#   core/*.c（去掉 wl_crc.c，由 cgracc 生成的同名桩替代）+ host_stubs.c
#   + libwlbench_prog.a + am/vp + VP 模型
# 用法（WSL）：bash /mnt/d/Data/GPCP/vp/build_cgra_vp.sh
set -euo pipefail

ROOT=/mnt/d/Data/GPCP
WB=$ROOT/wlbench
VP=$ROOT/vp
CG=$ROOT/cgracc/build/wb_mixed
OUT=$VP/build/cgra
mkdir -p "$OUT"

CFLAGS="-O2 -std=c11 -Wall -Wextra -ffp-contract=off -I$WB/include -I$WB/core"

for f in "$WB"/core/*.c; do
  b=$(basename "$f" .c)
  if [ "$b" = "wl_crc" ]; then continue; fi   # 由 CGRA 桩替代
  gcc $CFLAGS -c "$f" -o "$OUT/$b.o"
done

gcc -O2 -std=c11 -Wall -I"$CG" -I"$WB/include" -c "$CG/host_stubs.c" -o "$OUT/host_stubs.o"

g++ -std=c++17 -O2 -Wall -o "$OUT/gpcp-vp-cgra" \
  "$VP/build/gpcp_vp.o" "$VP/build/am_vp.o" "$VP/build/am_sink.o" \
  "$OUT"/*.o "$WB/build/libwlbench_prog.a"

echo "built: $OUT/gpcp-vp-cgra"
