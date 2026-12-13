#!/usr/bin/env python3
"""gen_ldpc_tables.py —— 从 38.212 原始 CSV 生成 exp2_ldpc_tables.h

数据源（仓库内、已有出处与交叉校验）：
  GPCP_RTL/tools/data/38.212-bg1-shifts.csv
  GPCP_RTL/tools/data/38.212-bg2-shifts.csv
CSV 每行一个 (row, col) 非零块，后 8 列为 i_LS=0..7 的移位系数 V。
本 harness 只用到 i_LS 0/1/2（Zc 2/20/64/128/384 落在这些 lifting set）。

生成前做一次独立校验：如果 GPCP_RTL/tools/ldpc_nr.py 可用，则把
CSV 读出结果与 ldpc_nr.load_table 全矩阵比较；该模块自带 BG2 i_LS=2
对 ldpc5g.BG2_A5 的等价性自检（见其 docstring）。

用法（WSL）：
  python3 gen_ldpc_tables.py
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))  # .../GPCP
DATA = os.path.join(ROOT, "GPCP_RTL", "tools", "data")
NR_DIR = os.path.join(ROOT, "GPCP_RTL", "tools")

DIMS = {1: (46, 68, 22, "38.212-bg1-shifts.csv"),
        2: (42, 52, 10, "38.212-bg2-shifts.csv")}
ILS = (0, 1, 2)


def load_bg(bg):
    rows, cols, kb, name = DIMS[bg]
    tab = [[[-1] * 8 for _ in range(cols)] for _ in range(rows)]
    path = os.path.join(DATA, name)
    r_ind = 0
    with open(path, encoding="utf-8") as f:
        for ln in f:
            fld = ln.rstrip("\n").split(";")
            if len(fld) < 3:
                continue
            if fld[0].strip():
                try:
                    r_ind = int(fld[0])
                except ValueError:
                    continue
            if not fld[1].strip() or not fld[1].lstrip("-").isdigit():
                continue
            c = int(fld[1])
            for k in range(8):
                v = fld[k + 2].strip() if k + 2 < len(fld) else ""
                if v:
                    tab[r_ind][c][k] = int(float(v))
    return tab, rows, cols, kb


def cross_check(tab, bg):
    if NR_DIR not in sys.path:
        sys.path.insert(0, NR_DIR)
    try:
        import ldpc_nr as NR
    except Exception as exc:  # pragma: no cover - optional provenance check
        print("warn: ldpc_nr cross-check skipped: %s" % exc)
        return
    for ils in range(8):
        ref = NR.load_table(bg, ils)
        bad = sum(1 for r in range(len(ref)) for c in range(len(ref[0]))
                  if tab[r][c][ils] != ref[r][c])
        if bad:
            raise SystemExit("BG%d i_LS=%d: %d cells differ from ldpc_nr"
                             % (bg, ils, bad))
    print("cross-check BG%d: all 8 i_LS match ldpc_nr.load_table" % bg)


def emit():
    bgs = {}
    for bg in (1, 2):
        tab, rows, cols, kb = load_bg(bg)
        cross_check(tab, bg)
        bgs[bg] = (tab, rows, cols, kb)

    L = []
    L.append("/* 自动生成：3GPP TS 38.212 Table 5.3.2-2/-3 基图移位系数。勿手改。")
    L.append(" * 生成脚本：wlbench_cgra/testbench/type_exp/gen_ldpc_tables.py")
    L.append(" * 数据源：GPCP_RTL/tools/data/38.212-bg{1,2}-shifts.csv（i_LS=0..7），")
    L.append(" * 本文件只保留 i_LS=0/1/2（Zc 2/20/64/128/384 所需）。")
    L.append(" * V_ij = -1 为零块；否则为循环移位系数，使用前对 Zc 取模。 */")
    L.append("#ifndef EXP2_LDPC_TABLES_H")
    L.append("#define EXP2_LDPC_TABLES_H")
    L.append("")
    L.append("#include <stdint.h>")
    L.append("")
    L.append("#define EXP2_LDPC_ILS_COUNT %d" % len(ILS))
    for bg in (1, 2):
        tab, rows, cols, kb = bgs[bg]
        nz = [sum(1 for r in range(rows) for c in range(cols)
                  if tab[r][c][ils] >= 0) for ils in ILS]
        L.append("")
        L.append("#define EXP2_BG%d_ROWS %d" % (bg, rows))
        L.append("#define EXP2_BG%d_COLS %d" % (bg, cols))
        L.append("#define EXP2_BG%d_KB %d" % (bg, kb))
        L.append("static const uint16_t exp2_bg%d_nonzero[EXP2_LDPC_ILS_COUNT] = "
                 "{%s};" % (bg, ", ".join(str(v) for v in nz)))
        L.append("static const int16_t exp2_bg%d_shift[EXP2_LDPC_ILS_COUNT][%d] = {"
                 % (bg, rows * cols))
        for ils in ILS:
            L.append("  { /* i_LS=%d, %d nonzero */" % (ils, nz[ils - ILS[0]]))
            for r in range(rows):
                vals = [str(tab[r][c][ils]) for c in range(cols)]
                L.append("    " + ", ".join("%4s" % v for v in vals) + ",")
            L.append("  },")
        L.append("};")
        L.append("static const int16_t exp2_bg%d_deg[EXP2_LDPC_ILS_COUNT][%d] = {"
                 % (bg, rows))
        for ils in ILS:
            deg = [sum(1 for c in range(cols) if tab[r][c][ils] >= 0)
                   for r in range(rows)]
            L.append("  {" + ", ".join(str(v) for v in deg) + "},")
        L.append("};")
    L.append("")
    L.append("#endif /* EXP2_LDPC_TABLES_H */")
    out = os.path.join(HERE, "exp2_ldpc_tables.h")
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")
    print("wrote %s" % out)


if __name__ == "__main__":
    emit()
