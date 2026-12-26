#!/usr/bin/env python3
"""Generate BG1/Zc=80 tiled layer descriptors (P4.1b-1).

Layout assumptions mirror the BG2 tiled scheduler:
  - host-fallback rows (degree 19) first: row 0..3, handled by CPU reference;
  - big rows (degree 7..10) next: existing 8-core big-layer chain;
  - small rows (degree <=6) last: existing ldpc6 slice kernel.
Every row keeps its original BG1 row index (`src_row`) for shift table lookup.
lbase is packed with Zc=80: lbase[L+1] = lbase[L] + deg[L]*80.
"""
from __future__ import annotations

import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
GPCP = ROOT.parent
sys.path.insert(0, str(GPCP / "GPCP_RTL" / "tools"))

import ldpc_nr as NR  # noqa: E402

ZC = 80
ROWS, COLS, KB, _ = NR.DIMS[1]
MAXD = 20


def main() -> int:
    table = NR.load_table(1, 2)  # BG1 i_LS=2 covers Zc=80
    layers = []
    for r in range(ROWS):
        cols = [c for c in range(COLS) if table[r][c] >= 0]
        # Zc=80 descriptor: store shifts already reduced mod Zc (max 79)
        shs = [int(table[r][c]) % 80 for c in cols]
        real = len(cols)
        # Big-layer slice kernels consume 8 or 10 edges.  Pad deg7/9 to
        # 8/10 with the identity edge (post=32000, msg=0); min-sum result is
        # unchanged.  lbase/message layout uses the effective degree.
        if real in (7, 8):
            eff = 8
        elif real in (9, 10):
            eff = 10
        else:
            eff = real
        layers.append({"src": r, "deg": eff, "real": real,
                       "cols": cols + [0] * (MAXD - len(cols)),
                       "shs": shs + [0] * (MAXD - len(shs))})
    # P4.1b hybrid: keep the original 38.212 row order (0..45) so layered
    # min-sum matches nr_ldpc.py row-by-row; CPU rows and tiled small rows
    # are dispatched per row by degree.
    order = layers
    out = [
        "/* 自动生成：BG1 / Zc=80 tiled 层描述（P4.1b-1）。勿手改。",
        " * 生成脚本：wlbench_cgra/tools/gen_ldpc_bg1_layers.py",
        " * 顺序 = 38.212 原行序 0..45（layered 结果依赖行序）；",
        " * lbase 按有效 deg*80 累加（deg7/9 的 big 行补齐为 8/10，加恒等边）；",
        " * shift 表取 i_LS=2。 */",
        "#ifndef WLBENCH_LDPC_BG1_LAYERS_H",
        "#define WLBENCH_LDPC_BG1_LAYERS_H",
        "#include <stdint.h>",
        "",
        "#define WL_BG1_TILED_ZC 80",
        "#define WL_BG1_TILED_ROWS 46",
        "#define WL_BG1_MAXD 20",
        "",
        "typedef struct {",
        "    uint8_t src_row;",
        "    uint8_t deg;        /* effective degree (8/10 for big padding) */",
        "    uint8_t real_deg;   /* 38.212 row degree */",
        "    uint8_t host_fallback;",
        "    uint16_t lbase;",
        "    uint8_t col[WL_BG1_MAXD];",
        "    uint16_t sh[WL_BG1_MAXD];",
        "} wl_bg1_layer_t;",
        "",
        "#define WL_BG1_HOST_COUNT 4",
        "#define WL_BG1_BIG_COUNT 10",
        "#define WL_BG1_SMALL_COUNT 32",
        "static const wl_bg1_layer_t wl_bg1_tiled_layers[WL_BG1_TILED_ROWS] = {",
    ]
    lbase = 0
    for l in order:
        hf = 1 if l["real"] > 10 else 0
        cols = ", ".join(str(x) for x in l["cols"])
        shs = ", ".join(str(x) for x in l["shs"])
        out.append("    {%2d, %2d, %2d, %d, %5d, {%s}, {%s}},"
                   % (l["src"], l["deg"], l["real"], hf, lbase, cols, shs))
        lbase += l["deg"] * ZC
    out += [
        "};",
        "",
        "#endif /* WLBENCH_LDPC_BG1_LAYERS_H */",
        "",
    ]
    path = ROOT / "include" / "wl_ldpc_bg1_layers.h"
    path.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print(f"wrote {path}: {ROWS} layers, host={sum(1 for l in layers if l['real']>10)} "
          f"big={sum(1 for l in layers if 6<l['real']<=10)} "
          f"small={sum(1 for l in layers if l['real']<=6)}, "
          f"total edges*Zc={lbase}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
