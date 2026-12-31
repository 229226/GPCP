"""S5：`dse`（设计空间探索 / auto-tuning）+ 配置库 + 预测误差报告 单测。

覆盖：
1. 框架：Knob/DesignSpace 过滤与顺序、grid/coordinate/random 搜索、预算、
   不可行/异常配置处理、Pareto（去重）、baseline 优先 tie-break；
2. 评估器：FFT256 搬运配置（S1.4 标定模型：全单拍 981,391 → spair/tburst
   210,933；W 非常驻 476,201）、memplan 存储/搬运 knob 的方向性（pipeline /
   burst 上限 / dma_mode）、xfer `modes` 强制过滤；
3. 第二条整链：LTE PDSCH 整链 384 组存储/搬运/调度配置穷举 = 基线等价（无更优）；
4. 配置库：`configs/library.json` 落盘/重载/内容与重生成一致；
5. 预测误差报告：`configs/anchors.json` → MAPE 1.59% / max 4.46%（21 行），
   2 个离群项（Viterbi prep 估计、S4 未校准 est）被排除。
"""
from __future__ import annotations

import json
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.dse import (MEM_BASELINE, MEM_KNOBS, SCHED_BASELINE, SCHED_KNOBS,
                        FFT256_BASELINE, FFT256_KNOBS, ConfigLibrary, DesignSpace,
                        EvalResult, Knob, fft256_chain_evaluator,
                        format_prediction_error, memplan_evaluator,
                        prediction_error, schedule_evaluator, search)
from cgracc.ir.workload import Workload
from cgracc.xfer import (fft256_chain_model, fft256_stage2_transfer,
                         fft256_stage3_pairs, plan_pairs)

ROOT = Path(__file__).resolve().parents[1]
CFG = ROOT / "configs"
LIB = CFG / "library.json"
ANCHORS = CFG / "anchors.json"
LTE = ROOT / "workloads" / "lte_pdsch_chain.json"
GP_TARGETS = ROOT.parent / "GPCP_RTL" / "compiler" / "targets"


# ---------------------------------------------------------------------------
# 框架语义
# ---------------------------------------------------------------------------

def test_design_space_product_order_and_constraint():
    space = DesignSpace(knobs=(Knob("a", (1, 2)), Knob("b", ("x", "y"))),
                        constraint=lambda c: not (c["a"] == 2 and c["b"] == "x"))
    assert space.names() == ("a", "b")
    assert space.size() == 3
    assert space.configs() == [
        {"a": 1, "b": "x"}, {"a": 1, "b": "y"}, {"a": 2, "b": "y"}]
    assert space.knob_dict()["a"]["values"] == [1, 2]


def _quad_eval(cfg):
    x, y = cfg["x"], cfg["y"]
    return EvalResult(objective=float((x - 2) ** 2 + (y - 1) ** 2),
                      metrics={"x": x, "y": y})


def test_search_grid_coordinate_random_and_budget():
    space = DesignSpace(knobs=(Knob("x", (0, 1, 2, 3)), Knob("y", (0, 1, 2))))
    base = {"x": 0, "y": 0}
    g = search(space, _quad_eval, baseline=base, strategy="grid")
    assert (g.space_size, g.evaluated, g.feasible) == (12, 12, 12)
    assert g.best_config == {"x": 2, "y": 1} and g.best.objective == 0.0
    assert g.baseline.objective == pytest.approx(5.0)
    assert g.improvement == pytest.approx(5.0)

    # coordinate：从基线出发坐标下降到同一最优（可分离二次）
    c = search(space, _quad_eval, baseline=base, strategy="coordinate")
    assert c.best_config == {"x": 2, "y": 1} and c.best.objective == 0.0
    assert c.evaluated < g.evaluated        # 坐标下降少评

    # random：有种子确定、样本量=budget
    r1 = search(space, _quad_eval, baseline=base, strategy="random", budget=5, seed=7)
    r2 = search(space, _quad_eval, baseline=base, strategy="random", budget=5, seed=7)
    assert r1.evaluated == 5 and r2.evaluated == 5
    assert r1.best_config == r2.best_config and r1.best.objective == r2.best.objective
    assert r1.best.objective >= 0.0

    with pytest.raises(ValueError):
        search(space, _quad_eval, strategy="grid", budget=3)
    with pytest.raises(ValueError):
        search(space, _quad_eval, strategy="bogus")


