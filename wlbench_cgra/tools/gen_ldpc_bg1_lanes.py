#!/usr/bin/env python3
"""Generate BG1/Zc=80 AGU lane tables for the tiled small-layer path (P4.1b).

Mirrors tools/gen_ldpc_lanes.py but from the BG1 i_LS=2 table in original row
order 0..45.  Only degrees <= 6 get real entries; larger rows are handled by
the CPU layered helper in the hybrid runner and leave their tables zero.
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
GPCP = ROOT.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(GPCP / "GPCP_RTL" / "tools"))

from ldpc_tiled_desc import pack  # noqa: E402
import ldpc_nr as NR  # noqa: E402

ZC = 80
ROWS, COLS, _KB, _ = NR.DIMS[1]


def emit_arr(name, arr, cols):
    out = [f"static const uint64_t {name}[{len(arr)}][{cols}] = {{"]
    for row in arr:
        out.append("    {" + ", ".join(f"0x{v:016x}ULL" for v in row) + "},")
    out.append("};")
    return "\n".join(out)


def main() -> int:
    table = NR.load_table(1, 2)
    layers = []
    lbase = 0
    for r in range(ROWS):
        cols = [c for c in range(COLS) if table[r][c] >= 0]
        sh = [int(table[r][c]) for c in cols]
        layers.append((len(cols), lbase, cols, sh))
        lbase += len(cols) * ZC

    small_post, small_msg = [], []
    for deg, _lb, cols, sh in layers:
        pe, me = [], []
        for k in range(6):
            if deg <= 6 and k < deg:
                pe.append(pack(cols[k] * ZC, dst_off=k, shift=sh[k] % ZC))
                me.append(pack(k * 16, dst_off=6 + k))
            elif deg <= 6:
                pe.append(pack(0, dst_off=k, const=True, cval=32000))
                me.append(pack(0, dst_off=6 + k, const=True))
            else:
                pe.append(0)
                me.append(0)
        small_post.append(pe)
        small_msg.append(me)

    out = [
        "/* 自动生成：BG1/Zc=80 tiled 小层 AGU lane 表（P4.1b）。勿手改。",
        " * 生成脚本：wlbench_cgra/tools/gen_ldpc_bg1_lanes.py",
        " * 行序 0..45 原序；deg>6 行的表为 0（hybrid 走 CPU 层）。 */",
        "#ifndef WLBENCH_LDPC_BG1_LANES_H",
        "#define WLBENCH_LDPC_BG1_LANES_H",
        "#include <stdint.h>",
        "",
        "static const uint8_t g_bg1_layer_deg[46] = {",
        "    " + ", ".join(str(l[0]) for l in layers),
        "};",
        "static const uint16_t g_bg1_layer_lbase[46] = {",
        "    " + ", ".join(str(l[1]) for l in layers),
        "};",
        "",
        emit_arr("g_bg1_small_post0", small_post, 6),
        "",
        emit_arr("g_bg1_small_msg", small_msg, 6),
        "",
        "/* 首迭代 msg 全 0：6 条 const 0 lane，dst=6..11。 */",
        "static const uint64_t g_bg1_small_msgz[6] = {",
        "    " + ", ".join(f"0x{pack(0, dst_off=6 + k, const=True):016x}ULL"
                        for k in range(6)) + ",",
        "};",
        "",
        "#endif /* WLBENCH_LDPC_BG1_LANES_H */",
        "",
    ]
    path = ROOT / "core" / "wl_ldpc_bg1_lanes.h"
    path.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print(f"wrote {path}: 46 rows, lbase={lbase}, small tables zero for deg>6")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
