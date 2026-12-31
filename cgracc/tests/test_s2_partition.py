"""S2：SoC 级代价模型（cost.SocCostModel/Roofline/Calibration）+ 代价驱动划分（partition）单测。"""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.archreg import load_arch
from cgracc.cost import Calibration, Roofline, SocCostModel
from cgracc.ir.workload import Workload
from cgracc.partition import plan_partition

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parent
CHAIN = ROOT / "workloads" / "lte_pdsch_chain.json"
HELDOUT = ROOT / "workloads" / "heldout_48.json"
GP_TARGETS = REPO / "GPCP_RTL" / "compiler" / "targets"
G4 = REPO / "docs" / "history" / "data" / "P2.G4.json"


def _wl(ops, tensors=None, name="s2sync"):
    return Workload.from_dict({"name": name, "tensors": tensors or [], "ops": ops})


# ---------------------------------------------------------------------------
# SocCostModel：容量 / 带宽 / 启动开销
# ---------------------------------------------------------------------------

def test_soc_model_from_target_geometry():
    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    soc = SocCostModel.from_target(model)
    assert (soc.spad_words, soc.tiles) == (128, 16)
    assert (soc.beat_bits, soc.max_burst_beats) == (64, 32)
    # 缺 target 时退回默认，且可覆盖
    d = SocCostModel.from_target(None)
    assert d.spad_words == 2048 and d.tiles == 1 and d.speedup_prior is None
    o = SocCostModel.from_target(model, install_cyc=0.0, speedup_prior=3.0)
    assert o.install_cyc == 0.0 and o.speedup_prior == 3.0


def test_bulk_cycles_burst_vs_single_and_chunking():
    soc = SocCostModel(spad_words=128, tiles=16, beat_bits=64, max_burst_beats=32)
    # 8 字 = 4 beats → 一笔 burst 19+3×4 = 31（远低于 4×43.7）
    assert soc.bulk_cycles(8) == pytest.approx(31.0)
    assert soc.bulk_cycles(0) == 0.0
    # 513 字 → 257 beats → 9 笔 burst（8×32 + 1）= 9×19 + 257×3
    assert soc.bulk_cycles(513) == pytest.approx(9 * 19.0 + 257 * 3.0)
    # 超过 dma_max_words 分块累加：1024+8 字 = 两笔（512 beats + 4 beats）
    expect = (16 * 19.0 + 512 * 3.0) + 31.0
    assert soc.bulk_cycles(1032) == pytest.approx(expect)
    # 若 burst 固定开销极高，plan_bulk 退 single（代价模型驱动选型）
    slow = SocCostModel(burst_base_cyc=1e4, burst_beat_cyc=100.0)
    assert slow.bulk_cycles(8) == pytest.approx(4 * 43.7)


def test_roofline_compute_and_memory_bound():
    soc = SocCostModel(ddr_bytes_per_cycle=8.0)
    rf = soc.roofline(100, 64, 0, actual_cycles=150)
    assert isinstance(rf, Roofline)
    assert rf.memory_cycles == pytest.approx(32.0)       # 64 字 × 4B / 8 B/拍
    assert rf.ideal_cycles == pytest.approx(100.0)
    assert rf.bottleneck == "compute"
    assert rf.efficiency == pytest.approx(100 / 150)
    rf2 = soc.roofline(10, 200, 0, actual_cycles=120)
    assert rf2.memory_cycles == pytest.approx(100.0)
    assert rf2.bottleneck == "memory" and rf2.ideal_cycles == pytest.approx(100.0)
    assert soc.roofline(50, 50, 50).bottleneck == "balanced"


