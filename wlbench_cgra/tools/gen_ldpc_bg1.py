#!/usr/bin/env python3
"""Generate the NR BG1 base-graph tables used by the P4.1 BG1 decoder.

Data source: `GPCP_RTL/tools/ldpc_nr.py` (the official TS 38.212 Table
5.3.2-2 coefficients already used by the SoC encoder/decoder benches).
Emits both lifting sets needed by the P4.1 matrix:
  * i_LS = 0 -> Zc = 64, 128
  * i_LS = 2 -> Zc = 20, 80

The generated header is committed; C only does integer comparisons.
Re-run: python3 tools/gen_ldpc_bg1.py
"""
from __future__ import annotations

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
GPCP = os.path.dirname(ROOT)
sys.path.insert(0, os.path.join(GPCP, "GPCP_RTL", "tools"))

import ldpc_nr as NR  # noqa: E402

BG = 1
ROWS, COLS, KB, _NAME = NR.DIMS[BG]


def emit() -> str:
    out = [
        "/* 自动生成：3GPP TS 38.212 BG1 基矩阵（46 x 68, Kb=22）。勿手改。",
        " * 生成脚本：wlbench_cgra/tools/gen_ldpc_bg1.py",
        " * V_ij = -1 表示零块；否则为循环移位系数（使用前对 Zc 取模）。",
        " * 两套提升集：i_LS=0（Zc 64/128）与 i_LS=2（Zc 20/80）。 */",
        "#ifndef WLBENCH_LDPC_BG1_TABLES_H",
        "#define WLBENCH_LDPC_BG1_TABLES_H",
        "",
        "#include <stdint.h>",
        "",
        f"#define WL_BG1_ROWS {ROWS}",
        f"#define WL_BG1_COLS {COLS}",
        f"#define WL_BG1_KB   {KB}",
        "#define WL_BG1_MAX_ZC 128",
        "",
    ]
    for ils in (0, 2):
        table = NR.load_table(BG, ils)
        out.append(f"static const int16_t wl_bg1_ils{ils}_shift"
                   f"[WL_BG1_ROWS][WL_BG1_COLS] = {{")
        for r, row in enumerate(table):
            vals = ", ".join("%4d" % v for v in row)
            out.append("    { %s }%s" % (vals, "," if r + 1 < ROWS else ""))
        out.append("};")
        out.append("")
    out.extend([
        "/* zc -> i_LS（38.212 提升集定义）。 */",
        "static inline int wl_bg1_ils_for_zc(int zc)",
        "{",
        "    switch (zc) {",
        "    case 64: case 128: return 0;",
        "    case 20: case 80:  return 2;",
        "    default: return -1;",
        "    }",
        "}",
        "",
        "#endif /* WLBENCH_LDPC_BG1_TABLES_H */",
        "",
    ])
    return "\n".join(out)


def main() -> int:
    path = os.path.join(ROOT, "include", "wl_ldpc_bg1_tables.h")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(emit())
    nz0 = sum(1 for row in NR.load_table(BG, 0) for v in row if v >= 0)
    nz2 = sum(1 for row in NR.load_table(BG, 2) for v in row if v >= 0)
    print(f"wrote {path}: {ROWS}x{COLS}, Kb={KB}, nonzero iLS0={nz0} iLS2={nz2}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
