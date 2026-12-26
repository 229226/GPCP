#!/usr/bin/env python3
"""P3.1 demap64 接链微基准检查器 v2（_spad + AGU burst）。

结果区（32-bit）：[0]=MAGIC 0x444d5332 [1]=EPI [2]=stub_err [3]=stub_sat
  [4]=总通过数；每流 10 字（[5..14] A 核主序 / [15..24] C 核主序+每次重装 /
  [25..34] B 批主序）：total gather kern scatter sync fails first got want passes
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x444D5332
EPI = 0x444D5332


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_demap64_spad.py <dump>")
        return 2
    w = words32(parse_dump(sys.argv[1]))[:35]
    checks = [
        ("MAGIC", w[0] == MAGIC),
        ("EPI", w[1] == EPI),
        ("stub_err=0", w[2] == 0),
        ("stub_sat=0", w[3] == 0),
        ("A fails=0", w[5 + 5] == 0),
        ("C fails=0", w[15 + 5] == 0),
        ("B fails=0", w[25 + 5] == 0),
    ]
    bad = [n for n, ok in checks if not ok]
    print("P3.1 demap64 接链微基准 v2（_spad + AGU burst，120 SC/slot）：")
    for n, ok in checks:
        print(f"  {'PASS' if ok else 'FAIL'}  {n}")
    print(f"  总通过={w[4]}（期望 3×720=2160）")
    for name, base in (("A 核主序", 5), ("C 核主序+每次重装", 15), ("B 批主序", 25)):
        t = w[base:base + 10]
        print(f"  {name}: total={t[0]} gather={t[1]} kern={t[2]} scatter={t[3]} "
              f"sync={t[4]} | fails={t[5]} first={t[6]} got={t[7]:#x} want={t[8]:#x} "
              f"passes={t[9]}")
    if bad:
        print(f"RESULT: FAIL ({', '.join(bad)})")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