def test_cgra_op_cost_breakdown():
    soc = SocCostModel(spad_words=128, tiles=16, beat_bits=64, max_burst_beats=32)
    op = Workload.from_dict({"name": "t", "tensors": [], "ops": [
        {"id": "k", "engine": "cgra", "cycles": 500, "io_included": False,
         "ddr_in_words": 16, "ddr_out_words": 8}]}).op("k")
    cg = soc.cgra_op_cost(op)
    assert cg["compute"] == pytest.approx(500)
    assert cg["transfer"] == pytest.approx(soc.bulk_cycles(16) + soc.bulk_cycles(8))
    assert cg["transfer"] == pytest.approx(43.0 + 31.0)   # 8 beats / 4 beats
    assert cg["call"] == pytest.approx(117.0)
    assert cg["install"] == pytest.approx(1225.0)
    assert cg["total"] == pytest.approx(1225 + 500 + 74 + 117)
    # io_included：搬运已含在阶段拍数里 → transfer=0
    op2 = Workload.from_dict({"name": "t", "tensors": [], "ops": [
        {"id": "k", "engine": "cgra", "cycles": 500, "io_included": True,
         "ddr_in_words": 16, "ddr_out_words": 8}]}).op("k")
    assert soc.cgra_op_cost(op2)["transfer"] == 0.0
    # runs=3：首装一次，其余按调用次数
    op3 = Workload.from_dict({"name": "t", "tensors": [], "ops": [
        {"id": "k", "engine": "cgra", "cycles": 500, "runs": 3,
         "io_included": True}]}).op("k")
    assert soc.cgra_op_cost(op3)["total"] == pytest.approx(1225 + 3 * 500 + 3 * 117)
    # 没有微码拍数（cpu-only 算子）→ 不构成 CGRA 选项（total=0）
    op4 = Workload.from_dict({"name": "t", "tensors": [], "ops": [
        {"id": "c", "engine": "cpu", "cycles": 300}]}).op("c")
    assert soc.cgra_op_cost(op4)["total"] == 0.0


def test_cpu_op_cost_sources():
    soc = SocCostModel(speedup_prior=5.0)
    op_cpu = Workload.from_dict({"name": "t", "tensors": [], "ops": [
        {"id": "c", "engine": "cpu", "cycles": 300}]}).op("c")
    assert soc.cpu_op_cost(op_cpu) == (300.0, "measured")
    op_both = Workload.from_dict({"name": "t", "tensors": [], "ops": [
        {"id": "k", "engine": "cgra", "cycles": 600, "cpu_cycles": 4000,
         "cgra_cycles": 600}]}).op("k")
    assert soc.cpu_op_cost(op_both) == (4000.0, "measured")
    op_prior = Workload.from_dict({"name": "t", "tensors": [], "ops": [
        {"id": "k", "engine": "cgra", "cycles": 600, "cgra_cycles": 600}]}).op("k")
    assert soc.cpu_op_cost(op_prior) == (3000.0, "prior")
    assert soc.cpu_op_cost(op_prior, allow_prior=False) == (None, "none")
    assert SocCostModel().cpu_op_cost(op_prior) == (None, "none")


# ---------------------------------------------------------------------------
# Calibration：E0–E4 / coverage ledger / held-out 审计回灌
# ---------------------------------------------------------------------------

@pytest.mark.skipif(not (REPO / "docs" / "coverage_ledger.json").is_file(),
                    reason="coverage ledger 不在仓库")
def test_calibration_load_from_repo():
    cal = Calibration.load(REPO)
    assert cal is not None
    # coverage ledger 的实测加速比：2.08 / 42.67 / 2.95 / 7.14 → 中位 5.045
    assert len(cal.speedups) == 4
    assert cal.speedup_prior == pytest.approx(5.045, abs=0.01)
    # offload_coverage = 可下沉 CPU 拍 / 净基带 CPU 拍
    wifi = cal.offload_coverage["wifi_11be"]
    assert wifi == pytest.approx(404238 / (404238 + 593763 + 281606), rel=1e-6)
    assert cal.amdahl_max["wifi_11be"] == pytest.approx(1 / (1 - wifi))
    # 回灌的 held-out 审计
    assert cal.heldout["suite_size"] == 48 and cal.heldout["passed"] == 35
    # bench ladder 证据级别
    assert "E0" in cal.evidence and cal.evidence["E0"]["targets"] > 0
    assert any("coverage_ledger" in s for s in cal.sources)
    assert any("bench_ladder" in s for s in cal.sources)
    txt = cal.summary()
    assert "speedup_prior=" in txt and "held-out 48" in txt and "E0×" in txt


def test_calibration_missing_dir_returns_none(tmp_path):
    assert Calibration.load(tmp_path) is None


# ---------------------------------------------------------------------------
# plan_partition：门控 / 净收益 / 先验 / 临界 runs
# ---------------------------------------------------------------------------

def _soc(**kw):
    base = dict(spad_words=64, tiles=2, beat_bits=64, max_burst_beats=32,
                install_cyc=1225.0, call_overhead_cyc=117.0)
    base.update(kw)
    return SocCostModel(**base)


