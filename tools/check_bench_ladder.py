#!/usr/bin/env python3
"""P0.2 评估阶梯校验器.

检查 docs/bench_ladder.yaml 是否覆盖项目两个 Makefile 里全部 run-* / soc-run-* 目标：
  - 100% 目标有 E0-E4 标签；
  - 每个目标有 runtime 预算（>0）；
  - 每个目标有确定性检查方式；
  - E0 总预算 < 600 s；
  - 无 unknown / 无空标签 / 无重复 / 无多余条目。

用法：
    python3 tools/check_bench_ladder.py
"""

from __future__ import annotations

import glob
import json
import os
import re
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LADDER = ROOT / "docs" / "bench_ladder.yaml"
MD = ROOT / "docs" / "BENCH-LADDER.md"
LEVELS = {"E0", "E1", "E2", "E3", "E4"}
E0_LIMIT_S = 600


def fail(msg: str) -> None:
    print(f"[FAIL] {msg}")


def load_ladder() -> dict:
    text = LADDER.read_text(encoding="utf-8")
    try:
        return json.loads(text)
    except json.JSONDecodeError:
        try:
            import yaml  # type: ignore
        except Exception:
            raise SystemExit(
                "bench_ladder.yaml 不是 JSON 语法，且当前 Python 没有 PyYAML；"
                "请用 JSON 语法保存（合法 YAML 1.2）或安装 pyyaml。"
            )
        return yaml.safe_load(text)


def discover_targets() -> dict[str, list[str]]:
    """返回 {相对文件路径: [目标名]}; 目标名仅保留 run-* / soc-run-*."""
    files = ["GPCP_RTL/sim/soc/Makefile", "GPCP_RTL/Makefile"]
    out: dict[str, list[str]] = {}
    all_names: dict[str, set[str]] = {}
    for rel in files:
        p = ROOT / rel
        if not p.exists():
            continue
        txt = p.read_text(encoding="utf-8", errors="ignore")
        found: set[str] = set()
        for m in re.finditer(r"(?m)^([A-Za-z0-9_.-]*run-[A-Za-z0-9_-]+)\s*:", txt):
            found.add(m.group(1))
        for line in txt.splitlines():
            if line.strip().startswith(".PHONY:"):
                for tok in line.split(":", 1)[1].split():
                    if re.fullmatch(r"(?:soc-)?run-[A-Za-z0-9_-]+", tok):
                        found.add(tok)
        out[rel] = sorted(found)
        all_names[rel] = found

    # 协议场景是动态目标 run-proto-$(PROTO)，把场景名展开成静态目标。
    scen_dir = ROOT / "GPCP_RTL" / "proto" / "scenarios"
    scen = sorted(p.stem for p in scen_dir.glob("*.py")) if scen_dir.exists() else []
    proto_names: set[str] = set()
    for s in scen:
        proto_names.add(f"run-proto-{s}")
        proto_names.add(f"soc-run-proto-{s}")
    if proto_names:
        out["GPCP_RTL/proto/scenarios/*.py"] = sorted(proto_names)
    return out


