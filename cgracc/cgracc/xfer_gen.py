"""搬运表代码生成（S1.2/S1.3 / CB-01·CB-02）：把 `xfer` 规划变成可 include 的 C 表。

`cgracc.layout` 生成的是**布局变体 kernel**；本模块生成的是**搬运 lane 表 + 参数宏**：

- `lane_entries(plan)`：把 `XferPlan.lane_off/lane_dst` 编码成 HAL 的 64-bit lane 表项
  ``(dst_off << 48) | src_off``（与 `wl_tiled_fft256.c` 原手写表逐项一致）；
- `hal_args(plan)`：映射到 ``cgracc_target_gather_setup_tab(base, 0, tiles, lanes, tstep,
  0, 128, 0, tab, n)`` 的 ``tiles/lanes/tstep/n`` 与 run 的 ``ctrl``
  （降级 ``single`` 的 plan 没有 lane 表，直接报错）；
- `TableSpec` / `LaneGroup`：一张 const 表里可拼多组 lane（如 stage1 的
  data@0..7 + W@8..15 + scatter@16..31 共用一张 32 项表、各自参数宏）；
  `encode_lanes()` 支持无 pair-plan 的布局派生表（stage1 scatter、stage2 W 常驻）；
- `emit_inc(specs)`：生成带 ``#ifndef`` 保护的 C 头；驱动直接 ``#include`` 生成物；
- CLI：``python3 -m cgracc.xfer_gen --out wlbench_cgra/core/wl_fft256_xfer_gen.inc``。

首例（S1.2/S1.3）：FFT256 默认路径的全部搬运表 ——
- `wl_fft256_s1_tab[32]`：stage1 data spair(0..7) + W spair(8..15) + scatter 单拍(16..31)；
- `wl_fft256_s2_w_tab[16]`：stage2 W 常驻单拍 gather；
- `wl_fft256_s2_spair_tab[8]`：stage2 数据 spair；
- `wl_fft256_s3_tburst_tab[16]`：stage3 gather/scatter tburst。
表值与驱动原手写实现逐项一致（`tests/test_xfer_gen.py` 锁定）。
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
from typing import List, Sequence, Tuple, Union

from .xfer import (XferPlan, fft256_stage1_data_pairs, fft256_stage1_scatter_lanes,
                   fft256_stage1_w_pairs, fft256_stage2_pairs, fft256_stage2_w_lanes,
                   fft256_stage3_pairs, plan_pairs)


@dataclass(frozen=True)
class LaneGroup:
    """一张合并表里的一组 lane：前缀 + 表内基址 + HAL 参数 + 已编码表项。"""

    prefix: str
    entries: tuple[int, ...]
    tiles: int
    lanes: int
    tstep: int
    ctrl: int
    base: int = 0


@dataclass(frozen=True)
class TableSpec:
    """一个生成的 C 表块：``static const uint64_t {table}[N]`` + 每组参数宏。"""

    table: str
    groups: tuple[LaneGroup, ...]
    title: str = ""
    macros: tuple[tuple[str, str], ...] = ()


@dataclass(frozen=True)
class PlanSpec:
    """单 plan 表的便捷写法（S1.2 兼容）：等价于一个 base=0 的单组 TableSpec。"""

    prefix: str
    table: str
    plan: XferPlan
    title: str = ""


Spec = Union[PlanSpec, TableSpec]


def encode_lane(off: int, dst: int) -> int:
    """HAL lane 表项：``(dst_off << 48) | src_off``。"""
    return ((int(dst) & 0xFFFF) << 48) | (int(off) & 0xFFFFFFFF)


def encode_lanes(pairs: Sequence[Tuple[int, int]]) -> tuple[int, ...]:
    """``[(src_off, dst_off), ...]`` → 64-bit lane 表项元组。"""
    return tuple(encode_lane(o, d) for o, d in pairs)


def lane_entries(plan: XferPlan) -> tuple[int, ...]:
    """`XferPlan` → HAL lane 表项（64-bit）：``(dst_off << 48) | src_off``。"""
    if plan.mode not in ("spair", "tburst"):
        raise ValueError(f"{plan.mode} 模式没有 lane 表（只有 spair/tburst 可由表描述）")
    if len(plan.lane_off) != len(plan.lane_dst):
        raise ValueError("lane_off / lane_dst 长度不一致")
    return tuple(encode_lane(o, d) for o, d in zip(plan.lane_off, plan.lane_dst))


def hal_args(plan: XferPlan) -> dict:
    """映射到 ``cgracc_target_gather_setup_tab`` 与 ``run_lb_mode`` 的参数。

    - ``tburst``：活跃 tile 数 = ``plan.lanes``（每 tile 一条 lane）；
    - ``spair``：活跃 tile 数 = ``plan.beats``（每 word 一条 lane、beat = tile）；
    - 两种模式的 ``lanes`` 都是 lane 表条数 = ``plan.lanes``，``tstep`` 取 ``plan.tstep``。
    """
    if plan.mode == "tburst":
        tiles = plan.lanes
    elif plan.mode == "spair":
        tiles = plan.beats
    else:
        raise ValueError(f"{plan.mode} 模式没有 lane 表参数（只有 spair/tburst 支持）")
    return {"tiles": int(tiles), "lanes": int(plan.lanes),
            "tstep": int(plan.tstep), "ctrl": int(plan.ctrl),
            "n": len(plan.lane_off)}


def _group_from_plan(prefix: str, plan: XferPlan, base: int = 0) -> LaneGroup:
    a = hal_args(plan)
    return LaneGroup(prefix=prefix, entries=lane_entries(plan), tiles=a["tiles"],
                     lanes=a["lanes"], tstep=a["tstep"], ctrl=a["ctrl"], base=base)


def plan_table(prefix: str, table: str, plan: XferPlan, title: str = "") -> TableSpec:
    """把一个 `XferPlan` 变成单组 `TableSpec`。"""
    return TableSpec(table=table, groups=(_group_from_plan(prefix, plan),), title=title)


def fft256_specs() -> List[TableSpec]:
    """FFT256 默认路径（S1SPAIR / S2SPAIR / TBURST）的全部搬运表。"""
    s1_d = plan_pairs(fft256_stage1_data_pairs(), "gather")
    s1_w = plan_pairs(fft256_stage1_w_pairs(), "gather")
    s1_tab = TableSpec(
        table="wl_fft256_s1_tab",
        groups=(
            _group_from_plan("WL_FFT256_S1_DATA", s1_d, base=0),
            _group_from_plan("WL_FFT256_S1_W", s1_w, base=8),
            LaneGroup("WL_FFT256_S1_SCATTER",
                      encode_lanes(fft256_stage1_scatter_lanes()),
                      tiles=16, lanes=16, tstep=4, ctrl=0, base=16),
        ),
        title="stage1 三搬合并表（data/W spair 8 lane×16 beat + scatter 单拍 16 lane）")
    s2_w = TableSpec(
        table="wl_fft256_s2_w_tab",
        groups=(LaneGroup("WL_FFT256_S2_W",
                          encode_lanes(fft256_stage2_w_lanes()),
                          tiles=8, lanes=16, tstep=2, ctrl=0, base=0),),
        title="stage2 W 常驻 gather（16 lane 单拍，TILES=8/TSTEP=2）")
    s2 = plan_table("WL_FFT256_S2_SPAIR", "wl_fft256_s2_spair_tab",
                    plan_pairs(fft256_stage2_pairs(), "gather"),
                    "stage2 数据 spair（8 lane × 8 beat）")
    s3 = plan_table("WL_FFT256_S3_TBURST", "wl_fft256_s3_tburst_tab",
                    plan_pairs(fft256_stage3_pairs(), "gather"),
                    "stage3 gather/scatter tburst（16 lane × 8 beat）")
    # H-06：stage1 scatter 改 tburst（16 lanes×2 beats；dstbase=8+2q 取布局 b2 的
    # 相邻 (a_q,b_q) 配对 word；lane t 源 = 4t，SRC=ws+(128q+64b)）。落在 lane 16..31。
    s1sct = TableSpec(
        table="wl_fft256_s1sct_tab",
        groups=(LaneGroup("WL_FFT256_S1SCT",
                          encode_lanes([(4 * t, 0) for t in range(16)]),
                          tiles=16, lanes=16, tstep=2, ctrl=0x102000, base=16),),
        title="stage1 scatter tburst（H-06：16 lane × 2 beat，dstbase=8+2q；布局 b2）",
        macros=(("WL_FFT256_S1SCT_DSTB0", "8u"),
                ("WL_FFT256_S1SCT_DSTB_STEP", "2u")),
    )
    return [s1_tab, s2_w, s2, s3, s1sct]


def _guard_for(path: str | Path) -> str:
    stem = "".join(c if c.isalnum() else "_" for c in Path(path).stem).upper()
    return f"CGRA_{stem}_INC"


def _table_macro(table: str) -> str:
    stem = table[:-4] if table.endswith("_tab") else table
    return stem.upper() + "_TAB_N"


def _as_table(spec: Spec) -> TableSpec:
    if isinstance(spec, TableSpec):
        return spec
    return plan_table(spec.prefix, spec.table, spec.plan, spec.title)


def emit_inc(specs: Sequence[Spec], *, guard: str, source: str = "") -> str:
    """生成 C 头文本：每个表块输出 ``{group}_{CTRL,TILES,LANES,TSTEP,N}`` 宏
    （合并表额外给 ``{prefix}_LANE_BASE``）+ ``{TABLE}_TAB_N`` + const 表。"""
    lines: List[str] = [
        "/* 生成物：cgracc.xfer_gen 由 xfer 规划自动生成搬运 lane 表与参数宏。勿手改；重生成：",
        " *   python3 -m cgracc.xfer_gen --out <此文件>",
    ]
    if source:
        lines.append(f" * 规划：{source}")
    lines.append(" */")
    lines.append(f"#ifndef {guard}")
    lines.append(f"#define {guard}")
    lines.append("")
    lines.append("#include <stdint.h>")
    lines.append("")
    for raw in specs:
        t = _as_table(raw)
        multi = len(t.groups) > 1
        total = sum(len(g.entries) for g in t.groups)
        if t.title:
            lines.append(f"/* {t.title} */")
        for g in t.groups:
            lines.append(f"#define {g.prefix}_LANE_BASE {g.base}u")
            lines.append(f"#define {g.prefix}_CTRL 0x{g.ctrl:X}u")
            lines.append(f"#define {g.prefix}_TILES {g.tiles}u")
            lines.append(f"#define {g.prefix}_LANES {g.lanes}u")
            lines.append(f"#define {g.prefix}_TSTEP {g.tstep}u")
            lines.append(f"#define {g.prefix}_N {len(g.entries)}u")
        for mname, mval in t.macros:
            lines.append(f"#define {mname} {mval}")
        lines.append(f"#define {_table_macro(t.table)} {total}u")
        lines.append(f"static const uint64_t {t.table}[{total}] = {{")
        for g in t.groups:
            if multi:
                lines.append(f"    /* {g.prefix} @ lane {g.base} */")
            for j, e in enumerate(g.entries):
                off = int(e) & 0xFFFFFFFF
                dst = (int(e) >> 48) & 0xFFFF
                tag = (f"{g.prefix}[{j}]" if multi else f"lane {j}")
                lines.append(f"    0x{int(e):016x}ull,   /* {tag}: off={off} dst={dst} */")
        lines.append("};")
        lines.append("")
    lines.append(f"#endif /* {guard} */")
    return "\n".join(lines) + "\n"


FFT256_SOURCE = "xfer.plan_pairs(fft256_stage1/2/3) + 布局派生 lane 表"


def generate_text(specs: Sequence[Spec] | None = None,
                  guard: str = "CGRA_WL_FFT256_XFER_GEN_INC",
                  source: str = "") -> str:
    if specs is None:
        specs = fft256_specs()
        source = source or FFT256_SOURCE
    return emit_inc(specs, guard=guard, source=source)


def generate_file(out_path: str, specs: Sequence[Spec] | None = None,
                  source: str = "") -> int:
    text = generate_text(specs, guard=_guard_for(out_path), source=source)
    p = Path(out_path)
    if str(p.parent) not in ("", "."):
        p.parent.mkdir(parents=True, exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(text.splitlines())


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", required=True, help="生成物路径（C 头，驱动 include）")
    a = ap.parse_args(argv)
    n = generate_file(a.out)
    print(f"[cgracc.xfer_gen] FFT256 stage1/W/stage2/stage3 搬运表 ({n} 行) → {a.out}")
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
