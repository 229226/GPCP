#!/usr/bin/env bash
# 构建并运行 fp32 VP 阵列端到端对拍（M4）。
# 产物落在仓库 tmp/vptest/ 下，不进源码树。
set -e
cd "$(dirname "$0")/../.."          # vp/tests -> 仓库根
mkdir -p tmp/vptest
g++ -std=c++17 -O2 -ffp-contract=off -DVP_FP32=1 -I vp/include \
    vp/src/gpcp_vp.cpp vp/tests/test_fp32_array.cpp \
    -o tmp/vptest/test_fp32_array
./tmp/vptest/test_fp32_array