"""目标插件接口：硬件项目提供 model.yaml + 可选 emitter.py，编译器核心零改动。

一个 target 是一个目录：

    <target-root>/<name>/
      model.yaml      必需：机器契约（时间 / 算子 / 存储 / 搬运 / 互连）
      emitter.py      可选：Emitter 子类；缺省回退到通用 listing

发现顺序：
  1. `--target-path` 指定的根目录（可重复）；
  2. 环境变量 `CGRA_TARGET_PATH`（os.pathsep 分隔）；
  3. 当前目录的 `targets/`、`arch/`（兼容旧布局）；
  4. 已安装包的 entry point 组 `cgracc.targets`。

entry point 指向一个可调用对象，返回 `TargetPlugin`（或直接返回 `Target`）：

    def get_target():
        return TargetPlugin(name="my_chip", root=Path(__file__).parent / "target")

`TargetPlugin.root` 仍然指向一个含 model.yaml 的目录，因此目录布局和入口发现
共享同一套语义。编译器核心只依赖 `Emitter` 接口和机器模型，不认识任何具体芯片。
"""
from __future__ import annotations

import hashlib
import importlib.util
import os
import re
import sys
from dataclasses import dataclass
from importlib.metadata import entry_points
from pathlib import Path
from typing import Callable, Iterable, Sequence

from .emit.base import Emitter
from .emit.listing import ListingEmitter
from .ir.model import MachineModel, load_model

ENV_PATH = "CGRA_TARGET_PATH"
ENTRY_GROUP = "cgracc.targets"
DEFAULT_ROOTS = ("targets", "arch")


@dataclass(frozen=True)
class Target:
    """一个已加载的目标：模型 + 发射器 + 它来自哪个目录。"""

    name: str
    root: Path
    model: MachineModel
    emitter: Emitter

    @property
    def description(self) -> str:
        return f"{self.name} @ {self.root}"


@dataclass(frozen=True)
class TargetPlugin:
    """entry point 的返回类型：只描述位置，加载由编译器完成。"""

    name: str
    root: Path | str
    emitter_factory: Callable[[], Emitter] | None = None


def _split_paths(values: Iterable[str | os.PathLike | Sequence]) -> list[str]:
    out: list[str] = []
    for value in values:
        if value is None:
            continue
        if isinstance(value, (list, tuple)):
            out.extend(_split_paths(value))
            continue
        for part in os.fspath(value).split(os.pathsep):
            if part:
                out.append(part)
    return out


def target_roots(extra: str | os.PathLike | Sequence | None = None) -> list[Path]:
    """返回去重后的搜索根目录；顺序即优先级。"""
    raw: list[str] = []
    if extra:
        raw.extend(_split_paths([extra]))
    raw.extend(_split_paths([os.environ.get(ENV_PATH)]))
    raw.extend(DEFAULT_ROOTS)

    # 源码树里直接运行（python -m cgracc）时，包旁边的 targets/ 也参与搜索。
    raw.append(str(Path(__file__).resolve().parent / "targets"))

    seen: set[str] = set()
    out: list[Path] = []
    for item in raw:
        path = Path(item).expanduser()
        key = str(path.resolve()) if path.exists() else str(path)
        if key not in seen:
            seen.add(key)
            out.append(path)
    return out


def _direct_dir(name: str) -> Path | None:
    """`--arch` 直接给目录（或 model.yaml）时，不走名字查找。"""
    path = Path(name).expanduser()
    if path.is_file() and path.name == "model.yaml":
        return path.parent
    if path.is_dir() and (path / "model.yaml").is_file():
        return path
    return None


def _module_name(path: Path) -> str:
    digest = hashlib.sha1(str(path.resolve()).encode("utf-8")).hexdigest()[:12]
    stem = re.sub(r"\W+", "_", path.stem)
    return f"_cgracc_target_{stem}_{digest}"