def main() -> int:
    errors = 0
    if not LADDER.exists():
        fail(f"缺少 {LADDER.relative_to(ROOT)}")
        return 1
    if not MD.exists():
        fail(f"缺少 {MD.relative_to(ROOT)}")
        return 1
    try:
        doc = load_ladder()
    except SystemExit as e:
        print(e)
        return 1

    if doc.get("schema") != "gpcp.bench-ladder/1":
        fail(f"schema 不是 gpcp.bench-ladder/1: {doc.get('schema')!r}")
        errors += 1

    groups = doc.get("groups") or []
    if not isinstance(groups, list) or not groups:
        fail("groups 为空或不是列表")
        return 1

    expanded: dict[str, dict] = {}
    for g in groups:
        gid = str(g.get("id", "?"))
        level = str(g.get("level", ""))
        det = str(g.get("determinism", "")).strip()
        budget = g.get("runtime_budget_s", 0)
        if level not in LEVELS:
            fail(f"组 {gid}: level={level!r} 不是 E0-E4")
            errors += 1
        if not det:
            fail(f"组 {gid}: determinism 为空")
            errors += 1
        if not isinstance(budget, (int, float)) or budget <= 0:
            fail(f"组 {gid}: runtime_budget_s={budget!r} 非法")
            errors += 1
        for item in g.get("targets") or []:
            if isinstance(item, str):
                name, override = item, None
            elif isinstance(item, dict):
                name = str(item.get("name", ""))
                override = item.get("runtime_budget_s")
            else:
                fail(f"组 {gid}: target 条目类型非法: {item!r}")
                errors += 1
                continue
            if not name:
                fail(f"组 {gid}: 空目标名")
                errors += 1
                continue
            if name in expanded:
                fail(f"目标重复: {name}（组 {gid} 与 {expanded[name]['group']}）")
                errors += 1
                continue
            b = override if override is not None else budget
            if not isinstance(b, (int, float)) or b <= 0:
                fail(f"目标 {name}: runtime_budget_s={b!r} 非法")
                errors += 1
            expanded[name] = {
                "group": gid,
                "level": level,
                "family": g.get("family", ""),
                "budget": float(b),
                "determinism": det,
            }

    # 根 Makefile 的 soc-run-* 是包装入口，级别/预算跟随底层 run-*。
    for n in list(discover_targets().get("GPCP_RTL/Makefile", [])):
        if n.startswith("soc-run-") and n not in expanded:
            base = "run-" + n[len("soc-run-"):]
            if base in expanded:
                e = dict(expanded[base])
                e["group"] = e["group"] + ":wrapper"
                expanded[n] = e

    discovered_files = discover_targets()
    discovered = set()
    for names in discovered_files.values():
        discovered.update(names)

    missing = sorted(discovered - set(expanded))
    extra = sorted(set(expanded) - discovered)
    if missing:
        fail(f"未分类目标 {len(missing)} 个:")
        for n in missing:
            print(f"       {n}")
        errors += len(missing)
    if extra:
        fail(f"阶梯中多出 {len(extra)} 个目标（Makefile 不存在）:")
        for n in extra:
            print(f"       {n}")
        errors += len(extra)

    # 逐目标字段完整性
    for n, e in sorted(expanded.items()):
        if e["level"] not in LEVELS:
            fail(f"{n}: level 非法 {e['level']!r}")
            errors += 1
        if not e["determinism"]:
            fail(f"{n}: determinism 为空")
            errors += 1
        if not e["budget"] or e["budget"] <= 0:
            fail(f"{n}: runtime 预算缺失")
            errors += 1

    cnt = Counter(e["level"] for e in expanded.values())
    budget = Counter()
    for e in expanded.values():
        budget[e["level"]] += e["budget"]

    print("P0.2 评估阶梯校验")
    print(f"  schema={doc.get('schema')}")
    print(f"  目标总数={len(discovered)}  已分类={len(discovered) - len(missing)}  未分类={len(missing)}")
    print("  级别分布：" + "  ".join(f"{lvl}={cnt.get(lvl, 0)}" for lvl in ["E0", "E1", "E2", "E3", "E4"]))
    print(f"  E0 总预算={budget.get('E0', 0):.0f}s  (上限 {E0_LIMIT_S}s)")
    print(f"  E1 总预算={budget.get('E1', 0):.0f}s  E2={budget.get('E2', 0):.0f}s  E3={budget.get('E3', 0):.0f}s  E4={budget.get('E4', 0):.0f}s")
    print(f"  空标签={sum(1 for e in expanded.values() if not e['level'])}  空预算={sum(1 for e in expanded.values() if not e['budget'])}")

    if budget.get("E0", 0) >= E0_LIMIT_S:
        fail(f"E0 总预算 {budget.get('E0', 0):.0f}s >= {E0_LIMIT_S}s")
        errors += 1

    if errors:
        print(f"\nP0.2 RESULT: FAIL ({errors} error(s))")
        return 1
    print("\nP0.2 RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
