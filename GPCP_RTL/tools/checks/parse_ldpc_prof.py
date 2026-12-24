#!/usr/bin/env python3
"""解析 wlbench_ldpc_prof_dump.txt：分阶段 rdcycle 桶（64-bit dump word 拆 32-bit）。

结果区布局（32-bit）：
  [0]=总拍 [1]=迭代数 [2..9]=桶 0..7     （max_iter=1，预热后）
  [10]=总拍 [11]=迭代数 [12..19]=桶 0..7 （max_iter=2，同上）
  [20]=EXIT_MAGIC
桶 0=层内 host、1=AGU load、2=gather、3=kernel、4=scatter、5=层外 host、
6=init 拷贝、7=硬判决+flush。
"""
import pathlib
import re
import sys

NAMES = ["层内 host", "AGU load", "gather", "kernel", "scatter", "层外 host",
         "init 拷贝+flush", "硬判决+flush"]


def dump_raw(path):
    raw = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+",
                                         pathlib.Path(path).read_text())]
    vals = []
    for w in raw:
        vals += [w & 0xFFFFFFFF, (w >> 32) & 0xFFFFFFFF]
    return vals


def show(title, total, it, prof):
    print(f"{title}: total={total:,} cycles, iters={it}")
    for name, value in zip(NAMES, prof):
        pct = 100.0 * value / total if total else 0.0
        print(f"  {name:10s} {value:>10,}  ({pct:5.1f}%)")


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    vals = dump_raw(sys.argv[1])
    t1, it1, p1 = vals[0], vals[1], vals[2:10]
    t2, it2, p2 = vals[10], vals[11], vals[12:20]
    show("max_iter=1", t1, it1, p1)
    show("max_iter=2", t2, it2, p2)
    d = [b - a for a, b in zip(p1, p2)]
    dt = t2 - t1
    print(f"增量（第 2 次迭代路径）: total={dt:,} cycles, "
          f"iters {it1}->{it2}")
    for name, value in zip(NAMES, d):
        pct = 100.0 * value / dt if dt else 0.0
        print(f"  {name:10s} {value:>10,}  ({pct:5.1f}%)")
    print(f"magic=0x{vals[20]:04X}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
