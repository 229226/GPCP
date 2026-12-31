"""C6：cgracc.ldpc_rg（LDPC 行组搬运规划 + WiFi lane 表生成）单测。"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parent
CORE = REPO / "wlbench_cgra" / "core"

from cgracc.ldpc_rg import (  # noqa: E402
    CODES,
    CTRL_BURST,
    CTRL_DIR,
    CTRL_START,
    LaneShift,
    build_code,
    dispatch_steps,
    generate_text,
    plan_post,
    post_burst_flags,
    post_burst_mask,
)
from cgracc.xfer import AguRunCost  # noqa: E402


def test_group_plan_648():
    p = build_code("648")
    assert p.z == 27
    assert len(p.groups) == 24
    # 每层两行组：16 + 11（Z=27）
    assert [g[2] for g in p.groups] == [16, 11] * 12
    assert p.msg_words == 2816
    # H-07 后 11-tile 组也 burst：全部 24 组 burst
    assert p.burst_mask == (1 << 24) - 1
    assert p.n_burst_groups == 24
    assert all(g[1] in (0, 16) for g in p.groups)


def test_group_plan_1296_1944():
    p9 = build_code("1296")
    assert p9.z == 54 and len(p9.groups) == 48 and p9.msg_words == 5568
    assert [g[2] for g in p9.groups] == [16, 16, 16, 6] * 12
    # H-07：6-tile 组也 burst
    assert p9.burst_mask == (1 << 48) - 1
    p4 = build_code("1944")
    assert p4.z == 81 and len(p4.groups) == 72 and p4.msg_words == 8256
    assert [g[2] for g in p4.groups] == [16, 16, 16, 16, 16, 1] * 12
    # H-07：1-tile 组实测 burst 亏（C12：+6k/迭代），保持 element → 60/72
    assert p4.burst_mask == 0x7df7df7df7df7df7df


def test_burst_flags_match_geometry_helper():
    for code, cfg in CODES.items():
        plan = build_code(code)
        flags = post_burst_flags(cfg["z"], 12, 16)
        assert plan.burst_flags == flags
        assert plan.burst_mask == sum(1 << g for g, b in enumerate(flags) if b)
        assert len(flags) == len(plan.groups)


def test_plan_post_hw_precondition_and_choice():
    cost = AguRunCost()
    lanes = [LaneShift(src_base=27 * c, shift=(5 + c) % 27) for c in range(7)]
    lanes.append(None)
    p16 = plan_post(16, 27, lanes, cost)
    assert p16.hw_burst_ok and p16.mode == "burst"
    assert p16.n_txn == 7 * 16
    assert 0 < p16.beats <= 70 and p16.pred_burst < p16.pred_element
    # H-07：非 16-tile 组（11/6/1）也满足硬件前提，且 burst 代价仍赢 element
    for tiles in (11, 6):
        p = plan_post(tiles, 27, lanes, cost)
        assert p.hw_burst_ok and p.mode == "burst"
        assert p.n_burst >= 1 and p.pred_burst < p.pred_element
        assert p.n_txn == 7 * tiles
        assert p.pred == p.pred_burst
    # 1-tile 组：burst 固定握手开销实测 > 单拍 1 笔 → 保持 element（C12）
    p1 = plan_post(1, 27, lanes, cost)
    assert not p1.hw_burst_ok and p1.mode == "element"
    assert p1.pred == p1.pred_element
    # z<16（mod<16）仍不可 burst：回绕判定要求 mod>=16
    p_bad = plan_post(16, 15, lanes, cost)
    assert not p_bad.hw_burst_ok and p_bad.mode == "element"


def test_predicted_post_cycles_anchor():
    """AguRunCost 模型：N648 post 搬运 element 预测 ≈ C5 实测 211,161 拍。"""
    el, bk = build_code("648").post_wall()
    assert abs(el - 211161) / 211161 < 0.01        # 预测 211,056
    assert bk < 0.5 * el                            # 16 组 burst 后 < 50%


def test_committed_headers_match_generator():
    for code, cfg in CODES.items():
        p = CORE / cfg["out"]
        assert p.is_file(), f"缺少 {cfg['out']}"
        assert p.read_text(encoding="utf-8") == generate_text(code), cfg["out"]
        txt = p.read_text(encoding="utf-8")
        assert "grp_post_burst[" in txt
        flags = build_code(code).burst_flags
        row = "    " + ", ".join(str(b) for b in flags)
        assert row in txt
        assert "rg_step[" in txt
        assert "msg_zero[" in txt


def test_dispatch_steps_encoding():
    """C7 派发计划：每组 4 个字（pg/mg/ps/ms），lane 表双 bank 交替。"""
    for code in CODES:
        plan = build_code(code)
        steps = dispatch_steps(plan)
        assert len(steps) == len(plan.groups)
        for g, (pg, mg, ps, ms) in enumerate(steps):
            bank = 16 if (g & 1) else 0
            burst = CTRL_BURST if plan.post_plans[g].mode == "burst" else 0
            # post 交互：start|dir|burst|post 基址（bank 起始）
            assert pg == (CTRL_START | burst | (bank << 6))
            assert ps == (CTRL_START | CTRL_DIR | burst | (bank << 6))
            # msg 交互：start|dir|burst|tstep=1<<16|msg 基址（bank+8）
            assert mg == (CTRL_START | 1 << 16 | CTRL_BURST | ((bank + 8) << 6))
            assert ms == (CTRL_START | CTRL_DIR | 1 << 16 | CTRL_BURST
                          | ((bank + 8) << 6))
            # 字段落在 RTL 位域内：lane 基址 [11:6] ≤ 31；post burst 位与规划一致
            for w in (pg, mg, ps, ms):
                assert ((w >> 6) & 0x3F) <= 31
            assert (pg & CTRL_BURST) == (ps & CTRL_BURST)
            assert (pg & CTRL_BURST) == burst


def test_msg_zero_src_covers_msg_layout():
    """首迭代零源：msg gather 读的地址集合 == msg scatter 写的地址集合（同一张表），
    且都在 [0, msg_words) 内 —— 首迭代换零源读取等价于入口清零 msg。"""
    for code in CODES:
        plan = build_code(code)
        for (li, row0, tiles), mt in zip(plan.groups, plan.msg_tabs):
            deg = plan.layers[li]["deg"]
            for k in range(8):
                e = mt[k]
                if e & 0x80000000:            # const lane：不读 RAM
                    continue
                ui = e & 0xFFFFFFFF
                src_off = ui & 0xFFFF
                assert k < deg
                assert src_off + tiles <= plan.msg_words


def test_cli_generate_and_check(tmp_path):
    out = tmp_path / "w648.h"
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.ldpc_rg", "--code", "648", "--out", str(out)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert out.read_text(encoding="utf-8") == generate_text("648")
    cp = subprocess.run([sys.executable, "-m", "cgracc.ldpc_rg", "--check"],
                        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    # H-07 后全部组 burst（N648 24/24；N1296 48/48、N1944 72/72 同理）
    assert "burst 24/24" in cp.stdout and "OK" in cp.stdout
