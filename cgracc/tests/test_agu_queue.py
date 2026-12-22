"""AGU 0x0530 预挂命令队列 + burst gather AR 预取的静态守护测试。

这些改动直接决定 LDPC 小层 S(c-1)+G(c+1) 能否连续下发、以及 burst
gather 跨 lane/段是否还能省掉 B_AR 往返。用源码守卫防止后续重构把
队列或预取路径静默删掉（功能验证仍由 wlbench_ldpc_layers 差分门覆盖）。
"""
from __future__ import annotations

import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]          # cgracc/
REPO = ROOT.parent


class TestAguQueueWiring(unittest.TestCase):
    def test_rtl_has_one_entry_command_queue(self):
        src = (REPO / "GPCP_RTL" / "rtl" / "cgra" /
               "cgra_top_tiled.sv").read_text(encoding="utf-8")
        for token in ("g_cmd_q_valid", "17'h0530", "g_cmd_q_src",
                      "g_cmd_q_tstep", "g_cmd_q_dstbase",
                      "g_done_q && !g_cmd_q_valid"):
            self.assertIn(token, src, "AGU 命令队列缺少 %s" % token)

    def test_rtl_has_burst_gather_ar_prefetch(self):
        src = (REPO / "GPCP_RTL" / "rtl" / "cgra" /
               "cgra_top_tiled.sv").read_text(encoding="utf-8")
        for token in ("g_gp_arvalid", "g_gp_sword", "g_ovl_barlen",
                      "g_lastbeat && g_ovl_ok && !g_dpair_q"):
            self.assertIn(token, src, "burst gather 预取缺少 %s" % token)

    def test_driver_posts_pair_before_waiting(self):
        src = (REPO / "wlbench_cgra" / "core" /
               "wl_ldpc_cgra.c").read_text(encoding="utf-8")
        for token in ("WL_G_NEXT", "wl_agu_post_tm", "wl_agu_post_next_tm",
                      "wl_agu_wait_next", "if (zero_msg && !need_msg_out)"):
            self.assertIn(token, src, "LDPC 驱动未使用 AGU 命令队列：%s" % token)


if __name__ == "__main__":
    unittest.main()
