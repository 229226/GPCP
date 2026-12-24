#!/usr/bin/env python3
# --- tools path bootstrap (subdirs import root modules) ---
import os as _os, sys as _sys
_T = _os.path.dirname(_os.path.abspath(__file__))
_TOOLS = _T if _os.path.basename(_T) == "tools" else _os.path.dirname(_T)
for _p in (_TOOLS, _os.path.join(_TOOLS, "models"), _os.path.join(_TOOLS, "checks"),
           _os.path.join(_os.path.dirname(_TOOLS), "cgra", "tools")):
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
_ROOT = _os.path.dirname(_TOOLS)
# --- end bootstrap ---
"""IEEE 802.11 rate 1/2 LDPC（12 x 24 基图）的基图、编码与 C 头生成。

支持三种码长（同一 12x24 结构、不同提升因子与移位表）：
  N648_R12  (Z=27)  —— 与公开实现 YairMZ/LDPC 的 N648_R12.qc 一致
  N1296_R12 (Z=54)  —— 同上 N1296_R12.qc（12x24、87 非零块、移位 0..53）
  N1944_R12 (Z=81)  —— 同上 N1944_R12.qc（12x24、86 非零块、移位 0..79）
硬件只做解码；模型用本文件的 GF(2) 消元生成合法码字。

    python3 tools/models/wifi_ldpc.py selftest [--code 648|1296|1944]
    python3 tools/models/wifi_ldpc.py dump-h sw/soc/gen/wifi_ldpc_648_r12.h
    python3 tools/models/wifi_ldpc.py dump-h sw/soc/gen/wifi_ldpc_1296_r12.h --code 1296
"""
import argparse
import os
import sys

MB = 12
NB = 24

# 12 x 24 基图 N648_R12：-1 = 全零块，0..26 = 单位阵循环移位。
BASE_648 = [
    [0, -1, -1, -1, 0, 0, -1, -1, 0, -1, -1, 0, 1, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1],
    [22, 0, -1, -1, 17, -1, 0, 0, 12, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1],
    [6, -1, 0, -1, 10, -1, -1, -1, 24, -1, 0, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1, -1],
    [2, -1, -1, 0, 20, -1, -1, -1, 25, 0, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1],
    [23, -1, -1, -1, 3, -1, -1, -1, 0, -1, 9, 11, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1],
    [24, -1, 23, 1, 17, -1, 3, -1, 10, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1],
    [25, -1, -1, -1, 8, -1, -1, -1, 7, 18, -1, -1, 0, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1],
    [13, 24, -1, -1, 0, -1, 8, -1, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1],
    [7, 20, -1, 16, 22, 10, -1, -1, 23, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1],
    [11, -1, -1, -1, 19, -1, -1, -1, 13, -1, 3, 17, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1],
    [25, -1, 8, -1, 23, 18, -1, 14, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0],
    [3, -1, -1, -1, 16, -1, -1, 2, 25, 5, -1, -1, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0],
]

# 12 x 24 基图 N1296_R12：Z=54，87 个非零块（deg 7/8）。
BASE_1296 = [
    [40, -1, -1, -1, 22, -1, 49, 23, 43, -1, -1, -1, 1, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1],
    [50, 1, -1, -1, 48, 35, -1, -1, 13, -1, 30, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1],
    [39, 50, -1, -1, 4, -1, 2, -1, -1, -1, -1, 49, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1, -1],
    [33, -1, -1, 38, 37, -1, -1, 4, 1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1],
    [45, -1, -1, -1, 0, 22, -1, -1, 20, 42, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1],
    [51, -1, -1, 48, 35, -1, -1, -1, 44, -1, 18, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1],
    [47, 11, -1, -1, -1, 17, -1, -1, 51, -1, -1, -1, 0, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1],
    [5, -1, 25, -1, 6, -1, 45, -1, 13, 40, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1],
    [33, -1, -1, 34, 24, -1, -1, -1, 23, -1, -1, 46, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1],
    [1, -1, 27, -1, 1, -1, -1, -1, 38, -1, 44, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1],
    [-1, 18, -1, -1, 23, -1, -1, 8, 0, 35, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0],
    [49, -1, 17, -1, 30, -1, 30, -1, 34, -1, -1, 19, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0],
]

