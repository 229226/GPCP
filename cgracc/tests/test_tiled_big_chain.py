"""大层微码链周期与契约静态检查（防 2026-12-21 的 454->462 回归）。"""
from __future__ import annotations

import importlib.util
import os
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from cgracc import tiled_big  # noqa: E402

_spec = importlib.util.spec_from_file_location(
    "check_stub_contract", ROOT / "tools" / "check_stub_contract.py")
csc = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(csc)


class TestChainCycles(unittest.TestCase):
    def test_chain_plan_counts_jump_bubbles(self):
        """链周期必须 = 成员行数之和 + 成员数（每条链内 jmp 多 1 拍取指）。"""
        class _Part:
            def __init__(self, c):
                self.cycles = c

        built = [{"name": name, "parts": [_Part(40)]}
                 for name in tiled_big.BIG_CHAIN]
        old = os.environ.get("CGRACC_TILED_BIG_CHAIN")
        os.environ["CGRACC_TILED_BIG_CHAIN"] = "1"
        try:
            plan = tiled_big.chain_plan(built)
        finally:
            if old is None:
                os.environ.pop("CGRACC_TILED_BIG_CHAIN", None)
            else:
                os.environ["CGRACC_TILED_BIG_CHAIN"] = old
        self.assertIsNotNone(plan)
        n = len(tiled_big.BIG_CHAIN)
        self.assertEqual(plan["total"], 40 * n + n,
                         "链周期少了跳转气泡：%d" % plan["total"])

    def test_fetch_sim_detects_truncation(self):
        """取指模拟必须能发现少给 cycles 时的尾部截断。"""
        # 两核链：每核 4 行，第一核末行带 jmp 到第二核
        imem = [0] * 16
        for i in range(4):
            imem[i] = 1
        imem[3] = (1 << 34) | (4 << 35)
        for i in range(4):
            imem[4 + i] = 1
        rows = set(range(8))
        self.assertTrue(rows <= csc._sim_chain_exec_rows(imem, 0, 12))
        self.assertFalse(rows <= csc._sim_chain_exec_rows(imem, 0, 8))
        need = csc._chain_min_cycles(imem, 0, rows, 12)
        self.assertEqual(need, 10)


if __name__ == "__main__":
    unittest.main()


class TestRegressionGuards(unittest.TestCase):
    """源码级守卫：防止旧基线三类静默 bug 被回退。"""

    def test_soc_peripheral_write_window_guard(self):
        p = ROOT.parent / "GPCP_RTL" / "rtl" / "soc" / "gpcp_soc.sv"
        t = p.read_text(encoding="utf-8")
        self.assertIn("cgra_wr_addr[16:9] == 8'd0", t,
                      "SoC 外设写译码必须限定 0x000..0x1FF 窗口（lane 28/29 别名）")
        self.assertIn("CGRA 外设窗口外写触发了外设写脉冲", t,
                      "缺少外设别名写断言")

    def test_tiled_top_has_sim_assertions(self):
        p = ROOT.parent / "GPCP_RTL" / "rtl" / "cgra" / "cgra_top_tiled.sv"
        t = p.read_text(encoding="utf-8")
        for needle in ("AGU start while busy", "array start while busy",
                       "SPAD bank conflict"):
            self.assertIn(needle, t, "cgra_top_tiled 缺少断言: %s" % needle)
