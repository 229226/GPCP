#!/usr/bin/env python3
"""G3 纯 CGRA BFP16（max + apply 两核）等价性检查器。

结果 8 字：[0]=MAGIC 0x42465031 [1]=fails [2]=passes [3]=first_bad
          [4]=batches [5]=EPI 0x42465045 [6]=stub_err [7]=stub_sat
共 8 批 × 17 字 = 136 个逐字检查（16 值 + bl）。
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x42465031
EPI = 0x42465045
WORDS = 8
EXPECT_CHECKS = 8 * 17


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_bfp16_pure.py <dump>")
        return 2
    w = words32(parse_dump(sys.argv[1]))[:WORDS]
    checks = [
        ("MAGIC", w[0] == MAGIC),
        ("fails=0", w[1] == 0),
        (f"passes={EXPECT_CHECKS}", w[2] == EXPECT_CHECKS),
        ("EPI", w[5] == EPI),
        ("stub_err=0", w[6] == 0),
        ("stub_sat=0", w[7] == 0),
    ]
    bad = [n for n, ok in checks if not ok]
    print("G3 pure-CGRA BFP16 (max + apply, ISA v2 general ops):")
    for n, ok in checks:
        print(f"  {'PASS' if ok else 'FAIL'}  {n}")
    print(f"  batches={w[4]} passes={w[2]} fails={w[1]} first_bad={w[3]}")
    if bad:
        print(f"RESULT: FAIL ({', '.join(bad)})")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
