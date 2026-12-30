#!/usr/bin/env python3
"""按评估级别复现 benchmark 目标。

P0.5：`--level E0` 串行跑 bench_ladder.yaml 中所有 gate=true 的 E0 目标，
保存每个目标到 docs/reports/logs/{LEVEL}-<target>.log，
汇总到 docs/reports/data/{LEVEL}-summary.json 与 docs/reports/{LEVEL}-SUMMARY.md；
任一目标失败时退出码非零。

用法：
    python3 tools/reproduce_level.py --level E0
    python3 tools/reproduce_level.py --level E0 --list       # 只列目标
    python3 tools/reproduce_level.py --level E0 --dry-run    # 只打印命令
"""

from __future__ import annotations

import argparse
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LADDER = ROOT / "docs" / "bench_ladder.yaml"
REPORT_DIR = ROOT / "docs" / "reports"
LOG_DIR = REPORT_DIR / "logs"
DATA_DIR = REPORT_DIR / "data"
LEVELS = {"E0", "E1", "E2", "E3", "E4"}


def load_ladder() -> dict:
    text = LADDER.read_text(encoding="utf-8")
    try:
        return json.loads(text)
    except json.JSONDecodeError:
        try:
            import yaml  # type: ignore
        except Exception as exc:
            raise SystemExit(f"无法解析 {LADDER}: {exc}")
        return yaml.safe_load(text)


def expand_targets(doc: dict, level: str, include_diagnostics: bool = False):
    """返回 [(name, budget_s, group, gate)]."""
    out = []
    for g in doc.get("groups", []):
        if g.get("level") != level:
            continue
        gate = g.get("gate", True)
        if not gate and not include_diagnostics:
            continue
        default_budget = g.get("runtime_budget_s", 0)
        for item in g.get("targets", []):
            if isinstance(item, str):
                name, budget = item, default_budget
            else:
                name = item.get("name")
                budget = item.get("runtime_budget_s", default_budget)
            if not name:
                continue
            out.append((name, float(budget or 0), g.get("id", ""), bool(gate)))
    return out


def wsl_root() -> str:
    """<repo> -> /mnt/d/Data/GPCP (Windows path conversion)."""
    p = ROOT.resolve()
    drive = p.drive.rstrip(":").lower()
    rest = str(p)[len(p.drive):].replace("\\", "/")
    return f"/mnt/{drive}{rest}"


def make_cmd(target: str) -> list[str]:
    if shutil.which("make"):
        return ["make", "-C", "GPCP_RTL/sim/soc", target]
    wsl = shutil.which("wsl")
    if wsl:
        # 日志内 cd 后执行，确保 Makefile 内 ROOT 相对路径正确。
        script = f"cd '{wsl_root()}' && make -C GPCP_RTL/sim/soc {target}"
        return [wsl, "-e", "bash", "-lc", script]
    raise RuntimeError("找不到 make，也找不到 wsl；请在 WSL/Linux 或安装 make 的终端运行")


def run_one(name: str, budget: float, timeout_extra: int = 180,
            level: str = "E0") -> dict:
    """执行一个目标，返回结果 dict；日志写入 docs/reports/logs/{level}-<target>.log。"""
    started = time.time()
    safe = name.replace("/", "_")
    log = LOG_DIR / f"{level}-{safe}.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    cmd = make_cmd(name)
    timeout_s = max(int(budget * 4), 180) + timeout_extra
    print(f"  $ {' '.join(cmd)}")
    try:
        with open(log, "w", encoding="utf-8", errors="replace") as fh:
            proc = subprocess.run(
                cmd, cwd=str(ROOT), stdout=fh, stderr=subprocess.STDOUT,
                timeout=timeout_s, env=dict(os.environ),
            )
        rc = proc.returncode
        status = "PASS" if rc == 0 else "FAIL"
        note = ""
    except subprocess.TimeoutExpired:
        rc = None
        status = "TIMEOUT"
        note = f"timeout>{timeout_s}s"
    elapsed = time.time() - started
    return {
        "target": name,
        "status": status,
        "rc": rc,
        "elapsed_s": round(elapsed, 2),
        "budget_s": budget,
        "log": log.relative_to(ROOT).as_posix(),
        "note": note,
    }


