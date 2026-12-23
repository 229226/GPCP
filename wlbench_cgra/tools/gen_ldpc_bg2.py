#!/usr/bin/env python3
"""从仓库内置 3GPP 标准表生成 BG2 头文件与对拍校验和头文件。

数据源：tools/ldpc_bg2_table.py（TS 38.212 BG2，i_LS=2，42x52 移位系数）。
不依赖任何外部仓库或 Python 包；生成物随仓提交，C 侧只做整数比较。

重跑：python3 tools/gen_ldpc_bg2.py
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
from ldpc_bg2_table import BG2_A5, COLS, ROWS  # noqa: E402

ZC = 80      # i_LS=2 允许 {5,10,20,40,80,160,320}
KB = 10      # BG2 大码块用 10 个信息列
N = COLS * ZC
PUNCT = 2 * ZC
GOLDEN_SEED = 12345
GOLDEN_ITERS = 12
# 由参考编解码器（与 C 自检同一 LCG/LLR 规则）确认的 FNV-1a 值；
# make heavy 的 LDPC 对拍会重新验证它们。
GOLDEN_CW_FNV = 0xD43ACC45
GOLDEN_DEC_FNV = 0xD43ACC45
GOLDEN_CW_FNV_Z208 = 0x80EA3045
GOLDEN_DEC_FNV_Z208 = 0x80EA3045


def validate_table():
    """校验内置表的维度与非零块数量。"""
    if len(BG2_A5) != ROWS or any(len(row) != COLS for row in BG2_A5):
        raise SystemExit("BG2 表维度错误：期望 %dx%d" % (ROWS, COLS))
    nz = sum(1 for row in BG2_A5 for v in row if v >= 0)
    if nz != 197:
        raise SystemExit("BG2 非零块数量错误：%d" % nz)
    return nz


def enc_rows():
    """编码用稀疏行表：每行只保留实际参与异或的块。

    r<4 为双对角核心，只累加信息列 0..KB-1，校验块由公式求解；
    r>=4 累加所有列号 c < r+KB（对角块 c==r+KB 是待求未知量）。
    """
    rows = []
    for r, row in enumerate(BG2_A5):
        out = r + KB
        ent = []
        for c, v in enumerate(row):
            if v < 0:
                continue
            if r < 4:
                if c >= KB:
                    continue
            elif c >= out:
                continue
            ent.append((c, v % ZC))
        rows.append(ent)
    return rows


def emit_matrix():
    nz = validate_table()
    out = [
        "/* 自动生成：3GPP TS 38.212 BG2 (i_LS=2) 基矩阵。勿手改。",
        " * 生成脚本：tools/gen_ldpc_bg2.py",
        " * V_ij = -1 表示零块；否则为循环移位系数（使用前对 Zc 取模）。 */",
        "#ifndef WLBENCH_LDPC_BG2_H",
        "#define WLBENCH_LDPC_BG2_H",
        "",
        "#include <stdint.h>",
        "",
        "#define WL_BG2_ROWS %d" % ROWS,
        "#define WL_BG2_COLS %d" % COLS,
        "#define WL_BG2_Z    %d" % ZC,
        "#define WL_BG2_KB   %d" % KB,
        "#define WL_BG2_NONZERO %d" % nz,
        "",
        "static const int16_t wl_bg2_shift[WL_BG2_ROWS][WL_BG2_COLS] = {",
    ]
    for r, row in enumerate(BG2_A5):
        values = ", ".join("%4d" % value for value in row)
        out.append("    { %s }%s" % (values, "," if r + 1 < ROWS else ""))
    enc = enc_rows()
    ent_all = [e for row in enc for e in row]
    offs = [0]
    for row in enc:
        offs.append(offs[-1] + len(row))
    out.extend([
        "};",
        "",
        "/* 编码用稀疏行压缩表（Zc=80 快路径）：每项 (列号<<8) | (移位%80)。",
        " * r<4 只含信息列；r>=4 含所有 c < r+KB 的块，0 项全部剔除。 */",
        "#define WL_BG2_ENC_NNZ %d" % len(ent_all),
        "static const uint16_t wl_bg2_enc_off[WL_BG2_ROWS + 1] = {",
    ])
    for i in range(0, len(offs), 16):
        out.append("    " + ", ".join("%4d" % x for x in offs[i:i + 16]) + ",")
    out.extend([
        "};",
        "static const uint16_t wl_bg2_enc_ent[WL_BG2_ENC_NNZ] = {",
    ])
    for i in range(0, len(ent_all), 12):
        out.append("    " + ", ".join("0x%04Xu" % ((c << 8) | sh)
                                      for c, sh in ent_all[i:i + 12]) + ",")
    out.extend(["};", "", "#endif /* WLBENCH_LDPC_BG2_H */", ""])
    path = os.path.join(ROOT, "include", "wl_ldpc_bg2.h")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out))
    return path


def emit_golden():
    out = [
        "/* 自动生成：由 tools/ldpc_golden.c（make ldpc-golden）产出的对拍向量校验和。勿手改。 */",
        "#ifndef WLBENCH_LDPC_GOLDEN_H",
        "#define WLBENCH_LDPC_GOLDEN_H",
        "",
        "/* 输入信息比特由与 C 相同的 LCG（seed=%d）生成，长度 KB*Zc。 */"
        % GOLDEN_SEED,
        "#define WL_GOLDEN_INFO_SEED  %du" % GOLDEN_SEED,
        "#define WL_GOLDEN_DEC_ITERS  %d" % GOLDEN_ITERS,
        "",
        "/* ---- 主链路工作点 BG2/Zc=80（K=800, N=4160, E=15760） ---- */",
        "#define WL_GOLDEN_CW_FNV_Z80    0x%08Xu" % GOLDEN_CW_FNV,
        "#define WL_GOLDEN_DEC_FNV_Z80   0x%08Xu" % GOLDEN_DEC_FNV,
        "",
        "/* ---- 重负载工作点 BG2/Zc=208（K=2080, N=10816, E=40976） ---- */",
        "#define WL_GOLDEN_CW_FNV_Z208   0x%08Xu" % GOLDEN_CW_FNV_Z208,
        "#define WL_GOLDEN_DEC_FNV_Z208  0x%08Xu" % GOLDEN_DEC_FNV_Z208,
        "",
        "#endif /* WLBENCH_LDPC_GOLDEN_H */",
        "",
    ]
    path = os.path.join(ROOT, "include", "wl_ldpc_golden.h")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out))
    return path


def main():
    nz = validate_table()
    matrix_path = emit_matrix()
    golden_path = emit_golden()
    print("BG2 %dx%d, Zc=%d, Kb=%d, nonzeros=%d, N=%d, M=%d, E=%d"
          % (ROWS, COLS, ZC, KB, nz, N, ROWS * ZC, nz * ZC))
    print("wrote %s" % os.path.relpath(matrix_path, ROOT))
    print("wrote %s" % os.path.relpath(golden_path, ROOT))
    print("golden cw=%08x dec=%08x" % (GOLDEN_CW_FNV, GOLDEN_DEC_FNV))


if __name__ == "__main__":
    main()
