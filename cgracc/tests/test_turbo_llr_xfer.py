"""LTE Turbo LLR 批处理搬运规划器（cgracc.turbo_llr_xfer）单测。"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.turbo_llr_xfer import (
    CTRL_TBURST_LL,
    K_PER_TILE,
    N_TURBO,
    NTILES,
    POST_BEATS,
    SCAL_BEATS,
    SPAN_WORDS,
    batch_plans,
    emit_inc_text,
    plan_batches,
    tile_k,
)

ROOT = Path(__file__).resolve().parents[1]
GEN_INC = ROOT.parent / "wlbench_cgra" / "core" / "wl_turbo_llr_xfer_gen.inc"


def test_batches_cover_k_range():
    batches, cpu_ks = plan_batches()
    covered = []
    for b in batches:
        n = b["hi"] - b["lo"] + 1
        assert n == b["tiles"] * K_PER_TILE
        assert 1 <= b["tiles"] <= NTILES
        covered.extend(range(b["lo"], b["hi"] + 1))
    assert covered == list(range(3, N_TURBO))
    assert cpu_ks == [0, 1, 2]
    assert [b["tiles"] for b in batches] == [16, 16, 16, 4]


@pytest.mark.parametrize("bidx", range(4))
def test_batch_plans_all_tburst(bidx):
    batches, _ = plan_batches()
    p = batch_plans(batches[bidx])
    for k in ("alpha", "beta", "scalar", "post"):
        plan = p[k]
        assert plan.mode == "tburst"
        assert plan.ctrl == CTRL_TBURST_LL
        assert 1 <= plan.tstep <= 16          # RTL tburst beat 上限
        assert len(plan.lane_off) == batches[bidx]["tiles"]
    assert p["alpha"].tstep == 4 * K_PER_TILE
    assert p["scalar"].tstep == SCAL_BEATS
    assert p["post"].tstep == POST_BEATS
    assert p["pred_cycles"] > 0


def test_span_budget_within_tile():
    # 每 tile 128 字（bank0/bank1 各 64）；span 是最高逻辑地址 +1
    assert 64 < SPAN_WORDS <= 128


def test_tile_k_maps_to_contiguous_pairs():
    batches, _ = plan_batches()
    for b in batches:
        for t in range(b["tiles"]):
            assert tile_k(t, b) == [b["lo"] + t * K_PER_TILE,
                                    b["lo"] + t * K_PER_TILE + 1]


def test_generated_header_matches_generator():
    assert GEN_INC.is_file(), "缺少提交的生成物 wl_turbo_llr_xfer_gen.inc"
    assert GEN_INC.read_text(encoding="utf-8") == emit_inc_text()


def test_cli_check_and_emit(tmp_path):
    cp = subprocess.run([sys.executable, "-m", "cgracc.turbo_llr_xfer", "--check"],
                        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert "[llr-xfer] check OK" in cp.stdout
    out = tmp_path / "gen.inc"
    cp = subprocess.run([sys.executable, "-m", "cgracc.turbo_llr_xfer",
                         "--emit-inc", str(out)],
                        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert out.read_text(encoding="utf-8") == emit_inc_text()
