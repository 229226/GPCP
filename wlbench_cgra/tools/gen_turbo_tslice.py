#!/usr/bin/env python3
"""P4.2b：生成 LTE Turbo max-log-MAP 前向/后向 tiled 切片核。

每 tile 独立处理 8 状态 RSC 的递推（16 tile 广播同一份微码，tile0 有效）：
  data[0..7]        = 初始 alpha[0..7]（fwd）或 beta[0..7]（bwd）
  data[8..8+2*S-1]  = S 步的 (sap=sys+apr, par)，按 k 递增顺序
  data[8+2*S ..]    = 输出 alpha[k0+1..k0+S][0..7]（fwd）
                      或 beta[k0+S-1..k0][0..7]（bwd，按 k 递增排布）

RSC 8 状态（ak = u ^ a2 ^ a3；ns = (ak<<2)|(a1<<1)|a2；
pk = ak ^ a1 ^ a3），每个 ns 恰有 2 个前驱 (s,u,p)。
分支度量 g = (u ? sap : -sap) + (p ? par : -par)；
递推 out[ns] = max(alpha[s0] + g0, alpha[s1] + g1)。
TURBO_NEG=-(1<<28) 加 g 不溢出，max 自然保持 -inf 语义，无需分支。
"""
from __future__ import annotations

from pathlib import Path

STEPS = 3
CUR_BASE = 8 + 2 * STEPS
OUT_BASE = CUR_BASE + 8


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


def term(s: str, u: int, p: int) -> str:
    a = "sap" if u else "-sap"
    b = "par" if p else "-par"
    return "%s + (%s) + (%s)" % (s, a, b)


def emit_body(pred, succ, bwd: bool) -> list[str]:
    lines = []
    for t in range(STEPS):
        # bwd 按 k 递减递推：先处理 step STEPS-1，output 写 k0+STEPS-1
        step = (STEPS - 1 - t) if bwd else t
        out_idx = step if bwd else t
        lines.append("    { /* step %d */" % step)
        lines.append("        int32_t sap = data[%d];" % (8 + 2 * step))
        lines.append("        int32_t par = data[%d];" % (9 + 2 * step))
        lines.append("        int32_t v0, v1;")
        for ns in range(8):
            # 前向：out[ns] 从 pred[ns] 的两条入边取 max；
            # 后向：out[s] 从 succ[s] 的两条出边取 max（索引是后继 ns）。
            (x0, u0, p0), (x1, u1, p1) = (succ if bwd else pred)[ns]
            lines.append("        v0 = %s;" % term("a%d" % x0, u0, p0))
            lines.append("        v1 = %s;" % term("a%d" % x1, u1, p1))
            lines.append("        n%d = v0 > v1 ? v0 : v1;" % ns)
        for ns in range(8):
            lines.append("        data[%d] = n%d;" % (OUT_BASE + 8 * out_idx + ns, ns))
        for ns in range(8):
            lines.append("        a%d = n%d;" % (ns, ns))
        lines.append("    }")
    return lines


def main():
    pred, succ = preds()
    lines = [
        "/* 由 wlbench_cgra/tools/gen_turbo_tslice.py 生成，勿手改。",
        " * P4.2b：LTE Turbo 8 状态 max-log-MAP 前向/后向递推切片核，%d 步/调用。" % STEPS,
        " * SPAD：data[0..7]=初值，data[8..%d]=%d 步 (sap,par)，"
        "data[%d..%d]=输出历史。" % (7 + 2 * STEPS, STEPS, CUR_BASE, OUT_BASE + 8 * STEPS - 1),
        " */",
        "#ifndef WL_TSLICE_TURBO_H",
        "#define WL_TSLICE_TURBO_H",
        "#define WL_TURBO_TSLICE_STEPS %d" % STEPS,
        "#define WL_TURBO_TSLICE_CUR_BASE %d" % CUR_BASE,
        "#define WL_TURBO_TSLICE_OUT_BASE %d" % OUT_BASE,
        "",
    ]
    for name, bwd in (("wl_tslice_turbo_fwd", False), ("wl_tslice_turbo_bwd", True)):
        lines.append("void %s(int32_t *data)" % name)
        lines.append("{")
        lines.append("    int32_t %s;" % ", ".join("a%d" % i for i in range(8)))
        lines.append("    int32_t %s;" % ", ".join("n%d" % i for i in range(8)))
        for i in range(8):
            lines.append("    a%d = data[%d];" % (i, i))
        lines += emit_body(pred, succ, bwd)
        lines.append("}")
        lines.append("")
    lines.append("#endif")
    out = Path(__file__).resolve().parents[1] / "core" / "wl_tslice_turbo.inc"
    out.write_text("\n".join(lines) + "\n")
    print("wrote %s (%d lines, STEPS=%d)" % (out, len(lines) + 1, STEPS))


if __name__ == "__main__":
    main()
