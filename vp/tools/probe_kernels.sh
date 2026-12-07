#!/usr/bin/env bash
# T3 / C-SELECT@1：用 cgracc compile-c 对 wlbench 代表性 PHY kernel 逐一试编，
# 判定「可下沉 / 保留纯 C」，产出 vp/build/cgra-gen/selected_kernels.json（机读）。
# 人读说明见 vp/docs/cgra-kernel-selection.md。
#
# 依赖 WSL 中的 clang（compile-c 前端）、Python>=3.10、PyYAML。
# 可用环境变量覆盖：ROOT / OUT / ARCH / PRESETS / SLOTS / PYTHON。
# 探测只读 wlbench/，不向其源树写任何文件。
set -uo pipefail

ROOT="${ROOT:-/mnt/d/Data/GPCP}"
if [ ! -d "$ROOT/wlbench" ]; then
    ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
fi
WB="$ROOT/wlbench"
CGRA="$ROOT/cgracc"
TARGETS="$ROOT/GPCP_RTL/compiler/targets"
OUT="${OUT:-$ROOT/vp/build/cgra-gen}"
ARCH="${ARCH:-gpcp_4x4}"
PRESETS="${PRESETS:-nr-full}"
SLOTS="${SLOTS:-5}"
PY="${PYTHON:-python3}"
PROBE="$OUT/probe"

mkdir -p "$OUT"
rm -rf "$PROBE"
mkdir -p "$PROBE"

# 候选：name|file(相对 wlbench)|kind|file_tag
# kind ∈ {int,float}，决定下游对账方式（C-CHECK）。file_tag 为同一源文件的探测目录名。
CANDIDATES=(
    "crc24_step|core/wl_crc.c|int|wl_crc"
    "crc24_tail|core/wl_crc.c|int|wl_crc"
    "crc24b_step|core/wl_crc.c|int|wl_crc"
    "crc24b_tail|core/wl_crc.c|int|wl_crc"
    "wl_phy_fft|core/wl_phy.c|float|wl_phy"
    "wl_phy_demap|core/wl_phy.c|float|wl_phy"
    "wl_phy_map|core/wl_phy.c|float|wl_phy"
    "wl_phy_slice|core/wl_phy.c|float|wl_phy"
    "ph_conv_channel|core/wl_phy.c|float|wl_phy"
    "ph_gold_next|core/wl_phy.c|int|wl_phy"
    "xor_shifted|core/wl_ldpc.c|int|wl_ldpc"
    "decode_flooding|core/wl_ldpc.c|int|wl_ldpc"
    "decode_layered|core/wl_ldpc.c|int|wl_ldpc"
)

: > "$PROBE/candidates.tsv"
for c in "${CANDIDATES[@]}"; do
    IFS='|' read -r nm fl kd tg <<< "$c"
    printf '%s\t%s\t%s\t%s\n' "$nm" "$fl" "$kd" "$tg" >> "$PROBE/candidates.tsv"
done

# 对某一源文件跑一次 compile-c --auto；extra 为附加参数（如 --outline）。
probe_file() {  # tag relfile extra sub
    local tag="$1" rel="$2" extra="$3" sub="$4"
    local d="$PROBE/$tag/$sub"
    mkdir -p "$d"
    local log="$d/probe.log"
    ( cd "$CGRA" && PYTHONPATH="$CGRA${PYTHONPATH:+:$PYTHONPATH}" \
        "$PY" -m cgracc compile-c --auto --arch "$ARCH" \
        --target-path "$TARGETS" \
        -I "$WB/include" -I "$WB/core" \
        --src "$WB/$rel" \
        --partition "$d/partition.json" $extra ) >"$log" 2>&1
    local rc=$?
    if [ "$rc" -ne 0 ]; then
        echo "  [warn] $tag ($sub): cgracc 返回 $rc，详见 $log"
    fi
}

echo "[probe] arch=$ARCH  输出=$OUT"
# 每个源文件两轮：baseline 与 --outline，随后逐候选归类。
for pair in "wl_crc:core/wl_crc.c" "wl_phy:core/wl_phy.c" "wl_ldpc:core/wl_ldpc.c"; do
    tag="${pair%%:*}"
    rel="${pair#*:}"
    echo "  [probe] $rel  (baseline)"
    probe_file "$tag" "$rel" "" auto
    echo "  [probe] $rel  (--outline)"
    probe_file "$tag" "$rel" "--outline" outline
done

# 汇总：解析各 partition.json，逐候选判定，写 C-SELECT JSON。
"$PY" - "$PROBE" "$OUT" "$ARCH" "$PRESETS" "$SLOTS" <<'PYEOF'
import json
import os
import sys

probe, outdir, arch, presets, slots = sys.argv[1:6]


def load(tag, sub):
    path = os.path.join(probe, tag, sub, "partition.json")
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


with open(os.path.join(probe, "candidates.tsv"), encoding="utf-8") as fh:
    cands = [ln.rstrip("\n").split("\t") for ln in fh if ln.strip()]

tags = sorted({row[3] for row in cands})
available = [
    (tag, sub)
    for tag in tags
    for sub in ("auto", "outline")
    if os.path.isfile(os.path.join(probe, tag, sub, "partition.json"))
]
if not available:
    sys.stderr.write(
        "[probe] 警告：没有任何 partition.json 产出，cgracc/compile-c 可能不可用。\n"
        "        不写 selected_kernels.json，交由 T2 的 C-SELECT 内置最小集合兜底。\n"
    )
    sys.exit(3)

rows = []
print("")
print("%-16s %-16s %-6s %-10s %s" % ("kernel", "file", "kind", "status", "extra_args"))
for name, relfile, kind, tag in cands:
    auto_data = load(tag, "auto")
    outline_data = load(tag, "outline")
    af = lookup(auto_data, name)
    of = lookup(outline_data, name)

    compilable = bool(af and af.get("kind") == "kernel")
    extra = []
    if not compilable and of and of.get("kind") == "kernel":
        compilable = True
        extra = ["--outline"]

    reason = ""
    if not compilable:
        if af and af.get("reason"):
            reason = af["reason"]
        elif auto_data is None:
            reason = "未探测：cgracc 未产出该文件 partition"
        elif of and of.get("reason"):
            reason = of["reason"]
        else:
            reason = "该函数未被扫描或判为主机"

    rows.append({
        "name": name,
        "file": relfile,
        "compilable": compilable,
        "kind": kind,
        "extra_args": extra,
        "exclude": [],
    })
    status = "可下沉" if compilable else "保留纯C"
    tail = ("  (%s)" % reason[:64]) if reason else ""
    print("%-16s %-16s %-6s %-10s %s%s" % (
        name, relfile, kind, status, json.dumps(extra), tail))

payload = {
    "arch": arch,
    "kernels": rows,
    "workload": {
        "presets": [p for p in presets.split(",") if p],
        "slots": [int(s) for s in slots.split(",") if s.strip()],
    },
}
dst = os.path.join(outdir, "selected_kernels.json")
with open(dst, "w", encoding="utf-8") as fh:
    json.dump(payload, fh, indent=1, ensure_ascii=False)
print("")
print("[probe] 写入 %s（%d 个候选，%d 可下沉）" % (
    dst, len(rows), sum(1 for r in rows if r["compilable"])))
PYEOF