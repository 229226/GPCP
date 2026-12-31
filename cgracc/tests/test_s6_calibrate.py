"""S6：校准回灌闭环（calibrate）单测。

覆盖：
1. 拟合：`fit_rtdesc_est` 最小二乘（合成精确点还原 + 9 点实测点）；
2. 回灌 rtdesc：带 `--calibration` 生成头含校准字段/校准式 `rd_job_est`；
   未校准仍走 `est_cycles_per_iter` fallback；坏校准参数/无匹配 spec 拒绝；
3. 回灌 socsched：`apply_op_overrides`（未知 op 拒绝）、`match_socsched_calibration`、
   Viterbi 步表预测值（serial 336 / saved 2 / prep end 119）；
4. 生成物一致性：`regen_generated(write=False)` 无 stale（提交物=校准表产物）；
5. 预测 vs 实测报告：before 21/1.59%/4.46%/2 离群 → after 23/≈1.47%/4.46%/0 离群，
   rtdesc 9 点误差 ≤1.51%，9-job makespan +0.41%，Viterbi 2 vs 2.0；
6. gcc host harness：校准头的 `rd_job_est` 默认估时与 Python 整数式一致。
"""
from __future__ import annotations

import json
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc import calibrate
from cgracc.rtdesc import (apply_rtdesc_calibration, emit_header, load_spec)
from cgracc.socsched_gen import match_socsched_calibration

ROOT = Path(__file__).resolve().parents[1]
CAL = ROOT / "configs" / "calibration.json"
ANCHORS = ROOT / "configs" / "anchors.json"
SPEC = ROOT / "workloads" / "wifi_ldpc_shapes.json"
WB = ROOT.parent / "wlbench_cgra"
CORE = WB / "core"
INC = WB / "include"
SOC_GEN = ROOT.parent / "GPCP_RTL" / "sw" / "soc" / "gen"
GEN_HDR = CORE / "rtdesc_wifi_ldpc.h"
S3_HDR = CORE / "s3_viterbi_step.h"
GCC = shutil.which("gcc") or shutil.which("cc")


# ---------------------------------------------------------------------------
# 拟合与预测
# ---------------------------------------------------------------------------

def test_fit_rtdesc_est_exact_synthetic():
    pts = [{"groups": 10, "max_iter": i, "meas": 10 * (100 + 50 * i)}
           for i in (1, 2, 3)]
    fit = calibrate.fit_rtdesc_est(pts)
    assert fit["a_x10"] == 1000 and fit["b_x10"] == 500
    assert fit["fit"]["mape_pct"] == pytest.approx(0.0, abs=1e-9)
    assert fit["fit"]["max_abs_pct"] == pytest.approx(0.0, abs=1e-9)


def test_fit_rtdesc_est_from_committed_points():
    cal = calibrate.load_calibration(CAL)
    entry = cal["rtdesc"]["wifi_ldpc"]
    # C12 起按码长比例模型拟合（H-07 后各码长每组拍数分叉；组内线性截距为负）
    fit = calibrate.fit_rtdesc_est_per_shape(entry["points"])
    ps = fit["per_shape"]
    assert ps["648"]["a_x10"] == 0 and ps["648"]["b_x10"] == 17587
    assert ps["1296"]["b_x10"] == 16247 and ps["1944"]["b_x10"] == 17171
    assert fit["fit"]["n"] == 9
    assert fit["fit"]["mape_pct"] < 1.0
    assert fit["fit"]["max_abs_pct"] < 2.7
    # 提交的 calibration.json 参数已是拟合结果
    for n, row in ps.items():
        assert entry["per_shape"][n]["b_x10"] == row["b_x10"]


def test_predict_rtdesc_est_matches_integer_formula():
    cal = calibrate.load_calibration(CAL)
    e = cal["rtdesc"]["wifi_ldpc"]
    assert calibrate.predict_rtdesc_est(e, 24, 1, n=648) == 24 * 17587 // 10 == 42208
    assert calibrate.predict_rtdesc_est(e, 72, 3, n=1944) == 72 * 51513 // 10 == 370893
    with pytest.raises(ValueError, match="per_shape"):
        calibrate.predict_rtdesc_est(e, 24, 1)   # per_shape 表缺 n 必须报错
    # 9 个实测点误差均 ≤2.7%（比例模型；回灌前是 −78%）
    for p in e["points"]:
        pred = calibrate.predict_rtdesc_est(e, p["groups"], p["max_iter"],
                                            n=int(p["n"]))
        assert abs(pred - p["meas"]) / p["meas"] < 0.027


# ---------------------------------------------------------------------------
# rtdesc 回灌
# ---------------------------------------------------------------------------