def load_emitter(path: Path) -> Emitter:
    """按文件路径加载 emitter.py，不依赖 `arch` 这个包名。

    同一个 target 在一个进程里可能被加载多次（测试、搜索），模块名带路径哈希，
    避免 sys.modules 冲突。
    """
    module_name = _module_name(path)
    spec = importlib.util.spec_from_file_location(module_name, path)
    if spec is None or spec.loader is None:
        raise ImportError(f"无法加载发射器 {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[module_name] = module
    try:
        spec.loader.exec_module(module)
    except Exception as exc:
        raise ImportError(f"发射器 {path} 加载失败：{exc}") from exc

    for obj in vars(module).values():
        if (isinstance(obj, type) and issubclass(obj, Emitter)
                and obj is not Emitter and obj.__module__ == module_name):
            return obj()
    return ListingEmitter()


def _load_dir(directory: Path, name: str,
              emitter_factory: Callable[[], Emitter] | None = None) -> Target:
    model_path = directory / "model.yaml"
    if not model_path.is_file():
        raise FileNotFoundError(f"target 目录 {directory} 缺少 model.yaml")
    model = load_model(model_path)

    emitter_path = directory / "emitter.py"
    if emitter_factory is not None:
        emitter = emitter_factory()
        if not isinstance(emitter, Emitter):
            raise TypeError(
                f"target '{name}' 的 emitter_factory 必须返回 Emitter，"
                f"实际是 {type(emitter).__name__}")
    elif emitter_path.is_file():
        emitter = load_emitter(emitter_path)
    else:
        emitter = ListingEmitter()
    return Target(name=name, root=directory, model=model, emitter=emitter)


def _load_entry_point(name: str) -> Target | None:
    try:
        candidates = entry_points(group=ENTRY_GROUP, name=name)
    except TypeError:                       # Python 3.10 的旧接口
        candidates = [ep for ep in entry_points().get(ENTRY_GROUP, [])
                      if ep.name == name]

    for ep in candidates:
        obj = ep.load()
        plugin = obj() if callable(obj) and not isinstance(obj, (Target, TargetPlugin)) else obj
        if isinstance(plugin, Target):
            return plugin
        if isinstance(plugin, TargetPlugin):
            root = Path(plugin.root).expanduser()
            return _load_dir(root, plugin.name or name, plugin.emitter_factory)
        if isinstance(plugin, (str, os.PathLike)):
            path = Path(plugin).expanduser()
            if (path / "model.yaml").is_file():
                return _load_dir(path, name)
            return load_target(name, [path], use_entry_points=False)
        raise TypeError(
            f"entry point '{ep.name}' 必须返回 TargetPlugin 或 Target，"
            f"实际是 {type(plugin).__name__}")
    return None


def load_target(name: str,
                search: str | os.PathLike | Sequence | None = None,
                use_entry_points: bool = True) -> Target:
    """按名字或目录加载 target。"""
    direct = _direct_dir(name)
    candidates: list[Path] = []
    if direct is not None:
        candidates.append(direct)
    else:
        candidates.extend(root / name for root in target_roots(search))

    for directory in candidates:
        if (directory / "model.yaml").is_file():
            target = _load_dir(directory, name)
            return Target(name=name, root=target.root,
                          model=target.model, emitter=target.emitter)

    if use_entry_points:
        target = _load_entry_point(name)
        if target is not None:
            return target

    searched = "、".join(str(p) for p in candidates) or "（无）"
    raise FileNotFoundError(
        f"找不到 target '{name}'。已搜索：{searched}\n"
        f"用 --target-path 指定硬件项目的 target 根目录，"
        f"或设置环境变量 {ENV_PATH}。")


def list_targets(search: str | os.PathLike | Sequence | None = None) -> list[str]:
    """列出搜索路径里可见的 target 名字（只做目录扫描，不加载模型）。"""
    found: list[str] = []
    for root in target_roots(search):
        if not root.is_dir():
            continue
        for child in sorted(root.iterdir()):
            if (child / "model.yaml").is_file() and child.name not in found:
                found.append(child.name)
    try:
        eps = entry_points(group=ENTRY_GROUP)
    except TypeError:
        eps = entry_points().get(ENTRY_GROUP, [])
    for ep in eps:
        if ep.name not in found:
            found.append(ep.name)
    return found
