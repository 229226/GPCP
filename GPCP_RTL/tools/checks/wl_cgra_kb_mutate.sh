#!/usr/bin/env bash
# WLKB@1 变异自检：证明判定器真的在逐字比对，而不是"恒 PASS"。
#
# 做法：把 golden 里第 <IDX> 个字（默认 16 = payload 第一个内核返回值）改 1 位，
# 用**同一份 dump** 再判一次 → 必须 FAIL；恢复 golden → 必须 PASS。
#
# 这一步的价值：正常门禁在实现正确时只会 PASS，无法区分"判定器有效"和
# "判定器根本没比"。只有变异之后 FAIL，才证明比对链路（dump 解析 → 下标 →
# golden 读取 → 退出码）真的接通了。
#
# 用法：wl_cgra_kb_mutate.sh [build_dir] [word_index]
#   build_dir 只用于定位默认 dump（$build_dir/../sim/soc/build/...）；可省略。
set -u

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"   # GPCP_RTL/tools/checks
ROOT="$(cd "$HERE/../.." && pwd)"                      # GPCP_RTL
GOLDEN="$ROOT/sw/soc/bench/golden/wl_cgra_kb.txt"
DUMP="$ROOT/sim/soc/build/wl_cgra_kb_dump.txt"
CHECK="$HERE/check_wl_cgra_kb.py"
IDX="${2:-16}"
BAK="$(mktemp)"

if [ ! -f "$GOLDEN" ]; then
    echo "[mutate] FAIL 找不到 golden：$GOLDEN（先跑 run-wlbench-cgra）" >&2
    exit 2
fi
if [ ! -f "$DUMP" ]; then
    echo "[mutate] FAIL 找不到 dump：$DUMP（先跑 run-wlbench-cgra）" >&2
    exit 2
fi

cp "$GOLDEN" "$BAK"
trap 'cp "$BAK" "$GOLDEN"; rm -f "$BAK"' EXIT

echo "[mutate] golden=$GOLDEN  dump=$DUMP  变异字下标=$IDX"
python3 - "$GOLDEN" "$IDX" <<'PY'
import sys
path, idx = sys.argv[1], int(sys.argv[2], 0)
lines = open(path, encoding="utf-8").read().splitlines()
hit = False
out = []
for ln in lines:
    s = ln.strip()
    if s and not s.startswith("#"):
        t = s.split()
        if len(t) >= 2 and int(t[0], 0) == idx:
            val = int(t[1], 0) ^ 0x1          # 只翻最低位：数值上"几乎没变"
            out.append("%d 0x%08x" % (idx, val))
            hit = True
            continue
    out.append(ln)
if not hit:
    sys.exit("[mutate] golden 里没有下标 %d" % idx)
open(path, "w", encoding="utf-8").write("\n".join(out) + "\n")
print("[mutate] 已把 golden[%d] 翻 1 位" % idx)
PY
[ $? -ne 0 ] && { echo "[mutate] FAIL 变异没打上" >&2; exit 2; }

set +e
python3 "$CHECK" "$DUMP" --golden "$GOLDEN" --max-cycles 1000000 >/tmp/wlkb_mut.out 2>&1
rc_mut=$?
set -e
echo "[mutate] 变异后判定器退出码=$rc_mut（期望 1=FAIL）"

cp "$BAK" "$GOLDEN"          # 先恢复，再用**同一份** golden 复核
set +e
python3 "$CHECK" "$DUMP" --golden "$GOLDEN" --max-cycles 1000000 >/tmp/wlkb_restore.out 2>&1
rc_res=$?
set -e
echo "[mutate] 恢复后判定器退出码=$rc_res（期望 0=PASS）"

if [ "$rc_mut" -eq 1 ] && [ "$rc_res" -eq 0 ]; then
    echo "[mutate] PASS：判定器对 1 位差异是敏感的，且恢复后仍 PASS"
    exit 0
fi
echo "[mutate] FAIL：变异=%s 恢复=%s（期望 1 / 0），日志见 /tmp/wlkb_mut.out" \
     "$rc_mut" "$rc_res" >&2
tail -20 /tmp/wlkb_mut.out >&2
exit 1
