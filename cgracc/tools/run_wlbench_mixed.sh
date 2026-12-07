#!/usr/bin/env bash
# 离线验收：把 cgracc 生成的混合构建跑起来，并与纯 CPU 版本的 wlbench 结果对比。
#
# 用法（WSL）：
#   tools/run_wlbench_mixed.sh <emit-build 目录> [slots] [seed]
#
# 前提：该目录已由
#   python -m cgracc compile-c --auto ... --emit-build <目录>
# 生成。脚本只做 gcc 编译、链接、运行和 diff，不改任何源码。
set -euo pipefail

OUT=${1:?用法: run_wlbench_mixed.sh <emit-build 目录> [slots] [seed]}
SLOTS=${2:-500}
SEED=${3:-1}
ROOT=${ROOT:-/mnt/d/Data/GPCP}
WB=${WB:-$ROOT/wlbench}
CC=${CC:-cc}
BUILD=${BUILD:-$OUT/obj}

mkdir -p "$BUILD"

# 先做毫秒级的硬件契约检查：调用序列不合 RTL 形状就直接退出，
# 不要等到跑完一轮（真机 SoC 一次 30~50 分钟）。
python3 "$(dirname "$0")/check_stub_contract.py" "$OUT" || {
    echo "契约检查未通过，已中止（确认无误可加 --allow-* 后手动继续）" >&2
    exit 1
}

# 内核定义降为弱符号，由 host_stubs.c 的同名强符号接管（与 partition.mk 一致）
WEAK=$(sed -n 's/^CGRACC_WEAK := //p' "$OUT/partition.mk" | tr -d '\r')
[ -n "$WEAK" ] || { echo "partition.mk 里没有 CGRACC_WEAK" >&2; exit 1; }

"$CC" -O2 -std=c11 -ffp-contract=off -fno-inline \
      -I"$WB/include" -I"$WB/src" -I"$OUT" \
      -c "$WB/src/wlbench.c" -o "$BUILD/wlbench.o"
cp "$BUILD/wlbench.o" "$BUILD/wlbench_host.o"
"$CC" -O2 -std=c11 -ffp-contract=off -fno-inline \
      -I"$WB/include" -I"$WB/src" -I"$OUT" \
      -c "$WB/src/wl_phy.c" -o "$BUILD/wl_phy.o"
for s in $WEAK; do
    objcopy --globalize-symbol="$s" "$BUILD/wlbench_host.o"
    objcopy --weaken-symbol="$s" "$BUILD/wlbench_host.o"
done

"$CC" -O2 -I"$OUT" -c "$OUT/host_stubs.c" -o "$BUILD/stubs.o"
"$CC" -O2 -I"$OUT" -c "$(dirname "$0")/sim_hal/cgracc_target_sim.c" -o "$BUILD/sim.o"
"$CC" -O2 -I"$WB/include" "$WB/src/host_main.c" \
      "$BUILD/wlbench_host.o" "$BUILD/wl_phy.o" "$BUILD/stubs.o" "$BUILD/sim.o" \
      -o "$BUILD/wlbench_mixed"

"$BUILD/wlbench_mixed" --scenario mixed --slots "$SLOTS" --seed "$SEED" \
                       --result "$BUILD/mixed.txt"
"$WB/build/wlbench_host" --scenario mixed --slots "$SLOTS" --seed "$SEED" \
                         --result "$BUILD/base.txt"

if diff -u "$BUILD/base.txt" "$BUILD/mixed.txt" > "$BUILD/diff.txt"; then
    echo "PASS: 混合构建与纯 CPU 结果一致（$SLOTS slots, seed $SEED）"
    echo "      弱化符号: $WEAK"
    echo "      结果文件: $BUILD/mixed.txt"
else
    echo "FAIL: 结果不一致，见 $BUILD/diff.txt" >&2
    head -40 "$BUILD/diff.txt" >&2
    exit 1
fi
