#!/usr/bin/env python3
"""P0.5 证据检查：验证 docs/reports/data/E0-summary.json 是一次全绿的 E0 运行。

不重新跑 E0（重跑请用 `python3 tools/reproduce_level.py --level E0`），
只校验已保存证据的完整性、时效口径与预算。
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SUMMARY = ROOT / "docs" / "reports" / "data" / "E0-summary.json"

errors: list[str] = []


def fail(msg: str) -> None:
    errors.append(msg)
    print(f"[FAIL] {msg}")


def main() -> int:
    if not SUMMARY.exists():
        print("[FAIL] 缺少 docs/reports/data/E0-summary.json（先跑 reproduce_level.py --level E0）")
        print("\nP0.5 RESULT: FAIL")
        return 1
    d = json.loads(SUMMARY.read_text(encoding="utf-8"))
    if d.get("level") != "E0":
        fail(f"level={d.get('level')!r} != E0")
    targets = d.get("targets") or []
    if not targets:
        fail("targets 为空")
    bad = [t for t in targets if t.get("status") != "PASS"]
    if bad:
        fail(f"{len(bad)} 个目标非 PASS: {[t.get('name') for t in bad]}")
    if d.get("failed") != 0:
        fail(f"failed={d.get('failed')} != 0")
    if d.get("passed") != len(targets):
        fail(f"passed={d.get('passed')} != targets={len(targets)}")
    elapsed = float(d.get("elapsed_s", 1e9))
    limit = float(d.get("max_seconds", 600))
    if elapsed > limit:
        fail(f"elapsed={elapsed:.1f}s > limit={limit:.0f}s")
    for t in targets:
        log = t.get("log")
        if not log:
            fail(f"目标 {t.get('name')} 缺日志路径")
        elif not (ROOT / log).exists():
            fail(f"日志不存在: {log}")
    print(f"E0 目标 {len(targets)} 个，PASS {d.get('passed')}，FAIL {d.get('failed')}，"
          f"耗时 {elapsed:.1f}s / 上限 {limit:.0f}s")
    if errors:
        print(f"\nP0.5 RESULT: FAIL ({len(errors)} errors)")
        return 1
    print("\nP0.5 RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
