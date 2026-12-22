"""大层微码链周期与契约静态检查（防 2026-12-21 的 454->462 回归）。"""
from __future__ import annotations

import importlib.util
import os
import re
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

    def test_combined_chain_array_places_members_at_bases(self):
        """合并微码数组必须按各核 IMEM 基址拼接，供单次 DMA 装载。"""
        class _Part:
            def __init__(self, c):
                self.cycles = c

        rows = {n: (i % 4) + 1 for i, n in enumerate(tiled_big.BIG_CHAIN)}
        built = [{"name": n, "parts": [_Part(rows[n])]}
                 for n in tiled_big.BIG_CHAIN]
        old = os.environ.get("CGRACC_TILED_BIG_CHAIN")
        os.environ["CGRACC_TILED_BIG_CHAIN"] = "1"
        try:
            blocks = []
            vals = {}
            for k, n in enumerate(tiled_big.BIG_CHAIN):
                v = [0x1000 * (k + 1) + i for i in range(rows[n])]
                vals[n] = v
                blocks.append(
                    "static const uint64_t %s_prog_b[%d]\n"
                    "    __attribute__((aligned(8))) = {\n%s\n};"
                    % (n, rows[n],
                       ",".join("0x%016xu" % x for x in v)))
            out = tiled_big.add_chain_prog_array("\n".join(blocks), built)
            m = re.search(
                r"static const uint64_t wl_tslice_ldpcbig_prog_b\[(\d+)\]"
                r"[^=]*=\s*\{(.*?)\};", out, re.S)
            self.assertIsNotNone(m, "缺少合并微码数组")
            got = [int(x.rstrip("uUlL"), 16)
                   for x in re.findall(r"0x[0-9a-fA-F]+[uUlL]*", m.group(2))]
            plan = tiled_big.chain_plan(built)
            self.assertEqual(len(got), int(m.group(1)))
            start = plan["start"]
            end = max(plan["bases"][n][0] + rows[n]
                      for n in tiled_big.BIG_CHAIN)
            self.assertEqual(len(got), end - start)
            for n in tiled_big.BIG_CHAIN:
                b, r = plan["bases"][n]
                self.assertEqual(got[b - start:b - start + r], vals[n],
                                 "合并数组 %s 段错位" % n)
        finally:
            if old is None:
                os.environ.pop("CGRACC_TILED_BIG_CHAIN", None)
            else:
                os.environ["CGRACC_TILED_BIG_CHAIN"] = old

    def test_deg8_short_chain_skips_c_kernels(self):
        """DEG8 5 核链（跳过 C 块三核）的取指模拟必须覆盖 5 个成员。"""
        base = {"wl_tslice_ldpcst4_b": 0, "wl_tslice_ldpcst2_c": 66,
                "wl_tslice_ldpcst4": 424, "wl_tslice_ldpcap4": 92,
                "wl_tslice_ldpcap4_b": 187, "wl_tslice_ldpcap2_c": 282,
                "wl_tslice_ldpcmerge_ab": 333, "wl_tslice_ldpcmerge_abc": 359}
        rows = {"wl_tslice_ldpcst4_b": 66, "wl_tslice_ldpcst2_c": 26,
                "wl_tslice_ldpcst4": 66, "wl_tslice_ldpcap4": 95,
                "wl_tslice_ldpcap4_b": 95, "wl_tslice_ldpcap2_c": 51,
                "wl_tslice_ldpcmerge_ab": 26, "wl_tslice_ldpcmerge_abc": 29}
        order = tiled_big.DEG8_MEMBERS
        imem = [0] * 512
        for i, n in enumerate(order):
            b = base[n]
            for j in range(rows[n]):
                imem[b + j] = 1
            if i + 1 < len(order):
                nb = base[order[i + 1]]
                imem[b + rows[n] - 1] = (1 << 34) | (nb << 35)
        # DEG8 运行时 patch：merge_ab 末行跳到 ap4（跳过 C 三核）
        mb = base["wl_tslice_ldpcmerge_ab"]
        imem[mb + rows["wl_tslice_ldpcmerge_ab"] - 1] = (
            (1 << 34) | (base["wl_tslice_ldpcap4"] << 35))
        need_rows = set()
        for n in order:
            need_rows |= set(range(base[n], base[n] + rows[n]))
        cyc = sum(rows[n] for n in order) + len(order)
        self.assertEqual(cyc, 353)
        self.assertTrue(need_rows <= csc._sim_chain_exec_rows(imem, 0, cyc))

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