def test_search_handles_infeasible_and_exceptions():
    space = DesignSpace(knobs=(Knob("v", (0, 1, 2)),))

    def ev(cfg):
        if cfg["v"] == 0:
            return EvalResult(objective=0.0, feasible=False, issues=("bad",))
        if cfg["v"] == 1:
            raise ValueError("非法配置")
        return EvalResult(objective=10.0, metrics={"v": 2})

    res = search(space, ev, strategy="grid")
    assert res.evaluated == 3 and res.feasible == 1
    assert res.best_config == {"v": 2} and res.best.objective == 10.0
    bad = {(c["v"]): r for c, r in res.results}
    assert not bad[0].feasible and bad[0].issues == ("bad",)
    assert not bad[1].feasible and "ValueError" in bad[1].issues[0]


def test_search_tie_prefers_baseline_and_pareto_dedupes():
    space = DesignSpace(knobs=(Knob("k", ("a", "b", "c")),))
    ev = lambda cfg: EvalResult(objective=5.0, metrics={"m": 1})  # noqa: E731
    base = {"k": "b"}
    res = search(space, ev, baseline=base, strategy="grid", pareto_keys=("m",))
    assert res.best_config == base and res.improvement == 0.0
    assert len(res.pareto) == 1           # 相同 objective/metrics 去重
    assert res.pareto[0]["objective"] == 5.0

    # 两目标前沿：a 低 objective 高 m、b 高 objective 低 m；mid 两项都不优于 a → 被支配
    space2 = DesignSpace(knobs=(Knob("k", ("a", "b", "mid")),))
    def ev2(cfg):
        m = {"a": 10.0, "b": 1.0, "mid": 10.0}[cfg["k"]]
        o = {"a": 1.0, "b": 9.0, "mid": 5.0}[cfg["k"]]
        return EvalResult(objective=o, metrics={"m": m})
    r2 = search(space2, ev2, strategy="grid", pareto_keys=("m",))
    assert [p["config"]["k"] for p in r2.pareto] == ["a", "b"]   # mid 被 a 支配


# ---------------------------------------------------------------------------
# FFT256 搬运配置评估器（S1.4 标定模型）
# ---------------------------------------------------------------------------

def test_fft256_dse_finds_spair_tburst_over_hand_single_baseline():
    space = DesignSpace(knobs=FFT256_KNOBS)
    res = search(space, fft256_chain_evaluator(6), baseline=FFT256_BASELINE,
                 strategy="grid", name="wifi_fft256_chain")
    assert res.space_size == 128 and res.evaluated == 128
    assert res.feasible == 54             # 各 stage 仅 1 种 burst 模式合法
    auto = fft256_chain_model(6)
    single = fft256_chain_model(6, modes={1: ("single",), 2: ("single",),
                                          3: ("single",)})
    assert res.best.objective == pytest.approx(auto["total"], abs=0.5)
    assert res.baseline.objective == pytest.approx(single["total"], abs=0.5)
    assert res.best.objective == pytest.approx(210933.4, abs=1.0)
    assert res.baseline.objective == pytest.approx(981391.0, abs=1.0)
    assert res.improvement == pytest.approx(770457.6, abs=1.0)
    assert res.best_config == {"stage1_mode": "auto", "stage2_mode": "auto",
                               "stage3_mode": "auto", "w_resident": True}
    # 非法模式（stage1/2 tburst、stage3 spair）被记为不可行
    infeas = [r for c, r in res.results
              if c["stage1_mode"] == "tburst" or c["stage3_mode"] == "spair"]
    assert infeas and all(not r.feasible for r in infeas)
    assert any("无合法搬运模式" in (r.issues[0] if r.issues else "")
               for r in infeas)
    # stage2 W 非常驻（每 run 重装）显著更贵：+48 次 W 单拍 gather
    wno = search(space, fft256_chain_evaluator(6), baseline=FFT256_BASELINE,
                 strategy="grid")
    by_cfg = {(c["stage1_mode"], c["stage2_mode"], c["stage3_mode"],
               c["w_resident"]): r for c, r in wno.results}
    assert by_cfg[("auto", "auto", "auto", False)].objective == pytest.approx(
        476201.0, abs=5.0)


