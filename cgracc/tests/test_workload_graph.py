"""S0：workload 全局图 IR 单测（整链描述符 / 布局描述符 / 反填 / 查询 / 校验）。"""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.archreg import load_arch
from cgracc.ir.workload import BufferLayout, OpNode, Workload

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"
CHAIN = ROOT / "workloads" / "lte_pdsch_chain.json"
GP_TARGETS = ROOT.parent / "GPCP_RTL" / "compiler" / "targets"


# ---------------------------------------------------------------------------
# 真实整链（LTE PDSCH）
# ---------------------------------------------------------------------------

def test_chain_structure():
    wl = Workload.load(CHAIN)
    assert wl.name == "lte_pdsch_rx_chain"
    assert wl.target == "gpcp_4x4_tiled"
    assert len(wl.ops) == 11 and len(wl.tensors) == 14
    assert wl.validate() == []

    order = wl.topo_order()
    assert order[0] == "transport_block" and order[-1] == "decode"
    assert set(wl.predecessors()["map_to_grid"]) == {"modulate", "dmrs"}

    fft = wl.op("ofdm_modulate")
    assert fft.engine == "cgra" and fft.kernel == "wl_tiled_fft4096"
    assert fft.io_included is True             # 整段快照拍数已含 I/O
    wave = wl.tensor("td_wave")
    assert wave.producer == "ofdm_modulate"
    assert wave.layout.kind == "interleaved" and wave.layout.stride == 2
    assert wave.words == 17536
    # 数据边：grid -> ofdm_modulate -> td_wave -> ofdm_demodulate
    edges = {(t, p, c) for t, p, c in wl.data_edges()}
    assert ("grid", "map_to_grid", "ofdm_modulate") in edges
    assert ("td_wave", "ofdm_modulate", "ofdm_demodulate") in edges


def test_chain_queries():
    wl = Workload.load(CHAIN)
    assert wl.serial_cycles() == pytest.approx(2115016)   # P4.10 prof 11 阶段之和
    cp, path = wl.critical_path()
    assert cp == pytest.approx(2106425)
    assert path == ("transport_block", "encode", "modulate", "map_to_grid",
                    "ofdm_modulate", "ofdm_demodulate", "estimate",
                    "equalise", "demap", "decode")
    # dmrs（8,591）不在关键路径上，可由并发掩盖
    assert wl.overlappable_cycles() == pytest.approx(8591)
    assert "dmrs" not in path

    assert wl.ddr_traffic_words() == 44516
    assert wl.io_words("ddr") == (20, 26)
    assert wl.const_words() == 18688 + 25
    assert wl.peak_spad_words() == 100

    dom = wl.domains()
    assert set(dom) == {"serial", "par:config"}
    assert dom["par:config"] == ("dmrs",)
    assert len(dom["serial"]) == 10
    assert wl.parallel_width() == 1

    text = wl.summary()
    assert "lte_pdsch_rx_chain" in text
    assert "2,115,016" in text and "2,106,425" in text
    assert "峰值 SPAD 100" in text
    assert "par:config=1" in text


# ---------------------------------------------------------------------------
# 最小布局描述符（CB-03）
# ---------------------------------------------------------------------------

def test_buffer_layout_offsets():
    lin = BufferLayout("linear", words=8, stride=2)
    assert lin.offset(3) == 6 and lin.span(4) == 7
    assert lin.access_matrix(2) == ((0,), (2,))

    inter = BufferLayout("interleaved", words=8, stride=2)
    assert [inter.offset(0, 0), inter.offset(0, 1), inter.offset(3, 1)] == [0, 1, 7]
    assert inter.span(4, 2) == 8
    assert inter.access_matrix(2, 2) == ((0, 1), (2, 3))

    plan = BufferLayout("planar", words=8, stride=1, plane_words=4)
    assert [plan.offset(0, 1), plan.offset(2, 1)] == [4, 6]
    assert plan.span(4, 2) == 8
    assert plan.access_matrix(2, 2) == ((0, 4), (1, 5))

    assert BufferLayout.from_dict({"kind": "interleaved", "words": 4}).stride == 2
    assert BufferLayout.from_dict({"words": 4}).kind == "linear"


