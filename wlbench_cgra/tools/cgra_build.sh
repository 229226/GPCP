#!/usr/bin/env bash
# cgra_build.sh —— CGRA 混合构建入口（复用 vp/tools/gen_mixed.sh，不复制 VP 工具）
#
# 只通过环境变量把源树指向变体：WB=$ROOT/wlbench_cgra，其余与 VP 工具默认一致。
# vp/tools/gen_mixed.sh 会自己 `make -C $WB BUILD=$WBBUILD lib prog-lib`，
# 因此本脚本的前置条件是变体构建目标名（lib / prog-lib）与库名保持不变。
#
# 可覆盖变量：ROOT / VP / WB / BUILD / ARCH / KERNEL_JSON（后者直接对应 C-SELECT）
set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
WB=${WB:-$(cd "$SCRIPT_DIR/.." && pwd)}
ROOT=${ROOT:-$(cd "$WB/.." && pwd)}
VP=${VP:-$ROOT/vp}
ARCH=${ARCH:-gpcp_4x4}
BUILD=${BUILD:-build}

[ -f "$VP/tools/gen_mixed.sh" ] || {
  echo "cgra_build: 缺少 $VP/tools/gen_mixed.sh（VP 仓库未就绪）" >&2; exit 2; }

exec env WB="$WB" ROOT="$ROOT" VP="$VP" ARCH="$ARCH" BUILD="$BUILD" \
  bash "$VP/tools/gen_mixed.sh" "$@"