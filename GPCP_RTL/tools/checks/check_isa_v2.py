#!/usr/bin/env python3
"""ISA v2（G1b）E0 定向向量检查器。

结果 14 字：
  [0] MAGIC 0x49534132 ("ISA2")  [1] schema=1
  [2] fails  [3] passes  [4..9] 各算子首个失败位置（0=通过）
  [10] 总检查数  [11] EPI 0x49534145  [12] stub_err  [13] stub_sat

覆盖：ABS（含 INT_MIN）、变量左移 0/1/7/31、变量算术右移 0/1/5/31、
CLZ（含 0）、POPCNT、BSWAP，共 6×16 + 3×16 + 3×16 = 192 个逐位检查。
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x49534132
EPI = 0x49534145
WORDS = 16
EXPECT_CHECKS = 208


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_isa_v2.py <dump>")
        return 2
    w = words32(parse_dump(sys.argv[1]))[:WORDS]
    names = ["ABS", "SHLV", "SHRV", "CLZ", "POPC", "BSWAP", "OR"]
    checks = [
        ("MAGIC", w[0] == MAGIC),
        ("schema", w[1] == 1),
        ("fail count = 0", w[2] == 0),
        ("pass count", w[3] == EXPECT_CHECKS),
        ("EPI", w[11] == EPI),
        ("stub_err=0", w[12] == 0),
        ("stub_sat=0", w[13] == 0),
    ]
    for i, n in enumerate(names[:6]):
        checks.append((f"{n} all bit-exact", w[4 + i] == 0))
    checks.append(("OR all bit-exact", w[14] == 0))
    bad = [n for n, ok in checks if not ok]
    print("ISA v2 (G1b) directed vectors: ABS / SHLV / SHRV / CLZ / POPC / BSWAP")
    for n, ok in checks:
        print(f"  {'PASS' if ok else 'FAIL'}  {n}")
    print(f"  checks={w[10]} fails={w[2]} passes={w[3]} "
          f"first_bad=[{w[4]},{w[5]},{w[6]},{w[7]},{w[8]},{w[9]}]")
    if bad:
        print(f"RESULT: FAIL ({', '.join(bad)})")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
