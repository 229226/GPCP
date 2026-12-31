"""文件与目录组织规范（AGENTS.md §5 / tools/check_layout.py）单测。

覆盖：合法树通过；R1–R7 各类违规（根散落、docs 命名/子目录、reports 主题大小写与
legacy 白名单、下划线/子目录平铺、data/logs 文件名、tools snake_case、全局禁止片段）；
refs 引用存在性（缺文件 warning / strict error、{json,md} 占位不误报）；
真实仓库 `check_layout --refs --strict` 零违规。
"""
from __future__ import annotations

import importlib.util
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]        # cgracc/
REPO = ROOT.parent
CL_PATH = REPO / "tools" / "check_layout.py"


def _load():
    spec = importlib.util.spec_from_file_location("check_layout", CL_PATH)
    mod = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(mod)
    return mod


cl = _load()


def _tree(tmp_path: Path, files: dict[str, str] | None = None) -> Path:
    base = {
        ".gitignore": "tmp/\n",
        "AGENTS.md": "# rules\n",
        "README.md": "# readme\n",
        "docs/INDEX.md": "# index\n",
        "docs/bench_ladder.yaml": "{}\n",
        "docs/coverage_ledger.json": "{}\n",
        "docs/history/P0-STATUS.md": "see `docs/reports/E0-SUMMARY.md`\n",
        "docs/contracts/abi.md": "# abi\n",
        "docs/contracts/arch.yaml": "{}\n",
        "docs/contracts/gate-plan.json": "{}\n",
        "docs/reports/S6-TEST.md": "ref `docs/reports/data/x.json` ok; "
                                   "placeholder `docs/reports/data/a.{json,md}` ok\n",
        "docs/reports/E0-SUMMARY.md": "# e0\n",
        "docs/reports/TECH-DEBT.json": "{}\n",
        "docs/reports/data/x.json": "{}\n",
        "docs/reports/logs/S6-gate-a.log": "log\n",
        "docs/reports/traces/DDR4_3200_replay.txt": "trace\n",
        "tools/foo_bar.py": "print(1)\n",
        "tools/ddr/helper.sh": "echo\n",
        "cgracc/dummy.py": "x = 1\n",
        "GPCP_RTL/docs/operator-catalog.md": "catalog\n",
    }
    base.update(files or {})
    for rel, content in base.items():
        p = tmp_path / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(content, encoding="utf-8")
    return tmp_path


def _errs(tmp_path: Path, files: dict[str, str] | None = None, **kw) -> list[str]:
    root = _tree(tmp_path, files)
    return cl.check_layout(root, **kw)["errors"]


def test_valid_tree_passes(tmp_path):
    rep = cl.check_layout(_tree(tmp_path), check_refs=True, strict=True)
    assert rep["errors"] == [] and rep["warnings"] == []


def test_r1_open_source_root_files_allowed(tmp_path):
    files = {
        ".gitattributes": "* text=auto eol=lf\n",
        "LICENSE": "Apache License 2.0\n",
        "README.zh-CN.md": "# 中文说明\n",
        "CONTRIBUTING.md": "# contributing\n",
        "CODE_OF_CONDUCT.md": "# coc\n",
        "SECURITY.md": "# security\n",
        "CHANGELOG.md": "# changelog\n",
        ".github/workflows/ci.yml": "name: CI\n",
        ".github/ISSUE_TEMPLATE/bug_report.md": "---\nname: Bug\n---\n",
        ".github/ISSUE_TEMPLATE/config.yml": "blank_issues_enabled: false\n",
        ".github/pull_request_template.md": "## Summary\n",
    }
    assert _errs(tmp_path, files) == []
    errs = _errs(tmp_path / "b", {"NOTICE.txt": "x"})
    assert any("R1 NOTICE.txt" in e for e in errs)


def test_r1_root_strays(tmp_path):
    errs = _errs(tmp_path, {"notes.txt": "x"})
    assert any("R1 notes.txt" in e for e in errs)
    errs = _errs(tmp_path / "b", {"misc/a.txt": "x"})
    assert any("R1 misc/a.txt" in e and "不在白名单" in e for e in errs)


def test_r2_docs_root_naming_and_dirs(tmp_path):
    errs = _errs(tmp_path, {"docs/plan.md": "x"})
    assert any("R2 docs/plan.md" in e and "全大写" in e for e in errs)
    errs = _errs(tmp_path / "b", {"docs/extra/a.md": "x"})
    assert any("R2 docs/extra/a.md" in e for e in errs)
    # 大写 md + 小写数据文件合法
    assert _errs(tmp_path / "c", {"docs/TRUTH.md": "x", "docs/my_data.json": "{}"}) == []
    errs = _errs(tmp_path / "d", {"docs/MyData.yaml": "x"})
    assert any("R2 docs/MyData.yaml" in e for e in errs)


