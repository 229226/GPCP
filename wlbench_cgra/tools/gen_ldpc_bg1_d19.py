#!/usr/bin/env python3
"""Generate wlbench_cgra/core/wl_tslice_d19.inc (BG1/Zc=80 deg19 two-phase kernels).

5 blocks of 4 edges (last block padded with one identity edge) in single-bank
SPAD layout, block i base B = 11*i:
  data[B+0..3] = x_raw (post after clamp)
  data[B+4..7] = msg -> a=|x| (stats) -> m (apply output)
  data[B+8..10]= min1, min2, sign
Global stats always live in block0's stats slots (data[8..10]); merges chain
b4 into b0 so every apply kernel reads data[8..10].
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "core" / "wl_tslice_d19.inc"

ST = []
for i in range(5):
    B = 11 * i
    lines = [f"void wl_tslice_d19st{i}(int32_t *data)",
             "{",
             "    int32_t min1 = 0x7fffffff, min2 = 0x7fffffff, sm = 0;",
             "    int32_t x, n_, a;"]
    for j in range(4):
        p = B + j
        m = B + 4 + j
        lines += [
            f"    x = data[{p}] - data[{m}];",
            f"    data[{p}] = x;",
            "    n_ = x >> 31;",
            "    a = (x + n_) ^ n_;",
            "    if (a > 32000) a = 32000;",
            f"    data[{m}] = a;",
            "    sm ^= n_;",
            "    if (a < min1) { min2 = min1; min1 = a; }",
            "    else if (a < min2) min2 = a;",
        ]
    lines += [f"    data[{B+8}] = min1;",
              f"    data[{B+9}] = min2;",
              f"    data[{B+10}] = sm;",
              "}"]
    ST.append("\n".join(lines))

AP = []
for i in range(5):
    B = 11 * i
    lines = [f"void wl_tslice_d19ap{i}(int32_t *data)",
             "{",
             "    int32_t min1 = data[8], min2 = data[9], sm = data[10];",
             "    int32_t x, n_, a, out, mag, mask, m;"]
    for j in range(4):
        p = B + j
        m = B + 4 + j
        lines += [
            f"    a = data[{m}];",
            "    out = (a == min1) ? min2 : min1;",
            "    mag = out - ((out + 3) >> 2);",
            f"    x = data[{p}];",
            "    n_ = x >> 31;",
            "    mask = sm ^ n_;",
            "    m = (mag ^ mask) - mask;",
            f"    data[{p}] = x + m;",
            f"    data[{m}] = m;",
        ]
    lines += ["}"]
    AP.append("\n".join(lines))


def merge(name, b, a):
    """merge stats slots at base a(8..10) and base b(8..10) into base a."""
    return "\n".join([
        f"void wl_tslice_d19mg{name}(int32_t *data)",
        "{",
        f"    int32_t m1a = data[{a+8}], m2a = data[{a+9}], sa = data[{a+10}];",
        f"    int32_t m1b = data[{b+8}], m2b = data[{b+9}], sb = data[{b+10}];",
        "    int32_t m1, m2, ss;",
        "    if (m1a <= m1b) { m1 = m1a; m2 = (m2a < m1b) ? m2a : m1b; }",
        "    else { m1 = m1b; m2 = (m2b < m1a) ? m2b : m1a; }",
        "    ss = sa ^ sb;",
        f"    data[{a+8}] = m1; data[{a+9}] = m2; data[{a+10}] = ss;",
        "}",
    ])


MG = [
    merge("01", 11, 0),      # b0 <- merge(b0, b1)
    merge("23", 33, 22),     # b2 <- merge(b2, b3)
    merge("0123", 22, 0),    # b0 <- merge(b0, b2)
    merge("4", 44, 0),       # b0 <- merge(b0, b4)
]

HEAD = """/* wl_tslice_d19.inc —— 自动生成（tools/gen_ldpc_bg1_d19.py），勿手改。
 * BG1/Zc=80 四行 deg19 的两相位切片核（5 block x 4 edge，块 i 基址 11*i）：
 *   stats 链：d19st0..4 -> mg01 -> mg23 -> mg0123 -> mg4（全局 stats 落 block0 8..10）
 *   apply 链：d19ap0..4（都读 data[8..10] 全局 stats）
 */
"""

parts = [HEAD] + ST + AP + MG
OUT.write_text("\n\n".join(parts) + "\n", encoding="utf-8")
print(f"wrote {OUT}: {len(ST)} st + {len(AP)} ap + {len(MG)} merge kernels")
