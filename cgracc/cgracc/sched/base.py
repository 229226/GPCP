"""调度器接口。

编译器核心只认这个接口：给它 (DFG, MachineModel)，还它一个 Schedule。
换执行模型 = 换一个实现，不改调用方。
"""
from __future__ import annotations

import os
import time
from abc import ABC, abstractmethod

from ..ir.dfg import DFG
from ..ir.model import MachineModel
from ..ir.schedule import Schedule


class SearchBudgetExceeded(RuntimeError):
    """调度/切段搜索超过配置的工作量或时间预算。消息须包含压力值。"""


class ResourceInfeasible(RuntimeError):
    """资源不足导致当前切分/调度不可实现（拍数/寄存器/SPAD/中转/微码预算）。"""


DEFAULT_WORK_BUDGET = 8_000_000
ENV_WORK_BUDGET = "CGRA_SCHED_BUDGET"
ENV_WALL_BUDGET_S = "CGRA_SCHED_BUDGET_S"


def _env_int(name: str, default: int) -> int:
    try:
        return int(os.environ.get(name, default))
    except (TypeError, ValueError):
        return default


def _env_float(name: str, default: float) -> float:
    try:
        return float(os.environ.get(name, default))
    except (TypeError, ValueError):
        return default


class BudgetGuard:
    """单次 `schedule()` 的工作量/墙钟预算计数器。

    工作量优先且确定性：达到上限即抛 `SearchBudgetExceeded`；
    `CGRA_SCHED_BUDGET_S` > 0 时才额外按墙钟兜底。
    """

    def __init__(self, n_nodes: int):
        self.n_nodes = n_nodes
        self.limit = _env_int(ENV_WORK_BUDGET, DEFAULT_WORK_BUDGET)
        secs = _env_float(ENV_WALL_BUDGET_S, 0.0)
        self.deadline = time.monotonic() + secs if secs > 0 else None
        self.work = 0

    def tick(self) -> None:
        self.work += 1
        if self.work > self.limit:
            raise SearchBudgetExceeded(
                "调度工作量超过预算 %d（节点 %d）" % (self.limit, self.n_nodes))
        if self.deadline is not None and (self.work & 0x3FF) == 0:
            self.check_time()

    def check_time(self) -> None:
        if self.deadline is not None and time.monotonic() > self.deadline:
            raise SearchBudgetExceeded(
                "调度时间超过预算（节点 %d，已尝试 %d 步）"
                % (self.n_nodes, self.work))


class Scheduler(ABC):
    name: str = "abstract"

    @abstractmethod
    def schedule(self, dfg: DFG, model: MachineModel) -> Schedule:
        """生成一个调度；是否合法由 verify.legality.check 判定，调度器自己不做保证。"""
        raise NotImplementedError