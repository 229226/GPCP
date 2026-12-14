#!/usr/bin/env python3
"""把 wlbench `--result` 文本转成 check_wlbench.py 所需的 schema=5 dump。

背景：check_wlbench.py 只吃 CVA6/verilator 产出的 dump（每行 `word <i> 0x<hex64>`
+ cycles/timeout/exit_code）。VP/主机版 wlbench 用 `--result FILE` 输出的是
  `# wlbench result v5: index value`
  `0 1464615491`
  ...（共 WL_RESULT_WORDS=309 行 `index value`，32-bit）
本脚本把这份 309 字（32-bit）按 little-endian 两两打包成 64-bit word，并追加
尾部 marker/slots/seed/epilogue(0x600D)，生成 check 可直接判定的 dump。

用法：
  wlres_to_dump.py <result.txt> <dump.txt> [--slots 500] [--seed 1] [--cycles 0]
"""
import argparse
import sys

RESULT_WORDS = 309          # wlbench.h WL_RESULT_WORDS
RESULT_MAGIC = 0x574C4243   # "WLBC"
EXIT_MAGIC = 0x600D


def parse_result(path):
    """解析 `index value` 文本 → {index: u32}，跳过以 # 开头的注释行。"""
    vals = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            s = line.strip()
            if not s or s.startswith("#"):
                continue
            t = s.split()
            if len(t) < 2:
                continue
            try:
                idx = int(t[0])
                val = int(t[1])
            except ValueError:
                continue
            vals[idx] = val & 0xFFFFFFFF
    return vals


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("result", help="wlbench --result 产出的 `index value` 文本")
    ap.add_argument("dump", help="输出 dump 路径")
    ap.add_argument("--slots", type=int, default=500)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--cycles", type=int, default=0)
    a = ap.parse_args()

    vals = parse_result(a.result)
    missing = [i for i in range(RESULT_WORDS) if i not in vals]
    if missing:
        print("[FAIL] result 文本缺 index：%s%s"
              % (missing[:8], "..." if len(missing) > 8 else ""), file=sys.stderr)
        return 2

    # 309 result words + 尾部 marker/slots/seed/epilogue
    w = [vals[i] for i in range(RESULT_WORDS)]
    w += [RESULT_MAGIC, a.slots & 0xFFFFFFFF, a.seed & 0xFFFFFFFF, EXIT_MAGIC]

    with open(a.dump, "w", encoding="utf-8") as f:
        f.write("cycles %d\n" % a.cycles)
        f.write("timeout 0\n")
        f.write("exit_code 0x%X\n" % EXIT_MAGIC)
        # 每两个 32-bit 打包成一个 64-bit word（parse_dump 的 words32 会再拆回低/高）
        for i in range(0, len(w), 2):
            lo = w[i]
            hi = w[i + 1] if i + 1 < len(w) else 0
            f.write("word %d 0x%016X\n" % (i // 2, (hi << 32) | lo))

    print("wrote %s：%d result words + 4 tail（slots=%d seed=%d）"
          % (a.dump, RESULT_WORDS, a.slots, a.seed))
    return 0


if __name__ == "__main__":
    sys.exit(main())