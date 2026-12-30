"""S6：TECH-DEBT（技术债/红区）结构化账本：校验 + Markdown 生成。

把「已知但未清的红区」从散落的报告局限段收进一份可追踪的账本：

- 数据：`docs/reports/TECH-DEBT.json`（schema 1，条目字段：`id/title/area/severity/
  status/owner/detected/impact/mitigation/evidence/linked_backlog/closed_by/note`）；
- 校验：id 唯一且 `TD-\\d+`、必填字段、枚举（severity ∈ red/orange/yellow，
  status ∈ open/mitigated/closed，area ∈ 集合）、`closed` 必须有 `closed_by`、
  `linked_backlog` 的 `CB-xx` 必须存在于 `docs/reports/COMPILER-BACKLOG.md`、
  `evidence` 路径必须存在（`strict=True` 为 error，否则 warning）；
- 生成：`docs/reports/TECH-DEBT.md`（统计 + 全表 + 闭环记录，自动生成勿手改）；
- CLI::

      python3 -m cgracc.techdebt --write          # 校验 + 重写 TECH-DEBT.md
      python3 -m cgracc.techdebt --check          # 校验 + 检查 md 是否最新（不写）
      python3 -m cgracc.techdebt --json X --md Y --write
"""
from __future__ import annotations

import argparse
import json
import re
from pathlib import Path
from typing import Any, Mapping, Sequence

SCHEMA = 1
ROOT = Path(__file__).resolve().parents[2]
DEFAULT_JSON = ROOT / "docs" / "reports" / "TECH-DEBT.json"
DEFAULT_MD = ROOT / "docs" / "reports" / "TECH-DEBT.md"
BACKLOG = ROOT / "docs" / "reports" / "COMPILER-BACKLOG.md"

SEVERITIES = ("red", "orange", "yellow")
STATUSES = ("open", "mitigated", "closed")
AREAS = ("model", "verification", "compiler", "hardware", "runtime", "coverage", "tests")
REQUIRED = ("id", "title", "area", "severity", "status", "owner", "detected",
            "impact", "mitigation")
_ID_RE = re.compile(r"^TD-\d+$")
_CB_RE = re.compile(r"CB-\d+")


# ---------------------------------------------------------------------------
# 载入 / 校验
# ---------------------------------------------------------------------------


def load_debt(path: str | Path | None = None) -> dict:
    p = Path(path) if path is not None else DEFAULT_JSON
    d = json.loads(p.read_text(encoding="utf-8"))
    if int(d.get("schema", 0)) != SCHEMA:
        raise ValueError(f"TECH-DEBT schema 不支持: {d.get('schema')}")
    return d


def _backlog_ids(root: Path) -> set[str]:
    p = root / "docs" / "reports" / "COMPILER-BACKLOG.md"
    if not p.is_file():
        return set()
    text = p.read_text(encoding="utf-8", errors="ignore")
    return set(re.findall(r"(?m)^\|\s*(CB-\d+)\s*\|", text))


def validate_debt(debt: Mapping[str, Any], *, root: str | Path = ROOT,
                  strict: bool = False) -> dict:
    """校验账本；返回 `{errors, warnings, stats}`（不抛异常）。"""
    root_p = Path(root)
    errors: list[str] = []
    warnings: list[str] = []
    entries = debt.get("entries")
    if not isinstance(entries, list) or not entries:
        errors.append("entries 必须是非空列表")
        entries = []
    cb_ids = _backlog_ids(root_p)
    seen: set[str] = set()
    stats = {"total": len(entries), "open": 0, "mitigated": 0, "closed": 0,
             "red": 0, "orange": 0, "yellow": 0}
    for i, e in enumerate(entries):
        if not isinstance(e, dict):
            errors.append(f"entries[{i}] 不是对象")
            continue
        eid = str(e.get("id", ""))
        tag = eid or f"entries[{i}]"
        for k in REQUIRED:
            v = e.get(k)
            if v is None or (isinstance(v, str) and not v.strip()):
                errors.append(f"{tag}: 缺必填字段 {k}")
        if eid and not _ID_RE.match(eid):
            errors.append(f"{tag}: id 必须形如 TD-<数字>")
        if eid in seen:
            errors.append(f"{tag}: id 重复")
        seen.add(eid)
        sev, st, area = e.get("severity"), e.get("status"), e.get("area")
        if sev is not None and sev not in SEVERITIES:
            errors.append(f"{tag}: severity={sev!r} 非法（{SEVERITIES}）")
        if st is not None and st not in STATUSES:
            errors.append(f"{tag}: status={st!r} 非法（{STATUSES}）")
        if area is not None and area not in AREAS:
            errors.append(f"{tag}: area={area!r} 非法（{AREAS}）")
        if st in stats:
            stats[st] += 1
        if sev in stats:
            stats[sev] += 1
        if st == "closed" and not str(e.get("closed_by", "")).strip():
            errors.append(f"{tag}: status=closed 必须给 closed_by")
        linked = e.get("linked_backlog") or []
        for cb in linked:
            if not _CB_RE.fullmatch(str(cb)):
                errors.append(f"{tag}: linked_backlog 项 {cb!r} 不是 CB-xx")
            elif cb not in cb_ids:
                errors.append(f"{tag}: linked_backlog {cb} 不在 COMPILER-BACKLOG.md")
        for ev in e.get("evidence") or []:
            if not (root_p / str(ev)).exists():
                msg = f"{tag}: evidence 路径不存在: {ev}"
                (errors if strict else warnings).append(msg)
    return {"errors": errors, "warnings": warnings, "stats": stats}