def test_xfer_forced_modes_and_stage2_w_resident_models():
    with pytest.raises(ValueError, match="无合法搬运模式"):
        plan_pairs(fft256_stage3_pairs(), "gather", modes=("spair",))
    p = plan_pairs(fft256_stage3_pairs(), "gather", modes=("single",))
    assert p.mode == "single" and p.n_single == 256
    s2r = fft256_stage2_transfer(6)
    assert s2r["w_mode"] == "resident"
    assert s2r["w_resident"] == pytest.approx(128 * 43.0 + 140)
    s2n = fft256_stage2_transfer(6, w_resident=False)
    assert s2n["w_mode"] == "per_run"
    assert s2n["w_resident"] == pytest.approx(48 * (128 * 43.0 + 140))
    # 单拍强制：stage3 单拍流水 256 笔/run，比 tburst 贵得多
    t3 = fft256_chain_model(6, modes={3: ("single",)})
    assert t3["total"] > fft256_chain_model(6)["total"] + 250000


# ---------------------------------------------------------------------------
# memplan / sched 评估器（knob 方向性）
# ---------------------------------------------------------------------------

GEOM = dict(spad_words=64, tiles=2, beat_bits=64, max_burst_beats=32)


def _wl_two_op():
    return Workload.from_dict({
        "name": "dse2",
        "tensors": [
            {"id": "x", "kind": "ddr", "layout": {"words": 120}},
            {"id": "y", "kind": "ddr", "layout": {"words": 120}, "producer": "a"},
            {"id": "z", "kind": "ddr", "layout": {"words": 120}, "producer": "b"},
        ],
        "ops": [
            {"id": "a", "engine": "cgra", "inputs": ["x"], "outputs": ["y"],
             "cycles": 100, "spad_words": 24},
            {"id": "b", "engine": "cgra", "inputs": ["y"], "outputs": ["z"],
             "cycles": 200, "spad_words": 24},
        ],
    })


def test_memplan_evaluator_knob_directions_and_schedule_evaluator():
    wl = _wl_two_op()
    ev = memplan_evaluator(wl, **GEOM)
    base = ev(MEM_BASELINE)
    assert base.feasible
    assert set(base.metrics) >= {"serial_cycles", "pipelined_cycles", "move_cycles",
                                 "overlap_saved", "ddr_total_words",
                                 "spad_peak_per_tile", "n_moves"}
    off = ev(dict(MEM_BASELINE, pipeline=False))
    assert off.objective > base.objective            # 关双缓冲 → 无预取重叠
    assert off.metrics["overlap_saved"] == 0.0
    small_burst = ev(dict(MEM_BASELINE, max_burst_beats=8))
    assert small_burst.objective > base.objective    # burst 短 → 笔数多、开销大
    single = ev(dict(MEM_BASELINE, dma_mode="single"))
    assert single.objective > base.objective         # 强制单拍更贵

    # grid 从「保守手调基线」出发能找到更优配置
    space = DesignSpace(knobs=MEM_KNOBS)
    hand = {"pipeline": False, "dma_max_words": 128, "max_burst_beats": 8,
            "dma_mode": "single"}
    res = search(space, ev, baseline=hand, strategy="grid", name="dse2")
    assert res.space_size == 48 and res.evaluated == 48
    assert res.best.objective < res.baseline.objective
    assert res.improvement > 0
    assert res.best_config["dma_mode"] == "auto"
    assert res.best_config["pipeline"] is True
    assert res.best_config["max_burst_beats"] == 32

    sev = schedule_evaluator(wl, **GEOM)
    s_base = sev(SCHED_BASELINE)
    assert s_base.feasible and s_base.metrics["makespan"] > 0


# ---------------------------------------------------------------------------
# 第二条整链：LTE PDSCH 整链（io_included 快照 → 配置空间内基线最优）
# ---------------------------------------------------------------------------

@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_lte_chain_dse_all_configs_tie_baseline_optimal():
    from cgracc.archreg import load_arch

    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    wl = Workload.load(LTE)
    space = DesignSpace(knobs=SCHED_KNOBS)
    res = search(space, schedule_evaluator(wl, model), baseline=SCHED_BASELINE,
                 strategy="grid", pareto_keys=("ddr_total_words",),
                 name=wl.name)
    assert res.space_size == 384 and res.evaluated == 384 and res.feasible == 384
    assert res.baseline.objective == pytest.approx(2115016.0)
    assert res.best.objective == pytest.approx(2115016.0)
    assert res.best_config == SCHED_BASELINE      # tie → 基线优先
    assert res.improvement == pytest.approx(0.0)
    assert all(abs(r.objective - 2115016.0) < 1e-6 for _, r in res.results)
    assert len(res.pareto) == 1                   # 384 组全部等价 → 前沿单点