# 12 x 24 基图 N1944_R12：Z=81，86 个非零块（deg 7/8）。与公开表
# （YairMZ/LDPC N1944_R12.qc、IEEE 802.11n z=81 base matrix）一致。
BASE_1944 = [
    [57, -1, -1, -1, 50, -1, 11, -1, 50, -1, 79, -1, 1, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1],
    [3, -1, 28, -1, 0, -1, -1, -1, 55, 7, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1],
    [30, -1, -1, -1, 24, 37, -1, -1, 56, 14, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1, -1],
    [62, 53, -1, -1, 53, -1, -1, 3, 35, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1, -1],
    [40, -1, -1, 20, 66, -1, -1, 22, 28, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1, -1],
    [0, -1, -1, -1, 8, -1, 42, -1, 50, -1, -1, 8, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1, -1],
    [69, 79, 79, -1, -1, -1, 56, -1, 52, -1, -1, -1, 0, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1, -1],
    [65, -1, -1, -1, 38, 57, -1, -1, 72, -1, 27, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1, -1],
    [64, -1, -1, -1, 14, 52, -1, -1, 30, -1, -1, 32, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1, -1],
    [-1, 45, -1, 70, 0, -1, -1, -1, 77, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, -1],
    [2, 56, -1, 57, 35, -1, -1, -1, -1, -1, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0],
    [24, -1, 61, -1, 60, -1, -1, 27, 51, -1, -1, 16, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0],
]

CODES = {
    "648": dict(z=27, base=BASE_648, sym="wifi_ldpc_base",
                guard="WIFI_LDPC_648_R12_H", title="N648_R12"),
    "1296": dict(z=54, base=BASE_1296, sym="wifi_ldpc_base_1296",
                 guard="WIFI_LDPC_1296_R12_H", title="N1296_R12"),
    "1944": dict(z=81, base=BASE_1944, sym="wifi_ldpc_base_1944",
                 guard="WIFI_LDPC_1944_R12_H", title="N1944_R12"),
}

# 648 的向后兼容全局（旧调用方/脚本按模块级常量用）。
Z = 27
N = NB * Z          # 648
K = (NB - MB) * Z   # 324
BASE = BASE_648

for _c in CODES.values():
    assert len(_c["base"]) == MB and all(len(r) == NB for r in _c["base"])


def h_rows(base, z):
    """MB*z 个校验行，每行是 NB*z 位的 Python int（bit v = 列 v）。"""
    rows = []
    for r in range(MB):
        for i in range(z):
            bits = 0
            for c in range(NB):
                s = base[r][c]
                if s < 0:
                    continue
                j = (i + s) % z
                bits |= 1 << (c * z + j)
            rows.append(bits)
    return rows


_H_ROWS_CACHE = {}


def _get_h_rows(code):
    if code not in _H_ROWS_CACHE:
        c = CODES[code]
        _H_ROWS_CACHE[code] = h_rows(c["base"], c["z"])
    return _H_ROWS_CACHE[code]


def syndrome(codeword, code="648"):
    c = 0
    for i, b in enumerate(codeword):
        if b:
            c |= 1 << i
    s = 0
    for r, row in enumerate(_get_h_rows(code)):
        if (row & c).bit_count() & 1:
            s |= 1 << r
    return s


def encode(info, code="648"):
    """信息位 -> 合法码字（GF(2) 消元求校验位）。"""
    z = CODES[code]["z"]
    n = NB * z
    k = (NB - MB) * z
    info = [int(b) & 1 for b in info]
    assert len(info) == k
    m = 0
    for i, b in enumerate(info):
        if b:
            m |= 1 << i

    pbits = n - k
    mask = (1 << pbits) - 1
    rows = []
    for row in _get_h_rows(code):
        rhs = ((row & m).bit_count() & 1)
        rows.append([(row >> k) & mask, rhs])

    piv = [-1] * pbits
    for col in range(pbits):
        bit = 1 << col
        sel = -1
        for i in range(len(rows)):
            if piv[i] == -1 and (rows[i][0] & bit):
                sel = i
                break
        if sel < 0:
            raise RuntimeError("parity matrix not invertible at col %d" % col)
        piv[sel] = col
        rows[sel][0] ^= bit
        for i in range(len(rows)):
            if i != sel and (rows[i][0] & bit):
                rows[i][0] ^= rows[sel][0]
                rows[i][1] ^= rows[sel][1]

    parity = [0] * pbits
    for i, col in enumerate(piv):
        if col >= 0:
            parity[col] = rows[i][1] & 1
    cw = info + parity
    assert syndrome(cw, code) == 0
    return cw


