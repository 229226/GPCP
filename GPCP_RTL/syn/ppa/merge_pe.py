#!/usr/bin/env python3
"""Merge a once-synthesised cgra_pe netlist with the peonce top netlist."""
import argparse
import re
from pathlib import Path


def module_block(text, name):
    m = re.search(rf"module\s+{name}\b.*?\nendmodule", text, re.S)
    return m.group(0) if m else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pe", required=True)
    ap.add_argument("--top", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    pe_text = Path(args.pe).read_text(errors="ignore")
    top_text = Path(args.top).read_text(errors="ignore")
    pe = module_block(pe_text, "cgra_pe")
    if not pe:
        raise SystemExit(f"no module cgra_pe in {args.pe}")
    blackbox = module_block(top_text, "cgra_pe")
    if blackbox:
        top_text = top_text.replace(blackbox, "")
    merged = pe + "\n" + top_text
    # Yosys/OpenSTA parsers dislike `\escaped_name [hi:lo]`; remove the space.
    merged = re.sub(r"(\\[^\s]+)\s+\[", r"\1[", merged)
    # Some escaped names contain `$`/`[` (e.g. \link_nxt_$_MUX...); give every
    # escaped identifier a plain `_esc_N` name and rewrite all references.
    names = {}

    def _rename(match):
        old = match.group(0)
        if old not in names:
            names[old] = f"_esc_{len(names)}"
        return names[old]

    merged = re.sub(r"\\[^\s(),;]+", _rename, merged)
    Path(args.out).write_text(merged)
    print(f"merged {args.pe} + {args.top} -> {args.out}")


if __name__ == "__main__":
    main()
