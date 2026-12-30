"""S1：全程序内存/搬运规划（memplan）单测。"""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.archreg import load_arch
from cgracc.ir.workload import Workload
from cgracc.memplan import plan_workload, split_chunks

ROOT = Path(__file__).resolve().parents[1]
CHAIN = ROOT / "workloads" / "lte_pdsch_chain.json"
GP_TARGETS = ROOT.parent / "GPCP_RTL" / "compiler" / "targets"

GEOM = dict(spad_words=128, tiles=16, beat_bits=64, max_burst_beats=32)


def _two_op_chain(spad: int = 48, io_included: bool = False) -> Workload:
    data = {
        "name": "chain2",
        "tensors": [
            {"id": "x", "kind": "ddr", "layout": {"words": 64}},
            {"id": "y", "kind": "ddr", "layout": {"words": 64}, "producer": "a"},
            {"id": "z", "kind": "ddr", "layout": {"words": 64}, "producer": "b"},
        ],
        "ops": [
            {"id": "a", "engine": "cgra", "inputs": ["x"], "outputs": ["y"],
             "cycles": 1000, "spad_words": spad, "io_included": io_included},
            {"id": "b", "engine": "cgra", "inputs": ["y"], "outputs": ["z"],
             "cycles": 1000, "spad_words": spad, "io_included": io_included},
        ],
    }
    return Workload.from_dict(data)


# ---------------------------------------------------------------------------
# 切块
# ---------------------------------------------------------------------------

def test_split_chunks_even_and_bounded():
    assert split_chunks(0, 100) == ()
    assert split_chunks(960, 768) == (480, 480)
    chunks = split_chunks(17536, 768)
    assert len(chunks) == 23 and sum(chunks) == 17536
    assert chunks == (764,) * 22 + (728,)
    assert max(chunks) <= 768
    # 单块足够大时整块
    assert split_chunks(324, 1024) == (324,)
    # 块长按拍对齐（2 字），最后一块可为奇
    c = split_chunks(5, 1024)
    assert c == (5,)


# ---------------------------------------------------------------------------
# DDR 生命周期与复用
# ---------------------------------------------------------------------------

def test_ddr_lifetime_reuse():
    data = {
        "name": "reuse",
        "tensors": [
            {"id": "a", "kind": "ddr", "layout": {"words": 100}},
            {"id": "b", "kind": "ddr", "layout": {"words": 100}, "producer": "k1"},
            {"id": "c", "kind": "ddr", "layout": {"words": 100}, "producer": "k2"},
        ],
        "ops": [
            {"id": "k1", "engine": "cpu", "inputs": ["a"], "outputs": ["b"], "cycles": 10},
            {"id": "k2", "engine": "cpu", "inputs": ["b"], "outputs": ["c"], "cycles": 20},
        ],
    }
    plan = plan_workload(Workload.from_dict(data), **GEOM)
    A = {a.tensor: a for a in plan.allocs}
    assert (A["a"].addr, A["a"].words, A["a"].first, A["a"].last) == (0, 100, 0, 0)
    assert (A["b"].addr, A["b"].first, A["b"].last) == (100, 0, 1)
    # c 在 k2 才用（a 已释放）→ 复用 a 的地址 0
    assert (A["c"].addr, A["c"].first, A["c"].last) == (0, 1, 1)
    assert plan.ddr_total_words == 200          # 复用后峰值
    assert plan.ddr_sum_words == 300            # 无复用总量
    assert plan.const_words == 0
    assert plan.moves == ()
    assert plan.serial_cycles == pytest.approx(30)
    assert plan.pipelined_cycles == pytest.approx(30)
    assert plan.issues == ()


# ---------------------------------------------------------------------------
# 双缓冲 / 预取重叠
# ---------------------------------------------------------------------------

def test_pipeline_overlap_synthetic():
    wl = _two_op_chain(spad=48)
    plan = plan_workload(wl, **GEOM)
    S = {s.op: s for s in plan.slots}
    assert (S["a"].pages, S["a"].page) == (2, 0)
    assert (S["b"].pages, S["b"].page) == (2, 1)
    assert S["a"].load_cycles == pytest.approx(115)
    assert S["a"].store_cycles == pytest.approx(115)
    # 每块 64 字 = 32 beats = 1 笔 32-beat burst = 19+96
    assert plan.move_cycles == pytest.approx(4 * 115)
    assert plan.modeled_extra_cycles == pytest.approx(460)
    assert plan.serial_cycles == pytest.approx(2460)
    # b 的输入预取（115）被 a 的计算（1000）掩盖 → 省 115
    assert plan.pipelined_cycles == pytest.approx(2345)
    assert plan.overlap_saved == pytest.approx(115)
    assert plan.spad_peak_per_tile == 96
    # DDR 复用：x@0, y@64, z@0
    A = {a.tensor: a.addr for a in plan.allocs}
    assert (A["x"], A["y"], A["z"]) == (0, 64, 0)
    assert plan.ddr_total_words == 128 and plan.ddr_sum_words == 192