def test_buffer_layout_validation():
    assert BufferLayout("linear", words=4).validate() == []
    assert BufferLayout("interleaved", words=4, stride=2).validate() == []
    assert BufferLayout("planar", words=8, plane_words=4).validate() == []

    bad_kind = BufferLayout("bogus", words=4).validate()
    assert any("kind" in s for s in bad_kind)
    bad_inter = BufferLayout("interleaved", words=4, stride=1).validate()
    assert any("stride" in s for s in bad_inter)
    bad_planar = BufferLayout("planar", words=4).validate()
    assert any("plane_words" in s for s in bad_planar)
    assert any("align" in s for s in BufferLayout("linear", words=4, align_words=3).validate())


# ---------------------------------------------------------------------------
# 反填：manifest.json / partition.json
# ---------------------------------------------------------------------------

def test_from_manifest():
    man = [
        {"name": "k_add", "segments": [10, 20], "input_words": {"%0": 16},
         "output_words": {"%1": 4}, "scalars": {"%2": 0, "%3": 1}},
        {"name": "k_ret", "segments": [7], "input_words": {},
         "output_words": {}, "scalars": {"%0": 0}},
    ]
    wl = Workload.from_manifest(man)
    assert [o.id for o in wl.ops] == ["k_add", "k_ret"]
    a = wl.op("k_add")
    assert a.engine == "cgra" and a.kernel == "k_add"
    assert a.cycles == pytest.approx(30) and a.segments == (10.0, 20.0)
    assert (a.ddr_in_words, a.ddr_out_words, a.spad_words) == (16, 4, 22)
    assert wl.validate() == []
    assert wl.topo_order() == ("k_add", "k_ret")


def test_from_partition_with_manifest():
    part = {
        "schema": 1, "src": "/tmp/mixed.c", "target": "gpcp_4x4_tiled",
        "summary": {"functions": 2, "kernels": 1, "hosts": 1, "stubs": 1},
        "functions": [
            {"name": "host_loop", "kind": "host", "reason": "control_flow",
             "blockers": ["control_flow"], "features": [], "calls": ["vec_add8"]},
            {"name": "vec_add8", "kind": "kernel", "nodes": 8, "segments": [12],
             "stub": True, "reason": "", "features": ["loop"]},
        ],
    }
    man = [{"name": "vec_add8", "segments": [12],
            "input_words": {"%0": 16, "%1": 16}, "output_words": {"%2": 16},
            "scalars": {}}]

    wl = Workload.from_artifacts(partition=part, manifest=man)
    assert wl.name == "partition" and wl.target == "gpcp_4x4_tiled"
    assert {o.id for o in wl.ops} == {"host_loop", "vec_add8"}
    h = wl.op("host_loop")
    assert h.engine == "cpu" and h.blockers == ("control_flow",)
    assert h.reason == "control_flow"
    k = wl.op("vec_add8")
    assert k.engine == "cgra" and k.cycles == pytest.approx(12)
    assert k.spad_words == 48 and k.features == ("loop",)
    assert k.after == ("host_loop",)
    assert wl.predecessors()["vec_add8"] == ("host_loop",)
    assert wl.topo_order() == ("host_loop", "vec_add8")
    assert wl.validate() == []

    # 无 manifest 时也能反填：拍数回落 partition 的 segments
    wl2 = Workload.from_partition(part)
    assert wl2.op("vec_add8").cycles == pytest.approx(12)
    assert wl2.op("vec_add8").spad_words == 0
    assert wl2.serial_cycles() == pytest.approx(12)


# ---------------------------------------------------------------------------
# 校验：环 / 坏引用 / 引擎 / 目标容量
# ---------------------------------------------------------------------------

def test_cycle_is_detected():
    cyc = {"name": "cyc", "tensors": [
        {"id": "t1", "kind": "ddr", "layout": {"words": 4}, "producer": "a"},
        {"id": "t2", "kind": "ddr", "layout": {"words": 4}, "producer": "b"}],
        "ops": [{"id": "a", "inputs": ["t2"], "outputs": ["t1"]},
                {"id": "b", "inputs": ["t1"], "outputs": ["t2"]}]}
    wl = Workload.from_dict(cyc)
    with pytest.raises(ValueError):
        wl.topo_order()
    issues = wl.validate()
    assert any("环" in s for s in issues)
    # 有环时 summary 也不能崩
    assert "不可用" in wl.summary()


