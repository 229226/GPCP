#!/usr/bin/env bash
# T1 / C-FIXEDTRIP@1：用 cgracc compile-c --hw-loop 试编固定 trip 批量核，
# 打印每个核在 partition/微码头文件里的 trip_count，证明常量循环被识别为
# 真硬件循环（trip_count>1）。
# 目标核（同源 core/wl_scalar_blk.c）：
#   wl_mmse_run_blk（WLB_MMSE_NSC=612）、wl_demap_qpsk_run / qam16_run /
#   qam64_run（WLB_DEMAP_NSYM=14）。
#
# 依赖 WSL 中的 clang（compile-c 前端）、Python>=3.10、PyYAML。
# 可用环境变量覆盖：ROOT / VP / WB / CGRA / TARGETS / ARCH / OUT / PYTHON。
# 探测只读变体源树，产物落在 OUT（默认 vp/build/cgra-gen/fixedtrip-probe）。
set -uo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
VP=${VP:-$(cd "$SCRIPT_DIR/.." && pwd)}
ROOT=${ROOT:-$(cd "$VP/.." && pwd)}
WB=${WB:-$ROOT/wlbench_cgra}
[ -f "$WB/core/wl_scalar_blk.c" ] || WB=$ROOT/wlbench
CGRA=${CGRA:-$ROOT/cgracc}
TARGETS=${TARGETS:-$ROOT/GPCP_RTL/compiler/targets}
ARCH=${ARCH:-gpcp_4x4}
PY=${PYTHON:-python3}
OUT=${OUT:-$VP/build/cgra-gen/fixedtrip-probe}

mkdir -p "$OUT"
PART="$OUT/partition.json"
EMIT="$OUT/kernels.h"
LOG="$OUT/cgracc.log"
SRC_REL="core/wl_scalar_blk.c"

echo "[probe] arch=$ARCH  变体=$WB  输出=$OUT"
( cd "$CGRA" && PYTHONPATH="$CGRA${PYTHONPATH:+:$PYTHONPATH}" \
    "$PY" -m cgracc compile-c --auto --hw-loop --arch "$ARCH" \
    --target-path "$TARGETS" \
    -I "$WB/include" -I "$WB/core" \
    --src "$WB/$SRC_REL" \
    --partition "$PART" --emit "$EMIT" ) >"$LOG" 2>&1
rc=$?
if [ "$rc" -ne 0 ]; then
    echo "  [warn] compile-c 返回 $rc，详见 $LOG" >&2
fi
[ -f "$PART" ] || { echo "[probe] 错误：未产出 partition.json，cgracc/compile-c 可能不可用" >&2; exit 3; }

"$PY" - "$PART" "$EMIT" <<'PYEOF'
import json
import os
import re
import sys

part_path, emit_path = sys.argv[1:3]

CANDS = [
    "wl_mmse_run_blk",
    "wl_demap_qpsk_run",
    "wl_demap_qam16_run",
    "wl_demap_qam64_run",
]

try:
    with open(part_path, encoding="utf-8") as fh:
        part = json.load(fh)
except (OSError, ValueError) as exc:
    sys.stderr.write("[probe] 无法读取 partition.json：%s\n" % exc)
    sys.exit(3)

kind = {fn.get("name"): fn.get("kind") for fn in part.get("functions", [])}

emit_text = ""
if emit_path and os.path.isfile(emit_path):
    with open(emit_path, encoding="utf-8", errors="replace") as fh:
        emit_text = fh.read()


def trip_count(name):
    """REG_LOOP_CTRL 打包为 (count<<18)|(end<<9)|start；count 即 trip-1。"""
    m = re.search(
        r"static const unsigned int %s_seg_loop_ctrl\[\d+\]\s*=\s*\{([^}]*)\};"
        % re.escape(name), emit_text)
    if not m:
        return 0
    first = m.group(1).split(",")[0].strip()
    try:
        word = int(first, 0)
    except ValueError:
        return 0
    return (word >> 18) & 0x3FFF


print("")
print("%-22s %-8s %-10s %s" % ("kernel", "kind", "trip_count", "结论"))
bad = 0
for name in CANDS:
    k = kind.get(name, "缺失")
    trip = trip_count(name) if k == "kernel" else 0
    ok = (k == "kernel" and trip > 1)
    if not ok:
        bad += 1
    print("%-22s %-8s %-10d %s" % (name, k, trip, "真循环" if ok else "未成循环（回退 host）"))
print("")
if bad:
    print("[probe] %d/%d 个固定核未达 trip_count>1" % (bad, len(CANDS)))
else:
    print("[probe] %d 个固定核均为 trip_count>1" % len(CANDS))
sys.exit(0 if bad == 0 else 3)
PYEOF