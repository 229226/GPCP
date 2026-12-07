"""通用 listing 发射器（架构无关的调试用后端）。

同族架构（静态同步拍、算子集相同）可以直接复用它：`<target-root>/<name>/` 里
不放 emitter.py 时，注册表会自动回退到这里。它不是真实微码编码，
只是把 Schedule 打印成人能读的拍×单元表。

产物可选携带 `loop_ctrl`（`{start, end, count}`）：此时在每段 run 的机身
（拍表）之前先输出一条 `REG_LOOP_CTRL(0x7C)` 写，表示该 run 内以硬件循环
重复执行 `[start, end]` 行 `count` 次。未给 `loop_ctrl` 或 `count == 0` 时
输出与原来逐字一致。
"""
from __future__ import annotations

from ..frontend.build import LOOP_CTRL_ADDR, LoweringError, loop_ctrl_word
from ..ir.dfg import DFG
from ..ir.model import MachineModel
from ..ir.schedule import Schedule
from .base import EmitError, Emitter


class ListingEmitter(Emitter):
    def __init__(self, loop_ctrl: dict | None = None) -> None:
        self.loop_ctrl = loop_ctrl

    def _resolve_loop_ctrl(self, schedule: Schedule, dfg: DFG) -> dict | None:
        """显式配置优先，其次看调度/图的产物级元数据。"""
        for ctrl in (self.loop_ctrl, getattr(schedule, "loop_ctrl", None),
                     getattr(dfg, "loop_ctrl", None)):
            if ctrl is not None:
                return ctrl
        return None

    def emit(self, schedule: Schedule, dfg: DFG, model: MachineModel) -> str:
        nodes = {n.id: n for n in dfg.nodes}
        lines = [
            f"# {model.name} reference listing (not the real machine encoding)",
            f"# dfg={dfg.name} run_cycles={schedule.run_cycles} "
            f"span={schedule.cycles()} ii={schedule.ii or '-'} slots={len(schedule.slots)}",
        ]
        ctrl = self._resolve_loop_ctrl(schedule, dfg)
        try:
            word = loop_ctrl_word(ctrl)
        except LoweringError as e:
            raise EmitError(str(e)) from None
        if word is not None:
            runs = max(schedule.runs, 1)
            for i in range(runs):
                lines.append(
                    f"# run {i + 1}/{runs}: REG_LOOP_CTRL(0x{LOOP_CTRL_ADDR:02X}) <= 0x{word:08X}"
                    f"  (start={ctrl['start']} end={ctrl['end']} count={ctrl['count']})"
                )
        lines += [
            "",
            f"{'cyc':>4}  {'unit':>4}  {'op':<5} {'dst':<4} {'srcs':<18} {'addr':>8}",
        ]
        for s in sorted(schedule.slots, key=lambda x: (x.cycle, x.unit)):
            n = nodes.get(s.node)
            srcs = ",".join(n.inputs) if n else ""
            addr = "-" if s.addr is None else f"{s.space or '?'}:{s.addr}"
            lines.append(
                f"{s.cycle:>4}  {s.unit:>4}  {s.op:<5} {(s.dst or '-'):<4} {srcs:<18} {addr:>8}"
            )
        return "\n".join(lines) + "\n"