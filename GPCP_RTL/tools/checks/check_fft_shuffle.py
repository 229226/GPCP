#!/usr/bin/env python3
"""AGU SPAD shuffle 单元测试检查器（P2.R1d-1）。

解析 `--dump` 的 12 个结果字：
  [0] MAGIC 0x53485546, [1] schema=1
  [2] diff4, [3] diff8, [4] diff_pingpong
  [5] cycles_8x8, [6] cycles_4x4
  [7] done4, [8] done8, [9] done_pp1, [10] done_pp2
  [11] 0x600D
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x53485546
WORDS = 12
MAX_8X8_CYCLES = 80
MAX_4X4_CYCLES = 30


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_fft_shuffle.py <dump>")
        return 2
    st = parse_dump(sys.argv[1])
    w = words32(st)[:WORDS]
    checks = [
        ("MAGIC", w[0] == MAGIC),
        ("schema", w[1] == 1),
        ("4x4 transpose exact", w[2] == 0),
        ("8x8 transpose exact", w[3] == 0),
        ("ping-pong A->B->A exact", w[4] == 0),
        (f"8x8 cycles {w[5]} <= {MAX_8X8_CYCLES}", 1 <= w[5] <= MAX_8X8_CYCLES),
        (f"4x4 cycles {w[6]} <= {MAX_4X4_CYCLES}", 1 <= w[6] <= MAX_4X4_CYCLES),
        ("4x4 done", w[7] == 1),
        ("8x8 done", w[8] == 1),
        ("ping-pong step1 done", w[9] == 1),
        ("ping-pong step2 done", w[10] == 1),
        ("EPI", w[11] == 0x600D),
    ]
    bad = [n for n, ok in checks if not ok]
    print("AGU SPAD shuffle (addr_mode=2):")
    for n, ok in checks:
        print(f"  {'PASS' if ok else 'FAIL'}  {n}")
    if bad:
        print(f"RESULT: FAIL ({', '.join(bad)})")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
