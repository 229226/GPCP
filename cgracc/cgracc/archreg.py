"""兼容层：旧的 `arch/<name>` 加载入口，内部委托给 targets 插件接口。

新代码请直接用 `cgracc.targets.load_target()`；这里保留 `load_arch()` 是为了
不破坏已有脚本和测试。`root` 可以是单个目录、目录列表，或 os.pathsep 分隔串。
"""
from __future__ import annotations

from pathlib import Path

from .emit.base import Emitter
from .emit.listing import ListingEmitter
from .ir.model import MachineModel
from .targets import load_target

DEFAULT_ROOT = None        # None = 使用 targets.target_roots() 的默认搜索路径


def arch_dir(name: str, root: str | Path | list | None = DEFAULT_ROOT) -> Path:
    return load_target(name, root).root


def load_arch(name: str, root: str | Path | list | None = DEFAULT_ROOT
              ) -> tuple[MachineModel, Emitter]:
    target = load_target(name, root)
    return target.model, target.emitter


__all__ = ["DEFAULT_ROOT", "arch_dir", "load_arch", "ListingEmitter"]