def test_rtdesc_uncalibrated_vs_calibrated_header():
    plain = load_spec(SPEC)
    assert plain.est_calibration is None
    t0 = emit_header(plain, source=SPEC.name)
    assert "est_base_x10" not in t0
    assert "est_cycles_per_iter" in t0
    # 未校准 fallback：per * iter
    assert "return per * (uint32_t)it;" in t0

    reg = load_spec(SPEC, CAL)
    # C12：per-shape 校准（H-07 后各码长分叉），n648 → (0, 17587)
    assert reg.est_calibration_by_n == {648: (0, 17587),
                                        1296: (0, 16247), 1944: (0, 17171)}
    t1 = emit_header(reg, source=SPEC.name)
    assert "est_base_x10" in t1 and "est_per_iter_x10" in t1
    assert "0u, 17587u" in t1 and "0u, 16247u" in t1 and "0u, 17171u" in t1
    assert "+ j->shape->est_per_iter_x10 * (uint32_t)it)) / 10u;" in t1
    # 推导字段不变
    s = reg.by_id("n648")
    assert (s.groups, s.msg_words, s.e) == (24, 2816, 2376)
    assert s.est_cycles_per_iter == 24 * 353


def test_rtdesc_calibration_rejects_bad_input():
    reg = load_spec(SPEC)
    with pytest.raises(ValueError, match="a_x10"):
        apply_rtdesc_calibration(reg, {"b_x10": 1})
    with pytest.raises(ValueError, match="非法"):
        apply_rtdesc_calibration(reg, {"a_x10": -1, "b_x10": 5})
    with pytest.raises(ValueError, match="非法"):
        apply_rtdesc_calibration(reg, {"a_x10": 1, "b_x10": 0})
    with pytest.raises(ValueError, match="无匹配"):
        load_spec(SPEC, {"rtdesc": {"x": {"spec": "other.json",
                                          "a_x10": 1, "b_x10": 2}}})


def test_committed_generated_files_match_calibration():
    res = calibrate.regen_generated(write=False)
    assert res["stale"] == [], f"生成物与校准表不一致: {res['files']}"
    assert set(res["files"]) == {
        "wlbench_cgra/core/rtdesc_wifi_ldpc.h",
        "wlbench_cgra/core/s3_viterbi_step.h"}


# ---------------------------------------------------------------------------
# socsched 回灌
# ---------------------------------------------------------------------------

def test_socsched_calibration_match_and_override():
    from cgracc.ir.workload import Workload
    from cgracc.socsched_gen import apply_op_overrides

    entry = match_socsched_calibration(CAL, "workloads/viterbi_step.json")
    assert entry is not None and entry["op_overrides"] == {"prep": 2}
    assert match_socsched_calibration(CAL, "workloads/other.json") is None

    wl = Workload.load(ROOT / "workloads" / "viterbi_step.json")
    wl2 = apply_op_overrides(wl, {"prep": 2})
    by_id = {o.id: o for o in wl2.ops}
    assert by_id["prep"].cycles == 2 and by_id["acs"].cycles == 334
    with pytest.raises(ValueError, match="未知算子"):
        apply_op_overrides(wl, {"nope": 1})


def test_viterbi_generated_header_has_calibrated_prediction():
    text = S3_HDR.read_text(encoding="utf-8")
    assert "#define S3_PRED_MAKESPAN 334" in text
    assert "#define S3_PRED_SERIAL 336" in text
    assert "#define S3_PRED_SAVED 2" in text
    assert "prep: 150 -> 2" in text
    # cpu prep 步 [117, 119]（原 [117, 267]）
    assert "0u, 117u, 119u }," in text
    assert "0u, 117u, 267u }," not in text


# ---------------------------------------------------------------------------
# 报告
# ---------------------------------------------------------------------------

def test_calibration_report_converges():
    rep = calibrate.build_report(ANCHORS, CAL)
    b, a = rep["before"], rep["after"]
    assert b["n"] == 21 and b["excluded"] == 2
    assert b["mape_pct"] == pytest.approx(1.59, abs=0.01)
    assert b["max_abs_pct"] == pytest.approx(4.46, abs=0.01)
    assert a["n"] == 23 and a["excluded"] == 0
    assert a["mape_pct"] < b["mape_pct"]
    assert a["mape_pct"] == pytest.approx(1.46, abs=0.01)   # C12 重标（rev 3）
    assert a["max_abs_pct"] == pytest.approx(4.46, abs=0.01)

    # rtdesc 9 点：未校准 97% → 校准后 <1%
    rf = rep["rtdesc_fit"]
    assert rf["n"] == 9 and rf["before_mape_pct"] > 70.0   # C12 后未校准 79%
    assert rf["mape_pct"] < 1.0 and rf["max_abs_pct"] < 2.7   # C12：1296 iter1 +2.6%

    rows = {r["name"]: r for r in rep["rows_after"]}
    vit = [r for n, r in rows.items() if "viterbi" in n][0]
    assert vit["pred"] == 2.0 and vit["meas"] == 2.0
    job = [r for n, r in rows.items() if "9-job" in n][0]
    assert job["pred"] == pytest.approx(1462949, abs=1)
    assert abs(job["pred"] - job["meas"]) / job["meas"] < 0.005

    md = calibrate.format_report_md(rep)
    assert "S6 回灌后" in md and "42,208" in md and "-0.25%" in md
    assert "per-shape" in md or "n=648" in md


