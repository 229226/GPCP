#!/usr/bin/env python3
"""P0.6 三轨看板校验器。

校验 docs/three_track.json 的结构、级别、差距计算与 P1 目标，
并确认 docs/THREE-TRACK.md 存在且包含关键内容。
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "docs" / "three_track.json"
MD = ROOT / "docs" / "THREE-TRACK.md"

errors: list[str] = []


def fail(msg: str) -> None:
    errors.append(msg)
    print(f"[FAIL] {msg}")


def ok(msg: str) -> None:
    print(f"[ OK ] {msg}")


def evidence_path(entry: str) -> str:
    for sep in ("：", ":"):
        if sep in entry:
            return entry.split(sep, 1)[0].strip()
    return entry.strip()


def main() -> int:
    if not DATA.exists():
        fail(f"缺少 {DATA.relative_to(ROOT)}")
        print("\nP0.6 RESULT: FAIL")
        return 1
    try:
        d = json.loads(DATA.read_text(encoding="utf-8"))
    except Exception as exc:  # noqa: BLE001
        fail(f"three_track.json 解析失败: {exc}")
        print("\nP0.6 RESULT: FAIL")
        return 1

    if d.get("schema") != "gpcp.three-track/1":
        fail(f"schema 非 gpcp.three-track/1: {d.get('schema')!r}")

    tracks = d.get("tracks", {})
    level_names = {
        "H": ["H0", "H1", "H2", "H3", "H4"],
        "C": ["C0", "C1", "C2", "C3"],
        "B": ["B0", "B1", "B2", "B3", "B4"],
    }
    for key in ("H", "C", "B"):
        t = tracks.get(key)
        if not t:
            fail(f"缺少轨道 {key}")
            continue
        if t.get("scale") != level_names[key]:
            fail(f"{key}.scale 与定义不一致: {t.get('scale')}")
        cur = t.get("current") or t.get("current_min")
        if cur not in level_names[key]:
            fail(f"{key}.current 非法: {cur!r}")
        if "current_index" in t and t["current_index"] != level_names[key].index(cur):
            fail(f"{key}.current_index 与 current 不一致")
        if "current_min" in t:
            for field in ("current_min", "current_max", "current_index_min", "current_index_max"):
                if field not in t:
                    fail(f"{key} 缺字段 {field}")
            else:
                if level_names[key].index(t["current_min"]) != t["current_index_min"]:
                    fail(f"{key}.current_index_min 与 current_min 不一致")
                if level_names[key].index(t["current_max"]) != t["current_index_max"]:
                    fail(f"{key}.current_index_max 与 current_max 不一致")
        ev = t.get("evidence") or []
        if len(ev) < 2:
            fail(f"{key} 证据少于 2 条")
        for e in ev:
            p = evidence_path(e)
            if not (ROOT / p).exists():
                fail(f"{key} 证据路径不存在: {p}")

    # 差距计算
    max_idx = max(
        tracks[k].get("current_index", tracks[k].get("current_index_max", -1))
        for k in ("H", "C", "B") if k in tracks
    )
    min_idx = min(
        tracks[k].get("current_index", tracks[k].get("current_index_min", 99))
        for k in ("H", "C", "B") if k in tracks
    )
    gap = max_idx - min_idx
    rule = d.get("rule", {})
    if rule.get("gap") != gap:
        fail(f"rule.gap={rule.get('gap')} 与实际计算 {gap} 不一致")
    if rule.get("violated") != (gap > rule.get("max_lead", 1)):
        fail("rule.violated 与实际规则判断不一致")

    targets = d.get("p1_targets", {})
    tgt_index = {"H": "H2", "C": "C1", "B": "B2"}
    for k, want in tgt_index.items():
        if targets.get(k) != want:
            fail(f"p1_targets.{k}={targets.get(k)!r}，预期 {want}")
    if level_names["C"].index(targets.get("C", "C0")) <= tracks.get("C", {}).get("current_index", 0):
        fail("P1 的 C 轨目标没有前进")
    if level_names["B"].index(targets.get("B", "B0")) <= tracks.get("B", {}).get("current_index_min", 0):
        fail("P1 的 B 轨目标没有前进")

    # 人读版存在且关键内容齐全
    if not MD.exists():
        fail("缺少 docs/THREE-TRACK.md")
    else:
        text = MD.read_text(encoding="utf-8")
        for token in ("H2", "C0", "B1–B2", "P1", "三轨最多领先一级"):
            if token not in text:
                fail(f"THREE-TRACK.md 缺少关键内容: {token}")

    # 输出摘要
    h = tracks.get("H", {})
    c = tracks.get("C", {})
    b = tracks.get("B", {})
    print(f"三轨：H={h.get('current')}({h.get('current_index')})  "
          f"C={c.get('current')}({c.get('current_index')})  "
          f"B={b.get('current_min')}–{b.get('current_max')}"
          f"({b.get('current_index_min')}-{b.get('current_index_max')})")
    status = "VIOLATED" if gap > rule.get("max_lead", 1) else "OK"
    print(f"最大差距：{gap}（上限 {rule.get('max_lead', 1)}）→ {status}")
    print(f"P1 目标：{targets.get('H')} / {targets.get('C')} / {targets.get('B')}")

    if errors:
        print(f"\nP0.6 RESULT: FAIL ({len(errors)} errors)")
        return 1
    print("\nP0.6 RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
