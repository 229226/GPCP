"""FFT4096 多 level 搬运规划（编译器优先 C4a/C4b，CB-06 分支）。

把 `wl_tiled_fft4096.c` 里手写的 `fft4096_lanes(M)` + 每 level 的 shape/CTRL
常量，改为由通用访问描述经 `cgracc.xfer.plan_pairs` 自动规划并生成：

- L0/L1/L2：固定 j、tile u 的 8B 对在 RAM 中随 u 连续 → **spair**
  （8 lanes × tiles beats，lane_off = 2*M*j words）；
- L3：每 tile = 连续 8 复数（16 words = 64B）→ **tburst**
  （16 lanes × 8 beats，lane_off = 16*u words）；
- W（L0/L1/L2）：wr/wi 两行各 8 lane 单拍，由 level spec 生成（本版不 burst 化）。

生成器与布局变体（`cgracc.layout`）解耦：本模块只产出访问计划与 lane 表；
kernel 的 SPAD 布局映射由 `cgracc.layout` 生成 `wl_tslice_fft8_b1` /
`wl_tslice_fft8_tw_b3` 变体，二者共同满足 `PairAccess` 的 bank0/bank1 契约。

生成物：`wlbench_cgra/core/wl_fft4096_xfer_gen.inc`（勿手改）。

用法::

    python3 -m cgracc.fft4096_xfer --out wlbench_cgra/core/wl_fft4096_xfer_gen.inc
    python3 -m cgracc.fft4096_xfer --check
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from typing import Dict, List, Sequence, Tuple

from .xfer import DEFAULT_COST, PairAccess, XferPlan, plan_pairs

N_FFT = 4096
RADIX = 8
N_LEVELS = 4


@dataclass(frozen=True)
class LevelSpec:
    """radix-8 DIF 单级参数（L = 本级子 DFT 长度，M = L/8）。"""

    level: int
    L: int
    M: int
    groups: int
    tiles: int
    t0_step: int = 16

    @property
    def is_tburst(self) -> bool:
        return self.level == N_LEVELS - 1


def level_specs(n: int = N_FFT, radix: int = RADIX) -> Tuple[LevelSpec, ...]:
    """从 (N, radix) 推导各级 spec（N = radix^L 时恰好 L 级）。"""
    out: List[LevelSpec] = []
    lvl, L = 0, n
    while L >= radix:
        M = L // radix
        out.append(LevelSpec(lvl, L, M, n // L, 8 if lvl == 2 else 16))
        L = M
        lvl += 1
    if len(out) != N_LEVELS:
        raise ValueError(f"unsupported N={n} radix={radix}: {len(out)} levels")
    return tuple(out)


LEVELS: Tuple[LevelSpec, ...] = level_specs()
# tw 表 W-spair 区（word 基址，由 wlbench_cgra/tools/gen_fft4096_tw.py 追加）
XPAIR_W_BASE: Dict[int, int] = {0: 32768, 1: 40960, 2: 41984}
CTRL_SPAIR = 0x82000


def level_pairs(spec: LevelSpec) -> List[PairAccess]:
    """一个批次的 8B 复合元素访问表（ram_word 相对本批 SRC 的 word 偏移）。

    L0-L2: 固定 j、tile u → ram_word = 2*(j*M + u)（u 连续 ⇒ 8B/beat 连续）；
    L3   : tile u 的 8 个复数连续 → ram_word = 16*u + 2*j。
    """
    if spec.is_tburst:
        return [PairAccess(ram_word=16 * u + 2 * j, tile=u, word=j)
                for u in range(spec.tiles) for j in range(RADIX)]
    return [PairAccess(ram_word=2 * (j * spec.M + u), tile=u, word=j)
            for j in range(RADIX) for u in range(spec.tiles)]


def level_plan(spec: LevelSpec) -> XferPlan:
    """用通用规划器枚举 single/tburst/spair，并断言选到预期的最优模式。"""
    plan = plan_pairs(level_pairs(spec), "gather", DEFAULT_COST)
    want = "tburst" if spec.is_tburst else "spair"
    if plan.mode != want:
        raise AssertionError(f"level {spec.level}: planner chose {plan.mode}, want {want}")
    return plan


def w_lane_entries(spec: LevelSpec) -> List[int]:
    """W-spair lane 0..7：lane m 读 [m][t] (wr,wi) 8B 对（src=m*2M），
    写 bank0 word m（wr）+ bank1 word m（wi），kernel 走 b3 布局（W@8..15/72..79）。"""
    return [((8 + m) << 48) | (2 * m * spec.M) for m in range(RADIX)]


def _emit_entries(entries: Sequence[int], per_line: int = 4) -> str:
    lines = []
    for i in range(0, len(entries), per_line):
        chunk = ", ".join(f"0x{e:016x}ULL" for e in entries[i:i + per_line])
        lines.append("    " + chunk + ("," if i + per_line < len(entries) else ""))
    return "\n".join(lines)


_HEAD = """/* 生成物：cgracc.fft4096_xfer 从 LevelSpec 自动生成，勿手改。
 * 重生成：
 *   python3 -m cgracc.fft4096_xfer --out wlbench_cgra/core/wl_fft4096_xfer_gen.inc
 *
 * 每 level 的 data lane 表/形状由 cgracc.xfer.plan_pairs 规划（L0-L2 spair、
 * L3 tburst）；W 表由 level spec 生成（wr/wi 各 8 lane 单拍）。
 */

