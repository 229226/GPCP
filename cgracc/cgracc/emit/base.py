"""发射器接口：Schedule -> 该架构的微码 / 配置位流 / 汇编。

由硬件项目实现（<target-root>/<name>/emitter.py）。编译器只负责调用与落盘。
"""
from __future__ import annotations

from abc import ABC, abstractmethod

from ..ir.dfg import DFG
from ..ir.model import MachineModel
from ..ir.schedule import Schedule


class EmitError(ValueError):
    """目标无法把调度编码成机器产物（算子不在 ISA、操作数无法编码等）。"""


class Emitter(ABC):
    @abstractmethod
    def emit(self, schedule: Schedule, dfg: DFG, model: MachineModel) -> str:
        """单段、单内核的产物。"""

    def emit_segments(self, parts, model: MachineModel, name: str = "prog") -> str:
        """多段 run 的产物；缺省只在单段时可用。"""
        if len(parts) == 1:
            dfg, schedule = parts[0]
            return self.emit(schedule, dfg, model)
        raise EmitError(
            f"target 的 emitter 未实现 emit_segments：程序需要 {len(parts)} 段")

    def emit_multi(self, kernels, model: MachineModel, name: str = "kernels") -> str:
        """一个 C 文件里多个内核共用一个头文件；需要 target 自己实现 ABI 导出。"""
        raise EmitError("target 的 emitter 未实现 emit_multi：无法生成多内核头文件")
