"""P4.73 C1：搬运代价模型 + burst 规划器单测。"""
from __future__ import annotations

import pytest

from cgracc.xfer import (
    CTRL_BURST,
    CTRL_SPAIR,
    CTRL_TBURST,
    DEFAULT_COST,
    PairAccess,
    XferCost,
    estimate_fft256_stage2,
    estimate_fft256_stage3,
    fft256_stage2_pairs,
    fft256_stage3_pairs,
    plan_pairs,
)


def test_stage3_plans_tburst():
    p = plan_pairs(fft256_stage3_pairs(), "gather")
    assert p.mode == "tburst"
    assert p.ctrl == CTRL_BURST | CTRL_TBURST
    assert p.lanes == 16 and p.beats == 8 and p.tstep == 8
    assert p.n_burst == 16
    assert p.lane_off == [16 * t for t in range(16)]
    # 8-beat burst = 19 + 3*8 = 43 拍；16 笔 = 688 拍/批/方向
    assert p.pred_cycles == pytest.approx(16 * 43.0)


def test_stage2_plans_spair():
    p = plan_pairs(fft256_stage2_pairs(), "gather")
    assert p.mode == "spair"
    assert p.ctrl == CTRL_BURST | CTRL_SPAIR
    assert p.lanes == 8 and p.beats == 8 and p.tiles == 8
    assert p.n_burst == 8
    assert p.lane_off == [16 * j for j in range(8)]
    assert p.lane_dst == list(range(8))
    assert p.pred_cycles == pytest.approx(8 * 43.0)


def test_cost_model_matches_measured_stage3():
    est = estimate_fft256_stage3()
    assert est["mode"] == "tburst"
    # 实测：P4.70b stage3 tburst 16,517；旧单拍 268,518
    assert est["new_cycles"] == pytest.approx(16512.0)
    assert abs(est["new_cycles"] - 16517) / 16517 < 0.001
    assert abs(est["old_cycles"] - 268518) / 268518 < 0.001
    assert est["n_burst_total"] == 384


def test_estimate_stage2_saving():
    est = estimate_fft256_stage2()
    assert est["mode"] == "spair"
    assert est["new_cycles"] == pytest.approx(24 * 2 * 8 * 43.0)
    assert est["old_cycles"] == pytest.approx(24 * 2 * 128 * 43.7)


def test_scatter_same_plan_modes():
    pg = plan_pairs(fft256_stage3_pairs(), "gather")
    ps = plan_pairs(fft256_stage3_pairs(), "scatter")
    assert pg.mode == ps.mode == "tburst"
    assert pg.ctrl == ps.ctrl
    assert pg.pred_cycles == pytest.approx(ps.pred_cycles)


def test_fallback_single_on_misaligned_subset():
    # 同 tile 内 word 不连续、跨 tile 的 word 覆盖不齐 → tburst/spair 均不合法 → single
    subset = [
        PairAccess(ram_word=0, tile=0, word=0),
        PairAccess(ram_word=4, tile=0, word=1),
        PairAccess(ram_word=2, tile=1, word=1),
    ]
    p = plan_pairs(subset, "gather")
    assert p.mode == "single"
    assert p.n_single == 6


def test_odd_word_falls_back_single():
    pairs = [PairAccess(ram_word=2 * t + 1, tile=t, word=0) for t in range(4)]
    p = plan_pairs(pairs, "gather")
    assert p.mode == "single"


def test_legacy_burst_meta_not_chosen_for_uncoupled_access():
    # tburst 要求每 tile 的 word 从 0 连续；spair 要求每 word 跨 tile 连续。
    # 混合形状两者都不满足 → single。
    pairs = [PairAccess(ram_word=16 * t + 2 * j, tile=t, word=j)
             for t in range(2) for j in range(4)]
    p = plan_pairs(pairs, "gather")
    # 2 tile × 4 word：tburst 合法（word 0..3）→ 不是 single！验证模型会选更便宜者
    assert p.mode == "tburst"
    assert p.pred_cycles < DEFAULT_COST.single(2 * len(pairs))


def test_empty_raises():
    with pytest.raises(ValueError):
        plan_pairs([], "gather")


def test_custom_cost_switches_choice():
    # 如果 burst 固定开销极高，应退回 single（证明决策由代价模型驱动）
    expensive = XferCost(single_cyc=10.0, burst_base_cyc=1000.0, burst_beat_cyc=100.0)
    p = plan_pairs(fft256_stage3_pairs(), "gather", expensive)
    assert p.mode == "single"
