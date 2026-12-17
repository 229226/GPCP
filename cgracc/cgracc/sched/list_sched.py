"""参考调度器：列表调度（list scheduling）。

目标不是 QoR，而是给接口一个**能跑通的最小实现**：
按拓扑序遍历，每条操作放在"依赖满足 + 资源空闲"的最早一拍。

资源约束全部从 model 读：单元数、每拍发射数、bank 读写端口数。
"""
from __future__ import annotations

from collections import defaultdict

from ..ir.dfg import DFG
from ..ir.model import MachineModel
from ..ir.schedule import Schedule, Slot, plan_trips
from .base import Scheduler


class ListScheduler(Scheduler):
    name = "list"

    def __init__(self, order: str = "topo", bind: str = "rotate"):
        if order not in ("topo", "height"):
            raise ValueError(f"未知排序 '{order}'（topo / height）")
        if bind not in ("rotate", "decl", "pack"):
            raise ValueError(f"未知绑定 '{bind}'（rotate / decl / pack）")
        self.order = order
        self.bind = bind            # decl = 首次适配；pack = 按分量大小 LPT 预分配 unit

    def schedule(self, dfg: DFG, model: MachineModel) -> Schedule:
        order = self._ordered(dfg, model)
        by_id = {n.id: n for n in dfg.nodes}
        when: dict[str, int] = {}
        # 切片核（wl_tslice_*）：整段程序只排在 PE0，tiled 发射器再把 PE0 这
        # 一列广播到 16 个 tile。每个 tile 跑同一份程序、处理自己的 128 字
        # 数据切片（host 侧按 tile 上传不同数据）。
        tslice = getattr(dfg, "name", "").startswith("wl_tslice_")
        if tslice:
            # 单 PE 只有 16 个寄存器：Kahn 的 BFS 拓扑序会把所有"就绪的 ld"
            # 先发出去（64 个 ld 全部同时活跃），必然爆寄存器。切片核改用
            # LIFO 的 DFS 拓扑序：刚产生值的消费者马上接上，活跃值只有当前
            # 这一小段链。
            succ = dfg.forward_edges()
            indeg = {n.id: 0 for n in dfg.nodes}
            for _s, _outs in succ.items():
                for _d in _outs:
                    indeg[_d] += 1
            ready = [n.id for n in reversed(dfg.nodes) if indeg[n.id] == 0]
            order = []
            while ready:
                nid = ready.pop()
                order.append(by_id[nid])
                for _d in succ.get(nid, ()):
                    indeg[_d] -= 1
                    if indeg[_d] == 0:
                        ready.append(_d)

        # 私有寄存器堆：同一依赖分量的节点必须落在同一个 unit。
        # 存储依赖（st→ld）不参与合并，否则 spad 中转切不开长链。
        mem_writers = {n.id for n in dfg.nodes
                       if "mem" in model.compute.op(n.op).writes}
        comp = dfg.components(mem_writers) if model.compute.private_registers else {}
        unit_of_comp: dict[str, int] = {}
        if comp and self.bind == "pack":
            # 分量多于 unit 时按"链长"做 LPT 装箱，避免长链和短链挤在同一颗 PE
            load: dict[str, int] = defaultdict(int)
            for n in dfg.nodes:
                load[comp[n.id]] += 1
            for idx, root in enumerate(sorted(load, key=lambda c: -load[c])):
                unit_of_comp[root] = idx % model.compute.units

        issue: dict[tuple[int, int], int] = defaultdict(int)
        rd: dict[tuple[str, int, int], set[int]] = defaultdict(set)
        wr: dict[tuple[str, int, int], set[int]] = defaultdict(set)
        slots: list[Slot] = []

        for i, node in enumerate(order):
            op = model.compute.op(node.op)

            # 依赖下界：所有节点输入的产出时刻 + 生产者延迟
            earliest = 0
            for src in node.inputs:
                if src in when:
                    src_op = model.compute.op(by_id[src].op)
                    earliest = max(earliest, when[src] + src_op.latency)

            space = node.space
            if space is None and ("mem" in op.writes or "mem" in op.reads):
                space = next(iter(model.store), None)
            imm = node.imm if space is not None else None
            sp = model.store.get(space) if space is not None else None
            is_write = "mem" in op.writes

            cycle = earliest
            if tslice:
                required = 0
            else:
                # 显式钉住的 PE 优先于分量绑定（私有 SPAD 的地址属于某个 tile）
                required = node.unit if node.unit is not None else (
                    unit_of_comp.get(comp.get(node.id, "")) if comp else None)
            while True:
                if cycle >= model.time.max_run_cycles:
                    raise RuntimeError(f"节点 '{node.id}' 在 {model.time.max_run_cycles} 拍内放不下")
                unit = self._pick_unit(0 if self.bind == "decl" else i,
                                       cycle, model, issue, required)
                if unit is None:
                    cycle += 1
                    continue
                # 私有存储：imm 是 tile 内偏移（16 个 tile 同构），真正的访存地址
                # 由执行该节点的 PE 决定。同一份数据在每个 tile 各存一份，
                # 因此哪个 PE 执行都能读到同样的值。
                if imm is None or sp is None:
                    addr = imm
                    bank = pword = None
                else:
                    addr = int(imm) + (sp.words_per_tile * unit
                                      if (sp.private and getattr(sp, "addressing", "partition") == "partition")
                                      else 0)
                    bank = sp.phys_bank(addr)
                    pword = sp.phys_word(addr)
                if bank is not None:
                    key = (space, cycle, bank)
                    table = wr if is_write else rd
                    cap = (sp.write_ports_per_bank if is_write
                           else sp.read_ports_per_bank)
                    # 同字多读/多写走广播，不占第二个端口
                    if pword not in table[key] and len(table[key]) >= cap:
                        cycle += 1
                        continue
                break

            issue[(unit, cycle)] += 1
            if comp:
                unit_of_comp.setdefault(comp[node.id], unit)
            if bank is not None:
                (wr if is_write else rd)[(space, cycle, bank)].add(pword)
            when[node.id] = cycle
            slots.append(Slot(
                node=node.id, op=node.op, unit=unit, cycle=cycle,
                dst=node.dst, addr=addr, space=space,
            ))

        span = max(when.values(), default=-1) + 1
        tpr, runs = plan_trips(max(dfg.trip_count, 1), None, span,
                               model.time.max_run_cycles)
        return Schedule(name=dfg.name, run_cycles=span * tpr, slots=tuple(slots),
                        trips_per_run=tpr, runs=runs)

    @staticmethod
    def _pick_unit(i: int, cycle: int, model: MachineModel,
                   issue: dict[tuple[int, int], int],
                   required: int | None = None) -> int | None:
        if required is not None:
            return required if issue[(required, cycle)] < model.compute.issue_per_unit_per_cycle else None
        n = model.compute.units
        for k in range(n):
            unit = (i + k) % n
            if issue[(unit, cycle)] < model.compute.issue_per_unit_per_cycle:
                return unit
        return None

    def _ordered(self, dfg: DFG, model: MachineModel) -> list:
        """拓扑序 / 关键路径高度序（后者通常把长依赖链排得更紧）。"""
        if self.order == "topo":
            return dfg.topo_order()
        succ = dfg.forward_edges()
        lat = {n.id: model.compute.op(n.op).latency for n in dfg.nodes}
        memo: dict[str, int] = {}

        def height(u: str) -> int:
            if u in memo:
                return memo[u]
            best = 0
            for s in succ.get(u, ()):
                best = max(best, height(s))
            memo[u] = lat[u] + best
            return memo[u]

        # 在拓扑序上做稳定排序：latency=0 的依赖仍保持"生产者在前"。
        topo = dfg.topo_order()
        return sorted(topo, key=lambda n: -height(n.id))