def test_blocker_and_spad_gates():
    wl = _wl([
        {"id": "blocked", "engine": "cgra", "cycles": 500, "cgra_cycles": 500,
         "cpu_cycles": 9000, "blockers": ["CONTROL-非结构化控制流"]},
        {"id": "toobig", "engine": "cgra", "cycles": 500, "cgra_cycles": 500,
         "cpu_cycles": 9000, "spad_words": 200},
        {"id": "ok", "engine": "cgra", "cycles": 500, "cgra_cycles": 500,
         "cpu_cycles": 9000, "spad_words": 24},
    ])
    plan = plan_partition(wl, soc=_soc(), calibration=None, allow_prior=False)
    D = {d.op: d for d in plan.decisions}
    assert D["blocked"].engine_out == "cpu" and not D["blocked"].eligible
    assert "blocker: CONTROL" in D["blocked"].reason
    assert D["toobig"].engine_out == "cpu" and "RESOURCE-SPAD容量" in D["toobig"].reason
    assert D["ok"].engine_out == "cgra" and D["ok"].eligible
    assert plan.counts["host_blocked"] == 2 and plan.counts["cgra"] == 1


def test_net_gain_and_net_loss_with_breakeven():
    # io_included=True → transfer=0；cgra_total = 1225 + cycles + 117×runs
    wl = _wl([
        {"id": "big", "engine": "cgra", "cycles": 500, "cgra_cycles": 500,
         "cpu_cycles": 10000, "io_included": True},
        {"id": "tiny", "engine": "cgra", "cycles": 100, "cgra_cycles": 100,
         "cpu_cycles": 300, "io_included": True},
        {"id": "many", "engine": "cgra", "cycles": 100, "cgra_cycles": 100,
         "cpu_cycles": 300, "io_included": True, "runs": 20},
    ])
    plan = plan_partition(wl, soc=_soc(), calibration=None, allow_prior=False)
    D = {d.op: d for d in plan.decisions}
    assert D["big"].engine_out == "cgra"
    assert D["big"].cgra_total == pytest.approx(1225 + 500 + 117)
    assert D["big"].savings == pytest.approx(10000 - 1842)
    assert "净收益" in D["big"].reason and "measured" in D["big"].reason
    # tiny：1442 > 300 → 净亏；临界 runs = floor(1225/(300−100−117))+1 = 15
    assert D["tiny"].engine_out == "cpu"
    assert D["tiny"].savings == pytest.approx(300 - 1442)
    assert D["tiny"].breakeven_runs == 15
    assert "净亏" in D["tiny"].reason and "临界 runs=15" in D["tiny"].reason
    # many：runs=20 → cpu 6000 vs cgra 1225+20×(100+117)=5565 → 净收益
    assert D["many"].engine_out == "cgra"
    assert D["many"].cgra_total == pytest.approx(1225 + 20 * 217)
    assert plan.counts["cgra"] == 2 and plan.counts["host_netloss"] == 1
    # 全局指标：可评估 3 个；cpu 基线 = 10000+300+6000
    assert plan.evaluable == 3 and plan.cpu_prior == 0
    assert plan.cpu_baseline == pytest.approx(16300)
    assert plan.cpu_measured == pytest.approx(16300)
    assert plan.planned_serial == pytest.approx(1842 + 300 + 5565)
    assert plan.cpu_baseline / plan.planned_serial > 1.0
    txt = plan.summary()
    assert "partition s2sync" in txt and "净收益" in txt and "净亏" in txt


def test_prior_estimation_and_allow_prior_false():
    wl = _wl([{"id": "k", "engine": "cgra", "cycles": 600, "cgra_cycles": 600,
               "io_included": True}])
    # 先验 5× → cpu 估计 3000 vs cgra 1942 → 净收益 +1058，cpu_src=prior
    plan = plan_partition(wl, soc=_soc(speedup_prior=5.0), calibration=None)
    d = plan.decisions[0]
    assert d.engine_out == "cgra" and d.cpu_src == "prior"
    assert d.cpu_cycles == pytest.approx(3000)
    assert d.savings == pytest.approx(3000 - 1942)
    assert plan.cpu_prior == pytest.approx(3000) and plan.cpu_measured == 0
    txt = plan.summary()
    assert "先验估计" in txt and "estimate" in txt
    # 不用先验 → 缺 CPU 代价，保留原引擎（不瞎猜）
    plan2 = plan_partition(wl, soc=_soc(), calibration=None, allow_prior=False)
    d2 = plan2.decisions[0]
    assert d2.engine_out == "cgra" and d2.cpu_src == "none"
    assert "缺 CPU 代价" in d2.reason
    assert plan2.counts["kept_original"] == 1 and plan2.evaluable == 0


