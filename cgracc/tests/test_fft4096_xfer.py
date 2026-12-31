"""FFT4096 搬运规划器（cgracc.fft4096_xfer）单测。"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.fft4096_xfer import (
    CTRL_SPAIR,
    LEVELS,
    N_FFT,
    XPAIR_W_BASE,
    generate_text,
    level_pairs,
    level_plan,
    level_specs,
    w_lane_entries,
)
from cgracc.xfer import DEFAULT_COST, plan_pairs

ROOT = Path(__file__).resolve().parents[1]
GEN_INC = ROOT.parent / "wlbench_cgra" / "core" / "wl_fft4096_xfer_gen.inc"


def test_level_specs_from_n_radix():
    specs = level_specs(N_FFT, 8)
    assert [(s.level, s.L, s.M, s.groups, s.tiles) for s in specs] == [
        (0, 4096, 512, 1, 16),
        (1, 512, 64, 8, 16),
        (2, 64, 8, 64, 8),
        (3, 8, 1, 512, 16),
    ]
    with pytest.raises(ValueError, match="unsupported"):
        level_specs(1024, 4)


@pytest.mark.parametrize("lvl,want_mode,want_lanes,want_beats,want_ctrl", [
    (0, "spair", 8, 16, CTRL_SPAIR),
    (1, "spair", 8, 16, CTRL_SPAIR),
    (2, "spair", 8, 8, CTRL_SPAIR),
    (3, "tburst", 16, 8, 0x102000),
])
def test_level_plan_matches_planner(lvl, want_mode, want_lanes, want_beats, want_ctrl):
    spec = LEVELS[lvl]
    pairs = level_pairs(spec)
    p = plan_pairs(pairs, "gather", DEFAULT_COST)
    assert p.mode == want_mode
    assert (p.lanes, p.beats, p.ctrl) == (want_lanes, want_beats, want_ctrl)
    assert level_plan(spec).as_dict() == p.as_dict()
    # 8B 复合元素对齐
    assert all(x.ram_word % 2 == 0 for x in pairs)
    assert len(p.lane_off) == len(p.lane_dst) == p.lanes


def test_w_lane_entries_pair_layout():
    for spec in LEVELS[:3]:
        ent = w_lane_entries(spec)
        assert len(ent) == 8
        for m, e in enumerate(ent):
            assert (e >> 48) == 8 + m          # dst_off = bank0 word m
            assert (e & 0xFFFF) == 2 * m * spec.M   # src_off (ram word)
            assert XPAIR_W_BASE[spec.level] >= 32768


def test_generated_header_matches_generator():
    assert GEN_INC.is_file(), "缺少提交的生成物 wl_fft4096_xfer_gen.inc"
    assert GEN_INC.read_text(encoding="utf-8") == generate_text()


def test_cli_check_and_generate(tmp_path):
    cp = subprocess.run([sys.executable, "-m", "cgracc.fft4096_xfer", "--check"],
                        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert "L0: spair 8 lanes × 16 beats" in cp.stdout
    assert "L3: tburst 16 lanes × 8 beats" in cp.stdout

    out = tmp_path / "gen.inc"
    cp = subprocess.run([sys.executable, "-m", "cgracc.fft4096_xfer", "--out", str(out)],
                        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert out.read_text(encoding="utf-8") == generate_text()


def test_per_kernel_route_cap_override(monkeypatch):
    """b3 布局变体（data_end≈80）需按内核把中转区压到 8 字才能切段。"""
    import os
    from cgracc.clic import _with_route_cap_tries

    monkeypatch.setenv("CGRA_ROUTE_LINK_ONLY", "1")
    monkeypatch.setenv("CGRA_LINK_ROUTE_CAP", "16")
    monkeypatch.setenv("CGRA_LINK_ROUTE_CAP_WL_TSLICE_FFT8_TW_B3_C", "8")
    seen = {}

    def fn():
        seen["cap"] = os.environ["CGRA_LINK_ROUTE_CAP"]
        return "ok"

    assert _with_route_cap_tries(fn, name="wl_tslice_fft8_tw_b3_c") == "ok"
    assert seen["cap"] == "8"
    assert os.environ["CGRA_LINK_ROUTE_CAP"] == "16"
    assert _with_route_cap_tries(fn, name="wl_tslice_fft8_tw_c") == "ok"
    assert seen["cap"] == "16"
