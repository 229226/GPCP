"""S1.2 / CB-01·CB-02：搬运 lane 表代码生成（cgracc.xfer_gen）单测。"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.xfer import (PairAccess, fft256_stage1_data_pairs, fft256_stage1_scatter_lanes,
                         fft256_stage1_w_pairs, fft256_stage2_pairs,
                         fft256_stage2_w_lanes, fft256_stage3_pairs, plan_pairs)
from cgracc.xfer_gen import (LaneGroup, PlanSpec, TableSpec, emit_inc, encode_lanes,
                             fft256_specs, generate_file, generate_text, hal_args,
                             lane_entries)

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parent
GEN_INC = REPO / "wlbench_cgra" / "core" / "wl_fft256_xfer_gen.inc"
DRIVER = REPO / "wlbench_cgra" / "core" / "wl_tiled_fft256.c"


# ---------------------------------------------------------------------------
# 规划 → lane 表/参数（与 P4.70b/P4.74 手写表逐项对照）
# ---------------------------------------------------------------------------

def test_stage2_spair_lane_entries_match_handwritten():
    plan = plan_pairs(fft256_stage2_pairs(), "gather")
    assert plan.mode == "spair"
    # 手写：s_tab[l] = ((uint64_t)l << 48) | ((uint64_t)l * 16u)
    assert lane_entries(plan) == tuple((j << 48) | (16 * j) for j in range(8))
    assert hal_args(plan) == {"tiles": 8, "lanes": 8, "tstep": 0,
                              "ctrl": 0x82000, "n": 8}


def test_stage3_tburst_lane_entries_match_handwritten():
    plan = plan_pairs(fft256_stage3_pairs(), "gather")
    assert plan.mode == "tburst"
    # 手写：s_tab[l] = (uint64_t)l * 16u；setup(16 tiles, tstep 8, n=16)
    assert lane_entries(plan) == tuple(16 * t for t in range(16))
    assert hal_args(plan) == {"tiles": 16, "lanes": 16, "tstep": 8,
                              "ctrl": 0x102000, "n": 16}


def test_single_mode_has_no_lane_table():
    # ram_word 奇数 → tburst/spair 都非法 → 规划器回退 single
    plan = plan_pairs([PairAccess(ram_word=1, tile=0, word=0)], "gather")
    assert plan.mode == "single"
    with pytest.raises(ValueError):
        lane_entries(plan)
    with pytest.raises(ValueError):
        hal_args(plan)


# ---------------------------------------------------------------------------
# S1.3：stage1 / stage2 W 常驻表（xfer 规划 + 布局派生）
# ---------------------------------------------------------------------------

def test_stage1_spair_plans():
    d = plan_pairs(fft256_stage1_data_pairs(), "gather")
    assert d.mode == "spair" and d.lanes == 8 and d.beats == 16 and d.tstep == 0
    assert d.ctrl == 0x82000
    assert d.lane_off == [32 * j for j in range(8)]
    assert d.lane_dst == list(range(8))
    assert lane_entries(d) == tuple((j << 48) | (32 * j) for j in range(8))
    assert hal_args(d) == {"tiles": 16, "lanes": 8, "tstep": 0,
                           "ctrl": 0x82000, "n": 8}

    w = plan_pairs(fft256_stage1_w_pairs(), "gather")
    assert w.mode == "spair" and w.lanes == 8 and w.beats == 16
    assert w.lane_off == [64 * j for j in range(8)]
    assert lane_entries(w) == tuple((j << 48) | (64 * j) for j in range(8))
    assert hal_args(w) == {"tiles": 16, "lanes": 8, "tstep": 0,
                           "ctrl": 0x82000, "n": 8}


def test_stage1_scatter_lanes_match_driver_formula():
    pairs = fft256_stage1_scatter_lanes()
    assert len(pairs) == 16
    # 原手写：l<4: 128l / 4..7: +2 / 8..11: +1 / 12..15: +3；dst: 8+l 或 72+(l-8)
    expected = []
    for l in range(16):
        if l < 4:
            off = 128 * l
        elif l < 8:
            off = 128 * (l - 4) + 2
        elif l < 12:
            off = 128 * (l - 8) + 1
        else:
            off = 128 * (l - 12) + 3
        expected.append((off, 8 + l if l < 8 else 72 + (l - 8)))
    assert pairs == expected
    assert pairs[0] == (0, 8) and pairs[4] == (2, 12)
    assert pairs[8] == (1, 72) and pairs[15] == (387, 79)
    entries = encode_lanes(pairs)
    assert entries[0] == 0x0008000000000000 and entries[15] == 0x004F000000000183


def test_stage2_w_lanes_match_driver_formula():
    pairs = fft256_stage2_w_lanes()
    assert len(pairs) == 16
    assert pairs[:8] == [(16 * m, 16 + m) for m in range(8)]
    assert pairs[8:] == [(128 + 16 * m, 24 + m) for m in range(8)]
    assert encode_lanes(pairs)[0] == 0x0010000000000000
    assert encode_lanes(pairs)[15] == 0x001F0000000000F0


# ---------------------------------------------------------------------------
# 生成文本 / 生成物一致性
# ---------------------------------------------------------------------------

def test_emit_inc_macros_and_tables():
    text = generate_text()
    assert "#ifndef CGRA_WL_FFT256_XFER_GEN_INC" in text
    assert "#include <stdint.h>" in text
    for line in (
        "#define WL_FFT256_S2_SPAIR_CTRL 0x82000u",
        "#define WL_FFT256_S2_SPAIR_TILES 8u",
        "#define WL_FFT256_S2_SPAIR_LANES 8u",
        "#define WL_FFT256_S2_SPAIR_TSTEP 0u",
        "#define WL_FFT256_S2_SPAIR_N 8u",
        "static const uint64_t wl_fft256_s2_spair_tab[8] = {",
        "0x0001000000000010ull,   /* lane 1: off=16 dst=1 */",
        "#define WL_FFT256_S3_TBURST_CTRL 0x102000u",
        "#define WL_FFT256_S3_TBURST_TILES 16u",
        "#define WL_FFT256_S3_TBURST_LANES 16u",
        "#define WL_FFT256_S3_TBURST_TSTEP 8u",
        "#define WL_FFT256_S3_TBURST_N 16u",
        "static const uint64_t wl_fft256_s3_tburst_tab[16] = {",
        "0x00000000000000f0ull,   /* lane 15: off=240 dst=0 */",
    ):
        assert line in text, line


def test_committed_inc_matches_generator():
    if not GEN_INC.is_file():
        pytest.skip("wlbench_cgra 不在旁边（独立部署 cgracc）")
    assert GEN_INC.read_text(encoding="utf-8") == generate_text()


def test_emit_inc_s1_and_w_tables():
    text = generate_text()
    for line in (
        "#define WL_FFT256_S1_DATA_LANE_BASE 0u",
        "#define WL_FFT256_S1_DATA_CTRL 0x82000u",
        "#define WL_FFT256_S1_DATA_TILES 16u",
        "#define WL_FFT256_S1_DATA_LANES 8u",
        "#define WL_FFT256_S1_DATA_TSTEP 0u",
        "#define WL_FFT256_S1_DATA_N 8u",
        "#define WL_FFT256_S1_W_LANE_BASE 8u",
        "#define WL_FFT256_S1_W_CTRL 0x82000u",
        "#define WL_FFT256_S1_SCATTER_LANE_BASE 16u",
        "#define WL_FFT256_S1_SCATTER_TILES 16u",
        "#define WL_FFT256_S1_SCATTER_LANES 16u",
        "#define WL_FFT256_S1_SCATTER_TSTEP 4u",
        "#define WL_FFT256_S1_TAB_N 32u",
        "static const uint64_t wl_fft256_s1_tab[32] = {",
        "0x0001000000000020ull,   /* WL_FFT256_S1_DATA[1]: off=32 dst=1 */",
        "0x0001000000000040ull,   /* WL_FFT256_S1_W[1]: off=64 dst=1 */",
        "0x004f000000000183ull,   /* WL_FFT256_S1_SCATTER[15]: off=387 dst=79 */",
        "#define WL_FFT256_S2_W_TILES 8u",
        "#define WL_FFT256_S2_W_LANES 16u",
        "#define WL_FFT256_S2_W_TSTEP 2u",
        "#define WL_FFT256_S2_W_N 16u",
        "static const uint64_t wl_fft256_s2_w_tab[16] = {",
        "0x001f0000000000f0ull,   /* lane 15: off=240 dst=31 */",
    ):
        assert line in text, line


def test_driver_uses_generated_tables_not_handwritten_loops():
    if not DRIVER.is_file():
        pytest.skip("wlbench_cgra 不在旁边（独立部署 cgracc）")
    src = DRIVER.read_text(encoding="utf-8")
    assert '#include "wl_fft256_xfer_gen.inc"' in src
    for sym in ("WL_FFT256_S2_SPAIR_CTRL", "WL_FFT256_S3_TBURST_CTRL",
                "WL_FFT256_S1_DATA_CTRL", "WL_FFT256_S1_W_CTRL",
                "WL_FFT256_S1_DATA_LANE_BASE", "WL_FFT256_S1_W_LANE_BASE",
                "WL_FFT256_S1_SCATTER_LANE_BASE", "WL_FFT256_S2_W_LANE_BASE",
                "wl_fft256_s2_spair_tab", "wl_fft256_s3_tburst_tab",
                "wl_fft256_s1_tab", "wl_fft256_s2_w_tab"):
        assert sym in src, sym
    # 原手写表/参数不再出现在默认路径
    assert "s_tab[l] = ((uint64_t)l << 48) | ((uint64_t)l * 16u);" not in src
    assert "s_tab[l] = (uint64_t)l * 16u;" not in src
    assert "(1u << 13) | (1u << 20)" not in src
    assert "(1u << 13) | (1u << 19)" not in src
    assert "fft256_lanes_s1_spair" not in src
    # 回退路径（宏关闭）保留旧实现；默认分支已不调用 S2 手写 W 表函数
    assert src.count("fft256_lanes_r8(8u, 1, 8u);") == 1    # 仅 #else 回退分支


def test_generate_file_and_cli(tmp_path):
    out = tmp_path / "wl_fft256_xfer_gen.inc"
    n1 = generate_file(str(out))
    assert out.read_text(encoding="utf-8") == generate_text()
    assert n1 == len(generate_text().splitlines())

    out2 = tmp_path / "cli" / "wl_fft256_xfer_gen.inc"
    r = subprocess.run([sys.executable, "-m", "cgracc.xfer_gen", "--out", str(out2)],
                       cwd=ROOT, capture_output=True, text=True)
    assert r.returncode == 0, r.stdout + r.stderr
    assert "[cgracc.xfer_gen]" in r.stdout
    assert out2.read_text(encoding="utf-8") == generate_text()


def test_emit_inc_custom_spec_uses_given_guard():
    plan = plan_pairs(fft256_stage2_pairs(), "gather")
    one = [PlanSpec("MY_P", "my_tab", plan, "custom")]
    text = emit_inc(one, guard="MY_GUARD", source="unit-test")
    assert "#ifndef MY_GUARD" in text and "#endif /* MY_GUARD */" in text
    assert "WL_FFT256_S2_SPAIR" not in text     # 不泄漏内置命名
    assert "MY_P_TILES 8u" in text and "static const uint64_t my_tab[8]" in text


def test_emit_inc_table_spec_with_two_groups():
    plan = plan_pairs(fft256_stage2_pairs(), "gather")
    tab = TableSpec(
        table="my_dual_tab",
        groups=(LaneGroup("A", lane_entries(plan), tiles=8, lanes=8, tstep=0,
                          ctrl=0x82000, base=0),
                LaneGroup("B", encode_lanes([(0, 5), (16, 6)]), tiles=4, lanes=2,
                          tstep=1, ctrl=0, base=8)),
        title="dual")
    text = emit_inc([tab], guard="G")
    assert "#define A_LANE_BASE 0u" in text and "#define B_LANE_BASE 8u" in text
    assert "#define MY_DUAL_TAB_N 10u" in text
    assert "static const uint64_t my_dual_tab[10] = {" in text
    assert "/* B[1]: off=16 dst=6 */" in text
    assert "0x0006000000000010ull," in text
