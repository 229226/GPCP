#!/usr/bin/env bash
# M5 第一步端到端：cgracc 把 saxpy4.c 编成 gpcp_4x4_f32 微码 + 主机桩，
# 证书链接 gpcp_vp.cpp(-DVP_FP32) 提供的 HAL，在 VP fp32 阵列上运行并对拍。
set -e
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)     # vp/tests/fp32_e2e -> 仓库根
H="$ROOT/tmp/vptest/fp32_e2e_host"
mkdir -p "$H"

echo "== 1) compile-c → fp32 微码 + host 桩 =="
( cd "$ROOT/cgracc" && python3 -m cgracc compile-c --auto \
    --src "$ROOT/vp/tests/fp32_e2e/saxpy4.c" --arch gpcp_4x4_f32 \
    --target-path "$ROOT/GPCP_RTL/compiler/targets" --emit-host "$H" )

echo "== 2) 编译：host_stubs(C) + main(C) + gpcp_vp(C++ fp32) =="
gcc -std=c11 -O2 -I "$H" -c "$H/host_stubs.c" -o "$H/host_stubs.o"
gcc -std=c11 -O2 -I "$H" -c "$ROOT/vp/tests/fp32_e2e/saxpy4_main.c" -o "$H/main.o"
g++ -std=c++17 -O2 -ffp-contract=off -DVP_FP32=1 -I "$ROOT/vp/include" \
    -c "$ROOT/vp/src/gpcp_vp.cpp" -o "$H/gpcp_vp.o"
g++ "$H/host_stubs.o" "$H/main.o" "$H/gpcp_vp.o" -o "$H/e2e_saxpy4"

echo "== 3) 运行 =="
"$H/e2e_saxpy4"