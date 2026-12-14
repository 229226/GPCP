#!/usr/bin/env python3
"""把 tb_soc 的 `--pc-hist N` 采样直方图归属到函数。

用法：
    python3 tools/pc_hist_attr.py dump.txt.pchist build/sw/wlbench_bm.elf
    python3 tools/pc_hist_attr.py ... --top 30 --elf riscv64-linux-gnu-nm

输入 .pchist 每行 "count 0xPC"（tb_soc.cpp 的 --pc-hist 输出）。
按 ELF 的符号表（nm -n -S，按地址排序、带 size）把每个 PC 归到函数，
输出「采样数 / 占比 / 函数」表。采样周期在 pchist 首行注释里，count×周期
即该函数占用的拍数（采样是均匀的，误差 ~1/sqrt(n)）。
"""
from __future__ import annotations

import argparse
import bisect
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path


def load_symbols(elf: Path, nm: str) -> tuple[list[int], list[tuple[int, int, str]]]:
    """返回 (起始地址列表, [(addr, size, name)])，按地址升序。"""
    out = subprocess.run([nm, "-n", "-S", "--defined-only", str(elf)],
                         capture_output=True, text=True, check=True).stdout
    syms: list[tuple[int, int, str]] = []
    for line in out.splitlines():
        parts = line.split()
        # 三种形态：addr size type name / addr type name / (无 size 的其它行)
        if len(parts) >= 4 and re.fullmatch(r"[0-9a-fA-F]+", parts[0]):
            try:
                addr = int(parts[0], 16)
                size = int(parts[1], 16)
            except ValueError:
                continue
            name = parts[3]
            if size:
                syms.append((addr, size, name))
        elif len(parts) == 3 and re.fullmatch(r"[0-9a-fA-F]+", parts[0]):
            try:
                addr = int(parts[0], 16)
            except ValueError:
                continue
            syms.append((addr, 0, parts[2]))
    syms.sort()
    return [s[0] for s in syms], syms


def attribute(pc: int, starts: list[int], syms: list[tuple[int, int, str]]) -> str:
    i = bisect.bisect_right(starts, pc) - 1
    if i < 0:
        return "??"
    addr, size, name = syms[i]
    if size and pc >= addr + size:
        return f"??+0x{pc - addr:x}（{name} 之后的空隙）"
    return f"{name}+0x{pc - addr:x}"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("pchist")
    ap.add_argument("elf")
    ap.add_argument("--top", type=int, default=25)
    ap.add_argument("--nm", default="riscv64-linux-gnu-nm")
    args = ap.parse_args()

    path = Path(args.pchist)
    every = None
    rows: list[tuple[int, int]] = []
    for line in path.read_text().splitlines():
        if line.startswith("#"):
            m = re.search(r"every (\d+) cycles", line)
            if m:
                every = int(m.group(1))
            continue
        parts = line.split()
        if len(parts) != 2:
            continue
        rows.append((int(parts[0]), int(parts[1], 16)))

    starts, syms = load_symbols(Path(args.elf), args.nm)
    per_fn: dict[str, int] = defaultdict(int)
    for count, pc in rows:
        per_fn[attribute(pc, starts, syms)] += count

    total = sum(per_fn.values()) or 1
    per_fn_sorted = sorted(per_fn.items(), key=lambda kv: kv[1], reverse=True)
    period = every or 0
    print(f"# {path}  samples={total}  period={period} cycles"
          f"  (≈{total * period / 1e6:.1f}M cycles covered)")
    print(f"{'samples':>9} {'share':>7} {'≈cycles':>12}  symbol")
    for name, cnt in per_fn_sorted[:args.top]:
        print(f"{cnt:9d} {100.0 * cnt / total:6.2f}% {cnt * period:12d}  {name}")
    if len(per_fn_sorted) > args.top:
        rest = sum(c for _, c in per_fn_sorted[args.top:])
        print(f"{rest:9d} {100.0 * rest / total:6.2f}% {rest * period:12d}  "
              f"（其余 {len(per_fn_sorted) - args.top} 个函数/位置）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
