#!/usr/bin/env python3
"""P0.4 真相表校验器。

检查 docs/TRUTH.md 的每条记录是否具备：
  id, 类别, 指标, 工作点, 值, 单位, 评估级别, 状态, commit, 命令, 日志/证据
并检查：
  - id 唯一；
  - 同一 (指标, 工作点) 无 active/candidate/derived 冲突值（stale 可并存）；
  - 评估级别在 E0-E4 / ARCH / PPA / STALE；
  - 状态在 active/candidate/derived/pending/stale；
  - stale 条目数量 > 0（旧口径必须有去处）。

用法：
    python3 tools/check_truth.py
"""

from __future__ import annotations

import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TRUTH = ROOT / "docs" / "TRUTH.md"
HEADER = [
    "id", "类别", "指标", "工作点", "值", "单位",
    "评估级别", "状态", "commit", "命令", "日志/证据",
]
LEVELS = {"E0", "E1", "E2", "E3", "E4", "ARCH", "PPA", "STALE"}
STATUSES = {"active", "candidate", "derived", "pending", "stale"}

errors: list[str] = []
warnings: list[str] = []


def fail(msg: str) -> None:
    errors.append(msg)
    print(f"[FAIL] {msg}")


def warn(msg: str) -> None:
    warnings.append(msg)
    print(f"[WARN] {msg}")


def clean_cell(s: str) -> str:
    return s.strip().strip("`").strip()


def parse_rows(text: str):
    rows = []
    lines = text.splitlines()
    in_table = False
    for line in lines:
        if line.strip().startswith("|"):
            cells = [clean_cell(c) for c in line.strip().strip("|").split("|")]
            if cells == HEADER:
                in_table = True
                continue
            if in_table:
                if all(set(c) <= {"-", ":", " "} for c in cells):
                    continue
                if len(cells) == len(HEADER):
                    rows.append(dict(zip(HEADER, cells)))
                else:
                    fail(f"表格行列数 {len(cells)} != {len(HEADER)}: {line[:100]}")
        else:
            in_table = False
    return rows


def check_log_path(log: str) -> None:
    # 只检查第一段像路径的部分；允许 README.md §7.0 / 带括号备注。
    token = log.split("（")[0].strip()
    token = token.split("#")[0].strip()
    if not token or token in {"—", "-", "n/a"}:
        return
    # 含空格时取第一个 token（如 "README.md §7.0"）
    path_token = token.split()[0]
    if "/" not in path_token and "\\" not in path_token and not path_token.endswith(".md"):
        return
    p = (ROOT / path_token).resolve()
    if not p.exists():
        warn(f"日志/证据路径不存在: {path_token}")


def main() -> int:
    if not TRUTH.is_file():
        fail("缺少 docs/TRUTH.md")
        return 1
    text = TRUTH.read_text(encoding="utf-8", errors="replace")
    if "# GPCP 真相表" not in text:
        fail("TRUTH.md 缺少标题")
    rows = parse_rows(text)
    if not rows:
        fail("TRUTH.md 未解析到任何记录")
        return 1

    ids: dict[str, dict] = {}
    status_count = Counter()
    level_count = Counter()
    groups: dict[tuple[str, str], list[dict]] = defaultdict(list)

    for r in rows:
        rid = r["id"]
        missing = [k for k in HEADER if not r.get(k)]
        if missing:
            fail(f"{rid or '(空 id)'}: 缺失字段 {missing}")
        if rid in ids:
            fail(f"重复 id: {rid}")
        ids[rid] = r
        st = r["状态"]
        lv = r["评估级别"]
        status_count[st] += 1
        level_count[lv] += 1
        if st not in STATUSES:
            fail(f"{rid}: 状态 {st!r} 非法")
        if lv not in LEVELS:
            fail(f"{rid}: 评估级别 {lv!r} 非法")
        if st != "stale":
            commit = r["commit"]
            if commit != "n/a" and not re.fullmatch(r"[0-9a-fA-F]{7,40}", commit):
                fail(f"{rid}: commit {commit!r} 不是 7-40 位 hash 或 n/a")
        check_log_path(r["日志/证据"])
        groups[(r["指标"], r["工作点"])].append(r)

    conflicts = 0
    for key, rs in groups.items():
        live = [r for r in rs if r["状态"] != "stale"]
        values = {r["值"] for r in live}
        if len(live) > 1 and len(values) > 1:
            conflicts += 1
            fail(f"同工作点冲突: {key} -> {[(r['id'], r['值'], r['状态']) for r in live]}")

    stale_n = status_count.get("stale", 0)
    if stale_n == 0:
        fail("没有任何 stale 记录：旧口径必须有 stale 标记或删除")

    print("P0.4 真相表校验")
    print(f"  记录数={len(rows)}  id 唯一={len(ids)}")
    print("  状态分布: " + "  ".join(f"{k}={status_count.get(k,0)}" for k in ["active", "candidate", "derived", "pending", "stale"]))
    print("  级别分布: " + "  ".join(f"{k}={level_count.get(k,0)}" for k in ["E0", "E1", "E2", "E3", "E4", "ARCH", "PPA", "STALE"]))
    print(f"  冲突数={conflicts}  stale 条目={stale_n}  缺失字段={sum(1 for e in errors if '缺失字段' in e)}")
    if warnings:
        print(f"  警告 {len(warnings)} 条（不阻塞）")
        for w in warnings:
            print(f"    - {w}")
    if errors:
        print(f"P0.4 RESULT: FAIL ({len(errors)} error(s))")
        return 1
    print("P0.4 RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
