"""S6：TECH-DEBT 账本（cgracc/techdebt.py + docs/reports/TECH-DEBT.json/md）单测。

覆盖：
1. 真实账本：schema/字段/枚举/证据/CB 链接校验全过（strict），统计数、
   md 与生成器逐字一致、CLI --check 通过；
2. 合成坏账本：缺字段、id 非法/重复、枚举非法、closed 缺 closed_by、
   未知 CB 链接、evidence 缺失（strict=error / 非 strict=warning）、空 entries；
3. CLI --write 生成 md、--check 检测过期 md、坏账本退出码 1。
"""
from __future__ import annotations

import copy
import json
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc import techdebt

ROOT = Path(__file__).resolve().parents[1]      # cgracc/
REPO = ROOT.parent
DEBT_JSON = REPO / "docs" / "reports" / "TECH-DEBT.json"
DEBT_MD = REPO / "docs" / "reports" / "TECH-DEBT.md"


def _debt() -> dict:
    return json.loads(DEBT_JSON.read_text(encoding="utf-8"))


def _first_ok(debt: dict) -> None:
    assert techdebt.validate_debt(debt, root=REPO, strict=True)["errors"] == []


# ---------------------------------------------------------------------------
# 真实账本
# ---------------------------------------------------------------------------

def test_committed_debt_ledger_is_valid():
    debt = techdebt.load_debt(DEBT_JSON)
    chk = techdebt.validate_debt(debt, root=REPO, strict=True)
    assert chk["errors"] == [] and chk["warnings"] == []
    st = chk["stats"]
    assert (st["total"], st["open"], st["closed"], st["red"], st["orange"],
            st["yellow"]) == (12, 9, 3, 2, 3, 7)
    ids = [e["id"] for e in debt["entries"]]
    assert len(ids) == len(set(ids))
    closed = {e["id"] for e in debt["entries"] if e["status"] == "closed"}
    assert closed == {"TD-01", "TD-02", "TD-05"}   # S6 回灌 2 红区 + C4 FFT4096 burst 关闭 TD-05


def test_committed_markdown_matches_render():
    debt = techdebt.load_debt(DEBT_JSON)
    md, chk = techdebt.render(debt, root=REPO, strict=True)
    assert chk["errors"] == []
    assert DEBT_MD.is_file()
    assert DEBT_MD.read_text(encoding="utf-8") == md
    assert "| TD-01 | red | **closed** |" in md
    assert "| TD-02 | red | **closed** |" in md
    assert "| TD-04 | orange | **open** |" in md
    assert "## 闭环记录" in md and "关闭依据" in md
    assert "S6-CALIBRATION-REPORT" in md


def test_cli_check_and_write(tmp_path):
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.techdebt", "--check", "--strict",
         "--json", str(DEBT_JSON), "--md", str(DEBT_MD)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert "TECH-DEBT 校验通过且 md 最新" in cp.stdout

    md = tmp_path / "TD.md"
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.techdebt", "--write", "--json",
         str(DEBT_JSON), "--md", str(md)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert md.read_text(encoding="utf-8") == DEBT_MD.read_text(encoding="utf-8")
    # 改坏 md → --check 报过期
    md.write_text("stale\n", encoding="utf-8")
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.techdebt", "--check",
         "--json", str(DEBT_JSON), "--md", str(md)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 1 and "不一致" in cp.stdout


# ---------------------------------------------------------------------------
# 校验规则（合成坏账本）
# ---------------------------------------------------------------------------

def _errors(debt: dict, **kw) -> list[str]:
    return techdebt.validate_debt(debt, root=REPO, **kw)["errors"]


def test_reject_missing_and_bad_fields():
    d = _debt()
    del d["entries"][0]["title"]
    assert any("缺必填字段 title" in e for e in _errors(d))

    d = _debt()
    d["entries"][0]["severity"] = "critical"
    d["entries"][0]["status"] = "doing"
    d["entries"][0]["area"] = "magic"
    errs = _errors(d)
    assert any("severity" in e for e in errs)
    assert any("status" in e for e in errs)
    assert any("area" in e for e in errs)

    d = _debt()
    d["entries"][1]["id"] = d["entries"][0]["id"]
    assert any("id 重复" in e for e in _errors(d))

    d = _debt()
    d["entries"][0]["id"] = "TD-X"
    assert any("TD-<数字>" in e for e in _errors(d))


def test_reject_bad_closed_and_links():
    d = _debt()
    d["entries"][0]["closed_by"] = ""
    assert any("closed 必须给 closed_by" in e for e in _errors(d))

    d = _debt()
    d["entries"][2]["linked_backlog"] = ["CB-99"]
    assert any("CB-99 不在 COMPILER-BACKLOG" in e for e in _errors(d))

    d = _debt()
    d["entries"][2]["linked_backlog"] = ["CB-abc"]
    assert any("不是 CB-xx" in e for e in _errors(d))


def test_evidence_missing_warn_or_error():
    d = _debt()
    d["entries"][2]["evidence"] = ["docs/reports/NO-SUCH-FILE.md"]
    loose = techdebt.validate_debt(d, root=REPO, strict=False)
    assert loose["errors"] == []
    assert any("evidence 路径不存在" in w for w in loose["warnings"])
    strict = techdebt.validate_debt(d, root=REPO, strict=True)
    assert any("evidence 路径不存在" in e for e in strict["errors"])


def test_empty_entries_and_schema():
    d = _debt()
    d["entries"] = []
    assert any("entries 必须是非空列表" in e for e in _errors(d))
    with pytest.raises(ValueError, match="schema"):
        bad = _debt()
        bad["schema"] = 9
        import tempfile
        with tempfile.TemporaryDirectory() as td:
            fp = Path(td) / "x.json"
            fp.write_text(json.dumps(bad), encoding="utf-8")
            techdebt.load_debt(fp)


def test_cli_fails_on_bad_ledger(tmp_path):
    d = _debt()
    d["entries"][0]["closed_by"] = ""
    j = tmp_path / "bad.json"
    j.write_text(json.dumps(d, ensure_ascii=False), encoding="utf-8")
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.techdebt", "--write",
         "--json", str(j), "--md", str(tmp_path / "bad.md")],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 1
    assert "[FAIL]" in cp.stdout and "closed_by" in cp.stdout
    assert not (tmp_path / "bad.md").exists()
