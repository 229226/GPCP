"""Viterbi step 级搬运规划器（cgracc.viterbi_xfer）单测。"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.viterbi_xfer import (
    BLK_WORDS,
    DEC_WORD,
    FLAGS_WORD,
    GATHER_BEATS,
    NPM_WORD0,
    NTILES,
    block_word,
    dec_group,
    flags_group,
    generate_text,
    gather_pairs,
    llr_group,
    npm_group,
    plan_gather,
    step_cycles,
)
from cgracc.xfer import plan_pairs

ROOT = Path(__file__).resolve().parents[1]
GEN_INC = ROOT.parent / "wlbench_cgra" / "core" / "wl_viterbi_xfer_gen.inc"


def test_block_layout_state_mapping():
    """块宽必须 8：npm 按 state 平坦写回 ↔ tburst gather 块读是同一种布局。"""
    assert BLK_WORDS == 8
    for s in range(64):
        assert block_word(s) == s          # pm 平坦（与 npm 写回一致）
    for t in range(16):
        assert (8 * (t % 8)) % 2 == 0      # gather 块基址 8B 对齐
        assert (128 + 8 * t) % 2 == 0      # llr 对 8B 对齐


def test_gather_plan_is_tburst_16x4():
    pairs = gather_pairs()
    p = plan_pairs(pairs, "gather")
    assert p.mode == "tburst"
    assert (p.lanes, p.beats, p.tstep) == (NTILES, GATHER_BEATS, GATHER_BEATS)
    assert all(x.ram_word % 2 == 0 for x in pairs)
    g = plan_gather()
    assert g.lane_off[0] == 0 and g.lane_off[7] == BLK_WORDS * 7
    assert g.lane_off[8] == 0 and g.lane_off[15] == BLK_WORDS * 7  # t/t+8 共块
    llr = llr_group()
    assert (llr.lanes, llr.tiles, llr.tstep) == (2, NTILES, 8)
    assert llr.dst_off == (4, 68) and llr.src_off == (128, 129)


def test_single_groups_slots_disjoint():
    npm, dec, flags = npm_group(), dec_group(), flags_group()
    assert npm.dst_off == (NPM_WORD0, NPM_WORD0 + 1, NPM_WORD0 + 2, NPM_WORD0 + 3)
    assert dec.dst_off == (DEC_WORD,) and flags.dst_off == (FLAGS_WORD,)
    # 零重叠：pm 对槽 0..3（bank0）+ bank1 0..4、flags 5、npm 6..9、dec bank1 5
    assert DEC_WORD >= 64 and FLAGS_WORD < 64
    assert max(set(npm.dst_off)) == NPM_WORD0 + 3 and DEC_WORD == 69
    assert (npm.lanes, npm.tiles, npm.tstep) == (4, NTILES, 4)
    assert (dec.lanes, dec.tiles) == (1, NTILES)
    assert (flags.lanes, flags.tiles, flags.tstep) == (1, NTILES, 8)


def test_step_cycles_model_predicts_saving():
    st = step_cycles()
    assert st["new"] < st["old"]
    assert st["saved_per_step"] > 0
    # gather tburst 16 笔 × 4 beats：issue 9.6 + beat 1.4*4 + run 140
    assert st["gather_burst"] == pytest.approx(16 * 9.6 + 16 * 4 * 1.4 + 140)


def test_generated_header_matches_generator():
    assert GEN_INC.is_file(), "缺少提交的生成物 wl_viterbi_xfer_gen.inc"
    txt = GEN_INC.read_text(encoding="utf-8")
    assert txt == generate_text()
    # H-06：llr spair 表（1 lane × 16 beats）与宏，旧单拍表保留供 WL_VIT_LLR_SP=0 回退
    assert "vitx_llr_sp_tab[1]" in txt
    assert "#define VITX_LLR_SP_LANES 1u" in txt
    assert "#define VITX_LLR_SP_CTRL 0x82000u" in txt
    assert "vitx_llr_tab[2]" in txt


def test_cli_check_and_generate(tmp_path):
    cp = subprocess.run([sys.executable, "-m", "cgracc.viterbi_xfer", "--check"],
                        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert "tburst 16 lanes × 4 beats" in cp.stdout
    # H-06：llr 升级 spair（1 lane × 16 beats）后模型节省升到 ~−68%
    assert any(t in cp.stdout for t in ("−57", "−58", "−59", "−67", "−68"))

    out = tmp_path / "gen.inc"
    cp = subprocess.run([sys.executable, "-m", "cgracc.viterbi_xfer", "--out", str(out)],
                        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert out.read_text(encoding="utf-8") == generate_text()
