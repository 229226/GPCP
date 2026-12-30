"""S6：统一门禁模板（tools/gate_template.py + docs/contracts/gate-plan.json）单测。

覆盖：
1. plan 校验（schema/id 重复/未知 kind/缺字段）；
2. rtl 门：mock 命令写 dump → 0x600d PASS；exit_code 非 0x600d / timeout / 命令失败 /
   checker 失败 → FAIL；dump 缺失 → FAIL；
3. ab 门：逐字一致 PASS（diff=0 + cycles 比值/指纹）；字不同或 exit_code 非 600d → FAIL；
4. ppa 门：解析 synth/sta → 面积增长/fmax/WNS 判定 PASS/FAIL；
5. dry-run 不执行命令；`--only` 未知 id 报错；Markdown 报告含 PASS/FAIL；
6. 真实 plan：结构可加载、dry-run 全 7 门、静态门（同二进制 A/B + PPA）实跑 PASS。
"""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]        # cgracc/
REPO = ROOT.parent
GT_PATH = REPO / "tools" / "gate_template.py"
PLAN = REPO / "docs" / "contracts" / "gate-plan.json"


def _load_gt():
    spec = importlib.util.spec_from_file_location("gate_template", GT_PATH)
    mod = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(mod)
    return mod


gt = _load_gt()


def _dump(exit_code: str = "600d", timeout: int = 0, cycles: int = 100,
          words: list[int] | None = None) -> str:
    words = words if words is not None else [0x600D, 0x1234, 0x5678]
    lines = [f"cycles {cycles}", f"timeout {timeout}", f"exit_code {exit_code}"]
    for i, w in enumerate(words):
        lines.append(f"word {i} 0x{w:016x}")
    return "\n".join(lines) + "\n"


def _rtl_gate(tmp_path: Path, dump_text: str | None, *, rc: int = 0,
              checker: str = "", checker_args: list[str] | None = None) -> dict:
    dump = tmp_path / "d.txt"
    script = tmp_path / "mk.py"
    if dump_text is not None:
        body = f"import pathlib\npathlib.Path({str(dump)!r}).write_text({dump_text!r})\n"
    else:
        body = ("import pathlib\n"
                f"p = pathlib.Path({str(dump)!r})\n"
                "if p.exists(): p.unlink()\n")
    body += f"raise SystemExit({rc})\n"
    script.write_text(body, encoding="utf-8")
    g: dict = {"id": "g", "kind": "rtl", "cmd": [sys.executable, str(script)],
               "dump": "d.txt"}
    if checker:
        g["checker"] = checker
        g["checker_args"] = checker_args or []
    return g


# ---------------------------------------------------------------------------
# 计划校验
# ---------------------------------------------------------------------------

def test_load_plan_validation(tmp_path):
    good = {"schema": 1, "gates": [
        {"id": "a", "kind": "rtl", "cmd": ["true"], "dump": "x"},
    ]}
    p = tmp_path / "plan.json"
    p.write_text(json.dumps(good), encoding="utf-8")
    assert gt.load_plan(p)["gates"][0]["id"] == "a"

    with pytest.raises(ValueError, match="schema"):
        bad = dict(good, schema=2)
        p.write_text(json.dumps(bad), encoding="utf-8")
        gt.load_plan(p)
    with pytest.raises(ValueError, match="重复"):
        bad = {"schema": 1, "gates": [good["gates"][0], good["gates"][0]]}
        p.write_text(json.dumps(bad), encoding="utf-8")
        gt.load_plan(p)
    with pytest.raises(ValueError, match="kind"):
        p.write_text(json.dumps({"schema": 1, "gates": [
            {"id": "a", "kind": "nope"}]}), encoding="utf-8")
        gt.load_plan(p)
    with pytest.raises(ValueError, match="需要 a/b"):
        p.write_text(json.dumps({"schema": 1, "gates": [
            {"id": "a", "kind": "ab", "a": "x"}]}), encoding="utf-8")
        gt.load_plan(p)
    with pytest.raises(ValueError, match="无 gates"):
        p.write_text(json.dumps({"schema": 1, "gates": []}), encoding="utf-8")
        gt.load_plan(p)