def test_pipeline_disabled_falls_back_to_serial():
    wl = _two_op_chain(spad=48)
    plan = plan_workload(wl, pipeline=False, **GEOM)
    assert all(s.pages == 1 and s.page is None for s in plan.slots)
    assert plan.pipelined_cycles == pytest.approx(plan.serial_cycles)
    assert plan.overlap_saved == pytest.approx(0)
    assert plan.serial_cycles == pytest.approx(2460)


def test_no_double_buffer_when_spad_too_small_for_two_pages():
    # spad_words=80 → 2×80=160 > 128 → 不能双缓冲 → 无预取重叠
    wl = _two_op_chain(spad=80)
    plan = plan_workload(wl, **GEOM)
    assert all(s.pages == 1 and s.page is None for s in plan.slots)
    assert plan.overlap_saved == pytest.approx(0)
    assert plan.spad_peak_per_tile == 80


def test_io_included_ops_do_not_add_moves_or_overlap():
    wl = _two_op_chain(spad=48, io_included=True)
    plan = plan_workload(wl, **GEOM)
    assert plan.stage_cycles == pytest.approx(2000)
    assert plan.move_cycles == pytest.approx(460)          # 仍给出对照预算
    assert plan.modeled_extra_cycles == pytest.approx(0)   # 但已含在阶段拍数内
    assert plan.serial_cycles == pytest.approx(2000)
    assert plan.pipelined_cycles == pytest.approx(2000)
    assert plan.overlap_saved == pytest.approx(0)


# ---------------------------------------------------------------------------
# tiling + burst 选择 + 容量告警
# ---------------------------------------------------------------------------

def test_tiling_chunks_and_cost():
    data = {
        "name": "tile",
        "tensors": [
            {"id": "x", "kind": "ddr", "layout": {"words": 200}},
            {"id": "y", "kind": "ddr", "layout": {"words": 200}, "producer": "k"},
        ],
        "ops": [{"id": "k", "engine": "cgra", "inputs": ["x"], "outputs": ["y"],
                 "cycles": 500, "spad_words": 16}],
    }
    # spad_words=16, tiles=4 → chunk = min(64, 1024) = 64
    plan = plan_workload(Workload.from_dict(data), spad_words=16, tiles=4,
                         beat_bits=64, max_burst_beats=32)
    m = {(m.op, m.direction): m for m in plan.moves}[("k", "store")]
    assert m.chunks == (50, 50, 50, 50) and m.n_chunks == 4
    assert m.beats == 4 * 25
    # 每块 25 beats → 1 笔 25-beat burst = 19 + 75 = 94；4 块 = 376
    assert m.n_burst == 4 and m.mode == "burst"
    assert m.pred_cycles == pytest.approx(4 * (19.0 + 3.0 * 25))
    assert plan.issues == ()


def test_spad_overflow_reported():
    data = {
        "name": "over",
        "ops": [{"id": "k", "engine": "cgra", "cycles": 10, "spad_words": 200}],
    }
    plan = plan_workload(Workload.from_dict(data), **GEOM)
    assert any("spad_words=200 超过每 tile 容量 128" in s for s in plan.issues)
    assert "issues: " in plan.summary()


def test_manifest_derived_workload_gets_synth_moves():
    man = [
        {"name": "k1", "segments": [100], "input_words": {"%0": 16},
         "output_words": {"%1": 8}, "scalars": {"%2": 0}},
        {"name": "k2", "segments": [50], "input_words": {"%0": 8},
         "output_words": {}, "scalars": {}},
    ]
    plan = plan_workload(Workload.from_manifest(man), **GEOM)
    keys = {(m.op, m.tensor, m.direction) for m in plan.moves}
    assert keys == {("k1", "k1:in", "load"), ("k1", "k1:out", "store"),
                    ("k2", "k2:in", "load")}
    # k1.in 16 字=8 beats=1 笔 burst=43；k1.out/k2.in 8 字=4 beats=31
    assert plan.move_cycles == pytest.approx(43 + 31 + 31)
    assert plan.modeled_extra_cycles == pytest.approx(105)
    assert plan.serial_cycles == pytest.approx(255)
    # k2 的输入（31）可被 k1 计算（100）掩盖
    assert plan.overlap_saved == pytest.approx(31)
    assert plan.pipelined_cycles == pytest.approx(224)
    S = {s.op: s for s in plan.slots}
    assert (S["k1"].pages, S["k1"].page) == (2, 0)
    assert (S["k2"].pages, S["k2"].page) == (2, 1)
    assert plan.issues == ()


