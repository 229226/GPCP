#!/usr/bin/env python3
"""位域子系统 E2 A/B（tiled vs CPU）对比。"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "GPCP_RTL" / "tools" / "checks"))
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


def read(path: Path) -> list[int]:
    st = parse_dump(str(path))
    vals: list[int] = []
    for w in st.get("words", [])[:5]:
        vals += [w & 0xFFFFFFFF, (w >> 32) & 0xFFFFFFFF]
    return vals[:10]


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: bitdomain_ab.py <tiled_dump> <cpu_dump>")
        return 2
    a = read(Path(sys.argv[1]))
    b = read(Path(sys.argv[2]))
    print("| 阶段 | CGRA (tiled) | CPU | CPU/CGRA |")
    print("|---|---:|---:|---:|")
    ta = tb = 0
    for i, name in enumerate(STAGES):
        ta += a[i]
        tb += b[i]
        ratio = b[i] / a[i] if a[i] else 0
        print(f"| {name} | {a[i]:,} | {b[i]:,} | {ratio:.2f}× |")
    print(f"| **合计** | **{ta:,}** | **{tb:,}** | **{tb/ta:.2f}×** |")
    print(f"\nstub_err: tiled={a[8]} cpu={b[8]}")
    ok = a[8] == 0 and b[8] == 0 and a[9] == 0x600D and b[9] == 0x600D
    print("P1.3 E2 A/B RESULT: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