# ---------------------------------------------------------------------------
# rtl 门
# ---------------------------------------------------------------------------

def test_rtl_gate_pass_and_fail(tmp_path):
    rep = gt.run_plan({"gates": [_rtl_gate(tmp_path, _dump(cycles=1234))]},
                      root=tmp_path, log_dir=tmp_path / "logs", tag="t")
    r = rep["gates"][0]
    assert r["status"] == "PASS" and r["cycles"] == 1234
    assert r["exit_code"] == "0x600d" and r["timeout"] == 0
    assert (tmp_path / "logs" / "S6-gate-t-g.log").is_file()

    # exit_code 非 600d → FAIL
    rep = gt.run_plan({"gates": [_rtl_gate(tmp_path, _dump(exit_code="0"))]},
                      root=tmp_path, log_dir=tmp_path / "logs")
    assert rep["gates"][0]["status"] == "FAIL"
    # timeout 非零 → FAIL
    rep = gt.run_plan({"gates": [_rtl_gate(tmp_path, _dump(timeout=1))]},
                      root=tmp_path, log_dir=tmp_path / "logs")
    assert rep["gates"][0]["status"] == "FAIL"
    # 命令失败 → FAIL
    rep = gt.run_plan({"gates": [_rtl_gate(tmp_path, _dump(), rc=2)]},
                      root=tmp_path, log_dir=tmp_path / "logs")
    assert rep["gates"][0]["status"] == "FAIL" and rep["gates"][0]["rc"] == 2
    # dump 缺失 → FAIL
    rep = gt.run_plan({"gates": [_rtl_gate(tmp_path, None)]},
                      root=tmp_path, log_dir=tmp_path / "logs")
    assert rep["gates"][0]["status"] == "FAIL" and "dump 不存在" in rep["gates"][0]["error"]
    assert rep["summary"]["all_pass"] is False


def test_rtl_gate_with_checker(tmp_path):
    ck_ok = tmp_path / "ck_ok.py"
    ck_ok.write_text("print('[PASS]')\n", encoding="utf-8")
    rep = gt.run_plan({"gates": [_rtl_gate(tmp_path, _dump(), checker="ck_ok.py")]},
                      root=tmp_path, log_dir=tmp_path / "logs")
    assert rep["gates"][0]["status"] == "PASS"
    assert rep["gates"][0]["checker_rc"] == 0

    ck_bad = tmp_path / "ck_bad.py"
    ck_bad.write_text("import sys; print('[FAIL]'); sys.exit(1)\n", encoding="utf-8")
    rep = gt.run_plan({"gates": [_rtl_gate(tmp_path, _dump(), checker="ck_bad.py")]},
                      root=tmp_path, log_dir=tmp_path / "logs")
    assert rep["gates"][0]["status"] == "FAIL"
    assert rep["gates"][0]["checker_rc"] == 1


def test_replay_existing_rtl_gate(tmp_path):
    (tmp_path / "d.txt").write_text(_dump(cycles=777), encoding="utf-8")
    gate = {"id": "g", "kind": "rtl",
            "cmd": [sys.executable, "-c", "raise SystemExit(9)"],
            "dump": "d.txt"}
    r = gt.run_plan({"gates": [gate]}, root=tmp_path, replay_existing=True)["gates"][0]
    assert r["status"] == "PASS" and r["cycles"] == 777 and r["replayed"] is True
    (tmp_path / "d.txt").write_text(_dump(exit_code="0"), encoding="utf-8")
    r = gt.run_plan({"gates": [gate]}, root=tmp_path, replay_existing=True)["gates"][0]
    assert r["status"] == "FAIL"
    (tmp_path / "d.txt").unlink()
    r = gt.run_plan({"gates": [gate]}, root=tmp_path, replay_existing=True)["gates"][0]
    assert r["status"] == "FAIL" and "dump 不存在" in r["error"]
    # 非 replay 模式会真的执行 cmd（rc=9 → FAIL，且不会读旧 dump）
    r = gt.run_plan({"gates": [gate]}, root=tmp_path, log_dir=tmp_path / "logs")["gates"][0]
    assert r["status"] == "FAIL" and r["rc"] == 9 and "replayed" not in r


