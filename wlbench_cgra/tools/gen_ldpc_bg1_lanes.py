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
        real = len(cols)
        eff = 8 if real in (7, 8) else (10 if real in (9, 10) else real)
        layers.append((eff, real, lbase, cols, sh))
        lbase += eff * ZC

    small_post, small_msg = [], []
    for deg, real, _lb, cols, sh in layers:
        if deg > 6:
            deg = 0   # small table unused for big/host rows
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

    def big_post_dst(k):
        return k if k < 4 else (k + 7 if k < 8 else k + 14)

    def big_msg_dst(k):
        return 4 + k if k < 4 else (k + 11 if k < 8 else k + 16)

    big_post, big_msg, big_msgz = [], [], []
    for eff, real, _lb, cols, sh in layers:
        pe, me, ze = [], [], []
        for k in range(10):
            dp = big_post_dst(k)
            dm = big_msg_dst(k)
            if not (7 <= real <= 10):
                pe.append(0); me.append(0); ze.append(0); continue
            if k < real:
                pe.append(pack(cols[k] * ZC, dst_off=dp, shift=sh[k] % ZC))
                me.append(pack(k * 16, dst_off=dm))
                ze.append(pack(0, dst_off=dm, const=True))
            else:
                # padding edge (deg7/9) or unused C block (deg8): identity
                # post=32000, msg=0 (const lanes keep x=+32000 every pass)
                pe.append(pack(0, dst_off=dp, const=True, cval=32000))
                me.append(pack(0, dst_off=dm, const=True))
                ze.append(pack(0, dst_off=dm, const=True))
        if 7 <= real <= 10:
            big_post.append(pe); big_msg.append(me); big_msgz.append(ze)
        else:
            big_post.append([0] * 10); big_msg.append([0] * 10); big_msgz.append([0] * 10)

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
        "    " + ", ".join(str(l[2]) for l in layers),
        "};",
        "",
        emit_arr("g_bg1_small_post0", small_post, 6),
        "",
        emit_arr("g_bg1_small_msg", small_msg, 6),
        "",
        "/* 大层（deg7-10，有效 8/10）c=0 表；其余行全 0。 */",
        emit_arr("g_bg1_big_post0", big_post, 10),
        "",
        emit_arr("g_bg1_big_msg", big_msg, 10),
        "",
        emit_arr("g_bg1_big_msgz", big_msgz, 10),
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
