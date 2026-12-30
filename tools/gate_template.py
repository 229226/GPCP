#!/usr/bin/env python3
"""S6：统一门禁模板（bit-exact RTL 门 / 同二进制 A/B / 综合 PPA）。

把此前散落在 `GPCP_RTL/sim/soc/Makefile`、`tools/samebin_ab.py`、综合/STA 日志里的
三类验收判据收进一份声明式计划（`docs/contracts/gate-plan.json`），一条命令出
JSON + Markdown 报告：

- ``rtl``：执行门禁命令（`cmd`，支持 `{wsl_root}` / `{root}` 占位符）→ 解析 dump
  （`exit_code` 必须 = `0x600d`、`timeout`=0、记录 `cycles`）→ 可选再跑 `checker`
  （host python，`{dump}` 占位符）→ `PASS/FAIL`；
- ``ab``：两份 dump（`a`=on / `b`=off 或对照）→ 前 `words` 个 32-bit 结果字逐字
  比较（默认 309）+ exit_code 校验 + cycles 比值/加速比；`mode` 标
  `same_binary`（同 ELF 运行期开关）或 `same_source`（同源宏切换，不等同严格 A/B）；
- ``ppa``：解析综合统计（cells / 面积 µm²）与 OpenSTA 日志（worst slack / fmax）→
  面积增长（vs 基线面积）≤ `max_area_growth_pct`、fmax ≥ `min_fmax_mhz`、WNS ≥ 0。

用法（在 WSL/Linux 仓库根或任意 cwd，路径相对 `--root`）::

    python3 tools/gate_template.py --plan docs/contracts/gate-plan.json --dry-run
    python3 tools/gate_template.py --only wifi_ldpc_rtdesc --tag s6 \
        --json docs/reports/data/S6-gates.json --md docs/reports/S6-GATES.md
    python3 tools/gate_template.py --only ppa_cgra_top_tiled

退出码：任一门禁 FAIL/ERROR → 1；全部 PASS（或 dry-run）→ 0。
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path
from typing import Any, Mapping, Sequence

ROOT = Path(__file__).resolve().parents[1]
EXIT_OK = 0x600D
VALID_KINDS = ("rtl", "ab", "ppa")


# ---------------------------------------------------------------------------
# 解析器
# ---------------------------------------------------------------------------


def parse_dump(path: str | Path) -> dict:
    """解析仿真 dump：cycles / exit_code / timeout / 32-bit 结果字序列。"""
    p = Path(path)
    text = p.read_text(encoding="utf-8", errors="ignore")
    m = re.search(r"^\s*cycles\s+(\d+)", text, re.M)
    cycles = int(m.group(1)) if m else None
    m = re.search(r"^\s*exit_code\s+([0-9a-fA-Fx]+)", text, re.M)
    exit_code = int(m.group(1), 16) if m else None
    m = re.search(r"^\s*timeout\s+(\d+)", text, re.M)
    timeout = int(m.group(1)) if m else 0
    vals: list[int] = []
    for line in text.splitlines():
        mm = re.match(r"word\s+\d+\s+0x([0-9a-fA-F]+)", line.strip())
        if mm:
            vals.append(int(mm.group(1), 16))
    words32: list[int] = []
    for v in vals:
        words32.append(v & 0xFFFFFFFF)
        words32.append((v >> 32) & 0xFFFFFFFF)
    return {"path": str(p), "cycles": cycles, "exit_code": exit_code,
            "timeout": timeout, "words32": words32}


def fingerprint(words: Sequence[int], n: int = 309) -> str:
    h = hashlib.sha256()
    for w in words[:n]:
        h.update(int(w).to_bytes(4, "little"))
    return h.hexdigest()[:16]


def parse_ppa_synth(path: str | Path) -> dict:
    text = Path(path).read_text(encoding="utf-8", errors="ignore")
    m = re.search(r"Chip area for module .*?:\s*([0-9.]+)", text)
    area = float(m.group(1)) if m else None
    m = re.search(r"(?m)^\s*(\d+)\s+[0-9.E+-]+\s+cells\b", text)
    cells = int(m.group(1)) if m else None
    if area is None:
        raise ValueError(f"{path}: 未找到 'Chip area for module' 行")
    return {"cells": cells, "area_um2": area}


def parse_ppa_sta(path: str | Path) -> dict:
    text = Path(path).read_text(encoding="utf-8", errors="ignore")
    m = re.search(r"WORST_SLACK\s+([-0-9.eE+]+)", text)
    slack = float(m.group(1)) if m else None
    if slack is None:
        m = re.search(r"worst slack max\s+([-0-9.]+)", text)
        slack = float(m.group(1)) if m else None
    m = re.search(r"Freq\(MHz\)\s+([0-9.]+)", text)
    freq = float(m.group(1)) if m else None
    return {"worst_slack_ns": slack, "fmax_mhz": freq}


# ---------------------------------------------------------------------------
# 计划
# ---------------------------------------------------------------------------


def load_plan(path: str | Path) -> dict:
    d = json.loads(Path(path).read_text(encoding="utf-8"))
    if int(d.get("schema", 0)) != 1:
        raise ValueError(f"gate-plan schema 不支持: {d.get('schema')}")
    gates = d.get("gates") or []
    if not gates:
        raise ValueError("gate-plan 无 gates")
    seen: set[str] = set()
    for g in gates:
        gid = str(g.get("id", ""))
        if not gid:
            raise ValueError("gate 缺 id")
        if gid in seen:
            raise ValueError(f"gate id 重复: {gid}")
        seen.add(gid)
        kind = str(g.get("kind", ""))
        if kind not in VALID_KINDS:
            raise ValueError(f"gate {gid}: 未知 kind={kind!r}（可用 {VALID_KINDS}）")
        if kind == "rtl" and not g.get("cmd"):
            raise ValueError(f"gate {gid}: rtl gate 需要 cmd")
        if kind == "ab" and not (g.get("a") and g.get("b")):
            raise ValueError(f"gate {gid}: ab gate 需要 a/b dump")
        if kind == "ppa" and not (g.get("synth") and g.get("sta")):
            raise ValueError(f"gate {gid}: ppa gate 需要 synth/sta")
    return d


def _wsl_root(root: Path) -> str:
    """Windows 盘符路径 → WSL 路径（非 Windows 原样返回）。"""
    s = str(root.resolve()).replace("\\", "/")
    m = re.match(r"^([A-Za-z]):/(.*)$", s)
    return f"/mnt/{m.group(1).lower()}/{m.group(2)}" if m else s


def _expand(argv: Sequence[Any], root: Path) -> list[str]:
    sub = {"{root}": str(root), "{wsl_root}": _wsl_root(root)}
    out = [str(a) for a in argv]
    for k, v in sub.items():
        out = [x.replace(k, v) for x in out]
    return out


# ---------------------------------------------------------------------------
# 评估
# ---------------------------------------------------------------------------


def _status(ok: bool) -> str:
    return "PASS" if ok else "FAIL"


def eval_rtl(gate: Mapping[str, Any], root: Path, *, dry_run: bool,
             log_dir: Path, tag: str, replay_existing: bool = False) -> dict:
    cmd = _expand(gate.get("cmd") or [], root)
    dump_rel = str(gate.get("dump", ""))
    out: dict[str, Any] = {"id": gate["id"], "kind": "rtl",
                           "label": gate.get("label", ""), "cmd": cmd,
                           "dump": dump_rel}
    checker = gate.get("checker")
    ck_cmd: list[str] | None = None
    if checker:
        if isinstance(checker, str):
            ck_cmd = [sys.executable, str(root / checker),
                      str(root / dump_rel)] + list(gate.get("checker_args") or [])
        else:
            ck_cmd = [x.replace("{dump}", dump_rel) for x in checker]
        out["checker"] = ck_cmd
    if dry_run:
        out["status"] = "dry-run"
        return out

    dump_path0 = root / dump_rel
    if replay_existing:
        # 复判已有 dump（不重跑 cmd / checker；用于门禁结果已产出后的汇总报告）
        if not dump_path0.is_file():
            out.update(status="FAIL", error=f"dump 不存在: {dump_rel}")
            return out
        d0 = parse_dump(dump_path0)
        out.update(cycles=d0["cycles"],
                   exit_code=(hex(d0["exit_code"])
                              if d0["exit_code"] is not None else None),
                   timeout=d0["timeout"], words=len(d0["words32"]),
                   replayed=True)
        ok0 = d0["exit_code"] == EXIT_OK and d0["timeout"] == 0
        out["status"] = _status(ok0)
        return out

    log_dir.mkdir(parents=True, exist_ok=True)
    log_path = log_dir / f"S6-gate-{tag or 'run'}-{gate['id']}.log"
    try:
        cp = subprocess.run(cmd, cwd=str(root), capture_output=True, text=True,
                            encoding="utf-8", errors="replace")
        log_text = (cp.stdout or "") + ("\n" + cp.stderr if cp.stderr else "")
        if ck_cmd is not None:
            cp2 = subprocess.run(ck_cmd, cwd=str(root), capture_output=True,
                                 text=True, encoding="utf-8", errors="replace")
            out["checker_rc"] = cp2.returncode
            log_text += ("\n--- checker ---\n" + (cp2.stdout or "")
                         + ("\n" + cp2.stderr if cp2.stderr else ""))
        log_path.write_text(log_text, encoding="utf-8", errors="replace")
        out["log"] = str(log_path.relative_to(root)).replace("\\", "/")
        out["rc"] = cp.returncode
    except OSError as e:
        out["status"] = "ERROR"
        out["error"] = f"{type(e).__name__}: {e}"
        return out

    dump_path = root / dump_rel
    if not dump_path.is_file():
        out["status"] = "FAIL"
        out["error"] = f"dump 不存在: {dump_rel}"
        return out
    d = parse_dump(dump_path)
    out.update(cycles=d["cycles"], exit_code=(hex(d["exit_code"])
                                              if d["exit_code"] is not None else None),
               timeout=d["timeout"], words=len(d["words32"]))
    ok = (cp.returncode == 0
          and (ck_cmd is None or out.get("checker_rc") == 0)
          and d["exit_code"] == EXIT_OK and d["timeout"] == 0)
    out["status"] = _status(ok)
    return out


def eval_ab(gate: Mapping[str, Any], root: Path, **_: Any) -> dict:
    out: dict[str, Any] = {"id": gate["id"], "kind": "ab",
                           "label": gate.get("label", ""),
                           "mode": gate.get("mode", "same_binary")}
    pa, pb = root / gate["a"], root / gate["b"]
    if not (pa.is_file() and pb.is_file()):
        out.update(status="FAIL", error="a/b dump 缺失",
                   missing=[str(p) for p in (pa, pb) if not p.is_file()])
        return out
    da, db = parse_dump(pa), parse_dump(pb)
    n = int(gate.get("words", 309))
    wa, wb = da["words32"], db["words32"]
    ndiff = sum(1 for i in range(min(n, len(wa), len(wb))) if wa[i] != wb[i])
    ndiff += abs(len(wa[:n]) - len(wb[:n]))
    first_diff = next((i for i in range(min(n, len(wa), len(wb)))
                       if wa[i] != wb[i]), None)
    ca, cb = da["cycles"], db["cycles"]
    out.update({
        "a": str(gate["a"]), "b": str(gate["b"]), "words_checked": n,
        "word_diffs": ndiff, "first_diff": first_diff,
        "cycles_a": ca, "cycles_b": cb,
        "speedup_b_over_a": (cb / ca) if (ca and cb) else None,
        "exit_a": da["exit_code"], "exit_b": db["exit_code"],
        "fp_a": fingerprint(wa, n), "fp_b": fingerprint(wb, n),
        "label_a": gate.get("label_a", "A"), "label_b": gate.get("label_b", "B"),
    })
    ok = (da["exit_code"] == EXIT_OK and db["exit_code"] == EXIT_OK
          and ndiff == 0)
    out["status"] = _status(ok)
    return out


def eval_ppa(gate: Mapping[str, Any], root: Path, **_: Any) -> dict:
    out: dict[str, Any] = {"id": gate["id"], "kind": "ppa",
                           "label": gate.get("label", "")}
    try:
        syn = parse_ppa_synth(root / gate["synth"])
        sta = parse_ppa_sta(root / gate["sta"])
    except (OSError, ValueError) as e:
        out.update(status="ERROR", error=f"{type(e).__name__}: {e}")
        return out
    base = float(gate.get("baseline_area_um2", 0.0))
    max_growth = float(gate.get("max_area_growth_pct", 5.0))
    min_fmax = float(gate.get("min_fmax_mhz", 500.0))
    growth = ((syn["area_um2"] / base - 1.0) * 100.0) if base else None
    prev = gate.get("prev_area_um2")
    grow_prev = ((syn["area_um2"] / float(prev) - 1.0) * 100.0) if prev else None
    out.update({
        "cells": syn["cells"], "area_um2": syn["area_um2"],
        "baseline_area_um2": base, "area_growth_pct": growth,
        "area_growth_vs_prev_pct": grow_prev,
        "fmax_mhz": sta["fmax_mhz"], "worst_slack_ns": sta["worst_slack_ns"],
        "max_area_growth_pct": max_growth, "min_fmax_mhz": min_fmax,
    })
    checks = [growth is not None and growth <= max_growth,
              sta["fmax_mhz"] is not None and sta["fmax_mhz"] >= min_fmax]
    if sta["worst_slack_ns"] is not None:
        checks.append(sta["worst_slack_ns"] >= 0.0)
    out["status"] = _status(all(checks))
    return out


def run_gate(gate: Mapping[str, Any], root: Path, *, dry_run: bool,
             log_dir: Path, tag: str, replay_existing: bool = False) -> dict:
    kind = gate["kind"]
    try:
        if kind == "rtl":
            return eval_rtl(gate, root, dry_run=dry_run, log_dir=log_dir, tag=tag,
                            replay_existing=replay_existing)
        if kind == "ab":
            return eval_ab(gate, root)
        return eval_ppa(gate, root)
    except Exception as e:  # noqa: BLE001 - 单门禁异常记为 ERROR，不中断其余门禁
        return {"id": gate.get("id", "?"), "kind": kind, "status": "ERROR",
                "error": f"{type(e).__name__}: {e}"}


def run_plan(plan: Mapping[str, Any], *, root: Path = ROOT, only: Sequence[str] = (),
             dry_run: bool = False, tag: str = "run",
             log_dir: Path | None = None, replay_existing: bool = False) -> dict:
    gates = list(plan.get("gates") or [])
    if only:
        want = set(only)
        known = {g["id"] for g in gates}
        unknown = sorted(want - known)
        if unknown:
            raise ValueError(f"--only 含未知 gate: {unknown}（可用 {sorted(known)}）")
        gates = [g for g in gates if g["id"] in want]
    ld = log_dir if log_dir is not None else (root / "docs" / "reports" / "logs")
    results = [run_gate(g, root, dry_run=dry_run, log_dir=ld, tag=tag,
                        replay_existing=replay_existing) for g in gates]
    summary = {
        "total": len(results),
        "pass": sum(1 for r in results if r["status"] == "PASS"),
        "fail": sum(1 for r in results if r["status"] == "FAIL"),
        "error": sum(1 for r in results if r["status"] == "ERROR"),
        "dry_run": sum(1 for r in results if r["status"] == "dry-run"),
    }
    summary["all_pass"] = (summary["fail"] == 0 and summary["error"] == 0
                           and (dry_run or summary["pass"] == summary["total"]))
    return {"schema": 1, "title": plan.get("title", ""), "tag": tag,
            "dry_run": bool(dry_run), "gates": results, "summary": summary}


# ---------------------------------------------------------------------------
# 报告
# ---------------------------------------------------------------------------


def format_md(rep: Mapping[str, Any]) -> str:
    L: list[str] = []
    L.append("# S6 统一门禁报告")
    L.append("")
    s = rep["summary"]
    L.append(f"- tag: `{rep.get('tag', '')}`；总计 {s['total']}：PASS {s['pass']} / "
             f"FAIL {s['fail']} / ERROR {s['error']} / dry-run {s['dry_run']}；"
             f"all_pass={s['all_pass']}")
    L.append("")
    L.append("| gate | kind | status | 关键指标 |")
    L.append("|---|---|---|---|")
    for r in rep["gates"]:
        if r["kind"] == "rtl":
            met = (f"cycles={r.get('cycles')} exit={r.get('exit_code')} "
                   f"timeout={r.get('timeout')}") if "cycles" in r else str(
                       r.get("error", ""))
        elif r["kind"] == "ab":
            if "cycles_a" in r:
                met = (f"{r.get('mode')}: cycles {r.get('cycles_a')} → "
                       f"{r.get('cycles_b')}（×{r.get('speedup_b_over_a') or 0:.3f}）"
                       f"，diff={r.get('word_diffs')}/{r.get('words_checked')}，"
                       f"fp {r.get('fp_a')}/{r.get('fp_b')}")
            else:
                met = str(r.get("error", ""))
        else:
            if "area_um2" in r:
                met = (f"cells={r.get('cells'):,} area={r.get('area_um2'):,.1f} µm² "
                       f"({r.get('area_growth_pct'):+.3f}% vs base"
                       + (f"，{r.get('area_growth_vs_prev_pct'):+.3f}% vs prev"
                          if r.get("area_growth_vs_prev_pct") is not None else "")
                       + f") fmax={r.get('fmax_mhz'):.2f} MHz "
                       f"WNS={r.get('worst_slack_ns'):+.4f} ns")
            else:
                met = str(r.get("error", ""))
        L.append(f"| {r['id']} | {r['kind']} | **{r['status']}** | {met} |")
    L.append("")
    L.append("## 门禁明细")
    L.append("")
    for r in rep["gates"]:
        L.append(f"### {r['id']}（{r['kind']}，{r['status']}）")
        L.append("")
        if r.get("label"):
            L.append(f"- 说明：{r['label']}")
        if r["kind"] == "rtl":
            L.append(f"- cmd: `{' '.join(r.get('cmd', []))}`"
                     + ("（replayed：复判已有 dump，未重跑）" if r.get("replayed") else ""))
            L.append(f"- dump: `{r.get('dump', '')}`"
                     + (f"（log `{r.get('log')}`）" if r.get("log") else ""))
            if r.get("checker"):
                L.append(f"- checker: `{' '.join(r['checker'])}` → rc="
                         f"{r.get('checker_rc')}")
        elif r["kind"] == "ab":
            L.append(f"- mode: `{r.get('mode')}`；a=`{r.get('a')}`，b=`{r.get('b')}`")
            if r.get("word_diffs") is not None:
                L.append(f"- 前 {r['words_checked']} 字逐字比较：diff={r['word_diffs']}"
                         f"（first_diff={r['first_diff']}），exit={r.get('exit_a')}/"
                         f"{r.get('exit_b')}，cycles={r.get('cycles_a')}/"
                         f"{r.get('cycles_b')}（b/a={r.get('speedup_b_over_a')}）")
        else:
            L.append(f"- synth/sta 门限：面积增长 ≤ {r.get('max_area_growth_pct')}%"
                     f"（基线 {r.get('baseline_area_um2'):,.2f} µm²），"
                     f"fmax ≥ {r.get('min_fmax_mhz')} MHz，WNS ≥ 0")
        if r.get("error"):
            L.append(f"- error: {r['error']}")
        L.append("")
    return "\n".join(L) + "\n"


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--plan", default=str(ROOT / "docs" / "contracts" / "gate-plan.json"))
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--only", default="", help="逗号分隔 gate id 子集")
    ap.add_argument("--dry-run", action="store_true", help="只展开命令不执行")
    ap.add_argument("--replay-existing", action="store_true",
                    help="rtl 门不执行 cmd，直接复判已有 dump（汇总已跑门禁结果）")
    ap.add_argument("--tag", default="run")
    ap.add_argument("--log-dir", default="")
    ap.add_argument("--json", default="")
    ap.add_argument("--md", default="")
    a = ap.parse_args(argv)

    root = Path(a.root)
    plan = load_plan(a.plan)
    only = [x.strip() for x in a.only.split(",") if x.strip()]
    log_dir = Path(a.log_dir) if a.log_dir else root / "docs" / "reports" / "logs"
    rep = run_plan(plan, root=root, only=only, dry_run=a.dry_run, tag=a.tag,
                   log_dir=log_dir, replay_existing=a.replay_existing)
    print(format_md(rep))
    if a.json:
        p = Path(a.json)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(rep, ensure_ascii=False, indent=1) + "\n",
                     encoding="utf-8")
    if a.md:
        p = Path(a.md)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(format_md(rep), encoding="utf-8", newline="\n")
    return 0 if rep["summary"]["all_pass"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
