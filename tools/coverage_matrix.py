#!/usr/bin/env python3
"""P4 覆盖矩阵渲染器（E4 汇总）。

读取 `docs/coverage_matrix.yaml`（机器可读行定义），校验：
  - status ∈ {✅, 🟡, 🟠, ❌}
  - level ∈ {E0,E1,E2,E3,E4}
  - 每个 evidence target 必须存在于 `docs/bench_ladder.yaml`，且其梯度级别
    与行声明一致（允许行级别 >= target 级别：E4 汇总可以引用 E0/E1 证据）；
  - `coverage_ref` 指向 `docs/coverage_ledger.json` 的 workload id 时，按
    offload_coverage 的定义现算（accelerated cpu baseline / 全部 net baseband）。

输出 Markdown 到 stdout 或 `--out`，并打印 ✅/🟡/🟠/❌ 计数。

用法：
  python3 tools/coverage_matrix.py
  python3 tools/coverage_matrix.py --out docs/history/COVERAGE-MATRIX-P4.md
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MATRIX = ROOT / "docs" / "coverage_matrix.yaml"
LADDER = ROOT / "docs" / "bench_ladder.yaml"
LEDGER = ROOT / "docs" / "coverage_ledger.json"

STATUS = ("✅", "🟡", "🟠", "❌")
LEVELS = ("E0", "E1", "E2", "E3", "E4")


def load_json(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


def ladder_index(ladder: dict) -> dict[str, str]:
    """target name -> E level."""
    out: dict[str, str] = {}
    for group in ladder.get("groups", []):
        lv = group.get("level")
        for t in group.get("targets", []):
            out[t["name"]] = lv
    return out


def coverage_for(ledger: dict, ref: str) -> str:
    """ref = workload id; returns 'xx.x%' or '—'."""
    for w in ledger.get("workloads", []):
        if w.get("id") != ref:
            continue
        num = 0
        den = 0
        for st in w.get("stages", []):
            if st.get("exclude_from_net_baseband"):
                continue
            den += int(st.get("cpu_baseline_cycles") or 0)
            if st.get("accelerated"):
                num += int(st.get("cpu_baseline_cycles") or 0)
        if den == 0:
            return "—"
        return f"{100.0 * num / den:.1f}%"
    return "—"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", help="write Markdown to this path")
    ap.add_argument("--strict", action="store_true", help="missing ladder targets are errors")
    args = ap.parse_args()

    matrix = load_json(MATRIX)
    ladder = load_json(LADDER)
    ledger = load_json(LEDGER)
    lv_index = ladder_index(ladder)

    errors: list[str] = []
    counts = {s: 0 for s in STATUS}
    rows = matrix.get("rows", [])
    for i, row in enumerate(rows):
        st = row.get("status")
        lv = row.get("level")
        if st not in STATUS:
            errors.append(f"row {i}: bad status {st!r}")
        else:
            counts[st] += 1
        if lv not in LEVELS:
            errors.append(f"row {i}: bad level {lv!r}")
        for tgt in row.get("targets", []):
            if tgt not in lv_index:
                msg = f"row {i}: target {tgt} not in bench_ladder"
                if args.strict:
                    errors.append(msg)
                else:
                    print(f"[warn] {msg}")
                continue
            tl = lv_index[tgt]
            if LEVELS.index(tl) > LEVELS.index(lv or "E0"):
                errors.append(f"row {i}: target {tgt} is {tl}, row claims {lv}")

    lines: list[str] = []
    lines.append(f"# P4 覆盖矩阵（基线 {matrix.get('updated', '?')}）")
    lines.append("")
    lines.append("> 由 `tools/coverage_matrix.py` 从 `docs/coverage_matrix.yaml` + "
                 "`docs/bench_ladder.yaml` + `docs/coverage_ledger.json` 生成；"
                 "状态：✅ 有 RTL 门禁 / 🟡 有块核未接链 / 🟠 仅 CPU/VP / ❌ 无。")
    lines.append("")
    lines.append("| # | 制式 | 配置 | 状态 | 级别 | 覆盖 | 证据（RTL 目标） | 备注 |")
    lines.append("|---:|---|---|:---:|:---:|---:|---|---|")
    for i, row in enumerate(rows, 1):
        cov = "—"
        if row.get("coverage_ref"):
            cov = coverage_for(ledger, row["coverage_ref"])
        tgts = "<br>".join(f"`{t}`" for t in row.get("targets", [])) or "—"
        lines.append(
            f"| {i} | {row.get('standard', '')} | {row.get('config', '')} | "
            f"{row.get('status', '')} | {row.get('level', '')} | {cov} | {tgts} | "
            f"{row.get('note', '')} |"
        )
    lines.append("")
    lines.append("## 汇总")
    lines.append("")
    lines.append("| 状态 | 数量 |")
    lines.append("|---|---:|")
    for s in STATUS:
        lines.append(f"| {s} | {counts[s]} |")
    lines.append(f"| **合计** | **{len(rows)}** |")
    lines.append("")
    lines.append(f"- ✅ 格数：**{counts['✅']}**（P4 出口目标 ≥20）")
    lines.append("")

    text = "\n".join(lines)
    if args.out:
        Path(args.out).write_text(text + "\n", encoding="utf-8")
        print(f"wrote {args.out}  ✅={counts['✅']} 🟡={counts['🟡']} "
              f"🟠={counts['🟠']} ❌={counts['❌']}")
    else:
        print(text)

    if errors:
        print("\n[FAIL] " + "; ".join(errors), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
