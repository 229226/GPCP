"""私有 per-tile SPAD 的布局重排与 DMA 计划。"""
from __future__ import annotations

import unittest

from cgracc.ir.dfg import DFG, Node
from cgracc.ir.model import Space
from cgracc.ir.schedule import Schedule, Slot
from cgracc.sched.list_sched import ListScheduler
from cgracc.sched.spad_private import check_layout, dma_plan, pack_private
from cgracc.verify.legality import check


def tiled_spad() -> Space:
    return Space(
        name="spad", banks=32, words_per_bank=64, pages=1,
        read_ports_per_bank=1, write_ports_per_bank=1,
        read_timing="registered", write_timing="next_cycle",
        broadcast="none", tiles=16, private=True,
    )


class TileGeometry(unittest.TestCase):
    def test_words_per_tile(self):
        self.assertEqual(tiled_spad().words_per_tile, 128)

    def test_tile_of_and_local(self):
        sp = tiled_spad()
        self.assertEqual(sp.tile_of(0), 0)
        self.assertEqual(sp.tile_of(127), 0)
        self.assertEqual(sp.tile_of(128), 1)
        self.assertEqual(sp.tile_local(130), 2)


class PrivateLayout(unittest.TestCase):
    def test_global_layout_violates_private_rule(self):
        sp = tiled_spad()
        bad = check_layout({"M0": (0, 1)}, sp)
        # stride=1 时 instance 1 落在地址 1，仍属于 tile 0
        self.assertTrue(bad)
        self.assertIn("tile 0", bad[0])

    def test_pack_private_makes_every_instance_land_in_its_tile(self):
        sp = tiled_spad()
        new, arrays = pack_private({"M0": (0, 1), "M1": (32, 1), "C": (7, 0)}, sp)
        self.assertEqual(check_layout(new, sp), [])
        # 每个数组的 stride 都是 words_per_tile
        for _name, (_base, stride) in new.items():
            self.assertEqual(stride, sp.words_per_tile)
        # 广播系数被标记为 replicate，且只占 1 字
        rep = [a for a in arrays if a.name == "C"][0]
        self.assertTrue(rep.replicate)
        self.assertEqual(rep.words, 1)

    def test_pack_private_rejects_overflow(self):
        sp = tiled_spad()
        with self.assertRaises(Exception):
            pack_private({f"a{i}": (i * 16, 16) for i in range(9)}, sp)

    def test_dma_plan_covers_every_tile(self):
        sp = tiled_spad()
        _new, arrays = pack_private({"M0": (0, 1)}, sp)
        ops = dma_plan(arrays, sp)
        self.assertEqual(len(ops), sp.tiles)
        self.assertEqual([o.tile for o in ops], list(range(sp.tiles)))
        self.assertEqual([o.dst_word for o in ops],
                         [t * sp.words_per_tile for t in range(sp.tiles)])


class TileLegality(unittest.TestCase):
    def test_r11_flags_cross_tile_access(self):
        sp = tiled_spad()
        dfg = DFG("t", (Node("a", "ld", imm=0, dst="r0", space="spad"),))
        sched = Schedule("t", run_cycles=1, slots=(
            Slot("a", "ld", unit=0, cycle=0, dst="r0", addr=sp.words_per_tile, space="spad"),
        ))
        rules = {v.rule for v in check(sched, dfg, _model(sp))}
        self.assertIn("R11", rules)

    def test_r12_flags_unit_pin_mismatch(self):
        sp = tiled_spad()
        dfg = DFG("t", (Node("a", "ld", imm=0, dst="r0", space="spad", unit=3),))
        sched = Schedule("t", run_cycles=1, slots=(
            Slot("a", "ld", unit=0, cycle=0, dst="r0", addr=0, space="spad"),
        ))
        rules = {v.rule for v in check(sched, dfg, _model(sp))}
        self.assertIn("R12", rules)


def _model(spad: Space):
    """最小 MachineModel：够 legality 跑 R11/R12 即可。"""
    from cgracc.ir.model import Compute, MachineModel, Op, TimeModel

    return MachineModel(
        api_version=1, name="t",
        time=TimeModel(kind="synchronous_static", max_run_cycles=2048, run_overhead_cycles=0),
        compute=Compute(units=16, issue_per_unit_per_cycle=1, registers=16,
                        acc=True, link=True,
                        ops={"ld": Op("ld", inputs=0, latency=1, writes=("dst",), reads=("mem",)),
                             "st": Op("st", inputs=1, latency=1, writes=("mem",))},
                        private_registers=True),
        store={"spad": spad},
        move={}, interconnect=None,
    )


class SchedulerHonorsPin(unittest.TestCase):
    def test_pinned_node_lands_on_its_unit(self):
        sp = tiled_spad()
        model = _model(sp)
        dfg = DFG("t", tuple(
            Node(f"l{u}", "ld", imm=u * sp.words_per_tile, dst=f"r{u}",
                 space="spad", unit=u) for u in range(4)))
        sched = ListScheduler().schedule(dfg, model)
        for slot in sched.slots:
            self.assertEqual(slot.unit, int(slot.node[1:]))


if __name__ == "__main__":
    unittest.main()