# ---------------------------------------------------------------------------
# 真实整链：LTE PDSCH
# ---------------------------------------------------------------------------

@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_lte_chain_memplan():
    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    plan = plan_workload(Workload.load(CHAIN), model)
    assert plan.issues == ()
    assert (plan.spad_per_tile, plan.tiles) == (128, 16)
    assert (plan.beat_bits, plan.max_burst_beats) == (64, 32)

    # DDR：const 钉在 0..18,713；动态区复用后峰值 19,622；arena 合计 38,335
    A = {a.tensor: a for a in plan.allocs}
    assert plan.const_words == 18713
    assert (A["twiddle"].addr, A["twiddle"].space) == (0, "const")
    assert (A["scr_table"].addr, A["scr_table"].space) == (18688, "const")
    assert (A["td_wave"].addr, A["td_wave"].words) == (20799, 17536)
    assert A["rx_grid"].addr == 18839          # 复用 coded_bits 释放的洞
    assert A["llr_tuple"].addr == 18713        # 复用动态区头部
    assert plan.ddr_total_words == 38335
    assert plan.ddr_sum_words == 40449
    # 不变式：存活区间重叠的动态张量，地址区间不得重叠
    ddr = [a for a in plan.allocs if a.space == "ddr"]
    for i, a in enumerate(ddr):
        for b in ddr[i + 1:]:
            if a.first <= b.last and b.first <= a.last:
                assert a.addr + a.words <= b.addr or b.addr + b.words <= a.addr

    # 搬运计划：6 条（两个 FFT 阶段各 load+store，Turbo 译码 load+store）
    M = {(m.op, m.tensor): m for m in plan.moves}
    assert set(M) == {("ofdm_modulate", "grid"), ("ofdm_modulate", "td_wave"),
                      ("ofdm_demodulate", "td_wave"), ("ofdm_demodulate", "rx_grid"),
                      ("decode", "llr_tuple"), ("decode", "rx_info")}
    g = M[("ofdm_modulate", "grid")]
    assert g.direction == "load" and g.chunks == (480, 480) and g.mode == "burst"
    assert g.n_burst == 16 and g.pred_cycles == pytest.approx(1744)
    w = M[("ofdm_modulate", "td_wave")]
    assert w.direction == "store" and w.n_chunks == 23
    assert sum(w.chunks) == 17536 and max(w.chunks) == 764
    assert w.beats == 8768 and w.n_burst == 276
    assert w.pred_cycles == pytest.approx(31548)
    assert M[("ofdm_demodulate", "td_wave")].pred_cycles == pytest.approx(31548)
    assert M[("decode", "llr_tuple")].chunks == (324,)
    assert M[("decode", "llr_tuple")].pred_cycles == pytest.approx(600)
    assert M[("decode", "rx_info")].chunks == (26,)
    assert M[("decode", "rx_info")].pred_cycles == pytest.approx(58)

    # SPAD / 双缓冲：FFT 阶段 48/tile → 可双缓冲（p0/p1）；Turbo 100/tile → 单页
    S = {s.op: s for s in plan.slots}
    assert (S["ofdm_modulate"].pages, S["ofdm_modulate"].page) == (2, 0)
    assert (S["ofdm_demodulate"].pages, S["ofdm_demodulate"].page) == (2, 1)
    assert (S["decode"].pages, S["decode"].page) == (1, None)
    assert S["ofdm_modulate"].load_cycles == pytest.approx(1744)
    assert S["ofdm_modulate"].store_cycles == pytest.approx(31548)
    assert plan.spad_peak_per_tile == 100

    # 阶段拍数已含 I/O（io_included）→ 模型搬运只作对照，不叠加、不重叠
    assert plan.stage_cycles == pytest.approx(2115016)
    assert plan.move_cycles == pytest.approx(67242)
    assert plan.modeled_extra_cycles == pytest.approx(0)
    assert plan.serial_cycles == pytest.approx(2115016)
    assert plan.pipelined_cycles == pytest.approx(2115016)
    assert plan.overlap_saved == pytest.approx(0)

    text = plan.summary()
    assert "memplan lte_pdsch_rx_chain" in text and "spad=128/tile×16" in text
    assert "38,335" in text and "67,242" in text and "复用省 2,114" in text
    assert "issues: OK" in text


