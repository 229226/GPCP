#!/usr/bin/env python3
"""Remove SPAD blackbox instances from the PPA netlist before iEDA STA.

iEDA's `link_design` cannot link the `spad_bank_bb` / `spad_bank_bb64`
blackboxes (it panics on a missing liberty/timing object), and SPAD read
timing is intentionally not modeled in this PPA (area is added separately by
ppa_report.py).  Replace each instance with a zero driver on its `rdata`
slice; the rest of the array logic and the fakeram45 macros are untouched.
"""
import re
import sys
from pathlib import Path


def main():
    path = Path(sys.argv[1])
    lines = path.read_text(errors="ignore").splitlines(keepends=True)
    out = []
    i = 0
    removed = 0
    while i < len(lines):
        line = lines[i]
        if re.match(r"^\s*spad_bank_bb(?:64)?\s+\S+\s*\(\s*$", line):
            block = [line]
            i += 1
            while i < len(lines):
                block.append(lines[i])
                if re.match(r"^\s*\);\s*$", lines[i]):
                    break
                i += 1
            text = "".join(block)
            m = re.search(r"\.rdata\s*\(([^)]*)\)", text)
            if not m:
                raise SystemExit(f"no .rdata in spad instance near line {i}")
            indent = re.match(r"^(\s*)", line).group(1)
            out.append(f"{indent}assign {m.group(1).strip()} = 32'b0;\n")
            removed += 1
            i += 1
            continue
        out.append(line)
        i += 1
    path.write_text("".join(out))
    print(f"removed {removed} spad_bank_bb/bb64 instances")


if __name__ == "__main__":
    main()
