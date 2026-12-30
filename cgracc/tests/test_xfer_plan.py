"""P4.73 C1：搬运代价模型 + burst 规划器单测。"""
from __future__ import annotations

import pytest

from cgracc.xfer import (
    CTRL_BURST,
    CTRL_SPAIR,
    CTRL_TBURST,
    DEFAULT_COST,
    DEFAULT_RUN_COST,
    AguRunCost,
    PairAccess,
    XferCost,
    estimate_fft256_stage2,
    estimate_fft256_stage3,
    fft256_stage1_data_pairs,
    fft256_stage1_scatter_lanes,
    fft256_stage1_transfer,
    fft256_stage1_w_pairs,
    fft256_chain_model,
    fft256_stage2_pairs,
    fft256_stage2_transfer,
    fft256_stage2_w_lanes,
    fft256_stage3_pairs,
    fft256_stage3_transfer,
    plan_bulk,
    plan_pairs,
    run_wall_cycles,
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


# ---------------------------------------------------------------------------
# S1：连续字块搬运（plan_bulk）
# ---------------------------------------------------------------------------

def test_bulk_picks_burst_for_contiguous_chunk():
    p = plan_bulk(960, "gather", beat_bits=64, max_burst_beats=32)
    assert p.beats == 480 and p.mode == "burst"
    assert p.burst_beats == 32 and p.n_burst == 15 and p.n_single == 0
    assert p.pred_cycles == pytest.approx(15 * (19.0 + 3.0 * 32))
    assert p.single_cycles == pytest.approx(480 * 43.7)
    assert p.saved_cycles > 0


def test_bulk_short_tail_burst_cost():
    p = plan_bulk(26, "scatter")             # 26 字 → 13 beats → 一笔 13-beat burst
    assert p.beats == 13 and p.n_burst == 1 and p.mode == "burst"
    assert p.pred_cycles == pytest.approx(19.0 + 3.0 * 13)


def test_bulk_cost_model_can_pick_single():
    cost = XferCost(single_cyc=10.0, burst_base_cyc=100.0, burst_beat_cyc=10.0)
    p = plan_bulk(64, "gather", beat_bits=64, max_burst_beats=32, cost=cost)
    assert p.beats == 32 and p.mode == "single" and p.n_single == 32
    assert p.n_burst == 0 and p.pred_cycles == pytest.approx(320.0)
    assert p.saved_cycles == pytest.approx(0.0)


def test_bulk_zero_and_odd_words():
    p0 = plan_bulk(0)
    assert p0.mode == "none" and p0.pred_cycles == 0 and p0.beats == 0
    p = plan_bulk(5)                         # 5 字 → 向上取整 3 beats
    assert p.beats == 3 and p.mode == "burst"
    assert p.pred_cycles == pytest.approx(19.0 + 3.0 * 3)


def test_bulk_rejects_bad_geometry():
    with pytest.raises(ValueError):
        plan_bulk(10, beat_bits=16)
    with pytest.raises(ValueError):
        plan_bulk(10, max_burst_beats=0)
    with pytest.raises(ValueError):
        plan_bulk(-1)
    with pytest.raises(ValueError):
        plan_bulk(10, "other")


# ---------------------------------------------------------------------------
# S1.3：stage1 / W 常驻访问描述 + AGU run 级代价模型（stageprof 实测标定）
# ---------------------------------------------------------------------------

def test_stage1_plans_are_spair():
    d = plan_pairs(fft256_stage1_data_pairs(), "gather")
    assert d.mode == "spair" and d.ctrl == CTRL_BURST | CTRL_SPAIR
    assert (d.lanes, d.beats, d.tstep) == (8, 16, 0)
    assert d.lane_off == [32 * j for j in range(8)]
    assert d.lane_dst == list(range(8))
    w = plan_pairs(fft256_stage1_w_pairs(), "gather")
    assert w.mode == "spair" and (w.lanes, w.beats) == (8, 16)
    assert w.lane_off == [64 * j for j in range(8)]


def test_stage1_scatter_and_stage2_w_lane_lists():
    sc = fft256_stage1_scatter_lanes()
    assert len(sc) == 16 and sc[0] == (0, 8) and sc[8] == (1, 72)
    assert sc[15] == (128 * 3 + 3, 79)
    wl = fft256_stage2_w_lanes()
    assert len(wl) == 16 and wl[0] == (0, 16) and wl[7] == (112, 23)
    assert wl[8] == (128, 24) and wl[15] == (240, 31)


def test_agu_run_cost_matches_stageprof_dumps():
    c = DEFAULT_RUN_COST
    assert c.run_overhead_cyc == pytest.approx(140.0)
    # 多 dump 样本（P4.74 / 2026-12-30 两次 / 用户当前）：
    # stage2 spair 8 burst×8 beat 单 run AGU 忙 159~187（均值 166.3）→ 预测 166.4
    assert c.burst_run(8, 8, wall=False) == pytest.approx(166.4, abs=0.1)
    # stage1 spair 8×16 单 run：234~281（均值 256）→ 预测 256
    assert c.burst_run(8, 16, wall=False) == pytest.approx(256.0, abs=0.1)
    # stage3 tburst 16×8 单 run：330~366（均值 340.5）→ 预测 332.8（−2.3%）
    assert c.burst_run(16, 8, wall=False) == pytest.approx(332.8, abs=0.1)
    assert abs(332.8 - 340.5) / 340.5 < 0.03
    # 单拍：stage2 W 128 笔（实测 5,554~5,874）、stage1 scatter 256 笔（10,886）
    assert abs(c.single_run(128, wall=False) - 5554) / 5554 < 0.01
    assert abs(c.single_run(256, wall=False) - 10886) / 10886 < 0.02


def test_stage_transfer_estimators():
    s2 = fft256_stage2_transfer(nsym=6)
    assert s2["mode"] == "spair" and s2["runs"] == 48
    assert s2["w_resident"] == pytest.approx(128 * 43.0 + 140)          # 5,644
    assert s2["per_run"] == pytest.approx(8 * 9.6 + 64 * 1.4 + 140)     # 306.4
    assert s2["total"] == pytest.approx(20351.2)
    # 实测 stage2 gather+scatter 墙钟（prof6）：20,198 / 20,680 / 20,684（P4.74）
    for measured in (20198, 20680, 20684):
        assert abs(s2["total"] - measured) / measured < 0.02

    s3 = fft256_stage3_transfer(nsym=6)
    assert s3["mode"] == "tburst" and s3["runs"] == 24
    assert s3["per_run"] == pytest.approx(16 * 9.6 + 128 * 1.4 + 140)   # 472.8
    assert s3["total"] == pytest.approx(11347.2)
    # 实测 stage3 gather+scatter 墙钟 = 6,223 + 5,569 = 11,792
    assert abs(s3["total"] - 11792) / 11792 < 0.05

    s1 = fft256_stage1_transfer(nsym=6)
    assert s1["mode"] == "spair+spair+single" and s1["runs"] == 12
    assert s1["data_run"] == pytest.approx(8 * 9.6 + 128 * 1.4 + 140)   # 396.0
    assert s1["scatter_run"] == pytest.approx(256 * 43.0 + 140)         # 11,148
    assert s1["total"] == pytest.approx(12 * (2 * 396.0 + 11148))       # 143,280
    # 实测 stage1 三搬 AGU 忙合计（两 dump）：136,340 / 136,420 → 预测 AGU 部分：
    agu = 12 * ((8 * 9.6 + 128 * 1.4) * 2 + 256 * 43.0)
    assert abs(agu - 136340) / 136340 < 0.02
    assert abs(agu - 136420) / 136420 < 0.02


def test_run_wall_cycles_modes():
    p = plan_pairs(fft256_stage2_pairs(), "gather")
    assert run_wall_cycles(p) == pytest.approx(306.4)
    single = plan_pairs([PairAccess(ram_word=1, tile=0, word=0)], "gather")
    assert single.mode == "single"
    assert run_wall_cycles(single) == pytest.approx(single.n_single * 43.0 + 140)
    cheap = AguRunCost(single_cyc=1.0, burst_issue_cyc=0.0, burst_beat_cyc=0.0,
                       run_overhead_cyc=0.0)
    assert run_wall_cycles(p, cheap) == pytest.approx(0.0)


# ---------------------------------------------------------------------------
# S1.4：内核启停 / 常量 / 框架项（整段级模型闭合）
# ---------------------------------------------------------------------------

def test_kernel_launch_cost_cross_check_against_hal_stats():
    from cgracc.xfer import (DEFAULT_KERNEL_COST, FFT256_CHAIN_FLUSH_CYC,
                             FFT256_CHAIN_INIT_CYC)
    c = DEFAULT_KERNEL_COST
    assert c.call_overhead_cyc == pytest.approx(117.0)
    assert c.install_cyc == pytest.approx(1225.0)
    assert c.const_word_cyc == pytest.approx(42.0)
    assert c.loop_overhead_cyc == pytest.approx(92.0)
    # HAL stats（S1.4 dump）：cyc_run = 19,765 / 60 次调用，微码合计 12,768
    micro = (12 * (113 + 129) + 24 * 334 + 12 * 154)
    cyc_run, calls = 19765.0, 60
    assert (cyc_run - micro) / calls == pytest.approx(c.call_overhead_cyc, abs=1.5)
    # cyc_imem = 4,554 / 4 个内核首装 ≈ 1,139，与 install_cyc 同量级（±15%）
    assert abs(4554.0 / 4 - c.install_cyc) / c.install_cyc < 0.15
    # cyc_up = 9,444 / 158 字：含每调用固定，按 per-word 42 估计字数部分 ≈ 6.6k（70%）
    assert 158 * c.const_word_cyc < 9444.0
    assert (FFT256_CHAIN_INIT_CYC, FFT256_CHAIN_FLUSH_CYC) == (120.0, 95.0)


def test_fft256_chain_model_matches_clean_stageprof_dump():
    m = fft256_chain_model(nsym=6)
    measured = {"stage1": 157216, "stage2": 35230, "stage3": 17713, "total": 211080}
    # 逐 stage 与整链（S1.3 干净 stageprof dump，nsym=6）：全部 <5%
    for k in ("stage1", "stage2", "stage3"):
        pred = m[k]["total"]
        assert abs(pred - measured[k]) / measured[k] < 0.05, (k, pred, measured[k])
    assert abs(m["total"] - measured["total"]) / measured["total"] < 0.02
    # 组成闭合：搬运 + 内核 + 框架 + init + flush == total
    assert m["total"] == pytest.approx(
        m["transfer"] + m["kernel"] + m["framework"] + m["init"] + m["flush"])
    # 内核侧拆分（stage2）：24×334 微码 + 24×117 调用 + 1×1225 首装 + 8×42 常量
    s2 = m["stage2"]
    assert s2["micro"] == pytest.approx(8016)
    assert s2["call_overhead"] == pytest.approx(24 * 117)
    assert s2["install"] == pytest.approx(1225)
    assert s2["const"] == pytest.approx(8 * 42)
    assert s2["kernel"] == pytest.approx(12385)
    assert s2["framework"] == pytest.approx(24 * 92)
    # stage3 内核墙钟：模型 4,729 vs 实测 4,740（+0.2%）
    assert abs(m["stage3"]["kernel"] - 4740) / 4740 < 0.01
    # stage1 内核侧：24 次调用 / 2 次首装 / 144 字常量上传（owner 每批失效重传）
    s1 = m["stage1"]
    assert s1["micro"] == pytest.approx(12 * (113 + 129))
    assert s1["const"] == pytest.approx(144 * 42)
    assert s1["kernel"] == pytest.approx(14210)


def test_fft256_chain_model_degenerate_and_custom():
    zero = fft256_chain_model(nsym=0)
    assert zero["stage1"]["total"] == 0 and zero["stage2"]["total"] == 0
    assert zero["stage3"]["total"] == 0
    assert zero["total"] == pytest.approx(120 + 95)      # 只剩 init + flush
    assert zero["stage2"]["install"] == 0                # 无迭代不装内核
    # 自定义成本线性生效（代价模型驱动）
    from cgracc.xfer import KernelLaunchCost
    free = KernelLaunchCost(call_overhead_cyc=0.0, install_cyc=0.0,
                            const_word_cyc=0.0, loop_overhead_cyc=0.0)
    m = fft256_chain_model(nsym=6, kcost=free)
    assert m["kernel"] == pytest.approx(8016 + 2904 + 1848)   # 只剩微码
    assert m["framework"] == pytest.approx(0.0)