def test_dry_run_does_not_execute(tmp_path):
    gate = _rtl_gate(tmp_path, _dump())
    rep = gt.run_plan({"gates": [gate]}, root=tmp_path, dry_run=True)
    assert rep["gates"][0]["status"] == "dry-run"
    assert not (tmp_path / "d.txt").exists()
    assert rep["summary"]["all_pass"] is True
    assert rep["summary"]["dry_run"] == 1


# ---------------------------------------------------------------------------
# ab 门
# ---------------------------------------------------------------------------

def test_ab_gate_identical_and_mismatch(tmp_path):
    (tmp_path / "a.txt").write_text(_dump(cycles=100), encoding="utf-8")
    (tmp_path / "b.txt").write_text(_dump(cycles=400), encoding="utf-8")
    gate = {"id": "ab", "kind": "ab", "mode": "same_binary",
            "a": "a.txt", "b": "b.txt", "words": 6}
    r = gt.run_plan({"gates": [gate]}, root=tmp_path)["gates"][0]
    assert r["status"] == "PASS" and r["word_diffs"] == 0
    assert r["speedup_b_over_a"] == pytest.approx(4.0)
    assert r["fp_a"] == r["fp_b"]

    # 第 3 个 64-bit word（words32[4]）不同 → 定位 first_diff=4
    (tmp_path / "b.txt").write_text(_dump(cycles=400, words=[0x600D, 0x1234, 0x9999]),
                                    encoding="utf-8")
    r = gt.run_plan({"gates": [gate]}, root=tmp_path)["gates"][0]
    assert r["status"] == "FAIL" and r["word_diffs"] == 1 and r["first_diff"] == 4

    (tmp_path / "b.txt").write_text(_dump(exit_code="0"), encoding="utf-8")
    r = gt.run_plan({"gates": [gate]}, root=tmp_path)["gates"][0]
    assert r["status"] == "FAIL"

    gate_missing = dict(gate, a="nope.txt")
    r = gt.run_plan({"gates": [gate_missing]}, root=tmp_path)["gates"][0]
    assert r["status"] == "FAIL" and r["error"] == "a/b dump 缺失"


# ---------------------------------------------------------------------------
# ppa 门
# ---------------------------------------------------------------------------

SYNTH_OK = """\
   100 1.5E+05 cells
   Area for cell type \\foo is unknown!
   Chip area for module '\\cgra_top_tiled': 364492.086000
     of which used for sequential elements: 81501.336000 (22.36%)
"""
STA_OK = """\
worst slack max 0.1120
WORST_SLACK 0.11198464694740284
Freq(MHz) 529.656709826629
"""


def test_ppa_gate_pass_and_thresholds(tmp_path):
    (tmp_path / "s.txt").write_text(SYNTH_OK, encoding="utf-8")
    (tmp_path / "t.log").write_text(STA_OK, encoding="utf-8")
    gate = {"id": "ppa", "kind": "ppa", "synth": "s.txt", "sta": "t.log",
            "baseline_area_um2": 361599.07, "prev_area_um2": 362723.984,
            "max_area_growth_pct": 5.0, "min_fmax_mhz": 500.0}
    r = gt.run_plan({"gates": [gate]}, root=tmp_path)["gates"][0]
    assert r["status"] == "PASS"
    assert r["cells"] == 100 and r["area_um2"] == pytest.approx(364492.086)
    assert r["area_growth_pct"] == pytest.approx(0.800, abs=0.002)
    assert r["area_growth_vs_prev_pct"] == pytest.approx(0.487, abs=0.002)
    assert r["fmax_mhz"] == pytest.approx(529.657) and r["worst_slack_ns"] > 0

    # 面积超 5% → FAIL
    (tmp_path / "s.txt").write_text(SYNTH_OK.replace("364492.086000", "390000.0"),
                                    encoding="utf-8")
    r = gt.run_plan({"gates": [gate]}, root=tmp_path)["gates"][0]
    assert r["status"] == "FAIL"
    # fmax < 500 → FAIL
    (tmp_path / "s.txt").write_text(SYNTH_OK, encoding="utf-8")
    (tmp_path / "t.log").write_text(STA_OK.replace("529.656709826629", "480.0"),
                                    encoding="utf-8")
    r = gt.run_plan({"gates": [gate]}, root=tmp_path)["gates"][0]
    assert r["status"] == "FAIL"
    # 缺文件 → ERROR
    r = gt.run_plan({"gates": [dict(gate, synth="missing.txt")]}, root=tmp_path)["gates"][0]
    assert r["status"] == "ERROR"


