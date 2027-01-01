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
    lines += emit_llr()
    lines.append("#endif")
    out = Path(os.environ.get("TURBO_OUT", str(Path(__file__).resolve().parents[1] / "core" / "wl_tslice_turbo.inc")))
    out.write_text("\n".join(lines) + "\n")
    print("wrote %s (%d lines, STEPS=%d, span=%d words, +llr)" % (
        out, len(lines) + 1, STEPS, 10 * STEPS))


# ---- C13：LLR 批处理核 ----
# tburst 8B beat 的物理布局：每 beat 低字 → bank0 word(dstb+b)、高字 → bank1 同
# word；逻辑字：bank0 word w → w，bank1 word w → 64+w（每 tile 128 字 = 2×64）。
#   alpha (dstb=0)  : 行 j 的 4 beat 占 word 4j+m：状态 2m @ 4j+m，2m+1 @ 64+4j+m
#   beta  (dstb=16) : 行 i 的 4 beat 占 16+4i+m（i=3-j 镜像），同 pair 映射
#   sys/apr/par     : dstb=32/36/40，窗口单元 c=KODD+j（偶 c→bank0，奇 c→bank1）
#   post  (dstb=44) : 槽 j → j 偶 @ 44+j//2，奇 @ 64+44+j//2
# 搬运表由 `python3 -m cgracc.turbo_llr_xfer --emit-inc` 生成
# （wlbench_cgra/core/wl_turbo_llr_xfer_gen.inc）。
LLR_K = 2
LLR_ALPHA_W = 0
LLR_BETA_W = 8
LLR_SYS_W = 16
LLR_APR_W = 18
LLR_PAR_W = 20
LLR_POST_W = 22
LLR_KODD = 1
LLR_SPAN = 87


def _c_idx(dstb: int, c: int) -> int:
    """tburst 32-bit 单元 c 的逻辑地址：偶 c → bank0 word(dstb+c//2)，奇 → bank1。"""
    return dstb + (c >> 1) + (64 if (c & 1) else 0)


def emit_llr() -> list:
    lines = [
        "",
        "/* ---- C13：wl_tslice_turbo_llr —— LLR 批处理核（bwd 全部完成后一次跑）。",
        " * 每 tile 处理 %d 个独立 k：post = b1-b0（max-log-MAP 主路径，k>=3；" % LLR_K,
        " * k<3 的 DEAD 特判路径留 CPU）。布局（tburst 8B beat = bank0/bank1 同 word）：",
        " *   alpha word 0..7  ：行 j @ 4j+m，状态 2m→bank0、2m+1→bank1（+64）",
        " *   beta  word 8..15 ：行 i=1-j 镜像，同 pair 映射",
        " *   sys/apr/par word 16/18/20：窗口单元 c=KODD+j（偶→bank0，奇→bank1）",
        " *   post  word 22：槽 j → 偶 @ 22+j//2，奇 @ 64+22+j//2",
        " * ext = clamp(post - sap)、hard = post > 0 由 CPU 完成（post 缓冲按",
        " * (tile,j) 槽位 scatter 回 RAM，映射表见 wl_turbo_llr_xfer_gen.inc）。",
        " */",
        "#define WL_TURBO_LLR_SPAN %d" % LLR_SPAN,
        "",
        "void wl_tslice_turbo_llr(int32_t *data)",
        "{",
    ]
    for j in range(LLR_K):
        i = LLR_K - 1 - j            # beta 区行序（镜像）
        lines.append("    { /* j=%d：alpha@%d beta@%d（镜像 i=%d）*/"
                     % (j, LLR_ALPHA_W + 4 * j, LLR_BETA_W + 4 * i, i))
        for s in range(8):
            idx = LLR_ALPHA_W + 4 * j + (s >> 1) + (64 if (s & 1) else 0)
            lines.append("        int32_t a%d = data[%d];" % (s, idx))
        for s in range(8):
            idx = LLR_BETA_W + 4 * i + (s >> 1) + (64 if (s & 1) else 0)
            lines.append("        int32_t b%d = data[%d];" % (s, idx))
        cs = LLR_KODD + j
        lines.append("        int32_t sap = data[%d] + data[%d];"
                     % (_c_idx(LLR_SYS_W, cs), _c_idx(LLR_APR_W, cs)))
        lines.append("        int32_t pk = data[%d];" % _c_idx(LLR_PAR_W, cs))
        # max-of-sums 逐层临时变量（三目 max → cgracc OP_MAX = 真值 max）
        groups = (
            ("m00", ((0, 0), (1, 4), (6, 7), (7, 3))),
            ("m11", ((0, 4), (1, 0), (6, 3), (7, 7))),
            ("m01", ((2, 5), (3, 1), (4, 2), (5, 6))),
            ("m10", ((2, 1), (3, 5), (4, 6), (5, 2))),
        )
        for g, edges in groups:
            for ei, (ai, bi) in enumerate(edges):
                lines.append("        int32_t %s_%d = a%d + b%d;" % (g, ei, ai, bi))
            lines.append("        int32_t %s_x = %s_0 > %s_1 ? %s_0 : %s_1;" % (g, g, g, g, g))
            lines.append("        int32_t %s_y = %s_2 > %s_3 ? %s_2 : %s_3;" % (g, g, g, g, g))
            lines.append("        int32_t %s = %s_x > %s_y ? %s_x : %s_y;" % (g, g, g, g, g))
        lines.append("        int32_t b0v = (m00 - pk > m01 + pk ? m00 - pk : m01 + pk) - sap;")
        lines.append("        int32_t b1v = (m10 - pk > m11 + pk ? m10 - pk : m11 + pk) + sap;")
        lines.append("        data[%d] = b1v - b0v;" % _c_idx(LLR_POST_W, j))
        lines.append("    }")
    lines.append("}")
    lines.append("")
    return lines


if __name__ == "__main__":
    main()
