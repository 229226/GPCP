#!/usr/bin/env bash
# probe_cgra.sh —— 变体叶核编译性探测（R7）
#
# 对每个含叶核的变体源文件跑一次
#   cgracc compile-c --auto --emit-build
# 读取 partition.json，逐叶核记录 compilable / blockers，写 build/cgra-gen/probe.json。
#
# 用法：
#   bash tools/probe_cgra.sh            # 只探测并写 probe.json
#   bash tools/probe_cgra.sh --gate     # 探测并做回退门禁：任一下沉目标由可下沉
#                                       # 变为不可下沉则退出码 1
#
# 可覆盖：CGRA / TARGETS / ARCH / GEN / PYTHON。探测只读变体源树，不向其写入。
set -uo pipefail

WB=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
ROOT=$(cd "$WB/.." && pwd)
CGRA=${CGRA:-$ROOT/cgracc}
TARGETS=${TARGETS:-$ROOT/GPCP_RTL/compiler/targets}
ARCH=${ARCH:-gpcp_4x4}
GEN=${GEN:-$WB/build/cgra-gen}
PY=${PYTHON:-python3}
OUT_JSON=$GEN/probe.json
PROBE=$GEN/probe

GATE=0
for arg in "$@"; do
  case "$arg" in
    --gate) GATE=1 ;;
    -h|--help)
      sed -n '2,14p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
      exit 0 ;;
    *)
      echo "probe_cgra: 未知参数: $arg" >&2
      exit 2 ;;
  esac
done

mkdir -p "$GEN"

# 叶核清单：role<TAB>file<TAB>name（内存持有，不落盘，避免被并行构建清理波及）。
#   sink      —— C-BLK@1 下沉目标（design.md §2.2），是 --gate 的判定对象；
#   reference —— C-FIXED/FFT/LDPC/MMSE/DEMAP 的 host 侧参考实现（int32 load/store
#                实测判为 host），只记录状态、不参与门禁。LDPC 当前无下沉入口。
LEAVES=""
emit_leaf() {  # role file name...
  local role=$1 f=$2
  shift 2
  local n
  for n in "$@"; do
    LEAVES+="${role}"$'\t'"${f}"$'\t'"${n}"$'\n'
  done
}

# 下沉目标（C-BLK@1）
emit_leaf sink core/wl_fft_blk.c wl_fft8_blk
emit_leaf sink core/wl_scalar_blk.c wl_mmse_sc_blk wl_demap_qpsk_blk \
  wl_demap_qam16_blk wl_demap_qam64_blk
emit_leaf sink core/wl_crc.c crc24_step crc24_tail crc24b_step crc24b_tail

# 参考实现（不下沉；每组保留一个代表条目，用于确认 int32 叶核仍判为 host）
emit_leaf reference core/wl_fixed.c wl_q16_mul
emit_leaf reference core/wl_fft_cgra.c wl_fft_stage_0
emit_leaf reference core/wl_ldpc_cgra.c wl_ldpc_layer_0_cgra
emit_leaf reference core/wl_mmse_cgra.c wl_mmse_eq_cgra
emit_leaf reference core/wl_demap_cgra.c wl_demap_qpsk_sym_cgra
emit_leaf reference core/wl_result.c wl_result_words

FILES=$(printf '%s' "$LEAVES" | cut -f2 | awk '!seen[$0]++')
echo "[probe] arch=$ARCH  输出=$OUT_JSON"

probe_one() {  # rel —— 跑一次 compile-c，返回 cgracc 退出码
  local rel=$1
  local d=$PROBE/$(basename "$rel" .c)
  mkdir -p "$d"
  ( cd "$CGRA" && PYTHONPATH="$CGRA${PYTHONPATH:+:$PYTHONPATH}" \
      "$PY" -m cgracc compile-c --auto --arch "$ARCH" \
      --target-path "$TARGETS" \
      -I "$WB/include" -I "$WB/core" \
      --src "$WB/$rel" \
      --partition "$d/partition.json" \
      --emit-build "$d/emit" ) >"$d/cgracc.log" 2>&1
  printf '%s' "$?" > "$d/rc"
}

for rel in $FILES; do
  [ -f "$WB/$rel" ] || { echo "  [probe] 缺少源文件 $rel" >&2; continue; }
  stem=$(basename "$rel" .c)
  probe_one "$rel"
  rc=$(cat "$PROBE/$stem/rc")
  # 并行构建可能清掉 build/ 下的中间产物：缺 partition.json 时有界重探一次。
  if [ ! -f "$PROBE/$stem/partition.json" ]; then
    echo "  [probe] $rel 产物缺失，重探一次"
    probe_one "$rel"
    rc=$(cat "$PROBE/$stem/rc")
  fi
  echo "  [probe] $rel -> rc=$rc（日志 $PROBE/$stem/cgracc.log）"
done

LEAVES_TSV=$LEAVES "$PY" - "$PROBE" "$OUT_JSON" "$ARCH" "$GATE" <<'PYEOF'
import json
import os
import sys