# ---------------------------------------------------------------------------
# 报告 / 真实 plan
# ---------------------------------------------------------------------------

def test_markdown_report_and_only_selection(tmp_path):
    (tmp_path / "a.txt").write_text(_dump(cycles=100), encoding="utf-8")
    (tmp_path / "b.txt").write_text(_dump(cycles=200), encoding="utf-8")
    plan = {"title": "t", "gates": [
        _rtl_gate(tmp_path, _dump()),
        {"id": "ab", "kind": "ab", "a": "a.txt", "b": "b.txt", "words": 6},
    ]}
    rep = gt.run_plan(plan, root=tmp_path, log_dir=tmp_path / "logs", tag="x")
    md = gt.format_md(rep)
    assert "| g |" in md and "| ab |" in md and "**PASS**" in md
    assert "first_diff" not in md or "diff=0" in md
    sub = gt.run_plan(plan, root=tmp_path, only=["ab"], log_dir=tmp_path / "logs")
    assert [r["id"] for r in sub["gates"]] == ["ab"]
    with pytest.raises(ValueError, match="未知 gate"):
        gt.run_plan(plan, root=tmp_path, only=["nope"])


def test_repository_gate_plan_dry_run_and_static_gates():
    plan = gt.load_plan(PLAN)
    ids = [g["id"] for g in plan["gates"]]
    assert ids == ["wifi_11be", "nr_tiled_smoke", "lte_pdsch", "wifi_ldpc",
                   "wifi_ldpc_rtdesc", "ab_samebin_tiled", "ppa_cgra_top_tiled"]
    # 静态门（同二进制 A/B + PPA）依赖的工作区文件：PPA 数据入库，A/B dump 是本地
    # 构建产物（build_tiled/ 不入库，干净 clone 中不存在）→ 缺任一即跳过静态段。
    miss = []
    for gid, keys in (("ab_samebin_tiled", ("a", "b")),
                      ("ppa_cgra_top_tiled", ("synth", "sta"))):
        g = next(x for x in plan["gates"] if x["id"] == gid)
        miss += [g[k] for k in keys if not (REPO / g[k]).is_file()]
    # dry-run：rtl 门只展开命令不执行（5 个）；ab/ppa 是静态文件解析，照常评估（2 个）
    rep = gt.run_plan(plan, root=REPO, dry_run=True)
    assert rep["summary"]["dry_run"] == 5
    w = rep["gates"][0]
    assert "run-wlbench-wifi-11be" in " ".join(w["cmd"])
    assert "/mnt/" in " ".join(w["cmd"]) or str(REPO) in " ".join(w["cmd"])
    if miss:
        pytest.skip(f"静态门数据文件缺失（干净 clone 无本地 A/B dump）: {miss}")
    assert rep["summary"]["pass"] == 2
    assert rep["summary"]["all_pass"] is True
    rep = gt.run_plan(plan, root=REPO, only=["ab_samebin_tiled",
                                             "ppa_cgra_top_tiled"])
    assert rep["summary"]["all_pass"] is True, json.dumps(rep, ensure_ascii=False, indent=1)
    ab = rep["gates"][0]
    assert ab["word_diffs"] == 0 and ab["words_checked"] == 309
    assert ab["cycles_a"] == 1345111 and ab["cycles_b"] == 7667147
    ppa = rep["gates"][1]
    assert ppa["cells"] == 242048
    assert ppa["area_um2"] == pytest.approx(364492.086)
    assert ppa["area_growth_pct"] <= 5.0 and ppa["fmax_mhz"] >= 500.0