def write_reports(results: list[dict], level: str, started_at: str, elapsed: float, max_seconds: float = 600.0) -> None:
    REPORT_DIR.mkdir(parents=True, exist_ok=True)
    DATA_DIR.mkdir(parents=True, exist_ok=True)
    summary = {
        "level": level,
        "started_at": started_at,
        "elapsed_s": round(elapsed, 2),
        "max_seconds": max_seconds,
        "targets": results,
        "passed": sum(1 for r in results if r["status"] == "PASS"),
        "failed": sum(1 for r in results if r["status"] != "PASS"),
        "total": len(results),
    }
    (DATA_DIR / f"{level}-summary.json").write_text(
        json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    lines = [
        f"# {level} 复现摘要",
        "",
        f"- 开始：{started_at}",
        f"- 总耗时：**{elapsed:.1f} s**",
        f"- 结果：**PASS {summary['passed']} / FAIL {summary['failed']} / 共 {summary['total']}**",
        "",
        "| 目标 | 状态 | 实际(s) | 预算(s) | 日志 |",
        "|---|---|---:|---:|---|",
    ]
    for r in results:
        lines.append(
            f"| `{r['target']}` | {r['status']} | {r['elapsed_s']:.1f} | {r['budget_s']:.0f} | `{r['log']}` |"
        )
    lines += ["", "> E0 总预算必须 <600 s；实际耗时以本表为准。"]
    (REPORT_DIR / f"{level}-SUMMARY.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--level", default="E0", choices=sorted(LEVELS))
    ap.add_argument("--list", action="store_true", help="只列出目标，不运行")
    ap.add_argument("--dry-run", action="store_true", help="打印命令，不运行")
    ap.add_argument("--include-diagnostics", action="store_true",
                    help="包含 gate=false 的诊断目标（默认不纳入 PASS/FAIL）")
    ap.add_argument("--max-seconds", type=float, default=600.0,
                    help="E0 总耗时上限（默认 600 s，超限即使目标全 PASS 也返回非零）")
    args = ap.parse_args()

    doc = load_ladder()
    targets = expand_targets(doc, args.level, args.include_diagnostics)
    if not targets:
        print(f"[FAIL] {args.level} 没有可运行的 gate=true 目标")
        return 1
    print(f"{args.level} 目标：{len(targets)} 个（gate=true）")
    for name, budget, group, gate in targets:
        print(f"  - {name:38s} budget={budget:.0f}s  group={group}")
    if args.list or args.dry_run:
        return 0

    LOG_DIR.mkdir(parents=True, exist_ok=True)
    started_at = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    t0 = time.time()
    results = []
    print(f"\n开始 {args.level}（串行）…")
    for i, (name, budget, group, gate) in enumerate(targets, 1):
        print(f"[{i}/{len(targets)}] {name}")
        r = run_one(name, budget, level=args.level)
        r["group"] = group
        results.append(r)
        print(f"    -> {r['status']}  {r['elapsed_s']:.1f}s  log={r['log']}")

    elapsed = time.time() - t0
    write_reports(results, args.level, started_at, elapsed, args.max_seconds)
    passed = sum(1 for r in results if r["status"] == "PASS")
    failed = len(results) - passed
    budget_ok = args.level != "E0" or elapsed <= args.max_seconds
    print(f"\n{args.level}: PASS {passed} / FAIL {failed} / {len(results)}  total={elapsed:.1f}s")
    print(f"写报告：docs/reports/{args.level}-SUMMARY.md / "
          f"docs/reports/data/{args.level}-summary.json")
    if not budget_ok:
        print(f"[FAIL] {args.level} 总耗时 {elapsed:.1f}s > 上限 {args.max_seconds:.0f}s")
    return 0 if failed == 0 and budget_ok else 1


if __name__ == "__main__":
    sys.exit(main())
