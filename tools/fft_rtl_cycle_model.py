#!/usr/bin/env python3
"""P2.R0 FFT RTL 周期模型（软件原型）。

把 docs/history/P2-RTL-SPEC.md §8 的分项参数化，预测 R1/R2 的 [2]+[9] 与 W1，
并给出相对 250k/160k 目标的余量。参数默认值来自 2026-12-25 的 RTL 实测
（wl_tslice_fft8 = 172 拍/16 tile；cmul16x8 = 144 拍/16 tile）与 P2-FFT-PRECHECK
的 f[0..4] 分解（非 FFT 部分 = 78k）。

用法：
    python3 tools/fft_rtl_cycle_model.py
    python3 tools/fft_rtl_cycle_model.py --json docs/history/data/P2.R0-fft-cycle-model.json \
                                        --md docs/history/reports/P2.R0-fft-cycle-model.md
    python3 tools/fft_rtl_cycle_model.py --symbols 29 --r1-target 250000 --r2-target 160000
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# ---------------------------------------------------------------- 默认参数
DEFAULTS = {
    # 阵列内核（16 tile 并行 = 2 符号，故每符号折半）
    "fft8_cycles": 172,     # wl_tslice_fft8，16 tile / 调用（2 符号）
    "cmul8_cycles": 144,    # wl_tslice_cmul16x8 目标（P2.0 原型 129 行 ≈144 拍）
    "bfp8_cycles": 40,      # FFT_BFP 目标 ≤40 拍/16 tile
    "scale8_cycles": 40,    # FFT_SCALE 目标 ≤40 拍/16 tile
    # 搬运（128 字/符号 = 64 个 64-bit beat，1 beat/拍）
    "gather_beats": 64,
    "scatter_beats": 64,
    "beat_cycles": 1,
    # 调度
    "sched_cycles": 20,     # FFT 描述符每符号内部调度/同步
    # 工作点
    "symbols": 29,          # TX+RX 一轮链的 64 点 FFT 数
    "non_fft_cycles": 78000,  # [2]+[9] 中 CP/卷积/其他（P2-FFT-PRECHECK 差额）
    # R1 额外主机成本（R2 假定输入直通/输出直通后可省）
    "r1_host_in_per_sym": 1000,   # double→int 128 点 × ~8 拍
    "r1_host_out_per_sym": 1000,  # int→double 128 点 × ~8 拍
    "r1_stage_launch": 128,       # 4 段 × 32 拍 run 启动
    # 保守系数（相对"理想"）
    "r1_factor": 1.60,
    "r2_factor": 1.75,
    # 目标
    "r1_target": 250000,
    "r2_target": 160000,
    "baseline_fft": 347069,
    "w1_baseline": 1102257,
}


def build_rows(p: dict) -> list[tuple[str, int, str]]:
    """返回 (名称, 每符号拍, 说明) 列表。"""
    return [
        ("输入转置 gather", p["gather_beats"] * p["beat_cycles"], "128 字 = 64 beat"),
        ("stage1 FFT8", p["fft8_cycles"] // 2, "172/2（16 tile=2 符号）"),
        ("中间级 CMUL8", p["cmul8_cycles"] // 2, "144/2"),
        ("BFP8", p["bfp8_cycles"] // 2, "40/2"),
        ("stage2 FFT8", p["fft8_cycles"] // 2, "172/2"),
        ("SCALE8", p["scale8_cycles"] // 2, "40/2"),
        ("输出 scatter", p["scatter_beats"] * p["beat_cycles"], "128 字 = 64 beat"),
        ("调度/同步", p["sched_cycles"], "FFT 描述符内部"),
    ]


def evaluate(p: dict, mode: str) -> dict:
    rows = build_rows(p)
    fft_core_per_sym = sum(x[1] for x in rows)
    extras = 0
    if mode == "r1":
        extras = (p["r1_host_in_per_sym"] + p["r1_host_out_per_sym"]
                  + p["r1_stage_launch"])
    per_sym = fft_core_per_sym + extras
    fft_total = per_sym * p["symbols"]
    total = fft_total + p["non_fft_cycles"]
    factor = p["r1_factor"] if mode == "r1" else p["r2_factor"]
    conservative = int(round(total * factor))
    target = p["r1_target"] if mode == "r1" else p["r2_target"]
    return {
        "mode": mode,
        "rows": [{"name": n, "cycles_per_symbol": c, "note": d} for n, c, d in rows],
        "fft_core_per_symbol": fft_core_per_sym,
        "host_extra_per_symbol": extras,
        "per_symbol_total": per_sym,
        "fft_core_total": fft_total,
        "non_fft_cycles": p["non_fft_cycles"],
        "ideal_total": total,
        "factor": factor,
        "conservative_total": conservative,
        "target": target,
        "target_met_ideal": total <= target,
        "target_met_conservative": conservative <= target,
        "margin_ideal_pct": round((target - total) / target * 100.0, 1),
        "margin_conservative_pct": round((target - conservative) / target * 100.0, 1),
        "reduction_vs_baseline_pct": round(
            (p["baseline_fft"] - conservative) / p["baseline_fft"] * 100.0, 1),
        "w1_predicted": p["w1_baseline"] - p["baseline_fft"] + conservative,
    }


def print_report(p: dict, r1: dict, r2: dict) -> None:
    print("P2.R0 FFT RTL cycle model")
    print(f"  工作点: {p['symbols']} 符号/链, 非 FFT {p['non_fft_cycles']:,} 拍")
    for r in (r1, r2):
        print(f"\n[{r['mode'].upper()}]")
        print("  阶段                     拍/符号")
        for row in r["rows"]:
            print(f"    {row['name']:<20} {row['cycles_per_symbol']:>8,}")
        print(f"    {'主机额外':<20} {r['host_extra_per_symbol']:>8,}")
        print(f"    {'合计':<20} {r['per_symbol_total']:>8,}")
        print(f"  FFT 核心总计: {r['fft_core_total']:,}")
        print(f"  理想 [2]+[9]: {r['ideal_total']:,}  目标 {r['target']:,}"
              f"  {'PASS' if r['target_met_ideal'] else 'FAIL'} ({r['margin_ideal_pct']:+.1f}%)")
        print(f"  保守 x{r['factor']}: {r['conservative_total']:,}"
              f"  {'PASS' if r['target_met_conservative'] else 'FAIL'}"
              f" ({r['margin_conservative_pct']:+.1f}%)")
        print(f"  相对基线 {p['baseline_fft']:,}: -{r['reduction_vs_baseline_pct']:.1f}%")
        print(f"  W1 预测: {r['w1_predicted']:,} 拍")


def to_markdown(p: dict, r1: dict, r2: dict) -> str:
    lines = [
        "# P2.R0 FFT RTL 周期模型（软件原型）",
        "",
        f"> 生成：`tools/fft_rtl_cycle_model.py`；参数与 `docs/history/P2-RTL-SPEC.md` §8 一致。",
        f"> 工作点：{p['symbols']} 符号/链；非 FFT 部分 {p['non_fft_cycles']:,} 拍（CP/卷积/其他）。",
        "",
        "## 1. 分项（每符号）",
        "",
        "| 阶段 | 拍/符号 | 说明 |",
        "|---|---:|---|",
    ]
    for row in r1["rows"]:
        lines.append(f"| {row['name']} | {row['cycles_per_symbol']} | {row['note']} |")
    lines += [
        "",
        "## 2. R1 / R2 预测",
        "",
        "| 项 | R1 | R2 |",
        "|---|---:|---:|",
        f"| FFT 核心/符号 | {r1['fft_core_per_symbol']:,} | {r2['fft_core_per_symbol']:,} |",
        f"| 主机额外/符号 | {r1['host_extra_per_symbol']:,} | {r2['host_extra_per_symbol']:,} |",
        f"| 每符号合计 | {r1['per_symbol_total']:,} | {r2['per_symbol_total']:,} |",
        f"| FFT 核心总计 | {r1['fft_core_total']:,} | {r2['fft_core_total']:,} |",
        f"| 理想 [2]+[9] | {r1['ideal_total']:,} | {r2['ideal_total']:,} |",
        f"| 保守系数 | x{r1['factor']} | x{r2['factor']} |",
        f"| 保守 [2]+[9] | {r1['conservative_total']:,} | {r2['conservative_total']:,} |",
        f"| 目标 | {r1['target']:,} | {r2['target']:,} |",
        f"| 目标判定 | {'PASS' if r1['target_met_conservative'] else 'FAIL'} | {'PASS' if r2['target_met_conservative'] else 'FAIL'} |",
        f"| 相对基线降幅 | {r1['reduction_vs_baseline_pct']}% | {r2['reduction_vs_baseline_pct']}% |",
        f"| W1 预测 | {r1['w1_predicted']:,} | {r2['w1_predicted']:,} |",
        "",
        "## 3. 结论",
        "",
        f"- R1 理想 {r1['ideal_total']:,}、保守 {r1['conservative_total']:,}（目标 {r1['target']:,}）→ "
        f"{'**PASS**' if r1['target_met_conservative'] else '**FAIL**'}",
        f"- R2 理想 {r2['ideal_total']:,}、保守 {r2['conservative_total']:,}（目标 {r2['target']:,}）→ "
        f"{'**PASS**' if r2['target_met_conservative'] else '**FAIL**'}",
        "- 该模型不含 RTL 实现误差、AGU 争用与 CP/卷积的潜在上浮；R1/R2 实测后回填。",
        "",
    ]
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser()
    for k, v in DEFAULTS.items():
        ap.add_argument(f"--{k.replace('_', '-')}", type=float if isinstance(v, float) else int, default=v)
    ap.add_argument("--json", default=None)
    ap.add_argument("--md", default=None)
    args = ap.parse_args()
    p = {k: getattr(args, k) for k in DEFAULTS}

    r1 = evaluate(p, "r1")
    r2 = evaluate(p, "r2")
    print_report(p, r1, r2)

    if args.json:
        out = Path(args.json)
        if not out.is_absolute():
            out = ROOT / out
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps({"params": p, "r1": r1, "r2": r2},
                                  ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(f"\n wrote {out.relative_to(ROOT)}")
    if args.md:
        out = Path(args.md)
        if not out.is_absolute():
            out = ROOT / out
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(to_markdown(p, r1, r2), encoding="utf-8")
        print(f" wrote {out.relative_to(ROOT)}")
    return 0 if r1["target_met_conservative"] and r2["target_met_conservative"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