def layer_edges(base, z):
    """每层紧凑边表（deg、列号、移位），供伴随式/快速遍历用（max deg <= 8）。"""
    degs, cols, shs = [], [], []
    for row in base:
        e = [(c, s % z) for c, s in enumerate(row) if s >= 0]
        degs.append(len(e))
        cols.append([c for c, _ in e] + [0] * (8 - len(e)))
        shs.append([s for _, s in e] + [0] * (8 - len(e)))
    return degs, cols, shs


def dump_h(path, code="648"):
    c = CODES[code]
    z = c["z"]
    n = NB * z
    k = (NB - MB) * z
    sym = c["sym"]
    guard = c["guard"]
    title = c["title"]
    degs, cols, shs = layer_edges(c["base"], z)
    assert all(d <= 8 for d in degs), degs
    lines = [
        f"/* 生成物：tools/models/wifi_ldpc.py dump-h，IEEE 802.11-2020 {title}。",
        f" * 12 x 24 基图，Z={z}，rate 1/2；-1 = 全零块，否则为单位阵循环移位。 */",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        f"#define WIFI_LDPC_Z   {z}",
        f"#define WIFI_LDPC_N   {n}",
        f"#define WIFI_LDPC_K   {k}",
        "#define WIFI_LDPC_MB  12",
        "#define WIFI_LDPC_NB  24",
        "",
        f"static const int8_t {sym}[12][24] = {{",
    ]
    for row in c["base"]:
        lines.append("    { " + ", ".join("%3d" % v for v in row) + " },")
    lines += ["};", ""]
    lines.append(f"/* 每层紧凑边表（deg <= 8）：列号与移位（已 mod Z）。 */")
    lines.append(f"static const uint8_t {sym}_deg[12] = {{")
    lines.append("    " + ", ".join(str(d) for d in degs))
    lines.append("};")
    lines.append(f"static const uint8_t {sym}_col[12][8] = {{")
    for cc in cols:
        lines.append("    { " + ", ".join(str(v) for v in cc) + " },")
    lines.append("};")
    lines.append(f"static const uint8_t {sym}_sh[12][8] = {{")
    for ss in shs:
        lines.append("    { " + ", ".join(str(v) for v in ss) + " },")
    lines.append("};")
    lines += ["", f"#endif /* {guard} */", ""]
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    return path


def selftest(code="648"):
    import random
    c = CODES[code]
    z = c["z"]
    n = NB * z
    k = (NB - MB) * z
    ok = True
    rnd = random.Random(0x11BE)
    for _ in range(3):
        info = [rnd.randrange(2) for _ in range(k)]
        cw = encode(info, code)
        ok &= syndrome(cw, code) == 0
        bad = list(cw)
        bad[rnd.randrange(n)] ^= 1
        ok &= syndrome(bad, code) != 0
    ok &= all(len(r) == NB for r in c["base"])
    print("802.11 %s (Z=%d): encode/syndrome %s"
          % (c["title"], z, "OK" if ok else "FAIL"))
    return 0 if ok else 1


def main(argv):
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd")
    st = sub.add_parser("selftest")
    st.add_argument("--code", default="648", choices=sorted(CODES))
    d = sub.add_parser("dump-h")
    d.add_argument("out")
    d.add_argument("--code", default="648", choices=sorted(CODES))
    a = ap.parse_args(argv)
    if a.cmd == "dump-h":
        print("wrote", dump_h(a.out, a.code))
        return 0
    return selftest(a.code if a.cmd == "selftest" else "648")


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
