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
    pat = re.compile(r"\{\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*\{([^}]*)\},\s*\{([^}]*)\}\s*\}")
    rows = []
    for m in pat.finditer(body):
        src, deg, real, hf, lbase = map(int, m.group(1, 2, 3, 4, 5))
        cols = [int(x) for x in m.group(6).split(",") if x.strip()]
        shs = [int(x) for x in m.group(7).split(",") if x.strip()]
        rows.append((src, deg, real, hf, lbase, cols, shs))
    errs = []
    if len(rows) != 46:
        errs.append(f"rows={len(rows)} != 46")
    table = NR.load_table(1, 2)
    seen = set()
    lb = 0
    for (src, deg, real, hf, lbase, cols, shs) in rows:
        if src in seen:
            errs.append(f"duplicate src row {src}")
        seen.add(src)
        exp_cols = [c for c in range(68) if table[src][c] >= 0]
        exp_shs = [int(table[src][c]) % 80 for c in exp_cols]
        real = len(exp_cols)
        if real != rows[src][2]:
            errs.append(f"row {src}: real_deg {rows[src][2]} != {real}")
        eff = 8 if real in (7, 8) else (10 if real in (9, 10) else real)
        if deg != eff:
            errs.append(f"row {src}: eff deg {deg} != {eff} (real {real})")
        if cols[:real] != exp_cols or any(cols[real:eff]):
            errs.append(f"row {src}: cols mismatch")
        if shs[:real] != exp_shs or any(shs[real:eff]):
            errs.append(f"row {src}: shifts mismatch")
        if lbase != lb:
            errs.append(f"row {src}: lbase {lbase} != {lb}")
        lb += deg * ZC
    if seen != set(range(46)):
        errs.append("missing source rows")
    # hybrid keeps the original 38.212 row order 0..45 (layered depends on it)
    if [r[0] for r in rows] != list(range(46)):
        errs.append("row order is not original 0..45")
    if errs:
        for e in errs:
            print("[FAIL]", e)
        return 1
    print(f"[ OK ] BG1 layers: 46 rows, host=4 big=10 small=32, lbase end={lb}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