#ifndef WL_FFT4096_XFER_GEN_INC
#define WL_FFT4096_XFER_GEN_INC

#define FFT4096_XFER_NLEVEL 4


typedef struct {
    unsigned          lanes;      /* 每 run lane 数（data） */
    unsigned          tiles;      /* tile 数 = beats（spair）/ shine */
    unsigned          tstep;      /* spair 0；tburst = beats */
    unsigned          ctrl;       /* CTRL[13]|SPAIR/TBURST */
    const uint64_t   *data_tab;
    unsigned          w_lanes;
    unsigned          w_tiles;
    unsigned          w_tstep;
    unsigned          w_ctrl;     /* W 的 CTRL（spair）或 0（旧单拍） */
    unsigned          w_base;     /* W-spair 区起始 word（tw 表内） */
    const uint64_t   *w_tab;      /* NULL = 本 level 无 W */
} fft4096_xfer_desc_t;
"""


def generate_text() -> str:
    parts: List[str] = [_HEAD.rstrip("\n")]
    descs: List[Tuple[LevelSpec, XferPlan]] = []
    for spec in LEVELS:
        plan = level_plan(spec)
        data_entries = [((plan.lane_dst[i] << 48) | plan.lane_off[i])
                        for i in range(plan.lanes)]
        parts.append(f"\n/* L{spec.level}: L={spec.L} M={spec.M} groups={spec.groups} "
                     f"tiles={spec.tiles} → {plan.mode} {plan.lanes} lanes × {plan.beats} beats */")
        parts.append(f"static const uint64_t fft4096_xfer_data_l{spec.level}[{len(data_entries)}] = {{")
        parts.append(_emit_entries(data_entries))
        parts.append("};")
        if spec.level < 3:
            wentries = w_lane_entries(spec)
            parts.append(f"static const uint64_t fft4096_xfer_w_l{spec.level}[{len(wentries)}] = {{")
            parts.append(_emit_entries(wentries))
            parts.append("};")
        descs.append((spec, plan))
    parts.append("\nstatic const fft4096_xfer_desc_t fft4096_xfer_desc[FFT4096_XFER_NLEVEL] = {")
    for spec, plan in descs:
        w_tab = f"fft4096_xfer_w_l{spec.level}" if spec.level < 3 else "0"
        wt = spec.tiles if spec.level < 3 else 0
        wl = RADIX if spec.level < 3 else 0
        wctrl = CTRL_SPAIR if spec.level < 3 else 0
        wbase = XPAIR_W_BASE.get(spec.level, 0)
        parts.append(f"    {{ {plan.lanes}u, {plan.tiles}u, {plan.tstep}u, 0x{plan.ctrl:05x}u, "
                     f"fft4096_xfer_data_l{spec.level}, {wl}u, {wt}u, 0u, 0x{wctrl:05x}u, {wbase}u, {w_tab} }},")
    parts.append("};\n")
    parts.append("#endif /* WL_FFT4096_XFER_GEN_INC */")
    return "\n".join(parts) + "\n"


def generate_file(out_path: str) -> int:
    from pathlib import Path
    text = generate_text()
    p = Path(out_path)
    if str(p.parent) not in ("", "."):
        p.parent.mkdir(parents=True, exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(text.splitlines())


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default="", help="生成物路径（C 头）")
    ap.add_argument("--check", action="store_true", help="只打印计划摘要不写文件")
    a = ap.parse_args(argv)
    if a.check or not a.out:
        for spec in LEVELS:
            plan = level_plan(spec)
            print(f"L{spec.level}: {plan.mode} {plan.lanes} lanes × {plan.beats} beats "
                  f"ctrl=0x{plan.ctrl:X} pred={plan.pred_cycles:.0f} 拍/批 "
                  f"lane_off={plan.lane_off[:4]}...")
        return 0
    n = generate_file(a.out)
    print(f"[cgracc.fft4096_xfer] {N_FFT} / {N_LEVELS} levels → {a.out} ({n} 行)")
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
