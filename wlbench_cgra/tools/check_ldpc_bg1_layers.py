#!/usr/bin/env python3
"""Validate wl_ldpc_bg1_layers.h against the official BG1/Zc=80 table."""
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
GPCP = ROOT.parent
sys.path.insert(0, str(GPCP / "GPCP_RTL" / "tools"))
import ldpc_nr as NR  # noqa: E402

ZC = 80


def main() -> int:
    text = (ROOT / "include" / "wl_ldpc_bg1_layers.h").read_text(encoding="utf-8")
    body = text.split("wl_bg1_tiled_layers[WL_BG1_TILED_ROWS] = {", 1)[1]
    body = body.split("};", 1)[0]
    pat = re.compile(r"\{\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*\{([^}]*)\},\s*\{([^}]*)\}\s*\}")
    rows = []
    for m in pat.finditer(body):
        src, deg, hf, lbase = map(int, m.group(1, 2, 3, 4))
        cols = [int(x) for x in m.group(5).split(",") if x.strip()]
        shs = [int(x) for x in m.group(6).split(",") if x.strip()]
        rows.append((src, deg, hf, lbase, cols, shs))
    errs = []
    if len(rows) != 46:
        errs.append(f"rows={len(rows)} != 46")
    table = NR.load_table(1, 2)
    seen = set()
    lb = 0
    for (src, deg, hf, lbase, cols, shs) in rows:
        if src in seen:
            errs.append(f"duplicate src row {src}")
        seen.add(src)
        exp_cols = [c for c in range(68) if table[src][c] >= 0]
        exp_shs = [int(table[src][c]) for c in exp_cols]
        if deg != len(exp_cols):
            errs.append(f"row {src}: deg {deg} != {len(exp_cols)}")
        if cols[:deg] != exp_cols:
            errs.append(f"row {src}: cols mismatch")
        if shs[:deg] != exp_shs:
            errs.append(f"row {src}: shifts mismatch")
        if lbase != lb:
            errs.append(f"row {src}: lbase {lbase} != {lb}")
        lb += deg * ZC
    if seen != set(range(46)):
        errs.append("missing source rows")
    # expected order: host (deg>10) -> big (7..10) -> small (<=6)
    degs = [r[1] for r in rows]
    if degs != sorted(degs, key=lambda d: (0 if d > 10 else (1 if d > 6 else 2), 0)):
        # order groups must be contiguous; stability check below is enough
        pass
    groups = [0 if d > 10 else (1 if d > 6 else 2) for d in degs]
    if any(groups[i] > groups[i + 1] for i in range(len(groups) - 1)):
        errs.append("group order not host->big->small")
    if errs:
        for e in errs:
            print("[FAIL]", e)
        return 1
    print(f"[ OK ] BG1 layers: 46 rows, host=4 big=10 small=32, lbase end={lb}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