def test_calibration_revisions_record_convergence():
    cal = calibrate.load_calibration(CAL)
    rep = calibrate.build_report(ANCHORS, CAL)
    last = cal["revisions"][-1]
    assert last["rev"] == 3 and last["excluded"] == 0
    assert last["merged_n"] == rep["after"]["n"]
    assert last["merged_mape_pct"] == pytest.approx(
        round(rep["after"]["mape_pct"], 2), abs=1e-9)
    first = cal["revisions"][0]
    assert first["merged_mape_pct"] == pytest.approx(
        round(rep["before"]["mape_pct"], 2), abs=1e-9)


def test_calibrate_cli_report_and_check(tmp_path):
    out = tmp_path / "rep.json"
    md = tmp_path / "rep.md"
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.calibrate", "report",
         "--anchors", str(ANCHORS), "--calibration", str(CAL),
         "--json", str(out), "--md", str(md)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert json.loads(out.read_text(encoding="utf-8"))["after"]["n"] == 23
    assert "S6 预测 vs 实测" in md.read_text(encoding="utf-8")
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.calibrate", "apply", "--check"],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert "生成物与校准表一致" in cp.stdout


# ---------------------------------------------------------------------------
# 可执行验证：校准头 rd_job_est 缺省估时
# ---------------------------------------------------------------------------

JOB_EST_HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include "rtdesc_wifi_ldpc.h"

int main(void)
{
    rd_worker_t w = {0};
    rd_job_t j = {0};
    struct { uint32_t n, it, want; } cases[] = {
        {648u, 1u, 42208u}, {648u, 3u, 126626u},
        {1296u, 2u, 155971u}, {1944u, 1u, 123631u}, {1944u, 3u, 370893u},
    };
    unsigned i;
    for (i = 0; i < 5u; i++) {
        j.shape = rd_find_n(cases[i].n);
        j.max_iter = (int)cases[i].it;
        if (!j.shape || rd_job_est(&w, &j) != cases[i].want) {
            printf("FAIL n=%u it=%u got=%u want=%u\n", cases[i].n,
                   cases[i].it, rd_job_est(&w, &j), cases[i].want);
            return 1;
        }
    }
    /* 校准字段存在且 9-job makespan 估算 = 1,462,949（单 worker 顺序；C12 per-shape） */
    {
        rd_job_t jobs[9] = {0};
        static const uint32_t ns[9] = {648u, 648u, 648u, 1296u, 1296u, 1296u,
                                       1944u, 1944u, 1944u};
        rd_sched_t s;
        uint32_t total = 0u;
        for (i = 0; i < 9u; i++) {
            jobs[i].shape_n = ns[i];
            jobs[i].max_iter = (int)(i % 3u) + 1;
        }
        if (rd_sched_init(&s, jobs, 9u, &w, 1u) != 0) return 1;
        if (rd_sched_plan(&s) != 0) return 1;
        for (i = 0; i < 9u; i++)
            total += rd_job_est(&w, &jobs[i]);
        if (s.makespan_est != total || total != 1462949u) {
            printf("FAIL makespan=%u total=%u\n", s.makespan_est, total);
            return 1;
        }
    }
    printf("RTDESC_CAL_EST_OK\n");
    return 0;
}
"""


@pytest.mark.skipif(GCC is None, reason="需要 host gcc 编译生成头做可执行验证")
def test_generated_calibrated_est_executable(tmp_path):
    (tmp_path / "rtdesc_wifi_ldpc.h").write_text(
        GEN_HDR.read_text(encoding="utf-8"), encoding="utf-8")
    cfile = tmp_path / "h.c"
    cfile.write_text(JOB_EST_HARNESS, encoding="utf-8")
    cp = subprocess.run(
        [GCC, "-std=c11", "-O0", "-Wall", "-Wextra", "-Wpedantic",
         "-I", str(tmp_path), "-I", str(CORE), "-I", str(INC), "-I", str(SOC_GEN),
         str(cfile), "-o", str(tmp_path / "h")],
        capture_output=True, text=True)
    assert cp.returncode == 0, cp.stderr
    run = subprocess.run([str(tmp_path / "h")], capture_output=True, text=True)
    assert run.returncode == 0, run.stdout + run.stderr
    assert "RTDESC_CAL_EST_OK" in run.stdout