# ---------------------------------------------------------------------------
# 序列化与 CLI
# ---------------------------------------------------------------------------

def test_plan_save_json(tmp_path):
    plan = plan_workload(_two_op_chain(), **GEOM)
    out = tmp_path / "plan.json"
    plan.save(out)
    d = json.loads(out.read_text(encoding="utf-8"))
    assert d["geometry"] == {"spad_per_tile": 128, "tiles": 16, "beat_bits": 64,
                             "max_burst_beats": 32}
    assert d["totals"]["serial_cycles"] == pytest.approx(2460)
    assert d["totals"]["pipelined_cycles"] == pytest.approx(2345)
    assert len(d["moves"]) == 4 and len(d["allocs"]) == 3


def test_cli_plan_requires_arch():
    r = subprocess.run(
        [sys.executable, "-m", "cgracc", "workload", "--spec", str(CHAIN), "--plan"],
        cwd=ROOT, capture_output=True, text=True)
    assert r.returncode == 1
    assert "--plan 需要 --arch" in r.stdout


@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_cli_plan_with_target(tmp_path):
    out = tmp_path / "plan.json"
    r = subprocess.run(
        [sys.executable, "-m", "cgracc", "workload", "--spec", str(CHAIN),
         "--arch", "gpcp_4x4_tiled", "--target-path", str(GP_TARGETS),
         "--plan", "--plan-json", str(out)],
        cwd=ROOT, capture_output=True, text=True)
    assert r.returncode == 0, r.stdout + r.stderr
    assert "memplan lte_pdsch_rx_chain" in r.stdout
    assert "workload: OK" in r.stdout
    d = json.loads(out.read_text(encoding="utf-8"))
    assert d["totals"]["ddr_total_words"] == 38335
    assert d["issues"] == []


# ---------------------------------------------------------------------------
# S1.4：隐式 I/O 缓冲入 DDR 分配（manifest 反填的 workload 也有地址）
# ---------------------------------------------------------------------------

def test_manifest_derived_workload_gets_implicit_allocs():
    man = [
        {"name": "k1", "segments": [100], "input_words": {"%0": 16},
         "output_words": {"%1": 8}, "scalars": {"%2": 0}},
        {"name": "k2", "segments": [50], "input_words": {"%0": 8},
         "output_words": {}, "scalars": {}},
    ]
    plan = plan_workload(Workload.from_manifest(man), **GEOM)
    A = {a.tensor: a for a in plan.allocs}
    assert set(A) == {"k1:in", "k1:out", "k2:in"}
    assert all(a.space == "ddr" for a in plan.allocs)
    assert (A["k1:in"].words, A["k1:out"].words, A["k2:in"].words) == (16, 8, 8)
    # 存活区间：k1:in/k1:out [0,0]（同轮不可复用 → 0 / 16）；k2:in [1,1] 可复用 k1:in 槽 0
    assert (A["k1:in"].addr, A["k1:out"].addr, A["k2:in"].addr) == (0, 16, 0)
    assert plan.ddr_total_words == 24 and plan.ddr_sum_words == 32
    assert plan.issues == ()
    # 与 moves 的名字一致（generator 才能解析 buf 下标）
    assert {m.tensor for m in plan.moves} == {"k1:in", "k1:out", "k2:in"}
    # 原断言不变：拍数/重叠
    assert plan.move_cycles == pytest.approx(43 + 31 + 31)
    assert plan.overlap_saved == pytest.approx(31)


def test_implicit_allocs_respect_liveness_reuse():
    # 三个同构算子：隐式 in/out 各 [i,i]；不同 i 的缓冲可复用同一槽
    man = [
        {"name": "a", "segments": [10], "input_words": {"%0": 64},
         "output_words": {"%1": 64}, "scalars": {}},
        {"name": "b", "segments": [10], "input_words": {"%0": 64},
         "output_words": {"%1": 64}, "scalars": {}},
    ]
    plan = plan_workload(Workload.from_manifest(man), **GEOM)
    A = {a.tensor: a for a in plan.allocs}
    # 同一算子 in/out 同轮（[i,i]）不能互复用 → 各占 0 / 64；下一算子（[i+1,i+1]）复用
    assert (A["a:in"].addr, A["a:out"].addr) == (0, 64)
    assert (A["b:in"].addr, A["b:out"].addr) == (0, 64)
    assert plan.ddr_total_words == 128 and plan.ddr_sum_words == 256
