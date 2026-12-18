#!/usr/bin/env python3
"""Expand concatenation assignments on the LHS into per-bit assigns.

Yosys `write_verilog -noexpr` emits lines like

    assign { _w[21:11], _w[9:0] } = { a, a, ..., b, ... };

for partially driven vectors.  iEDA's Verilog parser rejects a concatenation
on the left-hand side, so rewrite these few lines as individual bit assigns.
Only lines that start with `assign {` and contain `} = {` are touched; a width
mismatch is reported and the line is left unchanged (fail loudly, not silently).
"""
import re
import sys
from pathlib import Path


def split_top(text):
    parts, depth, cur = [], 0, ""
    for ch in text:
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
        if ch == "," and depth == 0:
            parts.append(cur)
            cur = ""
        else:
            cur += ch
    if cur.strip():
        parts.append(cur)
    return parts


def bits(expr, widths):
    expr = expr.strip()
    # allow whitespace before a bit/part select (escaped identifiers)
    expr = re.sub(r"\s+\[", "[", expr)
    m = re.match(r"^(.*)\[(\d+):(\d+)\]$", expr)
    if m:
        name, hi, lo = m.group(1), int(m.group(2)), int(m.group(3))
        return [f"{name}[{i}]" for i in range(hi, lo - 1, -1)]
    m = re.match(r"^(.*)\[(\d+)\]$", expr)
    if m:
        return [f"{m.group(1)}[{m.group(2)}]"]
    # Sized constant (e.g. 129'b0, 32'h0): expand to per-bit expressions.
    m = re.match(r"^(\d+)'([bodhBODH])([0-9a-fA-F_xXzZ]+)$", expr)
    if m:
        width = int(m.group(1))
        digits = m.group(3).replace("_", "").lower()
        if set(digits) <= {"0"}:
            return ["1'b0"] * width
        if set(digits) <= {"1"}:
            return ["1'b1"] * width
        return [f"(({expr}) >> {i}) & 1'b1"
                for i in range(width - 1, -1, -1)]
    # Plain identifier: use the declared width (default 1).
    width = widths.get(expr, 1)
    if width > 1:
        return [f"{expr}[{i}]" for i in range(width - 1, -1, -1)]
    return [expr]


def declared_widths(lines):
    widths = {}
    pat = re.compile(
        r"^\s*(?:wire|input|output|reg)\s*"
        r"(?:\[\s*(\d+)\s*:\s*(\d+)\s*\])?\s*([^;]+);")
    for line in lines:
        m = pat.match(line)
        if not m:
            continue
        width = int(m.group(1)) - int(m.group(2)) + 1 if m.group(1) else 1
        for name in m.group(3).split(","):
            name = name.strip().split("=")[0].strip()
            if name:
                widths[name] = width
    return widths


def expand(line, widths):
    m = re.match(r"^(\s*)assign\s*\{(.*)\}\s*=\s*(.*);\s*$", line)
    if not m:
        return None
    indent, lhs, rhs = m.group(1), m.group(2), m.group(3).strip()
    lh, rh = [], []
    for item in split_top(lhs):
        lh += bits(item, widths)
    if rhs.startswith("{") and rhs.endswith("}"):
        rhs_items = split_top(rhs[1:-1])
    else:
        rhs_items = [rhs]
    for item in rhs_items:
        rh += bits(item, widths)
    if len(lh) != len(rh):
        raise ValueError(f"width mismatch {len(lh)} vs {len(rh)}")
    return "".join(f"{indent}assign {l} = {r};\n" for l, r in zip(lh, rh))


def main():
    path = Path(sys.argv[1])
    lines = path.read_text(errors="ignore").splitlines(keepends=True)
    widths = declared_widths(lines)
    out, expanded, skipped = [], 0, 0
    for line in lines:
        if line.lstrip().startswith("assign {") and "} =" in line:
            try:
                new = expand(line, widths)
            except ValueError as exc:
                print(f"skip: {exc}: {line.strip()[:120]}", file=sys.stderr)
                skipped += 1
                out.append(line)
                continue
            if new is None:
                out.append(line)
            else:
                out.append(new)
                expanded += 1
        else:
            out.append(line)
    path.write_text("".join(out))
    # OpenSTA's parser also trips on `\escaped_name [hi:lo]` (space before
    # the bit-select); remove that space for escaped identifiers.
    text = path.read_text(errors="ignore")
    # Rename escaped identifiers BEFORE removing the space before bit-selects.
    # `\name [63:0]` -> token `\name` + range; `\bank[0].lane.blk` -> one
    # full hierarchical token.  The previous order merged the two cases and
    # produced invalid names like `_esc_0[0].g_imem_lane[0]...`.
    names = {}

    def _rename(match):
        old = match.group(0)
        if old not in names:
            names[old] = f"_esc_{len(names)}"
        return names[old]

    norm = re.sub(r"\\[^\s]+", _rename, text)
    norm = re.sub(r"(_esc_\d+)\s+\[", r"\1[", norm)
    # Some expanded partial assigns lost their trailing semicolon.
    fixed = []
    for line in norm.splitlines(keepends=True):
        if line.lstrip().startswith("assign ") and not line.rstrip().endswith(";"):
            line = line.rstrip() + ";\n"
        fixed.append(line)
    norm = "".join(fixed)
    if norm != text:
        path.write_text(norm)
    print(f"expanded {expanded} concatenation assigns, skipped {skipped}, "
          f"renamed {len(names)} escaped identifiers")


if __name__ == "__main__":
    main()
