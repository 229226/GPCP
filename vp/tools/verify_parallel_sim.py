#!/usr/bin/env python3
"""并行仿真度量与回归校验（读 C-VPSIM@1 的 vp_cycles.txt）。

字段来源优先级：
  1. 顶层 `key value` 行（C-VPSIM@1 新增 wall / dma_busy / bank_conflict /
     port_conflict，以及既有的 cycles / overlap_saved）；
  2. 回退 perf_ext / perf 计数段（旧账本无顶层字段：array_busy=perf 1、
     dma_busy=perf 14、bank_conflict=perf 12）。port_conflict 无旧索引，回退 0。

指标：
  并行度        array_busy / wall
  overlap 占比  overlap_saved / wall
  完全并行上限  (array_busy + dma_busy) / wall
                即 Σ非 CPU 执行体忙时长 / 墙钟；衡量非 CPU 工作相对墙钟的倍数，
                wall→max(busy) 时该值达到上限，wall==Σbusy 时退化为 1。

判据（任一 FAIL 即整体 FAIL）：
  - cycles == wall（容差 0.5 拍）
  - 各计数非负
  - overlap_saved >= 0
  - overlap_saved <= array_busy + dma_busy（重叠量不能超过可隐藏的非 CPU 忙时长）
  - 可选阈值：array_busy/wall >= --min-array-util、overlap_saved/wall >= --min-overlap-ratio
无下沉 host 路径（array_busy==dma_busy==0）时并行度/上限显式标注 N/A，
只校验 cycles==wall 与 overlap_saved==0。

用法：
  python3 vp/tools/verify_parallel_sim.py [vp_cycles.txt]
          [--min-array-util R] [--min-overlap-ratio R] [--json]

退出码：0=PASS，1=FAIL，2=读取/解析错误。
"""
from __future__ import annotations

import argparse
import json
import os
import sys

TOP_KEYS = {
    "wall",
    "cycles",
    "array_busy",
    "dma_busy",
    "overlap_saved",
    "bank_conflict",
    "port_conflict",
}

# 旧账本回退索引，与 gpcp_vp.h PerfIdx / vp_config.h 一致
PERF_ARRAY_BUSY = 1
PERF_SPAD_BANK_CONFLICT = 12
PERF_DMA_BUSY = 14

TOL = 0.5  # 计数按整拍舍入，比较容差


def load_cycles(path: str) -> tuple[dict[str, float], dict[int, float], dict[int, float]]:
    """返回 (顶层键值, perf, perf_ext)。"""
    tops: dict[str, float] = {}
    perf: dict[int, float] = {}
    perf_ext: dict[int, float] = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            p = line.split()
            if not p or p[0].startswith("#"):
                continue
            try:
                if p[0] in TOP_KEYS and len(p) >= 2:
                    tops[p[0]] = float(p[1])
                elif p[0] == "perf" and len(p) >= 3:
                    perf[int(p[1])] = float(p[2])
                elif p[0] == "perf_ext" and len(p) >= 3:
                    perf_ext[int(p[1])] = float(p[2])
            except ValueError:
                # 单行坏数据不应拖垮整份账本，跳过继续
                continue
    return tops, perf, perf_ext


def resolve(
    name: str, perf_idx: int | None,
    tops: dict[str, float], ext: dict[int, float],
) -> tuple[float, str]:
    """按 顶层 > perf_ext > perf 优先级取值，返回 (值, 来源)。"""
    if name in tops:
        return tops[name], "top"
    if perf_idx is not None and perf_idx in ext:
        return ext[perf_idx], "perf"
    return 0.0, "default"


def ratio(num: float, den: float) -> float | None:
    return (num / den) if den > 0 else None


def pct(x: float | None) -> str:
    return "N/A" if x is None else f"{100.0 * x:.2f}%"


def fmt(x: float) -> str:
    return f"{x:,.0f}"


