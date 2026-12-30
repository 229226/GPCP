"""S1.2 / CB-01·CB-02：搬运 lane 表代码生成（cgracc.xfer_gen）单测。"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.xfer import PairAccess, fft256_stage2_pairs, fft256_stage3_pairs, plan_pairs
from cgracc.xfer_gen import (PlanSpec, emit_inc, fft256_specs, generate_file,
                             generate_text, hal_args, lane_entries)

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


def test_driver_uses_generated_tables_not_handwritten_loops():
    if not DRIVER.is_file():
        pytest.skip("wlbench_cgra 不在旁边（独立部署 cgracc）")
    src = DRIVER.read_text(encoding="utf-8")
    assert '#include "wl_fft256_xfer_gen.inc"' in src
    assert "WL_FFT256_S2_SPAIR_CTRL" in src
    assert "WL_FFT256_S3_TBURST_CTRL" in src
    assert "wl_fft256_s2_spair_tab" in src
    assert "wl_fft256_s3_tburst_tab" in src
    # 原手写表/参数不再出现
    assert "s_tab[l] = ((uint64_t)l << 48) | ((uint64_t)l * 16u);" not in src
    assert "s_tab[l] = (uint64_t)l * 16u;" not in src
    assert "(1u << 13) | (1u << 20)" not in src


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
    specs = fft256_specs()
    one = [PlanSpec("MY_P", "my_tab", specs[0].plan, "custom")]
    text = emit_inc(one, guard="MY_GUARD", source="unit-test")
    assert "#ifndef MY_GUARD" in text and "#endif /* MY_GUARD */" in text
    assert "WL_FFT256_S2_SPAIR" not in text     # 不泄漏内置命名
    assert "MY_P_TILES 8u" in text and "static const uint64_t my_tab[8]" in text