probe_dir, out_json, arch, gate = sys.argv[1:5]
gate = gate == "1"
spec = [ln.split("\t") for ln in os.environ.get("LEAVES_TSV", "").splitlines() if ln.strip()]


def load_partition(stem):
    path = os.path.join(probe_dir, stem, "partition.json")
    if not os.path.isfile(path):
        return None
    try:
        with open(path, encoding="utf-8") as fh:
            return json.load(fh)
    except (OSError, ValueError):
        return None


def find(data, name):
    if not data:
        return None
    for fn in data.get("functions", []):
        if fn.get("name") == name:
            return fn
    return None


def read_rc(stem):
    try:
        with open(os.path.join(probe_dir, stem, "rc"), encoding="utf-8") as fh:
            return int(fh.read().strip())
    except (OSError, ValueError):
        return None


def has_stubs(stem):
    return os.path.isfile(os.path.join(probe_dir, stem, "emit", "host_stubs.c"))


prev = {}
if os.path.isfile(out_json):
    try:
        with open(out_json, encoding="utf-8") as fh:
            prev = {k["name"]: bool(k.get("compilable"))
                    for k in json.load(fh).get("kernels", [])
                    if k.get("role") == "sink"}
    except (OSError, ValueError, KeyError):
        prev = {}

rows = []
for role, rel, name in spec:
    stem = os.path.basename(rel)[:-2]
    data = load_partition(stem)
    fn = find(data, name)
    if data is None:
        compilable = False
        blockers = ["未产出 partition.json（cgracc 不可用或前端失败）"]
        status = "unprobed"
    elif fn is None:
        compilable = False
        blockers = ["该函数未被 cgracc 扫描到"]
        status = "missing"
    else:
        compilable = fn.get("kind") == "kernel"
        blockers = list(fn.get("blockers") or [])
        status = "kernel" if compilable else "host"
        if not compilable and not blockers and fn.get("reason"):
            blockers = [fn["reason"]]
    rows.append({
        "name": name,
        "role": role,
        "file": rel,
        "status": status,
        "compilable": compilable,
        "blockers": blockers,
        "cgracc_rc": read_rc(stem),
        "emit_stubs": has_stubs(stem),
    })

sinks = [r for r in rows if r["role"] == "sink"]
refs = [r for r in rows if r["role"] != "sink"]
regressions = [r["name"] for r in sinks if prev.get(r["name"]) and not r["compilable"]]
emit_incomplete = sorted({r["file"] for r in sinks
                          if not r["emit_stubs"] or (r["cgracc_rc"] or 0) != 0})

payload = {
    "generated_by": "tools/probe_cgra.sh",
    "arch": arch,
    "kernels": rows,
    "summary": {
        "leaves": len(rows),
        "sink_targets": len(sinks),
        "sink_compilable": sum(1 for r in sinks if r["compilable"]),
        "sink_not_compilable": sum(1 for r in sinks if not r["compilable"]),
        "references": len(refs),
        "reference_compilable": sum(1 for r in refs if r["compilable"]),
        "emit_incomplete": emit_incomplete,
        "regressions": regressions,
    },
}
os.makedirs(os.path.dirname(out_json) or ".", exist_ok=True)
with open(out_json, "w", encoding="utf-8") as fh:
    json.dump(payload, fh, indent=1, ensure_ascii=False)

print("")
print("%-26s %-20s %-9s %-8s %-8s %s" % (
    "kernel", "file", "role", "status", "sink", "blockers"))
for r in rows:
    if r["role"] == "sink" and r["compilable"] and not r["blockers"]:
        continue
    print("%-26s %-20s %-9s %-8s %-8s %s" % (
        r["name"], r["file"], r["role"], r["status"],
        "可下沉" if r["compilable"] else "不下沉",
        "; ".join(r["blockers"])[:80]))

s = payload["summary"]
print("")
print("[probe] 下沉目标 %d 个：可下沉 %d，不可下沉 %d；参考实现 %d 个（判为 kernel %d）；写入 %s" % (
    s["sink_targets"], s["sink_compilable"], s["sink_not_compilable"],
    s["references"], s["reference_compilable"], out_json))
if emit_incomplete:
    print("[probe] 警告：以下源文件内核判为可下沉但桩/微码未完整产出"
          "（cgracc rc!=0 或缺少 host_stubs.c）：%s" % ", ".join(emit_incomplete))

if not gate:
    sys.exit(0)
if not prev:
    print("[gate] 首次探测，本次结果即为基线；PASS")
    sys.exit(0)
if regressions:
    print("[gate] FAIL：以下下沉目标由可下沉回退为不可下沉：")
    for name in regressions:
        r = next(x for x in rows if x["name"] == name)
        print("  - %s（%s）：%s" % (name, r["file"], "; ".join(r["blockers"])[:100]))
    sys.exit(1)
print("[gate] PASS：无下沉目标回退（%d 个）" % len(sinks))
sys.exit(0)
PYEOF