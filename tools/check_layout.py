#!/usr/bin/env python3
"""仓库布局审计器（AGENTS.md §5 文件与目录组织规范）。

检查对象：git 跟踪文件（无 `.git` 的目录退化为遍历全部文件，供单测/独立树使用）。

结构规则（errors）：
  R1 根目录：只允许 README.md / AGENTS.md / .gitignore 与白名单一级目录
     （GPCP_RTL / cgracc / docs / tools / vp / wlbench / wlbench_cgra / tmp / archive）；
  R2 docs 根：`.md` 全大写主题（`^[A-Z0-9][A-Z0-9.-]*\\.md$`）；`.yaml/.yml/.json`
     小写 snake/kebab；只允许 contracts/ history/ reports/ 三个子目录；
  R3 docs/reports 根：只留活跃账本（_REPORT_CURRENT_NAMES）与当前系列报告
     （S*/C*/COMPILER-*/OSS-*/E0-*，主题全大写、不含下划线）；历史 P* 报告归档
     docs/history/reports/；允许成对账本数据 TECH-DEBT.json；子目录只允许
     data/ logs/ traces/ 且其下不再建子目录；
  R4 data/logs/traces：文件名仅 `[A-Za-z0-9._-]`（不以 `_` 开头），不得含 `_old/_tmp`、`copy`、`.bak`、`~`；
  R5 docs/contracts、docs/history：文件名 `[A-Za-z0-9._-]`，无空格/中文；
     docs/history 下只允许 reports/ logs/ data/ 一层平铺子目录；
  R6 tools 顶层 .py/.sh：snake_case（子目录如 tools/ddr/ 允许）；
  R7 全局：tracked 文件名不得含空格/非 ASCII/`.bak`/`~`/`copy` 拷贝后缀。

引用规则（`--refs`，默认 warning；`--strict` 视为 error）：
  当前态文档（AGENTS/README/docs 根/docs/contracts/docs/reports 根报告与账本）中
  出现的 `docs/...` 路径（跳过含 `*`/`{`/`<` 占位的 token）必须存在。

用法：
    python3 tools/check_layout.py [--root .] [--refs] [--strict] [--json OUT]
退出码：无 error（strict 时含 refs 断链）→ 0；否则 1。
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path
from typing import Any, Iterable

ROOT = Path(__file__).resolve().parents[1]

ROOT_FILES = {".gitignore", ".gitattributes", "AGENTS.md", "README.md", "README.zh-CN.md",
              "LICENSE", "CONTRIBUTING.md", "CODE_OF_CONDUCT.md", "SECURITY.md", "CHANGELOG.md"}
ROOT_DIRS = {"GPCP_RTL", "cgracc", "docs", "tools", "vp", "wlbench",
             "wlbench_cgra", "tmp", "archive", ".github"}
DOCS_DIRS = {"contracts", "history", "reports"}
REPORT_DIRS = {"data", "logs", "traces"}
REPORT_ROOT_DATA = {"TECH-DEBT.json"}
_UPPER_MD = re.compile(r"^[A-Z0-9][A-Z0-9.-]*\.md$")
_LOWER_DATA = re.compile(r"^[a-z0-9][a-z0-9_-]*\.(yaml|yml|json)$")
_SAFE_BASENAME = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]*$")
_SNAKE_PY = re.compile(r"^[a-z][a-z0-9_]*\.(py|sh)$")
_BAD_SEG = ("_old", "_tmp", "copy")
_LOWER3 = re.compile(r"[a-z]{3,}")
_DOC_REF = re.compile(r"(?<![\w/.-])(?:[A-Za-z0-9_.-]+/)*docs/[A-Za-z0-9_./-]+")


def repo_files(root: Path) -> list[str]:
    """返回仓库相对路径（正斜杠）。有 .git 用 git ls-files，否则遍历。"""
    if (root / ".git").exists():
        try:
            out = subprocess.check_output(
                ["git", "ls-files", "-z"], cwd=str(root),
                stderr=subprocess.DEVNULL)
            return [p for p in out.decode("utf-8", "replace").split("\0") if p]
        except (OSError, subprocess.CalledProcessError):
            pass
    files: list[str] = []
    skip_dirs = {".git", "__pycache__", "build", "third_party", "tmp",
                 "node_modules"}
    for p in sorted(root.rglob("*")):
        if p.is_dir():
            continue
        rel = p.relative_to(root).as_posix()
        parts = rel.split("/")
        if any(x in skip_dirs for x in parts[:-1]) or parts[-1].startswith("."):
            continue
        files.append(rel)
    return files


def _bad_basename(name: str) -> str | None:
    if not name or name != name.strip():
        return "首尾空白"
    if " " in name:
        return "含空格"
    if any(ord(c) > 126 or ord(c) < 32 for c in name):
        return "含非 ASCII 字符"
    if name.endswith(".bak") or name.endswith("~"):
        return "备份文件后缀"
    low = name.lower()
    for seg in _BAD_SEG:
        if seg in low:
            return f"含禁止片段 {seg!r}"
    return None


CURRENT_DOCS = (
    "AGENTS.md", "README.md", "README.zh-CN.md", "CONTRIBUTING.md", "CHANGELOG.md",
)
_CURRENT_DOC_PREFIXES = (
    "docs/", "docs/contracts/",
)
# docs/reports 根当前系列（S0–S6 / C4– / COMPILER-* / OSS-* / E0-*）；历史 P* 报告
# 一律归档 docs/history/reports/
_REPORT_CURRENT_RE = re.compile(r"^(?:S[0-9]|C[0-9]|COMPILER-|OSS-|E0-)")
# docs/reports 根活跃账本（大写主题，允许 P4 等历史命名规则例外）
_REPORT_CURRENT_NAMES = {
    "NIGHT-RUN-STATE.md", "PENDING-HW-DECISIONS.md", "TECH-DEBT.md",
    "CHAIN-LEVEL-BASELINE.md", "COMPILER-BACKLOG.md", "COMPILER-ROADMAP.md",
    "SOC-LEVEL-COMPILER-ROADMAP.md", "ARTIFACT-LEDGER.md",
}
# docs/history/ 子目录：历史报告/日志/数据归档（平铺，不再建子目录）
HISTORY_DIRS = {"reports", "logs", "data"}


def _is_current_doc(rel: str) -> bool:
    if rel in CURRENT_DOCS:
        return True
    if rel.startswith("docs/contracts/") or rel == "docs/INDEX.md":
        return True
    if rel.startswith("docs/") and rel.count("/") == 1 and rel.endswith(".md"):
        return True
    if rel.startswith("docs/reports/") and rel.count("/") == 2 and rel.endswith(".md"):
        return True
    return False


def _extract_refs(text: str) -> list[str]:
    refs: list[str] = []
    for m in _DOC_REF.finditer(text):
        end = m.end()
        nxt = text[end] if end < len(text) else ""
        tok = m.group(0).rstrip(".,;:)）")
        if nxt in "{<*" or tok.endswith("...") or "*" in tok or "<" in tok:
            continue
        if tok.rstrip("/") == "docs":
            continue
        refs.append(tok)
    return refs


def check_layout(root: str | Path = ROOT, *, check_refs: bool = False,
                 strict: bool = False) -> dict:
    root_p = Path(root)
    files = repo_files(root_p)
    errors: list[str] = []
    warnings: list[str] = []

    # 全局 basename
    for f in files:
        base = f.rsplit("/", 1)[-1]
        bad = _bad_basename(base)
        if bad:
            errors.append(f"R7 {f}: 文件名{bad}")

    for f in files:
        parts = f.split("/")
        base = parts[-1]
        # R1 根
        if len(parts) == 1:
            if base not in ROOT_FILES:
                errors.append(f"R1 {f}: 根目录散落文件（白名单 {sorted(ROOT_FILES)}）")
            continue
        if parts[0] not in ROOT_DIRS:
            errors.append(f"R1 {f}: 根一级目录 {parts[0]!r} 不在白名单")
            continue
        if parts[0] != "docs":
            # R6 tools 顶层脚本命名
            if parts[0] == "tools" and len(parts) == 2 and base.endswith((".py", ".sh")):
                if not _SNAKE_PY.match(base):
                    errors.append(f"R6 {f}: tools 脚本须 snake_case")
            continue

        # ---- docs ----
        rel = "/".join(parts[1:])
        rparts = rel.split("/")
        if len(rparts) == 1:
            # R2 docs 根文件
            if base.endswith(".md"):
                if not _UPPER_MD.match(base):
                    errors.append(f"R2 {f}: docs 根 md 须全大写（如 TRUTH.md）")
            elif not _LOWER_DATA.match(base):
                errors.append(f"R2 {f}: docs 根数据文件须小写 snake/kebab 的 .yaml/.json")
            continue
        top = rparts[0]
        if top not in DOCS_DIRS:
            errors.append(f"R2 {f}: docs 只允许 {sorted(DOCS_DIRS)} 子目录")
            continue

        if top == "reports":
            sub = rparts[1:]
            if len(sub) == 1:
                # R3 reports 根
                if base == "TECH-DEBT.json" or base in REPORT_ROOT_DATA:
                    continue
                if not base.endswith(".md"):
                    errors.append(f"R3 {f}: reports 根只允许 .md 报告与账本 JSON")
                    continue
                if "_" in base:
                    errors.append(f"R3 {f}: 报告名不要用下划线（用连字符）")
                if _LOWER3.search(base[:-3]):
                    errors.append(f"R3 {f}: 报告主题须全大写")
                if base not in _REPORT_CURRENT_NAMES and not _REPORT_CURRENT_RE.match(base):
                    errors.append(
                        f"R3 {f}: docs/reports 根只留活跃账本与当前系列"
                        f"（S*/C*/COMPILER-*/OSS-*/E0-*）；历史报告须归档 docs/history/reports/")
                continue
            if sub[0] not in REPORT_DIRS:
                errors.append(f"R3 {f}: reports 子目录只允许 {sorted(REPORT_DIRS)}")
                continue
            if len(sub) > 2:
                errors.append(f"R4 {f}: {sub[0]}/ 下不再建子目录（平铺存放）")
                continue
            if not _SAFE_BASENAME.match(base):
                errors.append(f"R4 {f}: 文件名仅允许 [A-Za-z0-9._-] 且不以 _ 开头")
            continue

        if top == "contracts":
            if not _SAFE_BASENAME.match(base):
                errors.append(f"R5 {f}: 文件名仅允许 [A-Za-z0-9._-]")
            continue
        if top == "history":
            if len(rparts) > 3:
                errors.append(f"R5 {f}: docs/history 下只允许 reports/ logs/ data/ 一层平铺")
                continue
            if len(rparts) == 3 and rparts[1] not in HISTORY_DIRS:
                errors.append(f"R5 {f}: docs/history 子目录只允许 {sorted(HISTORY_DIRS)}")
                continue
            if not _SAFE_BASENAME.match(base):
                errors.append(f"R5 {f}: 文件名仅允许 [A-Za-z0-9._-]")
            continue

    # refs（当前态文档中 docs/ 路径存在性）
    broken: list[str] = []
    if check_refs:
        for f in files:
            if not f.endswith(".md") or not _is_current_doc(f):
                continue
            text = (root_p / f).read_text(encoding="utf-8", errors="ignore")
            for tok in _extract_refs(text):
                target = root_p / tok
                if not (target.is_file() or target.is_dir()):
                    broken.append(f"{f}: -> {tok}")
        broken = sorted(set(broken))
        msg = [f"REF 断链引用: {b}" for b in broken]
        (errors if strict else warnings).extend(msg)

    return {
        "root": str(root_p),
        "checked_files": len(files),
        "errors": errors,
        "warnings": warnings,
        "refs_checked": bool(check_refs),
        "refs_broken": len(broken),
    }


def main(argv: Iterable[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--refs", action="store_true", help="同时检查当前态文档的 docs/ 引用")
    ap.add_argument("--strict", action="store_true", help="refs 断链视为 error")
    ap.add_argument("--json", default="")
    a = ap.parse_args(list(argv) if argv is not None else None)

    rep = check_layout(a.root, check_refs=a.refs, strict=a.strict)
    for w in rep["warnings"]:
        print(f"[WARN] {w}")
    for e in rep["errors"]:
        print(f"[FAIL] {e}")
    print(f"[check_layout] files={rep['checked_files']} errors={len(rep['errors'])} "
          f"warnings={len(rep['warnings'])}"
          + (f" refs_broken={rep['refs_broken']}" if rep["refs_checked"] else ""))
    if a.json:
        Path(a.json).write_text(json.dumps(rep, ensure_ascii=False, indent=1) + "\n",
                                encoding="utf-8")
    return 1 if rep["errors"] else 0


if __name__ == "__main__":
    sys.exit(main())