# ---------------------------------------------------------------------------
# Markdown 渲染
# ---------------------------------------------------------------------------


def _cell(s: Any) -> str:
    return str(s).replace("|", "\\|").replace("\n", " ")


def format_md(debt: Mapping[str, Any], check: Mapping[str, Any] | None = None) -> str:
    entries = list(debt.get("entries") or [])
    st = (check or {}).get("stats") or {}
    L: list[str] = []
    L.append("# GPCP 技术债账本（TECH-DEBT，自动生成）")
    L.append("")
    L.append("> 勿手改本文件：编辑 `docs/reports/TECH-DEBT.json` 后运行 "
             "`python3 -m cgracc.techdebt --write` 重新生成；"
             "`--check` 校验条目与证据链接。")
    L.append("")
    L.append(f"- 条目总数：{st.get('total', len(entries))}；"
             f"status：open {st.get('open', 0)} / mitigated {st.get('mitigated', 0)} / "
             f"closed {st.get('closed', 0)}；"
             f"severity：red {st.get('red', 0)} / orange {st.get('orange', 0)} / "
             f"yellow {st.get('yellow', 0)}")
    L.append("- 严重度：`red` 阻塞验收/正确性、`orange` 限制主指标或需硬件决策、"
             "`yellow` 已知局限/覆盖空白")
    L.append("")
    L.append("| ID | 严重度 | 状态 | 领域 | 标题 | 影响 | 缓解 / 关闭依据 | 关联 |")
    L.append("|---|---|---|---|---|---|---|---|")
    order = {"red": 0, "orange": 1, "yellow": 2}
    for e in sorted(entries, key=lambda x: (order.get(x.get("severity", "yellow"), 9),
                                            str(x.get("id", "")))):
        ev = e.get("evidence") or []
        link = []
        if e.get("linked_backlog"):
            link.append("backlog=" + ",".join(e["linked_backlog"]))
        if ev:
            link.append("ev=" + ",".join(f"`{x}`" for x in ev))
        basis = (f"关闭：{e.get('closed_by')}" if e.get("status") == "closed"
                 else str(e.get("mitigation", "")))
        L.append(
            "| {id} | {sev} | **{st}** | {area} | {title} | {impact} | {basis} | {link} |"
            .format(id=_cell(e.get("id", "")), sev=_cell(e.get("severity", "")),
                    st=_cell(e.get("status", "")), area=_cell(e.get("area", "")),
                    title=_cell(e.get("title", "")), impact=_cell(e.get("impact", "")),
                    basis=_cell(basis), link=_cell("; ".join(link))))
    L.append("")
    closed = [e for e in entries if e.get("status") == "closed"]
    L.append("## 闭环记录")
    L.append("")
    if closed:
        for e in closed:
            L.append(f"- **{e['id']}**（{e.get('severity')}，{e.get('detected')}）："
                     f"{e.get('title')} —— 关闭依据：{e.get('closed_by')}")
    else:
        L.append("- （无）")
    L.append("")
    L.append("## 关联账本")
    L.append("")
    L.append("- 编译器能力缺口/手写兜底：`docs/reports/COMPILER-BACKLOG.md`（CB-xx，"
             "本账本的 `linked_backlog` 必须存在）")
    L.append("- 预测 vs 实测校准报告：`docs/reports/data/S6-calibration-report.md`")
    L.append("- 统一门禁计划/报告：`docs/contracts/gate-plan.json`、"
             "`docs/reports/S6-gates.md`")
    L.append("")
    return "\n".join(L) + "\n"


def render(debt: Mapping[str, Any], *, root: str | Path = ROOT,
           strict: bool = False) -> tuple[str, dict]:
    chk = validate_debt(debt, root=root, strict=strict)
    return format_md(debt, chk), chk


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--json", default=str(DEFAULT_JSON), help="TECH-DEBT JSON 路径")
    ap.add_argument("--md", default=str(DEFAULT_MD), help="Markdown 输出路径")
    ap.add_argument("--write", action="store_true", help="校验并写出 Markdown")
    ap.add_argument("--check", action="store_true", help="校验并检查 md 是否最新（不写）")
    ap.add_argument("--strict", action="store_true", help="evidence 缺失按 error 计")
    a = ap.parse_args(argv)

    debt = load_debt(a.json)
    md, chk = render(debt, strict=a.strict)
    for w in chk["warnings"]:
        print(f"[WARN] {w}")
    for e in chk["errors"]:
        print(f"[FAIL] {e}")
    st = chk["stats"]
    print(f"[cgracc.techdebt] total={st['total']} open={st['open']} "
          f"mitigated={st['mitigated']} closed={st['closed']} | "
          f"red={st['red']} orange={st['orange']} yellow={st['yellow']}")
    if chk["errors"]:
        print("[FAIL] 账本校验未通过")
        return 1
    md_path = Path(a.md)
    if a.write:
        md_path.parent.mkdir(parents=True, exist_ok=True)
        md_path.write_text(md, encoding="utf-8", newline="\n")
        print(f"[OK] 写入 {md_path}")
        return 0
    if a.check:
        if not md_path.is_file():
            print(f"[FAIL] 缺少 {md_path}")
            return 1
        if md_path.read_text(encoding="utf-8") != md:
            print(f"[FAIL] {md_path} 与生成结果不一致（请跑 --write）")
            return 1
        print("[OK] TECH-DEBT 校验通过且 md 最新")
        return 0
    print(md)
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
