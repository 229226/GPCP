#!/usr/bin/env bash
# T1 / C-SINK-BLK@1：用 cgracc compile-c 对 4 个块核逐一试编，
# 判定「可编（可下沉）/ 不可编（回退 host）」，并打印所需 extra_args。
# 目标块核：wl_mmse_sc_blk、wl_demap_qpsk_blk、wl_demap_qam16_blk、wl_demap_qam64_blk
# （同源 core/wl_scalar_blk.c）。
#
# 依赖 WSL 中的 clang（compile-c 前端）、Python>=3.10、PyYAML。
# 可用环境变量覆盖：ROOT / VP / WB / CGRA / TARGETS / ARCH / OUT / PYTHON。
# 探测只读变体源树，产物落在 OUT（默认 vp/build/cgra-gen/blk-probe）。
set -uo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
VP=${VP:-$(cd "$SCRIPT_DIR/.." && pwd)}
ROOT=${ROOT:-$(cd "$VP/.." && pwd)}
# 块核只在变体 wlbench_cgra 的 core/ 内；缺省优先变体，缺失时回落到 wlbench。
WB=${WB:-$ROOT/wlbench_cgra}
[ -f "$WB/core/wl_scalar_blk.c" ] || WB=$ROOT/wlbench
CGRA=${CGRA:-$ROOT/cgracc}
TARGETS=${TARGETS:-$ROOT/GPCP_RTL/compiler/targets}
ARCH=${ARCH:-gpcp_4x4}
PY=${PYTHON:-python3}
OUT=${OUT:-$VP/build/cgra-gen/blk-probe}
PROBE="$OUT/probe"

mkdir -p "$OUT"
rm -rf "$PROBE"
mkdir -p "$PROBE"

SRC_REL="core/wl_scalar_blk.c"

# 对块核所在源文件跑一次 compile-c --auto；extra 为附加参数（如 --outline）。
probe_src() {  # sub extra
    local sub="$1" extra="$2"
    local d="$PROBE/$sub"
    mkdir -p "$d"
    local log="$d/cgracc.log"
    ( cd "$CGRA" && PYTHONPATH="$CGRA${PYTHONPATH:+:$PYTHONPATH}" \
        "$PY" -m cgracc compile-c --auto --arch "$ARCH" \
        --target-path "$TARGETS" \
        -I "$WB/include" -I "$WB/core" \
        --src "$WB/$SRC_REL" \
        --partition "$d/partition.json" $extra ) >"$log" 2>&1
    local rc=$?
    printf '%s' "$rc" > "$d/rc"
    if [ "$rc" -ne 0 ]; then
        echo "  [warn] compile-c ($sub) 返回 $rc，详见 $log" >&2
    fi
}

echo "[probe] arch=$ARCH  变体=$WB  输出=$OUT"
echo "  [probe] $SRC_REL  (baseline)"
probe_src auto ""
echo "  [probe] $SRC_REL  (--outline)"
probe_src outline "--outline"

# 汇总：解析 partition.json，逐块核判定可编性并写 C-SINK-BLK JSON。
"$PY" - "$PROBE" "$OUT" "$ARCH" <<'PYEOF'
import json
import os
import sys

probe_dir, outdir, arch = sys.argv[1:4]

CANDS = [
    ("wl_mmse_sc_blk", "core/wl_scalar_blk.c", "void"),
    ("wl_demap_qpsk_blk", "core/wl_scalar_blk.c", "void"),
    ("wl_demap_qam16_blk", "core/wl_scalar_blk.c", "void"),
    ("wl_demap_qam64_blk", "core/wl_scalar_blk.c", "void"),
]


def load(sub):
    path = os.path.join(probe_dir, sub, "partition.json")
    if not os.path.isfile(path):
        return None
    try:
        with open(path, encoding="utf-8") as fh:
            return json.load(fh)
    except (OSError, ValueError):
        return None


def lookup(data, name):
    if not data:
        return None
    for fn in data.get("functions", []):
        if fn.get("name") == name:
            return fn
    return None


auto_data = load("auto")
outline_data = load("outline")
if auto_data is None and outline_data is None:
    sys.stderr.write(
        "[probe] 警告：没有任何 partition.json 产出，cgracc/compile-c 可能不可用。\n"
    )
    sys.exit(3)

rows = []
print("")
print("%-20s %-24s %-6s %-10s %s" % (
    "kernel", "file", "kind", "status", "extra_args"))
for name, rel, kind in CANDS:
    af = lookup(auto_data, name)
    of = lookup(outline_data, name)

    compilable = bool(af and af.get("kind") == "kernel")
    extra = []
    if not compilable and of and of.get("kind") == "kernel":
        compilable = True
        extra = ["--outline"]

    if compilable:
        reason = ""
        status = "可编"
    else:
        status = "不可编"
        if af and af.get("reason"):
            reason = af["reason"]
        elif of and of.get("reason"):
            reason = of["reason"]
        elif auto_data is None and outline_data is None:
            reason = "未探测：cgracc 未产出该源文件 partition"
        else:
            reason = "该函数未被扫描或判为主机"

    rows.append({
        "name": name,
        "file": rel,
        "compilable": compilable,
        "kind": kind,
        "extra_args": extra,
        "exclude": [],
    })
    tail = ("  (%s)" % reason[:64]) if reason else ""
    print("%-20s %-24s %-6s %-10s %s%s" % (
        name, rel, kind, status, json.dumps(extra), tail))

payload = {
    "arch": arch,
    "kernels": rows,
}
dst = os.path.join(outdir, "probe_blk_sink.json")
with open(dst, "w", encoding="utf-8") as fh:
    json.dump(payload, fh, indent=1, ensure_ascii=False)
print("")
print("[probe] 块核 %d 个：可编 %d，不可编 %d；写入 %s" % (
    len(rows), sum(1 for r in rows if r["compilable"]),
    sum(1 for r in rows if not r["compilable"]), dst))
PYEOF