# ---------------------------------------------------------------------------
# 配置库与预测误差报告
# ---------------------------------------------------------------------------

def test_config_library_roundtrip_and_committed_entries(tmp_path):
    space = DesignSpace(knobs=(Knob("x", (0, 1, 2)),))
    res = search(space, lambda c: EvalResult(objective=float(abs(c["x"] - 1))),
                 baseline={"x": 0}, strategy="grid", name="toy")
    lib = ConfigLibrary(tmp_path / "lib.json")
    entry = lib.record("toy_chain", res, note="unit")
    assert entry["best"]["config"] == {"x": 1} and entry["improvement"] == 1.0
    lib2 = ConfigLibrary(tmp_path / "lib.json")
    assert lib2.list() == ["toy_chain"]
    assert lib2.best("toy_chain")["objective"] == 0.0
    # 覆盖同 id 可重复生成
    lib2.record("toy_chain", res, note="unit2")
    assert len(lib2.list()) == 1

    # 提交的配置库：两条 DSE 条目 + 关键数值
    assert LIB.is_file(), "缺少提交的 configs/library.json"
    committed = json.loads(LIB.read_text(encoding="utf-8"))
    ents = committed["entries"]
    assert {"wifi_fft256_chain", "lte_pdsch_rx_chain"} <= set(ents)
    fft = ents["wifi_fft256_chain"]
    assert fft["best"]["objective"] == pytest.approx(210933.4, abs=1.0)
    assert fft["baseline"]["objective"] == pytest.approx(981391.0, abs=1.0)
    assert fft["improvement"] == pytest.approx(770457.6, abs=1.0)
    assert fft["space_size"] == 128 and fft["evaluated"] == 128
    assert fft["feasible"] == 54
    lte = ents["lte_pdsch_rx_chain"]
    assert lte["best"]["objective"] == pytest.approx(2115016.0)
    assert lte["improvement"] == 0.0
    assert lte["space_size"] == 384 and lte["feasible"] == 384


@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_cli_regenerates_committed_library(tmp_path):
    lib = tmp_path / "library.json"
    cp1 = subprocess.run(
        [sys.executable, "-m", "cgracc.dse", "fft256", "--library", str(lib)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp1.returncode == 0, cp1.stdout + cp1.stderr
    assert "improvement vs baseline" in cp1.stdout
    cp2 = subprocess.run(
        [sys.executable, "-m", "cgracc.dse", "chain", "--spec", str(LTE),
         "--arch", "gpcp_4x4_tiled", "--target-path", str(GP_TARGETS),
         "--library", str(lib)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp2.returncode == 0, cp2.stdout + cp2.stderr
    assert "[lte_pdsch_rx_chain]" in cp2.stdout
    regen = json.loads(lib.read_text(encoding="utf-8"))
    committed = json.loads(LIB.read_text(encoding="utf-8"))
    assert regen == committed


def test_prediction_error_report_and_anchors():
    assert ANCHORS.is_file(), "缺少提交的 configs/anchors.json"
    doc = json.loads(ANCHORS.read_text(encoding="utf-8"))
    rep = prediction_error(doc["anchors"])
    assert rep["n"] == 21 and rep["excluded"] == 2
    assert rep["mape"] == pytest.approx(1.59, abs=0.05)
    assert rep["max_abs_pct"] == pytest.approx(4.46, abs=0.05)
    rows = {r["name"]: r for r in rep["rows"]}
    whole = rows["fft256 整链 nsym=6（S1.4 链模型）"]
    assert whole["err_pct"] == pytest.approx(-0.07, abs=0.01)
    vit = rows["viterbi 单拍异步节省/步（S3.1 调度模型）"]
    assert vit["include"] is False and vit["err_pct"] > 1000
    est = rows["wifi_ldpc 9-job 批量 makespan_est（S4 未校准 est）"]
    # C12 重标：meas 更新为 H-07 后 9-job 实测 1,460,936（校准式 pred≈meas，+0.14%）
    assert est["include"] is False and est["err_pct"] < 1
    txt = format_prediction_error(rep)
    assert "MAPE=1.59%" in txt and "[excluded]" in txt

    # CLI：pred 子命令可复现
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.dse", "pred", "--anchors", str(ANCHORS)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert "MAPE=1.59%" in cp.stdout
