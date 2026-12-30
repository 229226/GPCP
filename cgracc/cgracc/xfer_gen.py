"""搬运表代码生成（S1.2 / CB-01·CB-02）：把 `xfer.XferPlan` 变成可直接 include 的 C 表。

`cgracc.layout` 生成的是**布局变体 kernel**；本模块生成的是**搬运 lane 表 + 参数宏**：

- `lane_entries(plan)`：把 `XferPlan.lane_off/lane_dst` 编码成 HAL 的 64-bit lane 表项
  ``(dst_off << 48) | src_off``（与 `wl_tiled_fft256.c` 原手写表逐项一致）；
- `hal_args(plan)`：映射到 ``cgracc_target_gather_setup_tab(base, 0, tiles, lanes, tstep,
  0, 128, 0, tab, n)`` 的 ``tiles/lanes/tstep/n`` 与 run 的 ``ctrl``
  （降级 ``single`` 的 plan 没有 lane 表，直接报错）；
- `emit_inc(specs)`：生成带 ``#ifndef`` 保护的 C 头（参数宏 + ``static const uint64_t`` 表）；
  驱动直接 ``#include`` 生成物，不再手写数值表；
- CLI：``python3 -m cgracc.xfer_gen --out wlbench_cgra/core/wl_fft256_xfer_gen.inc``。

首例（S1.2）：FFT256 **stage2 数据 spair**（8 lane × 8 beat）与 **stage3 gather/scatter
tburst**（16 lane × 8 beat）—— 两者的表与参数由 `xfer.plan_pairs(fft256_stage2_pairs /
fft256_stage3_pairs)` 规划得到，生成的表与手写逐项一致（`tests/test_xfer_gen.py`）。
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
from typing import List, Sequence

from .xfer import (XferPlan, fft256_stage2_pairs, fft256_stage3_pairs,
                   plan_pairs)


@dataclass(frozen=True)
class PlanSpec:
    """一条搬运计划的生成命名：宏前缀 ``{prefix}_*`` + C 表名 ``table``。"""

    prefix: str
    table: str
    plan: XferPlan
    title: str = ""


def lane_entries(plan: XferPlan) -> tuple[int, ...]:
    """`XferPlan` → HAL lane 表项（64-bit）：``(dst_off << 48) | src_off``。"""
    if plan.mode not in ("spair", "tburst"):
        raise ValueError(f"{plan.mode} 模式没有 lane 表（只有 spair/tburst 可由表描述）")
    if len(plan.lane_off) != len(plan.lane_dst):
        raise ValueError("lane_off / lane_dst 长度不一致")
    return tuple(((int(d) & 0xFFFF) << 48) | (int(o) & 0xFFFFFFFF)
                 for o, d in zip(plan.lane_off, plan.lane_dst))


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


def fft256_specs() -> List[PlanSpec]:
    """首例：FFT256 stage2 数据 spair + stage3 tburst（来自 xfer 规划器）。"""
    s2 = plan_pairs(fft256_stage2_pairs(), "gather")
    s3 = plan_pairs(fft256_stage3_pairs(), "gather")
    return [
        PlanSpec("WL_FFT256_S2_SPAIR", "wl_fft256_s2_spair_tab", s2,
                 "stage2 数据 spair（8 lane × 8 beat）"),
        PlanSpec("WL_FFT256_S3_TBURST", "wl_fft256_s3_tburst_tab", s3,
                 "stage3 gather/scatter tburst（16 lane × 8 beat）"),
    ]


def _guard_for(path: str | Path) -> str:
    stem = "".join(c if c.isalnum() else "_" for c in Path(path).stem).upper()
    return f"CGRA_{stem}_INC"


def emit_inc(specs: Sequence[PlanSpec], *, guard: str,
             source: str = "") -> str:
    """生成 C 头文本：每条计划一组 ``{prefix}_{CTRL,TILES,LANES,TSTEP,N}`` 宏 + const 表。"""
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
    for spec in specs:
        p = spec.plan
        a = hal_args(p)
        entries = lane_entries(p)
        hdr = f"/* {spec.prefix}"
        if spec.title:
            hdr += f" — {spec.title}"
        hdr += f": mode={p.mode} lanes={p.lanes} beats={p.beats} ctrl=0x{p.ctrl:X} */"
        lines.append(hdr)
        lines.append(f"#define {spec.prefix}_CTRL 0x{a['ctrl']:X}u")
        lines.append(f"#define {spec.prefix}_TILES {a['tiles']}u")
        lines.append(f"#define {spec.prefix}_LANES {a['lanes']}u")
        lines.append(f"#define {spec.prefix}_TSTEP {a['tstep']}u")
        lines.append(f"#define {spec.prefix}_N {a['n']}u")
        lines.append(f"static const uint64_t {spec.table}[{a['n']}] = {{")
        for i, e in enumerate(entries):
            lines.append(f"    0x{e:016x}ull,   /* lane {i}: "
                         f"off={int(p.lane_off[i])} dst={int(p.lane_dst[i])} */")
        lines.append("};")
        lines.append("")
    lines.append(f"#endif /* {guard} */")
    return "\n".join(lines) + "\n"


def generate_text(specs: Sequence[PlanSpec] | None = None,
                  guard: str = "CGRA_WL_FFT256_XFER_GEN_INC",
                  source: str = "") -> str:
    specs = list(specs) if specs is not None else fft256_specs()
    if not source and specs and specs[0].prefix.startswith("WL_FFT256_"):
        source = "xfer.plan_pairs(fft256_stage2_pairs / fft256_stage3_pairs)"
    return emit_inc(specs, guard=guard, source=source)


def generate_file(out_path: str, specs: Sequence[PlanSpec] | None = None,
                  source: str = "") -> int:
    text = generate_text(specs, guard=_guard_for(out_path),
                         source=source)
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
    print(f"[cgracc.xfer_gen] FFT256 stage2 spair + stage3 tburst ({n} 行) → {a.out}")
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