def test_bad_refs_and_fields():
    bad = {"name": "bad",
           "tensors": [{"id": "t", "kind": "weird", "layout": {"kind": "bogus"}}],
           "ops": [{"id": "x", "engine": "gpu", "inputs": ["missing"],
                    "outputs": ["t"], "after": ["nobody"], "runs": 0}]}
    issues = Workload.from_dict(bad).validate()
    assert any("未知 kind" in s for s in issues)
    assert any("layout.kind" in s for s in issues)
    assert any("engine" in s for s in issues)
    assert any("'missing'" in s for s in issues)
    assert any("producer" in s for s in issues)
    assert any("'nobody'" in s for s in issues)
    assert any("runs" in s for s in issues)


def test_validate_against_target_spad():
    model, _ = load_arch("ref_4x4", [TARGETS])
    assert Workload.load(CHAIN).validate(model) == []

    small = Workload.from_dict({
        "name": "small", "ops": [{"id": "k", "engine": "cgra", "spad_words": 4096}]})
    issues = small.validate(model)          # ref_4x4 spad = 2048 字
    assert any("超过目标 SPAD 容量" in s for s in issues)


@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_chain_fits_tiled_spad():
    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    assert model.store["spad"].private and model.store["spad"].words_per_tile == 128
    wl = Workload.load(CHAIN)
    assert wl.validate(model) == []         # 峰值 100 字 ≤ 每 tile 128 字

    over = Workload.from_dict({
        "name": "over", "ops": [{"id": "k", "engine": "cgra", "spad_words": 200}]})
    issues = over.validate(model)
    assert any("超过目标 SPAD 容量 128" in s for s in issues)


# ---------------------------------------------------------------------------
# 其它：runs/启动开销、SPAD 生命周期、序列化、CLI
# ---------------------------------------------------------------------------

def test_runs_and_launch_cycles():
    o = OpNode(id="k", engine="cgra", cycles=100, runs=4, launch_cycles=32)
    assert o.total_cycles() == pytest.approx(4 * 132)
    wl = Workload(name="w", ops=(o,))
    assert wl.serial_cycles() == pytest.approx(528)
    assert wl.ddr_traffic_words() == 0


def test_peak_spad_liveness():
    data = {"name": "live", "tensors": [
        {"id": "a", "kind": "spad", "layout": {"words": 40}},
        {"id": "b", "kind": "spad", "layout": {"words": 30}, "producer": "k1"},
        {"id": "c", "kind": "spad", "layout": {"words": 50}, "producer": "k2"}],
        "ops": [
            {"id": "k1", "inputs": ["a"], "outputs": ["b"], "cycles": 10, "spad_words": 16},
            {"id": "k2", "inputs": ["b"], "outputs": ["c"], "cycles": 10, "spad_words": 20}]}
    wl = Workload.from_dict(data)
    assert wl.validate() == []
    # k1 期间 a(40)+工作区16=56；k2 期间 b(30)+工作区20=50；c 产出后 50
    assert wl.peak_spad_words() == 56


def test_serialization_roundtrip(tmp_path):
    wl = Workload.load(CHAIN)
    d = wl.to_dict()
    wl2 = Workload.from_dict(json.loads(json.dumps(d)))
    assert wl2.to_dict() == d
    out = tmp_path / "wl.json"
    wl.save(out)
    assert Workload.load(out).to_dict() == d


def test_cli_workload(tmp_path):
    out = tmp_path / "wl.json"
    r = subprocess.run(
        [sys.executable, "-m", "cgracc", "workload", "--spec", str(CHAIN),
         "--json", str(out)],
        cwd=ROOT, capture_output=True, text=True)
    assert r.returncode == 0, r.stdout + r.stderr
    assert "workload: OK" in r.stdout
    assert "lte_pdsch_rx_chain" in r.stdout
    assert Workload.load(out).to_dict() == Workload.load(CHAIN).to_dict()

    # 坏描述符：非零退出并给出可读错误
    bad = tmp_path / "bad.json"
    bad.write_text('{"name": "bad", "ops": [{"id": "a", "inputs": ["nope"]}]}',
                   encoding="utf-8")
    r2 = subprocess.run(
        [sys.executable, "-m", "cgracc", "workload", "--spec", str(bad)],
        cwd=ROOT, capture_output=True, text=True)
    assert r2.returncode == 1
    assert "[FAIL]" in r2.stdout
