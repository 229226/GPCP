#!/usr/bin/env bash
# WSL2 Ubuntu 一键环境 + wlbench 闭环
#
# 用法（在 Ubuntu 里）：
#   bash /mnt/d/Data/GPCP/cgracc/tools/wsl_bootstrap.sh
#   WITH_SIM=1 WL_SLOTS=20 bash .../wsl_bootstrap.sh   # 连 Verilator 一起跑
#
# 安装：clang（cgracc 的 C 前端）、gcc/make/binutils、python3、
#       riscv64-unknown-elf-gcc（SoC bench）。Verilator 用仓库里已 fetch 的
#       third_party/eda/oss-cad-suite，不装 apt 的老版本。
set -euo pipefail

ROOT=${ROOT:-/mnt/d/Data/GPCP}
SLOTS=${WL_SLOTS:-20}

echo "== 安装工具链 =="
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
    build-essential clang llvm make binutils python3 \
    gcc-riscv64-unknown-elf binutils-riscv64-unknown-elf

echo "== 版本 =="
clang --version | head -1
gcc --version | head -1
riscv64-unknown-elf-gcc --version | head -1
python3 --version

echo "== cgracc 全量测试 =="
cd "$ROOT/cgracc"
python3 -m unittest discover -s tests -v

echo "== wlbench CPU 参考 =="
make -C "$ROOT/wlbench"

echo "== cgracc：3 内核混合构建 =="
python3 -m cgracc compile-c --auto --src ../wlbench/src/wlbench.c \
    -I ../wlbench/include --arch gpcp_4x4 \
    --target-path ../GPCP_RTL/compiler/targets --max-prog-words 16384 --exclude wl_exp \
    --emit-host build/wb_mixed --emit-build build/wb_mixed

echo "== SoC bench =="
make -C "$ROOT/GPCP_RTL/sw/soc" wlbench_bm WL_BM_SLOTS="$SLOTS"
ls -l "$ROOT/GPCP_RTL/build/sw/wlbench_bm."* || true

if [ "${WITH_SIM:-0}" = "1" ]; then
    echo "== Verilator 闭环（首次要编译 CVA6，较慢）=="
    make -C "$ROOT/GPCP_RTL/sim/soc" run-wlbench WL_BM_SLOTS="$SLOTS"
else
    echo "== 跳过仿真；需要时加 WITH_SIM=1 =="
fi

echo "== done =="
