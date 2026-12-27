#!/usr/bin/env python3
"""P4.2b：生成 LTE Turbo max-log-MAP 前向/后向 tiled 切片核（P4.9 默认 S=10 步/调用）。

L4 布局（SPAD 数据共 10*S=80 字 + 常量 6 字 = 86 ≤ 128/tile）：
  data[0..8*S-9]      = 执行顺序历史输出 t=0..S-2，槽位 8*t（fwd: alpha[k0+1..]）
  data[8*(S-1)..8*S-1]= 初值槽（末步输出覆盖 → 正好是下一块的初值，块间自续）
  data[8*S..8*S+2S-1] = S 步 (sap=sys+apr, par)，按**执行顺序** t=0..S-1

执行顺序统一为 t=0..S-1：
  fwd: 第 t 步对应 k = k0+t，输出 alpha[k0+1+t]，host 按序读（直落表）。
  bwd: 第 t 步对应 k = t0+len-1-t（host 把度量按此顺序填，并用反转行号
       s_brev[r]=beta[N-r] 存，下载直落）；不足 S 步的短块把 pad 度量(0)放在
       t=len..S-1（最后执行），不影响前面真实步的输出（核无需知道 len）。
  RSC 8 状态：ak = u ^ a2 ^ a3；ns = (ak<<2)|(a1<<1)|a2；pk = ak^a1^a3。
  前向 out[ns] = max(a[s0]+g0, a[s1]+g1) 用 pred[ns] 入边；
  后向 out[s]  = max(a[ns0]+g0, a[ns1]+g1) 用 succ[s] 出边。
  g = (u ? sap : -sap) + (p ? par : -par)；TURBO_NEG+g 不溢出，max 保持
  -inf 语义（不可达态由 host LLR 的 DEAD 阈值跳过；旧版曾在拆包钳到 -1e9）。
"""
from __future__ import annotations

from pathlib import Path

import os
STEPS = int(os.environ.get("TURBO_STEPS", "10"))
INIT_BASE = 8 * (STEPS - 1)     # 初值槽（末步输出覆盖）
MEAS_BASE = 8 * STEPS           # 度量区
OUT_BASE = 0


def out_off(t: int) -> int:
    """第 t 步输出槽：t<S-1 在 data[8*t]；末步 t=S-1 写初值槽 data[8*(S-1)]。

    cgracc 调度不建模同址 load→store（WAR）顺序：若早步就覆盖初值槽，
    data[j]=n_j 可能被提前到 a_j=data[j] 之前（n_j 不依赖 a_j 时）。
    末步输出有 S 步递推的 SSA 依赖链，不可能被提前到初值 load 之前。
    """
    return INIT_BASE if t == STEPS - 1 else 8 * t


def rsc(state: int, u: int):
    a1 = (state >> 2) & 1
    a2 = (state >> 1) & 1
    a3 = state & 1
    ak = u ^ a2 ^ a3
    return (ak << 2) | (a1 << 1) | a2, ak ^ a1 ^ a3


def preds():
    p = [[] for _ in range(8)]   # ns -> [(s,u,pk)]（前向入边）
    q = [[] for _ in range(8)]   # s  -> [(ns,u,pk)]（后向出边）
    for s in range(8):
        for u in range(2):
            ns, pk = rsc(s, u)
            p[ns].append((s, u, pk))
            q[s].append((ns, u, pk))
    assert all(len(x) == 2 for x in p) and all(len(x) == 2 for x in q)
    return p, q


def term(src: int, u: int, p: int) -> str:
    a = "sap" if u else "-sap"
    b = "par" if p else "-par"
    return "a%d + (%s) + (%s)" % (src, a, b)


def emit_body(pred, succ, bwd: bool) -> list[str]:
    lines = []
    for t in range(STEPS):
        lines.append("    { /* t=%d */" % t)
        lines.append("        int32_t sap = data[%d];" % (MEAS_BASE + 2 * t))
        lines.append("        int32_t par = data[%d];" % (MEAS_BASE + 2 * t + 1))
        lines.append("        int32_t v0, v1;")
        for ns in range(8):
            (x0, u0, p0), (x1, u1, p1) = (succ if bwd else pred)[ns]
            lines.append("        v0 = %s;" % term(x0, u0, p0))
            lines.append("        v1 = %s;" % term(x1, u1, p1))
            lines.append("        n%d = v0 > v1 ? v0 : v1;" % ns)
        for ns in range(8):
            lines.append("        data[%d] = n%d;" % (out_off(t) + ns, ns))
        for ns in range(8):
            lines.append("        a%d = n%d;" % (ns, ns))
        lines.append("    }")
    return lines


def main():
    pred, succ = preds()
    lines = [
        "/* 由 wlbench_cgra/tools/gen_turbo_tslice.py 生成，勿手改。",
        " * P4.2b：LTE Turbo 8 状态 max-log-MAP 前向/后向递推切片核，%d 步/调用。" % STEPS,
        " * SPAD：data[0..%d]=执行顺序输出 t=0..%d；data[%d..%d]=初值（末步输出覆盖）；" % (
            8 * STEPS - 1, STEPS - 1, INIT_BASE, INIT_BASE + 7),
        " * data[%d..%d]=%d 步 (sap,par)。总 %d 字。" % (
            MEAS_BASE, MEAS_BASE + 2 * STEPS - 1, STEPS, 10 * STEPS),
        " */",
        "#ifndef WL_TSLICE_TURBO_H",
        "#define WL_TSLICE_TURBO_H",
        "#define WL_TURBO_TSLICE_STEPS %d" % STEPS,
        "#define WL_TURBO_TSLICE_MEAS_BASE %d" % MEAS_BASE,
        "#define WL_TURBO_TSLICE_OUT_BASE %d" % OUT_BASE,
        "#define WL_TURBO_TSLICE_INIT_BASE %d" % INIT_BASE,
        "#define WL_TURBO_TSLICE_SPAN %d" % (10 * STEPS),
        "",
    ]
    for name, bwd in (("wl_tslice_turbo_fwd", False), ("wl_tslice_turbo_bwd", True)):
        lines.append("void %s(int32_t *data)" % name)
        lines.append("{")
        lines.append("    int32_t %s;" % ", ".join("a%d" % i for i in range(8)))
        lines.append("    int32_t %s;" % ", ".join("n%d" % i for i in range(8)))
        for i in range(8):
            lines.append("    a%d = data[%d];" % (i, INIT_BASE + i))
        lines += emit_body(pred, succ, bwd)
        lines.append("}")
        lines.append("")
    lines.append("#endif")
    out = Path(os.environ.get("TURBO_OUT", str(Path(__file__).resolve().parents[1] / "core" / "wl_tslice_turbo.inc")))
    out.write_text("\n".join(lines) + "\n")
    print("wrote %s (%d lines, STEPS=%d, span=%d words)" % (
        out, len(lines) + 1, STEPS, 10 * STEPS))


if __name__ == "__main__":
    main()
