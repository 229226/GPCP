#!/usr/bin/env bash
# T12：构建独立（不改默认）的 imem32768 口径 VP 库，并运行层内子块双缓冲微基准。
# 产物：vp/build/l1-proto/libgpcp_vp.so（独立目录，不覆盖 vp/build/libgpcp_vp.so）。
#
# 用法（WSL）：
#   bash vp/tests/run_l1_subblock.sh
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
LIBDIR=$ROOT/vp/build/l1-proto
DEFS="-DVP_NPES=16 -DVP_NCOLS=4 -DVP_REGS=16 -DVP_IMEM_WORDS=32768 -DVP_SPAD_WORDS=2048 -DVP_SPAD_BANKS=64"

make -C "$ROOT/vp" BUILD=build/l1-proto EXTRA_DEFS="$DEFS" \
    build/l1-proto/libgpcp_vp.so >/dev/null

python3 "$HERE/l1_subblock_overlap_bench.py" "$LIBDIR/libgpcp_vp.so"