def test_cpu_only_ops_keep_original_engine():
    wl = _wl([
        {"id": "cpuop", "engine": "cpu", "cycles": 400},
        {"id": "cgraop", "engine": "cgra", "cycles": 500, "cgra_cycles": 500,
         "cpu_cycles": 9000},
    ])
    plan = plan_partition(wl, soc=_soc(), calibration=None, allow_prior=False)
    D = {d.op: d for d in plan.decisions}
    assert D["cpuop"].engine_out == "cpu" and D["cpuop"].eligible
    assert "无 CGRA 微码代价" in D["cpuop"].reason
    assert D["cpuop"].cgra_compute == 0 and D["cpuop"].roofline == {}
    assert D["cgraop"].engine_out == "cgra"
    assert plan.counts["kept_original"] == 1 and plan.counts["cgra"] == 1
    assert plan.evaluable == 2 and plan.cpu_baseline == pytest.approx(400 + 9000)


def test_search_finds_joint_overlap_pair():
    # 对称两算子链：单个下沉各净亏 80，但成对下沉后 B 的输入装载被 A 计算掩盖 400 → 联合净赚 240
    tensors = [
        {"id": "x", "kind": "ddr", "layout": {"words": 280}},
        {"id": "y", "kind": "ddr", "layout": {"words": 280}, "producer": "a"},
        {"id": "z", "kind": "ddr", "layout": {"words": 280}, "producer": "b"},
    ]
    ops = [
        {"id": "a", "engine": "cgra", "inputs": ["x"], "outputs": ["y"],
         "cycles": 400, "cgra_cycles": 400, "cpu_cycles": 1600,
         "spad_words": 24, "ddr_in_words": 280, "ddr_out_words": 280},
        {"id": "b", "engine": "cgra", "inputs": ["y"], "outputs": ["z"],
         "cycles": 400, "cgra_cycles": 400, "cpu_cycles": 1600,
         "spad_words": 24, "ddr_in_words": 280, "ddr_out_words": 280},
    ]
    soc = _soc(install_cyc=200.0, call_overhead_cyc=50.0)  # spad 64：2×24≤64 可双缓冲
    wl = _wl(ops, tensors)
    load_a = soc.bulk_cycles(280, "load")
    store_a = soc.bulk_cycles(280, "store")
    cgra_a = 200 + 400 + load_a + store_a + 50
    assert load_a == pytest.approx(515.0)                  # 280 字=140 beats→5 burst=95+420
    assert cgra_a == pytest.approx(1680.0)
    # 不搜索（逐算子独立）：两个都净亏 → 都留 CPU
    p0 = plan_partition(wl, soc=soc, calibration=None, allow_prior=False, search=False)
    D0 = {d.op: d for d in p0.decisions}
    assert D0["a"].engine_out == "cpu" and D0["b"].engine_out == "cpu"
    assert D0["a"].savings == pytest.approx(1600 - 1680)
    assert p0.cpu_makespan == pytest.approx(3200)
    # 搜索：成对翻转到 CGRA，吃掉 B 输入装载重叠（min(400, 515)=400）
    p1 = plan_partition(wl, soc=soc, calibration=None, allow_prior=False, search=True)
    D1 = {d.op: d for d in p1.decisions}
    assert D1["a"].engine_out == "cgra" and D1["b"].engine_out == "cgra"
    assert len(p1.search_steps) == 1
    assert p1.search_steps[0]["ops"] == ["a", "b"]
    assert p1.planned_makespan == pytest.approx(2 * 1680 - 400)   # 2960 < 3200
    assert p1.planned_makespan < p1.cpu_makespan
    assert "search:" in D1["b"].search_note
    assert p1.counts["cgra"] == 2


# ---------------------------------------------------------------------------
# 真实整链：LTE PDSCH（3 个 CGRA 阶段 + 8 个 CPU 阶段）
# ---------------------------------------------------------------------------

