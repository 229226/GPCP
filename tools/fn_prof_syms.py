#!/usr/bin/env python3
"""从 ELF 符号表生成 tb_soc `--fn-prof --fn-syms` 用的函数区间表。

用法：
    python3 tools/fn_prof_syms.py <elf> [-o out.syms] [--nm riscv64-linux-gnu-nm]

输出格式（每行一个函数，按地址升序）：
    <hex_start> <hex_size> <name>
同地址（别名/弱符号）只保留尺寸最大的一条。
配合：
    ./Vgpcp_soc ... --fn-prof --fn-syms out.syms --dump dump.txt
    python3 tools/fn_prof_report.py dump.txt.fnprof.csv
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

FUNC_TYPES = set("tTwWi")


def load_symbols(elf: Path, nm: str) -> list[tuple[int, int, str]]:
    out = subprocess.run([nm, "-n", "-S", "--defined-only", str(elf)],
                         capture_output=True, text=True, check=True).stdout
    by_start: dict[int, tuple[int, str]] = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 3:
            continue
        # 形态：addr size type name（有 size）或 addr type name（无 size）
        if len(parts) >= 4 and re.fullmatch(r"[0-9a-fA-F]+", parts[0]) \
                and re.fullmatch(r"[0-9a-fA-F]+", parts[1]):
            addr, size, typ, name = int(parts[0], 16), int(parts[1], 16), parts[2], parts[3]
        else:
            addr, size, typ, name = int(parts[0], 16), 0, parts[1], parts[2]
        if typ not in FUNC_TYPES or size == 0:
            continue
        prev = by_start.get(addr)
        if prev is None or size > prev[0]:
            by_start[addr] = (size, name)
    return sorted((a, sz, nm_) for a, (sz, nm_) in by_start.items())


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("-o", "--out", help="输出文件（缺省 stdout）")
    ap.add_argument("--nm", default="riscv64-linux-gnu-nm")
    args = ap.parse_args()

    funcs = load_symbols(Path(args.elf), args.nm)
    if not funcs:
        print("fn_prof_syms: no function symbols found", file=sys.stderr)
        return 1
    lines = [f"# C-FNPROF-SYMS@1 elf={Path(args.elf).name} funcs={len(funcs)}"]
    lines += [f"0x{a:016x} 0x{sz:x} {n}" for a, sz, n in funcs]
    text = "\n".join(lines) + "\n"
    if args.out:
        Path(args.out).write_text(text)
        print(f"fn_prof_syms: {len(funcs)} funcs -> {args.out}", file=sys.stderr)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
