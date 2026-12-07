"""寄存器分配：给每个节点分配 r0..r7，供 IMEM 编码使用。

GPCP 每个 PE 只有 8 个寄存器，且没有硬件重命名。分配策略是最朴素的
"最后一次使用后释放 + 找最小空闲号"：调度已经给出拍号，这一步只决定
每个值落在哪个寄存器上。
"""
from __future__ import annotations

from collections import defaultdict

from ..ir.dfg import DFG
from ..ir.model import MachineModel
from ..ir.schedule import Schedule


class RegPressureError(RuntimeError):
    """寄存器分配失败，携带结构化现场供调度器做压力感知重试。

    free_at：被占的寄存器里最早一个释放的拍（最后使用拍 + 1）——
    把肇事 def 推迟到这一拍之后，峰值占用至少降 1。
    """

    def __init__(self, unit: int, cycle: int, node: str, free_at: int, msg: str):
        super().__init__(msg)
        self.unit = unit
        self.cycle = cycle
        self.node = node
        self.free_at = free_at


def allocate(dfg: DFG, schedule: Schedule, model: MachineModel) -> dict[str, str]:
    by_id = {n.id: n for n in dfg.nodes}
    last_use: dict[str, int] = {}
    for slot in schedule.slots:
        for inp in by_id[slot.node].inputs:
            if inp in by_id:
                last_use[inp] = max(last_use.get(inp, -1), slot.cycle)

    per_unit: dict[int, list] = defaultdict(list)
    for slot in schedule.slots:
        per_unit[slot.unit].append(slot)
    _first: dict[str, int] = {}
    for slot in schedule.slots:
        if "dst" in model.compute.op(slot.op).writes:
            _first.setdefault(slot.node, slot.cycle)
    _by_id = {n.id: n for n in dfg.nodes} if hasattr(dfg, "nodes") else {}

    dst: dict[str, str] = {}
    for unit, slots in per_unit.items():
        slots.sort(key=lambda s: s.cycle)
        regs: list[str | None] = [None] * model.compute.registers
        for s in slots:
            op = model.compute.op(s.op)
            if "dst" not in op.writes:
                continue
            for i, v in enumerate(regs):          # 释放已经过了最后使用点的值
                if v is not None and last_use.get(v, -1) < s.cycle:
                    regs[i] = None
            free = [i for i, v in enumerate(regs) if v is None]
            if not free:
                occ = [v for v in regs if v is not None]
                # 最早释放点：占用者中最后使用拍最小的一个，过了那一拍就腾出位置
                free_at = min((last_use.get(v, s.cycle) for v in occ),
                              default=s.cycle) + 1
                if __import__("os").environ.get("CGRA_DBG_REGS"):
                    _det = ["%s(%s@%d~%d)" % (v, _by_id[v].op if v in _by_id else "?",
                                              _first.get(v, -1), last_use.get(v, -1))
                            for v in regs if v is not None]
                    print("[regs] PE %d 拍 %d 节点 %s 被占: %s" %
                          (unit, s.cycle, s.node, " ".join(_det)), flush=True)
                raise RegPressureError(
                    unit, s.cycle, s.node, free_at,
                    f"PE {unit} 在 {s.cycle} 拍寄存器耗尽（节点 '{s.node}'）："
                    f"{model.compute.registers} 个寄存器都被活跃值占满")
            regs[free[0]] = s.node
            dst[s.node] = "r%d" % free[0]
    return dst
