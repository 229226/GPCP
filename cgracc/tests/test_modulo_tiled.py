"""tiled 私有 spad 上的循环携带依赖（modulo + back_edge）回归。

覆盖本轮的三个改动：
- ModuloScheduler 尊重上游钉住的 unit（路由/粗映射把节点钉到 PE）
- segments._dfg 透传 back_edges（之前丢失导致有环/递归）
- 路由对回边免疫（拓扑排序摘掉回边输入，排完补回）

用 examples/loop_dot.json（mul + add 累加，back_edge acc->acc，trip=64）。
"""
from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

CGRA = Path(__file__).resolve().parents[1]     # .../cgracc
PROJ = CGRA.parent                              # .../GPCP
sys.path.insert(0, str(CGRA))

from cgracc.archreg import load_arch                      # noqa: E402
from cgracc.ir.dfg import BackEdge                        # noqa: E402
from cgracc.frontend.segments import _attempt_impl        # noqa: E402
from cgracc.verify.legality import check                  # noqa: E402


class TestModuloTiled(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.model, _ = load_arch("gpcp_4x4_tiled",
                                 str(PROJ / "GPCP_RTL" / "compiler" / "targets"))
        raw = json.loads((CGRA / "examples" / "loop_dot.json").read_text())
        cls.nodes = raw["nodes"]
        cls.trip = raw["trip_count"]
        cls.be = [BackEdge(e["src"], e["dst"], int(e.get("distance", 1)))
                  for e in raw["back_edges"]]

    def _run(self, route: bool):
        part = _attempt_impl(self.nodes, self.model, route, "modulo", "loop_dot",
                             route_base=16, route_cap=32,
                             trip_count=self.trip, back_edges=self.be)
        return part, part.sched

    def test_ii_and_total(self):
        for route in (False, True):
            _part, s = self._run(route)
            self.assertEqual(s.ii, 2, f"route={route}")
            # span=4, II=2, trip=64 -> (64-1)*2+4 = 130
            self.assertEqual(s.total_cycles(self.trip), 130, f"route={route}")

    def test_recurrence_stays_on_one_pe(self):
        _part, s = self._run(True)
        units = {sl.unit for sl in s.slots}
        self.assertEqual(len(units), 1, "递推环必须在同一个 PE 内")

    def test_legal(self):
        for route in (False, True):
            part, s = self._run(route)
            v = check(s, part.dfg, self.model)
            self.assertFalse(v, f"route={route}: {[(x.rule, x.message) for x in v]}")


if __name__ == "__main__":
    unittest.main()