def test_r3_reports_naming_legacy_and_subdirs(tmp_path):
    # 新报告主题必须全大写
    errs = _errs(tmp_path, {"docs/reports/S6-gates.md": "x"})
    assert any("R3 docs/reports/S6-gates.md" in e and "全大写" in e for e in errs)
    errs = _errs(tmp_path / "a", {"docs/reports/S6_BAD_NAME.md": "x"})
    assert any("下划线" in e for e in errs)
    # 当前系列在 reports 根合法；历史 P* 报告须归档 history/reports
    assert _errs(tmp_path / "b", {"docs/reports/C7-NEW-THING.md": "x"}) == []
    errs = _errs(tmp_path / "c", {"docs/reports/P4.70b-NEW-THING.md": "x"})
    assert any("历史报告须归档" in e for e in errs)
    assert _errs(tmp_path / "d",
                 {"docs/history/reports/P4.70b-NEW-THING.md": "x"}) == []
    # reports 子目录白名单 + 平铺
    errs = _errs(tmp_path / "e", {"docs/reports/misc/a.md": "x"})
    assert any("reports 子目录" in e for e in errs)
    errs = _errs(tmp_path / "f", {"docs/reports/data/sub/a.json": "{}"})
    assert any("R4 docs/reports/data/sub/a.json" in e for e in errs)
    # 账本 JSON 白名单
    assert _errs(tmp_path / "g") == []


def test_r5_history_subdirs(tmp_path):
    assert _errs(tmp_path, {
        "docs/history/logs/P4.72-wifi-win0-dump.txt": "x",
        "docs/history/data/P4.72-wifi-win0-dump.txt": "x",
    }) == []
    errs = _errs(tmp_path / "a", {"docs/history/reports/sub/a.md": "x"})
    assert any("docs/history" in e for e in errs)
    errs = _errs(tmp_path / "b", {"docs/history/misc/a.md": "x"})
    assert any("docs/history 子目录" in e for e in errs)


def test_r4_r7_data_logs_basenames(tmp_path):
    errs = _errs(tmp_path, {"docs/reports/logs/bad name.log": "x"})
    assert any("R4" in e and "bad name.log" in e for e in errs)
    assert any("R7" in e and "空格" in e for e in errs)
    errs = _errs(tmp_path / "b", {"docs/reports/traces/_hidden.txt": "x"})
    assert any("R4" in e and "_hidden" in e for e in errs)
    errs = _errs(tmp_path / "c", {"docs/reports/data/a_copy.txt": "x"})
    assert any("R7" in e and "copy" in e for e in errs)
    errs = _errs(tmp_path / "d", {"docs/reports/data/a_old.txt": "x"})
    assert any("R7" in e and "_old" in e for e in errs)
    errs = _errs(tmp_path / "e", {"docs/reports/data/a.bak": "x"})
    assert any("R7" in e and "备份" in e for e in errs)
    # 合法：大小写/数字/点/下划线/连字符
    assert _errs(tmp_path / "f",
                 {"docs/reports/data/P4.69-lte-win0_dump.txt": "x",
                  "docs/reports/traces/DDR4_3200_PROFILES.txt": "x"}) == []


def test_r6_tools_snake_case(tmp_path):
    assert _errs(tmp_path) == []
    errs = _errs(tmp_path / "b", {"tools/Bad-Name.py": "x"})
    assert any("R6 tools/Bad-Name.py" in e for e in errs)
    errs = _errs(tmp_path / "c", {"tools/check_X.py": "x"})
    assert any("R6" in e for e in errs)


def test_refs_missing_file_warn_or_strict_error(tmp_path):
    files = {"docs/reports/S6-BADREF.md": "missing `docs/reports/MISSING.md` and "
                                         "real `GPCP_RTL/docs/operator-catalog.md`\n"}
    root = _tree(tmp_path, files)
    rep = cl.check_layout(root, check_refs=True, strict=False)
    assert rep["errors"] == []
    assert rep["refs_broken"] == 1
    assert any("docs/reports/MISSING.md" in w for w in rep["warnings"])
    rep = cl.check_layout(root, check_refs=True, strict=True)
    assert any("docs/reports/MISSING.md" in e for e in rep["errors"])
    # 非当前态文档（历史阶段报告）不参与 refs 检查
    root2 = _tree(tmp_path / "h",
                  {"docs/history/reports/P4.1-OLD.md": "见 `docs/history/NOPE.md`\n"})
    rep2 = cl.check_layout(root2, check_refs=True, strict=True)
    assert rep2["errors"] == [] and rep2["refs_broken"] == 0


def test_repository_layout_is_clean():
    rep = cl.check_layout(REPO, check_refs=True, strict=True)
    assert rep["errors"] == [], "\n".join(rep["errors"][:20])
    assert rep["warnings"] == [], "\n".join(rep["warnings"][:20])
    assert rep["checked_files"] > 1000
