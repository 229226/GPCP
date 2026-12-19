#!/usr/bin/env python3
"""解析 wlbench_ldpc_prof_dump.txt：分阶段 rdcycle 桶（64-bit dump word 拆 32-bit）。

结果区布局：res[0]=总拍数，res[1]=迭代数，res[2..9]=桶 0..7，res[10]=EXIT_MAGIC。
桶 0=层内 host、1=AGU load、2=gather、3=kernel、4=scatter、5=层外 host。
"""
import pathlib
import re
import sys

NAMES = ["层内 host", "AGU load", "gather", "kernel", "scatter", "层外 host",
         "init 拷贝+flush", "硬判决+flush"]


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    raw = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+",
                                         pathlib.Path(sys.argv[1]).read_text())]
    vals = []
    for w in raw:
        vals += [w & 0xFFFFFFFF, (w >> 32) & 0xFFFFFFFF]
    total, it = vals[0], vals[1]
    prof = vals[2:10]
    print(f"LDPC 分阶段 profile: total={total:,} cycles, iters={it}, "
          f"magic=0x{vals[10]:04X}")
    for name, value in zip(NAMES, prof):
        print(f"  {name:10s} {value:>10,}  ({100.0 * value / total:5.1f}%)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
