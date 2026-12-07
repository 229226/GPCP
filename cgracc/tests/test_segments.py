"""图切段：动态中转区 + 段间传递区 ping-pong。"""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(TARGETS))

from cgracc.archreg import load_arch                 # noqa: E402
from cgracc.frontend.segments import cut_by_depth, split_into_runs  # noqa: E402


def long_chain(n: int, imm_base: int = 0) -> list[dict]:
    """n 个 add 组成的依赖链：跨度超过一次 run，必须切段。"""
    nodes = [{"id": "n0", "op": "ld", "inputs": [], "imm": imm_base}]
    for i in range(1, n):
        nodes.append({"id": "n%d" % i, "op": "add",
                      "inputs": ["n%d" % (i - 1), "n%d" % (i - 1)]})
    return nodes


class TestSplitRuns(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.model, _ = load_arch("ref_4x4", TARGETS)
        spad = cls.model.store.get("spad")
        cls.spad = spad.banks * spad.words_per_bank
        cls.max_run = cls.model.time.max_run_cycles

    def test_long_chain_is_split_and_fits_spad(self):
        parts = split_into_runs(long_chain(700), self.model, route=True,
                                name="chain")
        self.assertGreaterEqual(len(parts), 2)
        for p in parts:
            self.assertLessEqual(p.sched.cycles(), self.max_run)
            self.assertGreater(p.sched.cycles(), 0)

        # 中转/传递地址都必须落在 spad 内，且不与数据区（这里只有字 0）重叠
        for p in parts:
            for n in p.nodes:
                if n["id"].startswith(("rt", "xg")) and n["op"] in ("st", "ld"):
                    # 中转/传递地址必须落在 spad 的 10 位寻址窗口内（imm[9:0]）
                    self.assertLess(n["imm"], 1024)
                    self.assertGreaterEqual(n["imm"], 1)   # 不与输入字 0 重叠

    def test_data_end_pushes_route_region_up(self):
        """大常量表把数据区推到 600 字：路由中转区必须跟着上移，不能压数据。"""
        nodes = long_chain(700, imm_base=600)
        parts = split_into_runs(nodes, self.model, route=True, name="chain_hi")
        addrs = [n["imm"] for p in parts for n in p.nodes
                 if n["id"].startswith(("rt", "xg")) and n["op"] in ("st", "ld")]
        self.assertTrue(addrs)
        self.assertTrue(all(a > 600 for a in addrs),
                        "中转地址落进了数据区：%s" % sorted(addrs)[:5])

    def test_constant_clone_inputs_rewired(self):
        """克隆常量闭包时，祖先克隆先于子孙被访问也必须互指克隆 id。

        实测 64QAM demap（636 节点、3 段）的第三段里出现过克隆节点引用原始
        id 'n19'，尾段没有该节点，发射期报「操作数无法编码」。
        """
        nodes = [
            {"id": "c0", "op": "ld", "inputs": [], "imm": 0},
            {"id": "c1", "op": "shl", "inputs": ["c0", "c0"]},
            {"id": "c2", "op": "add", "inputs": ["c1", "c1"]},
            {"id": "c3", "op": "add", "inputs": ["c2", "c2"]},
            {"id": "t1", "op": "add", "inputs": ["c3", "c3"]},
        ]
        # c2 的闭包按 DFS 收集为 [c2, c1, c0]：祖先排在子孙之后
        res = cut_by_depth(nodes, 4, 128, 256, const_addrs={0})
        self.assertIsNotNone(res)
        _head, tail, _n_head, _pairs, _addr = res
        tail_ids = {n["id"] for n in tail}
        clones = [n for n in tail if n["id"].startswith("cc_")]
        self.assertEqual(len(clones), 3, "c0..c2 都应被克隆进尾段")
        for n in tail:
            for s in n["inputs"]:
                self.assertTrue(
                    s in tail_ids,
                    "%s 的输入 %s 不在尾段（尾段发射期会报无法编码）"
                    % (n["id"], s))


if __name__ == "__main__":
    unittest.main(verbosity=2)