def main() -> int:
    ap = argparse.ArgumentParser(description="并行仿真度量与回归校验（C-VPSIM@1）")
    ap.add_argument("cycles_file", nargs="?", default=None,
                    help="vp_cycles.txt 路径（缺省自动探测 build/cgra-vp/vp_cycles.txt）")
    ap.add_argument("--min-array-util", type=float, default=0.0,
                    help="并行度阈值：array_busy/wall 下限（默认 0，仅报告不改判）")
    ap.add_argument("--min-overlap-ratio", type=float, default=0.0,
                    help="overlap/wall 阈值下限（默认 0，仅报告不改判）")
    ap.add_argument("--json", action="store_true", help="输出 JSON 摘要")
    args = ap.parse_args()

    path = args.cycles_file
    if not path:
        for cand in ("vp/build/cgra-vp/vp_cycles.txt", "build/cgra-vp/vp_cycles.txt"):
            if os.path.isfile(cand):
                path = cand
                break
    if not path or not os.path.isfile(path):
        print(f"[ERROR] 找不到 vp_cycles 文件：{path or '(未指定且未探测到默认路径)'}",
              file=sys.stderr)
        return 2

    try:
        tops, perf, perf_ext = load_cycles(path)
    except OSError as e:
        print(f"[ERROR] 读取失败：{e}", file=sys.stderr)
        return 2

    ext = dict(perf)
    ext.update(perf_ext)  # perf_ext 为全量真值，覆盖兼容段

    wall, src_wall = resolve("wall", None, tops, ext)
    cycles, src_cycles = resolve("cycles", None, tops, ext)
    array_busy, src_arr = resolve("array_busy", PERF_ARRAY_BUSY, tops, ext)
    dma_busy, src_dma = resolve("dma_busy", PERF_DMA_BUSY, tops, ext)
    overlap, src_ov = resolve("overlap_saved", None, tops, ext)
    bank, src_bank = resolve("bank_conflict", PERF_SPAD_BANK_CONFLICT, tops, ext)
    port, src_port = resolve("port_conflict", None, tops, ext)

    # cycles 是 wall 的别名；若账本只有其中一个则互填，避免误判
    if "wall" not in tops and "cycles" in tops:
        wall = cycles
    if "cycles" not in tops and "wall" in tops:
        cycles = wall

    sum_busy = array_busy + dma_busy
    array_util = ratio(array_busy, wall)
    overlap_ratio = ratio(overlap, wall)
    parallel_ceiling = ratio(sum_busy, wall)

    checks: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str) -> None:
        checks.append((name, ok, detail))

    check("cycles == wall", abs(cycles - wall) <= TOL,
          f"cycles={fmt(cycles)} wall={fmt(wall)} Δ={cycles - wall:+.0f}")
    neg = [n for n, v in (("wall", wall), ("array_busy", array_busy),
                          ("dma_busy", dma_busy), ("overlap_saved", overlap),
                          ("bank_conflict", bank), ("port_conflict", port)) if v < 0]
    check("所有计数非负", not neg, "负值字段: " + (", ".join(neg) if neg else "无"))
    check("overlap_saved >= 0", overlap >= -TOL, f"overlap_saved={fmt(overlap)}")
    check("overlap_saved <= array_busy + dma_busy", overlap <= sum_busy + TOL,
          f"overlap={fmt(overlap)} Σbusy={fmt(sum_busy)}")

    host_path = sum_busy <= TOL
    if host_path:
        check("host 路径 overlap_saved == 0", abs(overlap) <= TOL,
              f"overlap_saved={fmt(overlap)}（无下沉，应无重叠）")
    else:
        check(f"并行度 array_busy/wall >= {args.min_array_util:g}",
              array_util is not None and array_util >= args.min_array_util - 1e-12,
              f"{pct(array_util)}")
        check(f"overlap/wall >= {args.min_overlap_ratio:g}",
              overlap_ratio is not None and overlap_ratio >= args.min_overlap_ratio - 1e-12,
              f"{pct(overlap_ratio)}")

    passed = all(ok for _, ok, _ in checks)

    if args.json:
        print(json.dumps({
            "file": path,
            "fields": {
                "wall": wall, "cycles": cycles, "array_busy": array_busy,
                "dma_busy": dma_busy, "overlap_saved": overlap,
                "bank_conflict": bank, "port_conflict": port,
            },
            "sources": {
                "wall": src_wall, "cycles": src_cycles, "array_busy": src_arr,
                "dma_busy": src_dma, "overlap_saved": src_ov,
                "bank_conflict": src_bank, "port_conflict": src_port,
            },
            "metrics": {
                "array_util": array_util,
                "overlap_ratio": overlap_ratio,
                "parallel_ceiling": parallel_ceiling,
                "host_path": host_path,
            },
            "checks": [{"name": n, "pass": ok, "detail": d} for n, ok, d in checks],
            "verdict": "PASS" if passed else "FAIL",
        }, ensure_ascii=False, indent=2))
        return 0 if passed else 1

    print("并行仿真度量报告（C-VPSIM@1）")
    print("=" * 56)
    print(f"输入文件        {path}")
    print(f"字段来源        wall={src_wall} cycles={src_cycles} array_busy={src_arr} "
          f"dma_busy={src_dma} overlap={src_ov} bank={src_bank} port={src_port}")
    print()
    print("字段")
    print(f"  wall            {fmt(wall)}")
    print(f"  cycles          {fmt(cycles)}")
    print(f"  array_busy      {fmt(array_busy)}")
    print(f"  dma_busy        {fmt(dma_busy)}")
    print(f"  overlap_saved   {fmt(overlap)}")
    print(f"  bank_conflict   {fmt(bank)}")
    print(f"  port_conflict   {fmt(port)}")
    print()
    print("指标")
    print(f"  Σbusy(array+dma)         {fmt(sum_busy)}")
    print(f"  并行度 array_busy/wall    {pct(array_util)}")
    print(f"  overlap/wall             {pct(overlap_ratio)}")
    print(f"  完全并行上限 Σbusy/wall   "
          f"{'N/A' if parallel_ceiling is None else f'{parallel_ceiling:.4f}x'}")
    print()
    print("判据")
    for name, ok, detail in checks:
        print(f"  [{'PASS' if ok else 'FAIL'}] {name}  ({detail})")
    print()
    print(f"结论            {'PASS' if passed else 'FAIL'}")
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())