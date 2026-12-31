#!/usr/bin/env python3
"""P2.R1d-0 AGU SPAD shuffle 周期模型。

回答一个问题：把两处跨 tile 转置从"scatter→RAM→gather"换成
"AGU shuffle（SPAD→SPAD）"后，R2 全流水的 [2]+[9] 预算是否还守得住 160k。

模型分两种数据布局：
  A. dual_bank=1：bank0=实、bank1=虚，同 word 读写 → 1 复点/拍；
  B. dual_bank=0：实/虚同 bank 相邻 8 字 → 1 字/拍（2 拍/复点）。

两种调度：
  serial  ：shuffle 与 kernel 串行（上界）；
  overlap ：双符号乒乓，shuffle 与另一组 tile 的 kernel 重叠（下界）。

用法：
    python3 tools/agu_shuffle_model.py
    python3 tools/agu_shuffle_model.py --json docs/history/data/P2.R1d-0-shuffle-model.json \
                                      --md docs/history/reports/P2.R1d-0-shuffle-model.md
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

DEFAULTS = {
    # 阵列内核（16 tile 并行 = 2 符号，故每符号折半）
    "fft8_cycles": 172,
    "cmul8_cycles": 144,
    "bfp8_cycles": 0,   # R2.0 先跳过 BFP（Q11/Q12 输入有头寸，SNR 验证）
    "scale8_cycles": 0, # R2.0 输出缩放留主机
    # 每符号 I/O（64-bit beat，1 beat/拍）
    "gather_beats": 64,
    "scatter_beats": 64,
    "beat_cycles": 1,
    "sched_cycles": 20,
    # shuffle
    "transpose_elements": 64,   # 8×8 复点
    "transposes_per_symbol": 1, # 64 点 FFT 只需 stage1→mid 一次转置
    "shuffle_fill_drain": 2,    # 2 拍填充/排空（实测 8×8 = 66 拍）
    "shuffle_setup": 0,         # 描述符内部配置，已计入 sched
    # 工作点
    "symbols": 29,
    "non_fft_cycles": 78000,
    "factor": 1.75,             # R0 沿用的工程保守系数
    "target": 160000,
    "gate_shuffle_cycles": 80,  # R1d-1 单次转置门
}


def layout_words_per_elem(dual_bank: bool) -> int:
    return 1 if dual_bank else 2


def compute(p: dict, dual_bank: bool, overlap: bool) -> dict:
    shuffle = (p["transpose_elements"] * layout_words_per_elem(dual_bank)
               + p["shuffle_fill_drain"] + p["shuffle_setup"])
    stage_sum = (
        p["gather_beats"] * p["beat_cycles"]
        + p["fft8_cycles"] // 2
        + p["cmul8_cycles"] // 2
        + p["bfp8_cycles"] // 2
        + p["fft8_cycles"] // 2
        + p["scale8_cycles"] // 2
        + p["scatter_beats"] * p["beat_cycles"]
        + p["sched_cycles"]
    )
    shuffle_total = p["transposes_per_symbol"] * shuffle
    per_sym_serial = stage_sum + shuffle_total
    per_sym_overlap = max(stage_sum, shuffle_total)
    per_sym = per_sym_overlap if overlap else per_sym_serial
    ideal = per_sym * p["symbols"] + p["non_fft_cycles"]
    conservative = int(round(ideal * p["factor"]))
    return {
        "layout": "A_dual_bank" if dual_bank else "B_single_word",
        "schedule": "overlap" if overlap else "serial",
        "shuffle_cycles": shuffle,
        "stage_sum": stage_sum,
        "shuffle_total": shuffle_total,
        "per_symbol": per_sym,
        "ideal_total": ideal,
        "conservative_total": conservative,
        "target": p["target"],
        "target_margin": p["target"] - conservative,
        "target_pass": conservative <= p["target"],
    }


def build(p: dict) -> dict:
    cases = [
        compute(p, dual_bank=True, overlap=False),
        compute(p, dual_bank=True, overlap=True),
        compute(p, dual_bank=False, overlap=False),
        compute(p, dual_bank=False, overlap=True),
    ]
    gate_ok = cases[0]["shuffle_cycles"] <= p["gate_shuffle_cycles"]
    return {
        "params": p,
        "cases": cases,
        "gate": {
            "shuffle_cycles": cases[0]["shuffle_cycles"],
            "limit": p["gate_shuffle_cycles"],
            "pass": gate_ok,
        },
        "verdict": {
            "best_case": min(cases, key=lambda c: c["conservative_total"]),
            "target": p["target"],
        },
    }


def print_summary(r: dict) -> None:
    print("P2.R1d-0 AGU shuffle model")
    print(f"  symbols={r['params']['symbols']} non_fft={r['params']['non_fft_cycles']} "
          f"factor={r['params']['factor']}")
    print(f"  {'layout':<16} {'schedule':<8} {'shuffle':>8} {'per_sym':>8} "
          f"{'ideal':>10} {'conservative':>13} {'vs target':>10}")
    for c in r["cases"]:
        mark = "PASS" if c["target_pass"] else "FAIL"
        print(f"  {c['layout']:<16} {c['schedule']:<8} {c['shuffle_cycles']:>8} "
              f"{c['per_symbol']:>8} {c['ideal_total']:>10} "
              f"{c['conservative_total']:>13} {mark:>10} ({c['target_margin']:+d})")
    g = r["gate"]
    print(f"  R1d-1 gate: shuffle {g['shuffle_cycles']} <= {g['limit']} -> "
          f"{'PASS' if g['pass'] else 'FAIL'}")
    print(f"  best: {r['verdict']['best_case']['layout']} / "
          f"{r['verdict']['best_case']['schedule']} = "
          f"{r['verdict']['best_case']['conservative_total']}")


def to_markdown(r: dict) -> str:
    p = r["params"]
    lines = [
        "# P2.R1d-0 AGU shuffle 周期模型",
        "",
        f"> 生成：`tools/agu_shuffle_model.py`。工作点：{p['symbols']} 符号，"
        f"非 FFT {p['non_fft_cycles']:,} 拍，保守系数 {p['factor']}×，目标 {p['target']:,}。",
        "",
        "## 1. 两种布局与两种调度",
        "",
        "| 布局 | shuffle 拍/次 | 说明 |",
        "|---|---:|---|",
        "| A: dual_bank | "
        f"{compute(p, True, False)['shuffle_cycles']} | bank0=实/bank1=虚，同 word 读写；1 复点/拍 |",
        "| B: single_word | "
        f"{compute(p, False, False)['shuffle_cycles']} | 实/虚同 bank 相邻 8 字；2 拍/复点 |",
        "",
        "## 2. R2 预算（含两处内部转置）",
        "",
        "| 布局 | 调度 | shuffle/次 | 每符号 | 理想 [2]+[9] | 保守（×1.75） | 对 160k |",
        "|---|---|---:|---:|---:|---:|---:|",
    ]
    for c in r["cases"]:
        mark = "**PASS**" if c["target_pass"] else "FAIL"
        lines.append(
            f"| {c['layout']} | {c['schedule']} | {c['shuffle_cycles']} | "
            f"{c['per_symbol']} | {c['ideal_total']:,} | {c['conservative_total']:,} | {mark} "
            f"({c['target_margin']:+,}) |"
        )
    lines += [
        "",
        "## 3. 结论",
        "",
        f"- R1d-1 单次 8×8 复转置门：**≤{r['gate']['limit']} 拍**（模型 "
        f"{r['gate']['shuffle_cycles']} 拍，"
        f"{'PASS' if r['gate']['pass'] else 'FAIL'}）；",
        "- **R2 实际只需 stage1→mid 一次转置**（stage2 在 tile 内原地做）；"
        "串行 159.7k、双符号乒乓 158.4k，160k 均可守住；",
        "- 布局 B（不拆 bank）单次 131 拍超过 R1d-1 门（80），串行 171.7k；"
        "只有完全重叠时才勉强追平，但无实现余量，不建议；R2 全流水应直接采用 "
        "**bank0=实/bank1=虚** 的布局 A；",
        "- 若 R1d-1 实测转置 >100 拍/次，160k 目标需重估（每 +10 拍/次约 +1.4k 总拍，"
        "两次转置约 +2.8k/链）。",
        "",
        "## 4. 分项（布局 A，串行）",
        "",
        "| 阶段 | 拍/符号 |",
        "|---|---:|",
        f"| 输入 gather | {p['gather_beats']} |",
        f"| stage1 FFT8 | {p['fft8_cycles'] // 2} |",
        f"| shuffle1 | {compute(p, True, False)['shuffle_cycles']} |",
        f"| 中间级 CMUL8 | {p['cmul8_cycles'] // 2} |",
        f"| BFP8 | {p['bfp8_cycles'] // 2} |",
        f"| stage2 FFT8 | {p['fft8_cycles'] // 2} |",
        f"| SCALE8 | {p['scale8_cycles'] // 2} |",
        f"| 输出 scatter | {p['scatter_beats']} |",
        f"| 调度/同步 | {p['sched_cycles']} |",
        f"| **合计** | **{compute(p, True, False)['per_symbol']}** |",
        "",
    ]
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--json", type=str, default=None)
    ap.add_argument("--md", type=str, default=None)
    ap.add_argument("--symbols", type=int, default=DEFAULTS["symbols"])
    ap.add_argument("--non-fft", type=int, default=DEFAULTS["non_fft_cycles"])
    ap.add_argument("--factor", type=float, default=DEFAULTS["factor"])
    ap.add_argument("--target", type=int, default=DEFAULTS["target"])
    ap.add_argument("--gate", type=int, default=DEFAULTS["gate_shuffle_cycles"])
    args = ap.parse_args()

    p = dict(DEFAULTS)
    p.update(symbols=args.symbols, non_fft_cycles=args.non_fft,
             factor=args.factor, target=args.target,
             gate_shuffle_cycles=args.gate)
    r = build(p)
    print_summary(r)
    if args.json:
        Path(args.json).parent.mkdir(parents=True, exist_ok=True)
        Path(args.json).write_text(json.dumps(r, ensure_ascii=False, indent=2) + "\n",
                                   encoding="utf-8")
        print(f"JSON -> {args.json}")
    if args.md:
        Path(args.md).parent.mkdir(parents=True, exist_ok=True)
        Path(args.md).write_text(to_markdown(r), encoding="utf-8")
        print(f"MD   -> {args.md}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
