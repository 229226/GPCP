"""gpcp_4x4_tiled 的发射器：复用 4x4 的指令编码，额外加私有 SPAD 校验。

指令编码（40-bit 槽、op/src/dst/imm 位域）与共享 SPAD 的 gpcp_4x4 完全一致，
差别只在**地址的合法性**：私有 SPAD 下，一条 LD/ST 的平坦地址必须落在执行它的
那个 PE 自己的 tile 里，否则真机访问不到。

因此这里不重写编码器，而是在基类 emit 之前做一次静态校验：把 Schedule 里每个
spad 访问的 (unit, addr) 逐条对照 `Space.tile_of`。违规直接抛 EmitError，避免
生成“看着能跑、上板全错”的微码。
"""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

from cgracc.emit.base import EmitError, Emitter
from cgracc.ir.dfg import DFG
from cgracc.ir.model import MachineModel
from cgracc.ir.schedule import Schedule


def _load_base_emitter() -> type[Emitter]:
    """按文件路径加载同仓库的 gpcp_4x4 发射器（target 目录不保证是包）。"""
    path = Path(__file__).resolve().parent.parent / "gpcp_4x4" / "emitter.py"
    if not path.is_file():
        raise ImportError(f"找不到 gpcp_4x4 发射器：{path}")
    name = "cgracc_target_gpcp_4x4_emitter"
    if name in sys.modules:
        module = sys.modules[name]
    else:
        spec = importlib.util.spec_from_file_location(name, path)
        if spec is None or spec.loader is None:
            raise ImportError(f"无法加载 {path}")
        module = importlib.util.module_from_spec(spec)
        sys.modules[name] = module
        spec.loader.exec_module(module)
    for obj in vars(module).values():
        if (isinstance(obj, type) and issubclass(obj, Emitter)
                and obj is not Emitter and obj.__module__ == name):
            return obj
    raise ImportError(f"{path} 里没有 Emitter 子类")


class Gpcp4x4TiledEmitter(_load_base_emitter()):
    """私有 SPAD 版本：先校验寻址，再按 4x4 的编码发射。"""

    def emit(self, schedule: Schedule, dfg: DFG, model: MachineModel) -> str:
        self._check_private_spad(schedule, model)
        return super().emit(schedule, dfg, model)

    def _build(self, schedule, dfg, model):
        grid, total, units, mem_pts, trip, runs = super()._build(
            schedule, dfg, model)
        if getattr(dfg, "name", "").startswith("wl_tslice_"):
            # 切片核：调度把整段程序排在 PE0（list_sched 的 tslice 分支）。
            # tiled 每个 tile 有自己的 IMEM 与 128 字私有 SPAD，所以把 PE0 这
            # 一列原样复制到 16 列——16 个 tile 跑同一份程序，各自处理 host
            # 按切片上传的 128 字数据（见 hostgen 的 _is_tslice 分支）。
            for row in grid:
                for u in range(1, units):
                    row[u] = row[0]
        return grid, total, units, mem_pts, trip, runs

    @staticmethod
    def _check_private_spad(schedule: Schedule, model: MachineModel) -> None:
        space = model.store.get("spad")
        if space is None or not space.private:
            return
        bad: list[str] = []
        for slot in schedule.slots:
            if slot.space != "spad" or slot.addr is None:
                continue
            addr = int(slot.addr)
            if not (0 <= addr < space.banks * space.words_per_bank):
                bad.append(f"{slot.node}@{slot.cycle}: 地址 {addr} 超出 SPAD 容量")
                continue
            owner = space.tile_of(addr)
            if owner != slot.unit:
                bad.append(
                    f"{slot.node}@{slot.cycle}: PE{slot.unit} 访问地址 {addr}，"
                    f"但它属于 tile {owner}（私有 SPAD 只能访问自己 tile）")
            if len(bad) >= 8:
                break
        if bad:
            raise EmitError(
                "私有 SPAD 寻址违规，先跑 cgracc.sched.spad_private.pack_private "
                "把布局改写成 stride=words_per_tile：\n  " + "\n  ".join(bad))
