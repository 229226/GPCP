#!/usr/bin/env python3
"""解析位域子系统 E2 基准 dump（wlbench_bitdomain_bm）。"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump  # noqa: E402

STAGES = [
    "CRC24A (776 bit)",
    "LDPC encode (BG2 Zc=80)",
    "速率匹配（简化 select）",
    "加扰 (4000 bit)",
    "QAM map QPSK (2000 sym)",
    "QAM demap QPSK",
    "LLR 解扰 (4000)",
]


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: parse_bitdomain.py <dump>")
        return 2
    st = parse_dump(sys.argv[1])
    words = st.get("words", [])
    if len(words) < 5:
        print("[FAIL] dump 太短")
        return 1
    res = []
    for w in words[:5]:
        res.append(w & 0xFFFFFFFF)
        res.append((w >> 32) & 0xFFFFFFFF)
    vals = res[:10]
    print("位域子系统 E2（1 PRB 规模）:")
    total = 0
    for i, name in enumerate(STAGES):
        print(f"  [{i}] {name:<28} {vals[i]:>9d} cycles")
        total += vals[i]
    print(f"  合计（7 段）{'':<20} {total:>9d} cycles")
    print(f"  stub_err={vals[8]}  magic=0x{vals[9]:04X}")
    ok = vals[8] == 0 and vals[9] == 0x600D
    print("\nP1.3 BITDOMAIN RESULT: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
