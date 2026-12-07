#!/usr/bin/env bash
# am_ab_diff.sh —— 逐字 A/B 对账（同一套参数，两个可执行，字节级比较）
#
# 用途（两种典型场景）：
#   1. 改造前 vs 改造后（A4 契约不漂移）：
#        bash tools/am_ab_diff.sh build/baseline/wlbench_host_base build/wlbench_host
#   2. host vs VP（A3 跨平台逐值一致）：
#        bash tools/am_ab_diff.sh build/wlbench_host ../vp/build/gpcp-vp
#
# 每个用例比较 5 项，任一不同即判失败：
#   - 进程退出码
#   - stdout（控制台文本，含人类摘要 / BENCH-RX / heavy 摘要）
#   - --result 落点文件（309 行结果字块）
#   - --json 落点文件
#   - --heavy-result 落点文件（33 行 = 1 行头 + 32 字）
#
# 用法: bash tools/am_ab_diff.sh <binA> <binB> [workdir] [--quiet-only]
#   binA = 参照（基线 / host），binB = 待验（改造后 / vp）
set -u
cd "$(dirname "$0")/.." || exit 9

A="${1:-}"; B="${2:-}"; OUT="${3:-build/ab_diff}"
MODE="${4:-}"
if [ -z "$A" ] || [ -z "$B" ]; then
  echo "用法: bash tools/am_ab_diff.sh <binA> <binB> [workdir] [--quiet-only]" >&2
  exit 2
fi
for f in "$A" "$B"; do
  if [ ! -x "$f" ]; then echo "不可执行: $f" >&2; exit 2; fi
done

rm -rf "$OUT"; mkdir -p "$OUT"
CASES=0
FAILS=0

# 单用例：比较控制台文本 + 退出码。
# 注意：控制台按 **stdout+stderr 合并** 比较。原因是 AM 化后程序只有一条 putch 流，
# 诊断信息从 stderr 移到这条流（PRD Q3 的既定语义），host 侧再把 `wlbench: `
# 前缀行镜像回 stderr。合并比较既能守住"文本逐字不变"，又不会因为流归属变化误报。
run_console() {
  local name="$1"; shift
  local ra rb bad=""
  "$A" "$@" > "$OUT/$name.a.out" 2>&1; ra=$?
  "$B" "$@" > "$OUT/$name.b.out" 2>&1; rb=$?
  CASES=$((CASES + 1))
  [ "$ra" != "$rb" ] && bad="$bad exit($ra/$rb)"
  cmp -s "$OUT/$name.a.out" "$OUT/$name.b.out" || bad="$bad stdout"
  if [ -n "$bad" ]; then
    FAILS=$((FAILS + 1))
    echo "FAIL $name:$bad   [args: $*]"
    diff -u "$OUT/$name.a.out" "$OUT/$name.b.out" 2>/dev/null | head -10
  else
    echo "PASS $name"
  fi
}

# 落点用例：比较 result / json / heavy 三个文件
run_outputs() {
  local name="$1"; shift
  local bad="" ra rb
  "$A" "$@" --result "$OUT/$name.a.res" --json "$OUT/$name.a.json" \
        --heavy-result "$OUT/$name.a.hv" > "$OUT/$name.a.out" 2>/dev/null; ra=$?
  "$B" "$@" --result "$OUT/$name.b.res" --json "$OUT/$name.b.json" \
        --heavy-result "$OUT/$name.b.hv" > "$OUT/$name.b.out" 2>/dev/null; rb=$?
  CASES=$((CASES + 1))
  [ "$ra" != "$rb" ] && bad="$bad exit($ra/$rb)"
  for ext in res json hv; do
    cmp -s "$OUT/$name.a.$ext" "$OUT/$name.b.$ext" || bad="$bad $ext"
  done
  cmp -s "$OUT/$name.a.out" "$OUT/$name.b.out" || bad="$bad stdout"
  if [ -n "$bad" ]; then
    FAILS=$((FAILS + 1))
    echo "FAIL $name:$bad   [args: $*]"
    for ext in res json hv; do
      if ! cmp -s "$OUT/$name.a.$ext" "$OUT/$name.b.$ext"; then
        echo "  --- 首个差异 ($ext):"
        diff -u "$OUT/$name.a.$ext" "$OUT/$name.b.$ext" 2>/dev/null | head -6
      fi
    done
  else
    echo "PASS $name"
  fi
}

PRESETS="default overload cell-edge high-mobility phy-heavy nr-full"

# ---- 1. 非 quiet 控制台网格（摘要 / PHY 段落 / %g / %+.2f 全被覆盖） ----
for p in $PRESETS; do
  for s in 1 2; do
    for sc in mixed nr-only; do
      if [ "$MODE" = "--quiet-only" ]; then
        run_outputs "q_${p}_${s}_${sc}" --preset "$p" --seed "$s" \
                    --scenario "$sc" --slots 5 --quiet
      else
        run_console "c_${p}_${s}_${sc}" --preset "$p" --seed "$s" \
                    --scenario "$sc" --slots 5
      fi
    done
  done
done

# ---- 2. 三个落点（--quiet：check.py / heavy_check.py 的真实路径） ----
for p in default nr-full; do
  run_outputs "doc_${p}" --preset "$p" --seed 1 --slots 5 --quiet --heavy on
done
run_outputs "doc_overload" --preset overload --seed 3 --slots 7 --quiet --heavy on

# ---- 3. --repeat 逐值一致性 ----
run_console "repeat2" --preset default --slots 5 --seed 3 --repeat 2
run_console "repeat3_q16path" --preset cell-edge --slots 4 --seed 5 --repeat 3

# ---- 4. 用法与参数错误路径 ----
run_console "help" --help
run_console "bad_arg" --preset default --no-such-option 1
run_console "missing_value" --preset default --slots

# ---- 5. BENCH-RX（耗时数值不可比，只在 binB 上验证不崩且字段齐全） ----
if [ "$MODE" != "--quiet-only" ]; then
  "$B" --preset default --slots 3 --seed 1 --bench-rx 2 > "$OUT/bench_rx.b.out" 2>&1
  if grep -q "^BENCH-RX 2 次 · " "$OUT/bench_rx.b.out"; then
    echo "PASS bench_rx（binB 可运行且字段齐全）"
  else
    echo "FAIL bench_rx（binB 输出异常）"; cat "$OUT/bench_rx.b.out"; FAILS=$((FAILS + 1))
  fi
  CASES=$((CASES + 1))
fi

echo "------------------------------------------------------------"
echo "am-ab: $CASES 个用例, $FAILS 处不一致"
if [ "$FAILS" -eq 0 ]; then echo "AM-AB PASS"; else echo "AM-AB FAIL"; fi
[ "$FAILS" -eq 0 ] || exit 1
