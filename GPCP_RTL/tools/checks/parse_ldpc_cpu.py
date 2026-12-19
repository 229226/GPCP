#!/usr/bin/env python3
"""解析 wlbench_ldpc_cpu_dump.txt：dump 每行是 64-bit word，需要拆成两个 32-bit 结果字。"""
import pathlib
import re
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    raw = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+",
                                         pathlib.Path(sys.argv[1]).read_text())]
    vals = []
    for w in raw:
        vals += [w & 0xFFFFFFFF, (w >> 32) & 0xFFFFFFFF]
    print(f"CPU LDPC decode: cycles={vals[0]:,}  iters={vals[1]}  "
          f"magic=0x{vals[2]:04X}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