@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_lte_chain_offload_plan():
    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    wl = Workload.load(CHAIN)
    plan = plan_partition(wl, model)
    D = {d.op: d for d in plan.decisions}
    assert plan.counts == {"cgra": 3, "host_blocked": 0, "host_netloss": 0,
                           "kept_original": 8}
    for op in ("ofdm_modulate", "ofdm_demodulate", "decode"):
        assert D[op].engine_out == "cgra" and D[op].cgra_compute > 0
        assert D[op].cgra_transfer == 0.0           # io_included → 搬运已含
    for op in ("transport_block", "encode", "dmrs", "map_to_grid", "estimate",
               "equalise", "demap", "modulate"):
        assert D[op].engine_out == "cpu" and "无 CGRA 微码代价" in D[op].reason
    # 3 个 cgra 阶段的 CPU 侧是 ledger 先验（5.04×），8 个 cpu 阶段是实测
    assert plan.evaluable == 11 and plan.unknown_cpu == 0
    assert plan.cpu_prior > 0 and plan.cpu_measured > 0
    # 规划串行 = 3 个 cgra 实测代价（含首装/调用）+ 8 个 cpu 实测拍数
    assert plan.planned_serial == pytest.approx(695317 + 501635 + 797462 + 3 * (1225 + 117)
                                              + 4543 + 22979 + 17460 + 8591 + 23252
                                              + 3113 + 10409 + 30255)
    # 不用先验：8 个 cpu 阶段可评估、3 个 cgra 阶段保留原引擎
    p2 = plan_partition(wl, model, allow_prior=False)
    assert p2.counts["kept_original"] == 11 and p2.evaluable == 8
    assert p2.cpu_prior == 0
    assert "含先验" in plan.summary()


# ---------------------------------------------------------------------------
# 冻结 held-out 48：与 blocker 审计一致 + 代价驱动建议
# ---------------------------------------------------------------------------

@pytest.mark.skipif(not HELDOUT.is_file() or not G4.is_file(),
                    reason="held-out 48 代价集未生成（tools/s2_heldout_costs.py）")
def test_heldout_48_blocker_consistency_and_cost_decisions():
    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    wl = Workload.load(str(HELDOUT))
    plan = plan_partition(wl, model)
    g4 = json.loads(G4.read_text(encoding="utf-8"))
    rows = g4["rows"]
    audit_compilable = {r["function"] for r in rows if r["compilable"]}
    audit_host = {r["function"] for r in rows if not r["compilable"]}
    D = {d.op: d for d in plan.decisions}
    assert len(D) == 48 and len(audit_compilable) == 35 and len(audit_host) == 13
    # 一致性：blocker 判定与 G4 审计完全一致（不可编译 → host，可编译 → 候选）
    assert {op for op, d in D.items() if not d.eligible} == audit_host
    assert {op for op, d in D.items() if d.eligible} == audit_compilable
    for op in audit_host:
        assert D[op].engine_out == "cpu" and "blocker" in D[op].reason
    # 代价驱动：35 个候选里按净收益选 cgra / 净亏留 host（可解释），并给出临界 runs
    picked = {op for op, d in D.items() if d.engine_out == "cgra"}
    netloss = {op for op, d in D.items() if d.engine_out == "cpu" and d.eligible}
    assert picked | netloss == audit_compilable and not (picked & netloss)
    assert plan.counts["cgra"] == len(picked)
    assert plan.counts["host_netloss"] == len(netloss)
    assert plan.counts["host_blocked"] == 13
    for op in picked:
        assert D[op].savings > 0 and "净收益" in D[op].reason
        assert D[op].cpu_src == "prior"
    for op in netloss:
        assert D[op].savings <= 0 and "净亏" in D[op].reason
        # 多跑可回本时给临界 runs；若单次调用开销已吃掉全部增收则 None（跑多少都亏）
        if "临界 runs" in D[op].reason:
            assert D[op].breakeven_runs is not None and D[op].breakeven_runs > D[op].runs
        else:
            assert D[op].breakeven_runs is None
    # 每个决策都带可解释字段（Roofline + 代价分解）
    for d in plan.decisions:
        assert d.engine_out in ("cpu", "cgra")
        if d.eligible:
            assert d.roofline and "bottleneck" in d.roofline
            assert "ideal_cycles" in d.roofline and "actual_cycles" in d.roofline
    txt = plan.summary()
    assert "partition heldout_48" in txt


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_cli_offload_json(tmp_path):
    out = tmp_path / "offload.json"
    r = subprocess.run(
        [sys.executable, "-m", "cgracc", "workload", "--spec", str(CHAIN),
         "--arch", "gpcp_4x4_tiled", "--target-path", str(GP_TARGETS),
         "--offload", "--offload-json", str(out)],
        cwd=ROOT, capture_output=True, text=True)
    assert r.returncode == 0, r.stdout + r.stderr
    assert "partition lte_pdsch_rx_chain" in r.stdout
    assert "workload: OK" in r.stdout
    d = json.loads(out.read_text(encoding="utf-8"))
    assert d["totals"]["counts"]["cgra"] == 3
    assert len(d["decisions"]) == 11
    assert all("reason" in x and "roofline" in x for x in d["decisions"])
