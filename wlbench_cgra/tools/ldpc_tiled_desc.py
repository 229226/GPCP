#!/usr/bin/env python3
"""Shared description model for the tiled LDPC standards.

This module is the single source for what a "standard" means to the tiled
LDPC generator and runner:

  base graph rows (cols + cyclic shifts, -1 = no edge)
    -> layers [(deg, lbase, cols, shifts)]  (lbase = cumulative deg*Z words)
    -> row-group plan [(layer, row0, tiles)] (tiles <= 16)
    -> AGU lane entries packed in the canonical RTL layout.

Canonical 64-bit AGU lane entry (g_lane_q):
  [15:0]  src_off  RAM word offset
  [30:16] cval     constant-lane value
  [31]    const    1 = do not read RAM, write cval
  [47:32] shift    start row offset; AGU wraps (ti*tstep + shift) mod mod
  [63:48] dst_off  SPAD word offset

Consumers:
  gen_ldpc_lanes.py  NR LDPC BG2 (Zc=80) small/big chunked engines
  gen_wifi_lanes.py  IEEE 802.11 N648_R12 (Z=27) row-group engine
"""
from __future__ import annotations

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def pack(src_off: int, dst_off: int = 0, shift: int = 0,
         const: bool = False, cval: int = 0) -> int:
    """Pack one 64-bit AGU lane entry (see module docstring)."""
    return ((src_off & 0xFFFF)
            | ((cval & 0xFFFF) << 16)
            | (0x80000000 if const else 0)
            | ((shift & 0xFFFF) << 32)
            | ((dst_off & 0xFFFF) << 48))


def parse_base_graph(path: Path, symbol: str, mb: int, nb: int):
    """Parse a `... <symbol>[mb][nb] = { {..}, ... };` C base-graph table.

    -1 denotes an all-zero block, otherwise the value is the cyclic shift.
    """
    text = Path(path).read_text(encoding="utf-8")
    pat = (r"\b" + re.escape(symbol) + r"\[" + str(mb) + r"\]\[" + str(nb)
           + r"\]\s*=\s*\{(.*?)\n\};")
    m = re.search(pat, text, re.S)
    if m is None:
        raise ValueError(f"base graph {symbol}[{mb}][{nb}] not found in {path}")
    rows = re.findall(r"\{([^}]*)\}", m.group(1))
    base = [[int(x) for x in r.split(",")] for r in rows]
    if len(base) != mb or any(len(r) != nb for r in base):
        raise ValueError("base graph shape mismatch")
    return base


def build_layers(base_rows, z: int, lbase0: int = 0):
    """Build per-layer metadata from base-graph rows.

    Returns (layers, total_msg_words).
    Each layer is dict(deg, lbase, cols, shifts); lbase/steps are in words
    (4 bytes each) so msg offsets match the tiled natural-order layout
    msg[lbase + row*deg + k].
    """
    layers = []
    lbase = lbase0
    for row in base_rows:
        edges = [(c, s) for c, s in enumerate(row) if s >= 0]
        layers.append({
            "deg": len(edges),
            "lbase": lbase,
            "cols": [c for c, _ in edges],
            "shifts": [s for _, s in edges],
        })
        lbase += len(edges) * z
    return layers, lbase


def row_groups(layers, z: int, group_size: int = 16):
    """Split every layer's z check rows into groups of at most group_size.

    Returns [(layer, row0, tiles)] where tiles = min(group_size, z - row0).
    """
    groups = []
    for li, _lay in enumerate(layers):
        row0 = 0
        while row0 < z:
            tiles = min(group_size, z - row0)
            groups.append((li, row0, tiles))
            row0 += tiles
    return groups


def transposed_msg_layout(layers, z: int, align: int = 16):
    """Per-layer base offsets for msg[chunk][k][i] layout (chunk = `align` rows).

    Rows are padded up to a multiple of `align` so each lane's chunk is a
    contiguous 16-word burst; the AGU reads/writes 16 words even when the last
    group has fewer active tiles (padding stays inside the layer region).
    Returns (bases, total_words, row_pad).
    """
    row_pad = ((z + align - 1) // align) * align
    bases = []
    total = 0
    for lay in layers:
        bases.append(total)
        total += lay["deg"] * row_pad
    return bases, total, row_pad


def emit_u64_rows(name: str, rows, static: bool = True,
                  decl: str = "") -> str:
    """Format a uint64_t 2-D table as C source lines (one row per line)."""
    dims = ""
    for d in decl:
        dims += f"[{d}]"
    kw = "static const" if static else "const"
    out = [f"{kw} uint64_t {name}{dims} = {{"]
    for row in rows:
        out.append("    {" + ", ".join(f"0x{v:016x}ULL" for v in row) + "},")
    out.append("};")
    return "\n".join(out)
