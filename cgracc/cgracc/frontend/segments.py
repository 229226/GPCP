"""M5：把装不进一次 run 的图切成多段（run 序列）。

GPCP 的 IMEM 一次 run 最多 max_run_cycles 拍，没有硬件循环、没有分支。
DFG 的跨度由关键路径决定；关键路径超过上限时，任何映射都装不下，只能切段：
前段的跨段值落 spad，后段用 ld 读回，主机按顺序装载并启动每个 run
（寄存器/spad 跨 run 保持）。

切分点取依赖深度：深度 d 的节点一定早于深度 d+1，所以按深度切不会破坏
依赖关系。每段仍然走完整流水线（粗映射 → 跨 PE 中转 → mesh 重调度），
段内若有节点确实需要多拍就继续往下切。
"""
from __future__ import annotations


import os
import time
from dataclasses import dataclass

from ..ir.dfg import DFG, Node
from ..ir.schedule import Schedule
from ..sched.base import ResourceInfeasible, SearchBudgetExceeded
from ..sched.list_sched import ListScheduler
from ..sched.mesh import MeshScheduler
from ..sched.modulo import ModuloScheduler
from ..verify.legality import check
from .regalloc import RegPressureError, allocate
from .route import BASE_ROUTE, _topo, coarse_map, insert_routes, route_slots
from .split import node_depth

BASE_CUT = 1536          # 段间传递用的 spad 区（字索引；输入/常量 <1 KB、切分 256、路由 512..1536）

# 跨段"输入 ld 重发"的全局唯一序号（见 cut_by_topo）。输入/常量 spad 跨段常驻，
# 长命输入可在每段直接重读，避免占用段间传递区（MMSE 等共享重的图必需）。
_RL = [0]

# 跨段 spad 中转节点的全局唯一序号（gate 在 CGRA_FINE_CUT，仅 fp32 启用）：
# 多轮/多段切段时 spad 地址会复用，仅用 addr 命名会产生重复 node id（被误判为环）。
_XG = [0]





@dataclass
class Part:
    nodes: list[dict]
    dfg: DFG
    sched: Schedule
    note: str = ""

    @property
    def cycles(self) -> int:
        # 硬件循环的段就是整段循环体：跨度按单轮算，不再乘迭代数
        trip = 1 if self.dfg.trip_count > 1 else self.dfg.trip_count
        return self.sched.per_run_cycles(trip)


def _copy(nodes: list[dict]) -> list[dict]:
    out = []
    for n in nodes:
        d = {"id": n["id"], "op": n["op"], "inputs": list(n["inputs"])}
        if "imm" in n:
            d["imm"] = n["imm"]
        if n.get("loop_idx"):
            # 硬件循环的地址平移标记必须跟着切段/中转走，否则发射器不知道要置 imm[14]
            d["loop_idx"] = True
        if "grp" in n:
            # hub 复制的组号必须跟着走：coarse_map 的组锚定靠它把
            # 一条状态链收拢到同一个 PE。丢了它，实际路由的映射和
            # route_slots 的估算不一致（实测 ACS hop 271→539）。
            d["grp"] = n["grp"]
        if n.get("link_hop"):
            # link-only 路由的逐跳 mov：link 是单条寄存器，时序必须精确，
            # 调度器按这个标记预留拍位（不能因寄存器/发射槽冲突被推迟）。
            d["link_hop"] = True
        out.append(d)
    return out


def _dfg(nodes: list[dict], name: str, trip_count: int = 1,
         back_edges=()) -> DFG:
    from ..ir.dfg import BackEdge as _BE
    be = tuple(back_edges) if back_edges else ()
    return DFG(name=name, nodes=tuple(
        Node(id=n["id"], op=n["op"], inputs=tuple(n["inputs"]), imm=n.get("imm"),
             dst=n.get("dst"), unit=n.get("unit"), space=n.get("space"),
             loop_idx=bool(n.get("loop_idx")), link_hop=bool(n.get("link_hop")))
        for n in nodes), back_edges=be, trip_count=max(trip_count, 1))


def _const_closure(nodes: list[dict], const_addrs) -> dict[str, bool]:
    """每个节点是否处于「常量闭包」：输入闭包只含常量表 ld 与纯算术，
    没有 st、没有数据/参数依赖。这类节点的值在任何段里重算都逐位相同，
    切段时可以克隆进尾段而不占跨段传递槽。"""
    is_c: dict[str, bool] = {}
    for n in nodes:
        op = n["op"]
        if op == "ld":
            is_c[n["id"]] = const_addrs is not None and n.get("imm") in const_addrs
        elif op == "st" or not n["inputs"]:
            is_c[n["id"]] = False
        else:
            is_c[n["id"]] = all(is_c.get(s) for s in n["inputs"])
    return is_c


def cut_by_depth(nodes: list[dict], cut: int, addr: int, limit: int,
                 const_addrs=None):
    """按深度切：depth < cut 归前段，其余归后段。

    返回 (head, tail, 前段节点数, 插入的中转对数, 下一个可用地址)；
    段间传递区放不下时返回 None。
    跨段边变成 st（前段）+ ld（后段）；若生产者的值本来就在 spad（st 节点），
    后段直接去掉这条调度依赖即可，不需要再中转。
    常量闭包的生产者不占跨段槽：把子图克隆进尾段就地重算（级联切段时
    祖先段留在传递区里的常量值是 4 个区轮换被占死的主因）。
    """
    depth = node_depth(nodes)
    by_op = {n["id"]: n["op"] for n in nodes}
    head_ids = {n["id"] for n in nodes if depth[n["id"]] < cut}
    is_c = _const_closure(nodes, const_addrs) if const_addrs is not None else {}
    by_id = {n["id"]: n for n in nodes}

    # 先收集跨段的常量闭包生产者，把子图克隆进尾段开头（拓扑序：ld 在最前）。
    clone_of: dict[str, str] = {}       # 原 nid -> 尾段里的克隆 nid
    clone_seq: list[dict] = []
    if is_c:
        _pending = []
        for n in nodes:
            if n["id"] in head_ids:
                continue
            for s in n["inputs"]:
                if s in head_ids and is_c.get(s) and s not in clone_of:
                    _pending.append(s)
        _done: set = set()
        for root in _pending:
            # 闭包子图（都是深度极小的 ld/算术），收集后按拓扑序克隆
            stack = [root]
            sub: list[str] = []
            while stack:
                cur = stack.pop()
                if cur in _done or cur not in head_ids:
                    continue
                _done.add(cur)
                sub.append(cur)
                stack.extend(by_id[cur]["inputs"])
            # 先把整棵子图的映射登记齐，再写 inputs：sub 的顺序由 DFS 决定，
            # 祖先克隆可能排在子孙之后，边写边查会把未登记的祖先留成原始 id
            # （尾段里没有该节点，发射时报「操作数无法编码」）。
            for cid in sub:
                clone_of[cid] = "cc_%s" % cid
            for cid in sub:
                src = by_id[cid]
                d = {"id": clone_of[cid], "op": src["op"],
                     "inputs": [clone_of.get(s, s) for s in src["inputs"]]}
                if "imm" in src:
                    d["imm"] = src["imm"]
                clone_seq.append(d)
        # 克隆子图的输入都指向别的克隆或常量 ld（无原始依赖），但多个根的
        # 展开序不保证拓扑序 —— 按克隆图内的依赖深度排序输出。
        if clone_seq:
            _d = node_depth(clone_seq)
            clone_seq.sort(key=lambda n: _d.get(n["id"], 0))

    head: list[dict] = []
    tail: list[dict] = list(clone_seq)
    spill: dict[str, str] = {}          # 生产节点 -> 后段读回的 ld
    pairs = 0
    for n in nodes:
        d = _copy([n])[0]
        if n["id"] in head_ids:
            head.append(d)
            continue
        params = []
        for s in d["inputs"]:
            if s not in head_ids:
                if s in clone_of:
                    params.append(clone_of[s])
                else:
                    params.append(s)
                continue
            if s in clone_of:
                params.append(clone_of[s])
                continue
            if by_op.get(s) == "st":    # 只是调度依赖，spad 里已经是持久值
                continue
            if s not in spill:
                if addr + 1 > limit:
                    if __import__("os").environ.get("CGRA_DBG_CUT"):
                        print("[cut] 跨段值溢出：已 spill %d 个（addr %d > limit %d）%s"
                              % (pairs, addr, limit,
                                 dict(__import__("collections").Counter(
                                     by_op.get(s, "?") for s in spill))), flush=True)
                    return None
                if __import__("os").environ.get("CGRA_FINE_CUT") == "1":
                    _XG[0] += 1
                    _sfx = "_%d" % _XG[0]
                else:
                    _sfx = ""
                st_id, ld_id = ("xg%d%s_st" % (addr, _sfx),
                                "xg%d%s_ld" % (addr, _sfx))
                head.append({"id": st_id, "op": "st", "inputs": [s], "imm": addr})
                tail.append({"id": ld_id, "op": "ld", "inputs": [], "imm": addr})
                spill[s] = ld_id
                addr += 1
                pairs += 1
            params.append(spill[s])
        d["inputs"] = params
        tail.append(d)
    return head, tail, len(head_ids), pairs, addr


def _stable_topo(nodes: list[dict]) -> list[dict]:
    """保持原序的拓扑排序：原序已拓扑合法时原样返回。

    与 route._topo（Kahn BFS、按层出队）不同：切段时「按拓扑位置切」要的
    是程序顺序（同层并行节点分散在各自边/块内）。BFS 会把同深度节点集中
    成一段，一切下去同时切开所有并行链，跨段值 = 并行链数 × 每链活跃值
    （私有 tile 的传递区装不下）。稳定拓扑序保留 lower_function 的 IR 顺序，
    切在边/块边界时跨段值为 0；多轮切段后 tail 混入了末尾的 reload ld（非
    拓扑），此时按「原下标小的优先」的 Kahn 恢复一个尽量贴近原序的顺序。
    """
    pos = {n["id"]: i for i, n in enumerate(nodes)}
    ok = True
    for i, n in enumerate(nodes):
        for s in n.get("inputs", ()):
            if s in pos and pos[s] > i:
                ok = False
                break
        if not ok:
            break
    if ok:
        return list(nodes)
    import heapq
    by_id = {n["id"]: n for n in nodes}
    indeg = {n["id"]: 0 for n in nodes}
    succ: dict[str, list[str]] = {n["id"]: [] for n in nodes}
    for n in nodes:
        for s in n.get("inputs", ()):
            if s in by_id:
                indeg[n["id"]] += 1
                succ[s].append(n["id"])
    heap = [(pos[nid], nid) for nid in indeg if indeg[nid] == 0]
    heapq.heapify(heap)
    order = []
    while heap:
        _, k = heapq.heappop(heap)
        order.append(by_id[k])
        for s in succ[k]:
            indeg[s] -= 1
            if indeg[s] == 0:
                heapq.heappush(heap, (pos[s], s))
    if len(order) != len(nodes):
        raise ValueError("DFG 有环，无法切段")
    return order


def cut_by_topo(nodes: list[dict], n_head: int, addr: int, limit: int):
    """按拓扑序位置切：前 n_head 个节点归前段，其余归后段。

    与 cut_by_depth 的区别：按深度切时，同一深度的成千上万个并行节点
    （如 64 点 FFT 一整级）永远落在同一段，段内路由中转区会爆；
    按拓扑序位置切能把同深度的节点分散到多段，降低每段的并发中转需求。

    lower_function 产出的 nodes 是严格拓扑序（每条边的生产者排在消费者
    前面），所以按位置切不会破坏依赖：前段节点只依赖前段或外部输入，
    跨段边只会是「后段依赖前段」。

    返回同 cut_by_depth：(head, tail, 前段节点数, 插入的跨段对数, 下一个地址)。
    """
    # 多轮切段后 tail 里混入了上一轮的 ld 节点，可能不再严格拓扑有序；
    # 按位置切依赖拓扑序，所以先重排一遍（稳定拓扑序：原序合法则不动，
    # 不能用 BFS 重排——那会把同深度并行节点叠在一起切）。
    nodes = _stable_topo(nodes) if len(nodes) == len({n["id"] for n in nodes}) else nodes
    head_ids = {n["id"] for n in nodes[:n_head]}
    by_op = {n["id"]: n["op"] for n in nodes}
    by_node = {n["id"]: n for n in nodes}
    reload: dict[str, str] = {}

    head: list[dict] = []
    tail: list[dict] = []
    spill: dict[str, str] = {}
    pairs = 0
    for n in nodes:
        d = _copy([n])[0]
        if n["id"] in head_ids:
            head.append(d)
            continue
        params = []
        for s in d["inputs"]:
            if s not in head_ids:
                params.append(s)
                continue
            if by_op.get(s) == "st":
                continue
            if (__import__("os").environ.get("CGRA_FINE_CUT") == "1"
                    and by_op.get(s) == "ld"
                    and not str(s).startswith(("xg", "rl"))):
                # 原始输入/常量 ld：spad 跨段常驻，后段直接重读，避免落传递区。
                _sn = by_node.get(s)
                if _sn is not None and not _sn.get("inputs"):
                    if s not in reload:
                        _RL[0] += 1
                        _nid = "rl%d_%s" % (_RL[0], s)
                        tail.append({"id": _nid, "op": "ld", "inputs": [],
                                     "imm": _sn.get("imm")})
                        reload[s] = _nid
                    params.append(reload[s])
                    continue
            if s not in spill:
                if addr + 1 > limit:
                    if __import__("os").environ.get("CGRA_DBG_CUT"):
                        print("[cut] 跨段值溢出：已 spill %d 个（addr %d > limit %d）%s"
                              % (pairs, addr, limit,
                                 dict(__import__("collections").Counter(
                                     by_op.get(s, "?") for s in spill))), flush=True)
                    return None
                if __import__("os").environ.get("CGRA_FINE_CUT") == "1":
                    _XG[0] += 1
                    _sfx = "_%d" % _XG[0]
                else:
                    _sfx = ""
                st_id, ld_id = ("xg%d%s_st" % (addr, _sfx),
                                "xg%d%s_ld" % (addr, _sfx))
                head.append({"id": st_id, "op": "st", "inputs": [s], "imm": addr})
                tail.append({"id": ld_id, "op": "ld", "inputs": [], "imm": addr})
                spill[s] = ld_id
                addr += 1
                pairs += 1
            params.append(spill[s])
        d["inputs"] = params
        tail.append(d)
    return head, tail, len(head), pairs, addr


def _long_values(dfg, sched, model) -> set[str]:
    """从一次完成的调度里提取周期域活跃区间，挑出长命值。

    宽图不能用拓扑位置近似区间（并行块把深度拉长但拍数不长），
    必须用真实拍号：span = 最后消费者拍 - def 拍，超过调度总跨度 1/4
    （且至少 32 拍）的值视为长命。基址/标量/跨块中间值都在这一档。
    """
    cyc: dict[str, int] = {}
    for s in sched.slots:
        if "dst" in model.compute.op(s.op).writes:
            cyc.setdefault(s.node, s.cycle)
    lastu: dict[str, int] = {}
    for n in dfg.nodes:
        c = cyc.get(n.id)
        if c is None:
            continue
        for s in n.inputs:
            if s in cyc:
                if c > lastu.get(s, -1):
                    lastu[s] = c
    if not cyc:
        return set()
    span = max(cyc.values())
    thr = max(32, span // 4)
    return {nid for nid, lc in lastu.items() if lc - cyc.get(nid, 0) > thr}


def _mesh_alloc(dfg, model, fixed, min_cycle: dict[str, int], rounds: int,
                order_mode: str | None = None):
    """mesh 调度 + 寄存器分配；失败返回 (最后一次调度, RegPressureError)。

    失败时也把调度带回去：第二次映射要用它的周期域活跃区间挑长命值。
    """
    sched = None
    last: Exception | None = None
    for _ in range(rounds):
        try:
            sched = MeshScheduler(fixed, min_cycle=min_cycle,
                                  order_mode=order_mode).schedule(dfg, model)
            allocate(dfg, sched, model)
            return sched, None
        except RegPressureError as e:
            min_cycle[e.node] = max(min_cycle.get(e.node, 0), e.free_at)
            last = e
    return sched, last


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


class _AttemptsExhausted(ResourceInfeasible):
    """单档 _attempt 次数超限（CGRA_CUT_MAX_TRIES）：交由上层细化切段，不被单点失败吞掉。"""


class _CutBudgetExceeded(ResourceInfeasible):
    """切段墙钟预算耗尽（CGRA_CUT_BUDGET_S）：必须穿透单点失败检查，直接中止搜索。"""


# 同一内核的多次 split_into_runs 调用（clic 的 route/list 回退与候选取优）共享
# 一个总预算窗口：key 为内核名。只有远超预算的空闲（10×，进程长驻场景）才重置。
_BUDGET_START: dict[str, float] = {}


def _cut_deadline(budget_s: float, name: str) -> float | None:
    if budget_s <= 0:
        return None
    now = time.monotonic()
    start = _BUDGET_START.get(name)
    if start is None or now - start >= budget_s * 10:
        start = now
        _BUDGET_START[name] = start
    return start + budget_s


def _attempt(nodes: list[dict], model, route: bool, scheduler: str, name: str,
             route_base: int = BASE_ROUTE, route_cap: int = 1024,
             trip_count: int = 1, max_gap: int | None = None,
             capmul: float = 1.3, order_mode: str | None = None) -> Part:
    # 调度工作量/时间超预算说明该图/该档太贵，按资源不可行让上层细化切段。
    try:
        return _attempt_impl(nodes, model, route, scheduler, name, route_base,
                             route_cap, trip_count, max_gap, capmul, order_mode)
    except SearchBudgetExceeded as e:
        raise ResourceInfeasible(str(e)) from e


def _attempt_impl(nodes: list[dict], model, route: bool, scheduler: str, name: str,
                  route_base: int = BASE_ROUTE, route_cap: int = 1024,
                  trip_count: int = 1, max_gap: int | None = None,
                  capmul: float = 1.3, order_mode: str | None = None,
                  back_edges=()) -> Part:
    work = _copy(nodes)
    dfg = _dfg(work, name, trip_count, back_edges)
    fixed = None
    note = ""
    if route:
        # 路由的拓扑排序不认回边：先把回边输入从"路由视图"里摘掉，排完再补回。
        # 回边只影响 RecMII（模调度）与合法性 R7，不参与跨 PE 中转。
        _be = {(e.src, e.dst) for e in (back_edges or ())}
        _orig = {n["id"]: n for n in work}
        if _be:
            work = [dict(n, inputs=[s for s in n["inputs"]
                                    if (s, n["id"]) not in _be]) for n in work]
        units = coarse_map(work, model, cap_mul=capmul)
        work, fixed, hops = insert_routes(work, model, units, tag=name + "_",
                                          base=route_base, cap=route_cap,
                                          max_gap=max_gap)
        if _be:
            for n in work:
                o = _orig.get(n["id"])
                if o is None:
                    continue
                for src in o["inputs"]:
                    if (src, n["id"]) in _be and src not in n["inputs"]:
                        n["inputs"].append(src)
        dfg = _dfg(work, name, trip_count, back_edges)
        note = "粗映射 + %d 个跨 PE 中转" % hops
    else:
        note = scheduler
    sched_cls = {"list": ListScheduler, "list_h": lambda: ListScheduler(order="height"),
                 "modulo": ModuloScheduler, "mesh": MeshScheduler}[scheduler]

    # 拍数装得下不代表寄存器装得下：先试分配一遍（mesh 支持把肇事 def
    # 推迟到占用者释放之后的小规模重排；list/modulo 失败交上层切段）。
    min_cycle: dict[str, int] = {}
    if scheduler == "modulo":
        # 模调度（带循环携带依赖）：先按 route 插好跨 PE 中转（节点已钉 unit），
        # 再由 ModuloScheduler 在固定 unit + II 投影下排。route=False 时就是
        # 纯单 PE/多 PE 无跨连的模调度。
        try:
            sched = ModuloScheduler().schedule(dfg, model)
            allocate(dfg, sched, model)
            err = None
        except RegPressureError as e:
            sched, err = None, e
    elif route or scheduler == "mesh":
            sched, err = _mesh_alloc(dfg, model, fixed, min_cycle, rounds=8,
                                     order_mode=order_mode)
    else:
        try:
            sched = sched_cls().schedule(dfg, model)
            allocate(dfg, sched, model)
            err = None
        except RegPressureError as e:
            sched, err = None, e
        except RuntimeError:
            raise

    # 峰值是结构性的（基址/标量被零 hop 优先钉死在同一 PE，推迟 def 无解）：
    # 用第一次调度的真实周期域活跃区间挑出长命值，重做粗映射把它们打散，
    # 每个 PE 最多 hosting regs-4 个长命值，宁可多付跨 PE 中转。
    long_set: set = set()
    if err is not None and route:
        long_set = _long_values(dfg, sched, model) if sched is not None else set()
        import os as _os
        if _os.environ.get("CGRA_DBG_PRESSURE"):
            print("[pressure] 一遍失败：%s；长命值 %d 个" % (err, len(long_set)),
                  flush=True)
        if long_set:
            work = _copy(nodes)
            units = coarse_map(work, model, long_set, cap_mul=capmul)
            work, fixed, hops = insert_routes(work, model, units, tag=name + "_",
                                              base=route_base, cap=route_cap,
                                              max_gap=max_gap)
            dfg = _dfg(work, name, trip_count)
            note = "粗映射(长命值打散) + %d 个跨 PE 中转" % hops
            if _os.environ.get("CGRA_DBG_PRESSURE"):
                _cnt = [0] * 16
                for nid2 in long_set:
                    if nid2 in units:
                        _cnt[units[nid2]] += 1
                print("[pressure] 二遍重映射：中转 %d，长命值/PE %s" % (hops, _cnt),
                      flush=True)
            sched, err = _mesh_alloc(dfg, model, fixed, {}, rounds=32,
                                     order_mode=order_mode)
    elif err is not None:
        if scheduler != "mesh":
            raise err
            sched, err = _mesh_alloc(dfg, model, fixed,
                                 {err.node: err.free_at}, rounds=31,
                                 order_mode=order_mode)

    # 周期域补洞（寄存器压力驱动的 spill）：密集调度下深度差不再是活期的
    # 好近似——深度只差一两层的边，在拍号上可能跨几十拍（64 状态 ACS 实测
    # PE0 上 4~6 个度量值活 20~45 拍，8 个寄存器只剩 2~3 个给实际计算）。
    # 对「消费者拍 - 生产者拍 > regs-1」的边逐个补 st+ld 中转：值算出后
    # 立刻落 spad，消费者临近再读回，寄存器的活期被压到 1~2 拍。
    if err is not None and route and sched is not None:
        forced: set = set()
        for _round in range(3):
            cyc: dict[str, int] = {}
            for _s in sched.slots:
                # 注意：调度后 dst 字段还没分配（那是 regalloc 的产物），
                # 判据只能用算子的 writes 契约。
                if "dst" in model.compute.op(_s.op).writes:
                    cyc.setdefault(_s.node, _s.cycle)
            by_op = {n["id"]: n["op"] for n in work}
            add = set()
            # 定点爆破：regalloc 报的直接肇事节点，把它的输入边也强制中转——
            # 那个节点落位时凑不齐寄存器，本质是它的输入活得太久。
            _en = getattr(err, "node", None)
            if _en is not None:
                for n in work:
                    if n["id"] == _en:
                        for k, s_ in enumerate(n["inputs"]):
                            if s_ in by_op and by_op[s_] not in ("ld", "st"):
                                add.add((_en, k))
            for n in work:
                c = cyc.get(n["id"])
                if c is None:
                    continue
                for k, s_ in enumerate(n["inputs"]):
                    c0 = cyc.get(s_)
                    if c0 is None or by_op.get(s_) in ("ld", "st"):
                        continue
                    if c - c0 > model.compute.registers - 1:
                        add.add((n["id"], k))
            add -= forced
            if not add:
                break
            forced |= add
            work = _copy(nodes)
            units = coarse_map(work, model, long_set or None, cap_mul=capmul)
            try:
                work, fixed, hops = insert_routes(
                    work, model, units, tag=name + "_", base=route_base,
                    cap=route_cap, forced=forced, max_gap=max_gap)
            except RuntimeError:
                break
            dfg = _dfg(work, name, trip_count)
            note += "；周期域补洞 %d 条长命边" % len(forced)
            if __import__("os").environ.get("CGRA_DBG_PRESSURE"):
                print("[spill] 第 %d 轮补 %d 条 → 中转共 %d" %
                      (_round + 1, len(add), hops), flush=True)
            sched, err = _mesh_alloc(dfg, model, fixed, {}, rounds=32,
                                     order_mode=order_mode)
            if err is None:
                break
    if err is not None or sched is None:
        raise err if err is not None else RuntimeError("调度失败")
    if min_cycle:
        note += "；寄存器压力重排 %d 处" % len(min_cycle)
    # 调度器各自建模资源，但都可能有漏项（例如 ld 的 space 缺省时漏掉 bank
    # 冲突）。发射前统一复核一遍：宁可在这里切段/报错，也不要把非法微码送进
    # 硬件（RTL 对 spad 端口冲突是直接 $error）。
    bad = check(sched, dfg, model)
    if bad:
        rules = "、".join(sorted({v.rule for v in bad}))
        raise RuntimeError("调度不合法（%s）：%s" % (rules, bad[0].message))

    return Part(work, dfg, sched, note)



def _old_spill_reads(nodes: list[dict], region_lo: int,
                     n_regions: int, half: int,
                     old_ids: set[str] | None = None) -> set[int]:
    """节点列表里引用的**旧**跨段槽位所在区。

    旧槽 = 进入本刀前就存在的 ld 节点（``old_ids``）对跨段区的读；
    本刀新生成的 spill ld（以及 rebase 产生的新 ld）不在 ``old_ids`` 里，
    不计入。旧实现在这里按 imm 落在本刀 fresh 区间就跳过——当级联切段
    （祖先值要跨 2 段）复用到同区时，旧读的 imm 恰好也落在 fresh 区间，
    被误当成新读，导致新 spill 覆盖尚未读走的旧值（P4.74 fft8_tw_b1 实测
    输出奇数位错乱，见 COMPILER-BACKLOG/CB-07）。改为按节点 id 区分新旧。
    """
    rs: set[int] = set()
    for n in nodes:
        if n["op"] != "ld":
            continue
        if old_ids is not None and n["id"] not in old_ids:
            continue
        imm = n.get("imm")
        if not isinstance(imm, int) or imm < region_lo:
            continue
        rs.add(min((imm - region_lo) // half, n_regions - 1))
    return rs


def _old_spill_reads_legacy(nodes: list[dict], region_lo: int,
                            fresh_lo: int, fresh_hi: int,
                            n_regions: int, half: int) -> set[int]:
    """旧逻辑（按 imm 跳过 fresh 区间）——只在兼容 fallback 用，保留旧切段行为。"""
    rs: set[int] = set()
    for n in nodes:
        if n["op"] != "ld":
            continue
        imm = n.get("imm")
        if not isinstance(imm, int) or imm < region_lo:
            continue
        if fresh_lo <= imm < fresh_hi:
            continue
        rs.add(min((imm - region_lo) // half, n_regions - 1))
    return rs


def _rebase_tail_spills(head: list[dict], tail: list[dict], region_lo: int,
                        fresh_lo: int, naddr: int, fresh_hi: int,
                        half: int):
    """把尾段对「祖先段旧槽」的读改写成读本刀新槽（级联切段的安全释放）。

    `cut_by_depth` 只把本刀跨段值写成新区，尾段里仍留着祖先段留下的旧 ld
    （读旧区）。这些旧 ld 会让 `_old_spill_reads` 认为所有祖先区都还活着——
    串行链（如 ph_gold_init 的 x1/x2 贯穿全部后代）因此永远切不动。
    做法：把旧 ld 移到头段（只读 spad，无依赖），头段末尾插 st 把读到的值
    写进本刀新区，尾段改用新区 ld；旧区在本段读完后即可被后续段复用。

    返回 (head, tail, naddr, released)；容量不足时原样返回且 released 为空
    （交给 `old` 判定失败，保持保守）。
    """
    old_lds = [n for n in tail if n["op"] == "ld"
               and isinstance(n.get("imm"), int)
               and n["imm"] >= region_lo
               and not (fresh_lo <= n["imm"] < naddr)]
    if not old_lds:
        return head, tail, naddr, set()
    by_imm: dict[int, list[dict]] = {}
    for n in old_lds:
        by_imm.setdefault(n["imm"], []).append(n)
    if naddr + len(by_imm) > fresh_hi:
        return head, tail, naddr, set()
    drop = {n["id"] for n in old_lds}
    tail = [n for n in tail if n["id"] not in drop]
    released: set[int] = set()
    remap: dict[str, str] = {}
    for imm, lds in by_imm.items():
        released.add((imm - region_lo) // max(1, half))
        keep = lds[0]
        head.append(keep)                   # 旧 ld 移入头段（读旧区）
        st_id = "rb%d_st" % naddr
        head.append({"id": st_id, "op": "st", "inputs": [keep["id"]],
                     "imm": naddr})
        new_ld = "rb%d_ld" % naddr
        tail.append({"id": new_ld, "op": "ld", "inputs": [], "imm": naddr})
        for ld in lds:
            remap[ld["id"]] = new_ld
        naddr += 1
    for n in tail:
        n["inputs"] = [remap.get(s, s) for s in n["inputs"]]
    return head, tail, naddr, released


def _split_into_runs_gap(nodes: list[dict], model, route: bool = True,
                         scheduler: str = "list", name: str = "prog",
                         const_addrs=None, n_regions: int = 4,
                         trip_count: int = 1,
                         max_gap: int | None = None,
                         capmul: float = 1.3,
                         order_mode: str | None = None,
                         deadline: float | None = None) -> list[Part]:
    """切到每段都装得下一次 run（拍数与寄存器都要装得下）；返回按执行顺序排列的段。

    max_gap：跨 PE 中转的活跃深度阈值（None = 模型默认 registers；4 = 更激进地把
    长命边落到 spad，压缩寄存器活期）。由 split_into_runs 双档取优调用。
    deadline：time.monotonic() 绝对截止时刻（None = 不限）；每个热循环上都检查，
    超过即抛 `_CutBudgetExceeded`（ResourceInfeasible 子类）。
    """
    max_run = model.time.max_run_cycles
    _max_tries = _env_int("CGRA_CUT_MAX_TRIES", 600)
    _tries = [0]

    def _check_deadline():
        if deadline is not None and time.monotonic() >= deadline:
            raise _CutBudgetExceeded(
                "切段搜索超过预算（CGRA_CUT_BUDGET_S，name=%s）" % name)

    def _try_attempt(*a, **kw):
        _check_deadline()
        if _tries[0] >= _max_tries:
            raise _AttemptsExhausted(
                "切段单档尝试次数超过上限 %d（%s）" % (_max_tries, name))
        _tries[0] += 1
        return _attempt(*a, **kw)
    spad = model.store.get("spad")
    spad_words = spad.banks * spad.words_per_bank if spad else BASE_CUT + 512
    # 数据区（输入/输出/常量/返回值）实际用到哪：路由中转与段间传递都排在它后面，
    # 不再写死 512/1536，否则大常量表会把中转区顶穿。
    data_end = 0
    for n in nodes:
        imm = n.get("imm")
        if n["op"] in ("ld", "st") and isinstance(imm, int):
            data_end = max(data_end, imm + 1)
    # 单次 run 的 spad 窗口：数据区在 10 位地址内（≤1024）时沿用单页窗口，既有
    # 内核逐字不变；数据区跨过 1024（DEG8/10 等大层）才放开到 2048 字双页窗口。
    # 硬件循环（trip_count>1）单段且不切段，同样可以用满 11 位双页窗口：列并行
    # 后中转需求上升，不放开会被 1024 字窗口卡死（DEG5 列并行只差 1 字）。
    _wide = __import__("os").environ.get("CGRA_WIDE_SPAD") == "1"
    _link_only = __import__("os").environ.get("CGRA_ROUTE_LINK_ONLY") == "1"
    _priv_rep = (spad is not None and spad.private
                 and getattr(spad, "addressing", "partition") == "replicate")
    # 私有 tile：整个 spad 工作集（数据+本地 spill+段间传递）必须落在每 tile 内
    limit = (spad.words_per_tile if _priv_rep else
             (min(spad_words, 2048)
              if (data_end > 1024 or trip_count > 1 or _wide)
              else min(spad_words, 1024)))
    # 中转区紧贴数据区（原来写死下限 512，白扔 200 多字，正好把段间区顶出窗口）。
    # 私有 tile：不做 16 字对齐（浪费 15 字会把段间区挤没），紧跟数据区
    route_base = (data_end + 1) if _priv_rep else max(16, (data_end + 15) // 16 * 16)
    # 硬件循环（trip_count>1）：循环体不得跨段（cgracc 禁止 trip>1 切段），
    # 因此根本不需要段间传递区。直接按单段尝试：路由中转区用窗口剩余空间
    # （limit - route_base），只要 route_slots 装得下且单轮 cycles ≤ max_run
    # 即成功。原实现为“段间切分”预留 reserve=556，会把 data_end 逼近窗口顶端
    # 的 DEG6 层在单段尝试之前就以 cut_base+8>limit 误判失败，这里提前短路。
    if trip_count > 1:
        single_cap = limit - route_base
        if single_cap <= 0:
            raise ResourceInfeasible(
                "spad 容量不足：数据到 %d 字，单页窗口 %d 字已被数据区占满"
                % (data_end, limit))
        p = _try_attempt(_copy(nodes), model, route, scheduler, name + "_s0",
                         route_base, single_cap, trip_count=trip_count,
                         max_gap=max_gap, capmul=capmul, order_mode=order_mode)
        cyc = p.sched.per_run_cycles(1)
        if cyc > max_run:
            raise ResourceInfeasible(
                "硬件循环单轮需要 %d 拍，超过单次 run 上限 %d（循环体不得跨段）"
                % (cyc, max_run))
        p.note = "单段硬件循环（%d 轮，单轮 %d 拍）" % (trip_count, cyc)
        return [p]
    # 中转区按实际需要的槽数定容（活跃区间复用），段间传递区排在它后面。
    # 中转区按「全图需要的槽数」估，但不能挤掉段间传递区；真正的上限由
    # insert_routes 卡（超出就报错，交给下面继续切段变小）。
    # 段间传递区至少留 128 字（ping-pong 各 64）：否则大图为了塞下中转区
    # 会把传递区压到装不下一次切段，直接报「段间 spad 传递区已满」。
    # +16 的余量：route_slots 的贪心与 insert_routes 的逐边分配在边界上
    # 有 ±1 的出入（实测 ACS 差 1），差一个字就白跑一整趟再失败。
    # +128 的余量：route_slots 的贪心与 insert_routes 的逐边分配在边界上
    # 有 ±1 的出入（实测 ACS 差 1）。默认 4 区时的上限 556 = 4 个跨段传递区
    # × 139 字：区数少于 4 时级联切段会撞上旧槽（祖先段的值还没读就被覆盖），
    # 区容量小于 135 时一次切段的 135 个跨段值装不下。这两条约束加上
    # 数据区把 1024 字窗口卡得很紧，改这里必须同时跑 acs_ab 判决位内核
    # （5 段、583 拍、4 条用例 EVM 0）验证。
    # n_regions=8 的重试路径（长串行链，见 _split_runs）：链式图每刀只有
    # 个位数的跨段值，8 区只需每区 ≥ 十几字；预算从 4×139 换成 8×16。
    if n_regions == 4:
        reserve = 556
    else:
        reserve = n_regions * 16
    # 路由中转区下限：data_end≤512 的紧凑内核（如 layer_22 单层）切段时实测
    # 至少需要 65 字才装得下中转，固定下限 64 会报「需 65 字 / 容量 64」。
    # data_end>512 的既有内核仍用 64 下限，route_cap 计算与改动前逐字相同，
    # 保证既有内核零退化（route_cap/half 不变，逐核拍数不增）。
    # link-only 不再需要大中转区（跨 PE 走 mov 链），只留本地 spill 的少量槽位
    min_route_cap = 2 if _link_only else (65 if data_end <= 512 else 64)
    if _link_only:
        # 跨 PE 已走 mov 链，中转区只剩本地 spill：按实际槽位数给，别吃满窗口，
        # 剩下的留给段间传递区（否则 128 字的 tile 会被挤到只剩 2 字）。
        _rs = route_slots(nodes, model)
        # 本地 spill 只要少量槽位；给段间传递区留出大头（枚举 8/16/24 三档）
        _want = int(__import__("os").environ.get("CGRA_LINK_ROUTE_CAP", "16"))
        route_cap = max(min_route_cap, min(_rs + 4, _want, limit - route_base - 8))
    else:
        route_cap = max(min_route_cap, min(route_slots(nodes, model) + 128,
                                           limit - route_base - reserve))
    cut_base = route_base + route_cap
    if cut_base + 8 > limit:
        raise ResourceInfeasible(
            "spad 容量不足以同时容纳路由中转区与段间传递区"
            "（数据到 %d 字，spad 共 %d 字）" % (data_end, limit))
    # 单段快路径：先按「不预留段间传递区」的满窗口试一次整图。
    # 段间传递区（4 区 × 139 字）是**切段时才需要**的预算，若整图本来就装得下
    # 一次 run，白留这 556 字会把路由中转区压到不够（实测 64 状态判决内核
    # 整车只需 293 槽，而预留后只剩 292，差一个字就把整图逼成 5 段，
    # 每步多出 4 次 run 启动）。
    # 单段还意味着微码全在一个 bank 里（≤max_run_cycles 行），
    # 常驻后每步只需一次 run。
    single_cap = max(64, limit - route_base)

    try:
        p1 = _try_attempt(_copy(nodes), model, route, scheduler, name + "_s0",
                          route_base, single_cap, max_gap=max_gap, capmul=capmul,
                          order_mode=order_mode)
        if p1.sched.cycles() <= max_run:
            p1.note = "单段整图（不切段）"
            return [p1]
        _single_err = RuntimeError(
            "整图需要 %d 拍，超过单次 run 上限 %d" % (p1.sched.cycles(), max_run))
    except RuntimeError as e:
        if isinstance(e, (_AttemptsExhausted, _CutBudgetExceeded)):
            raise
        _single_err = e
    if __import__("os").environ.get("CGRA_DBG_CUT"):
        print("[single] 整图不成立：%s" % _single_err, flush=True)

    parts: list[Part] = []
    # 队列元素 = (段节点, 该段仍要读的旧区集合)。祖先段写在区 R 里的值
    # 可能被任意深度的后代段读——切段时新槽必须避开所有这样的区，
    # 否则就是把还没读的旧值覆盖掉（实测 pb[43] 的 max 操作数被
    # 隔两段的槽复用毁掉）。
    queue = [(_copy(nodes), set())]
    seg_i = 0
    # 段间传递区 ping-pong 复用：正常情况段 k 写区 A 段 k+1 读 A 写 B。
    # 级联切段（段 k 的输入跨 k-1、k-2 两区）时由 _old_spill_reads 检查
    # 挡下，换另一区；两区都被占就只能换切点/报错。默认 4 区；长串行链
    # （深度 > 4×512 拍）需要更多段，由 _split_runs 用 n_regions=8 重试。
    # n_regions=2/3：链式两段 ping-pong 的最小配置（容量最大，单 PE
    # 私有 tile 数据区占满 128 字时只能靠减少区数换容量）。_old_spill_reads
    # 检查仍然挡下「祖先值还被读」的区复用，只是可选的区更少。
    n_regions = max(2, n_regions)
    half = (limit - cut_base) // n_regions
    # C 方案探针：把每刀的跨段值上限压到极小（靠段间 DMA 搬走），检验能否切得动。
    # 只由环境变量 CGRA_SPILL_CAP 启用，默认不影响任何现有目标。
    _spc = __import__("os").environ.get("CGRA_SPILL_CAP")
    if _spc:
        half = min(half, int(_spc))
    if half < 8:
        raise ResourceInfeasible(
            "spad 段间传递区只剩 %d 字，无法切段（数据到 %d 字）"
            % (limit - cut_base, data_end))

    _seg_cap = (8000 if __import__("os").environ.get("CGRA_FINE_CUT") == "1"
                else 1000000000)
    while queue:
        _check_deadline()
        if seg_i > _seg_cap:
            raise ResourceInfeasible(
                "切段不收敛：段数超过上限 %d（%s）" % (_seg_cap, name))
        seg, seg_reads = queue.pop(0)
        label = "%s_s%d" % (name, seg_i)
        seg_i += 1
        try:
            part = _try_attempt(seg, model, route, scheduler, label,
                                route_base, route_cap, max_gap=max_gap,
                                capmul=capmul, order_mode=order_mode)
            if part.sched.cycles() <= max_run:
                parts.append(part)
                continue
            err = RuntimeError(f"段 {label} 需要 {part.sched.cycles()} 拍，"
                               f"超过单次 run 上限 {max_run}")
        except RuntimeError as e:
            if isinstance(e, _AttemptsExhausted):
                raise
            err = e

        depth = node_depth(seg)
        maxd = max(depth.values()) if depth else 0
        # 切点必须真正缩短后段：按图深度的比例往下切（深度 2 只是把根节点换个
        # 位置，后段深度不变，会一直重复到 spad 用尽，所以最小切到 3）。
        # 段内链长直接决定私有寄存器的压力，深度大的图要一直试到能装进 8 个寄存器。
        cuts = []
        c = min(max_run, maxd) // 2
        while c >= 3:
            cuts.append(c)
            c //= 2
        # 可选：再往下试 2 / 1 的极细切分（私有 tile 只有 128 字，段间区很紧时）
        if __import__("os").environ.get("CGRA_CUT_FINE") == "1":
            cuts += [2, 1]

        def _try_cut(cut_fn, tag, how, last_box):
            """试一种切法：选一个安全区 → 切 → 编译头段。成功返回 True。"""
            def set_last(e):
                last_box[0] = e

            def accept(r, lo_r, head, tail, n_head, pairs, naddr, carry, old):
                try:
                    hp = _try_attempt(head, model, route, scheduler,
                                      label + "_" + tag, route_base, route_cap,
                                      max_gap=max_gap, capmul=capmul,
                                      order_mode=order_mode)
                except RuntimeError as e:
                    if isinstance(e, (_AttemptsExhausted, _CutBudgetExceeded)):
                        raise
                    set_last(e)
                    return False
                if hp.sched.cycles() > max_run:
                    set_last(RuntimeError(
                        f"{how} 的前段仍需 {hp.sched.cycles()} 拍"))
                    return False
                if __import__("os").environ.get("CGRA_DBG_CUT"):
                    print("[cut] %s → 区%d 槽[%d,%d) old=%d 个" %
                          (how, r, lo_r, naddr, len(old - {r})), flush=True)
                hp.note += "；第 %d 段，%s（%d 个节点，%d 个跨段值）" % (
                    len(parts), how, n_head, pairs)
                parts.append(hp)
                queue.insert(0, (tail, carry))
                return True

            queued_reads = set()
            for _, rd in queue:
                queued_reads |= rd
            order = sorted(range(n_regions),
                           key=lambda r_: (r_ != len(parts) % n_regions, r_))
            fallback = None
            for r in order:
                _check_deadline()
                lo_r = cut_base + r * half
                res = cut_fn(seg, lo_r, lo_r + half)
                if res is None:
                    set_last(RuntimeError("段间 spad 传递区已满"))
                    if __import__("os").environ.get("CGRA_DBG_CUT"):
                        print("[cut] %s 区%d 容量%d 装不下" % (how, r, half), flush=True)
                    continue
                head, tail, n_head, pairs, naddr = res
                if n_head == 0 or n_head >= len(seg) or not tail:
                    if __import__("os").environ.get("CGRA_DBG_CUT"):
                        print("[cut] 无效切点 n_head=%d len=%d tail=%d" %
                              (n_head, len(seg), len(tail)), flush=True)
                    continue
                head, tail, naddr, released = _rebase_tail_spills(
                    head, tail, cut_base, lo_r, naddr, lo_r + half, half)
                if n_regions == 2:
                    # 两区 ping-pong + 级联（值跨 2 段）时旧逻辑会把 fresh
                    # 区间里的旧 ld 误当新读、并把 head 消费完的旧区永久
                    # 锁死 → 只能同区覆盖未读旧值（CB-07，fft8_tw_b1）。
                    # 只在两区配置启用新判定；n_regions≥3 时保持旧行为
                    # 逐字不变（大内核的切段搜索预算敏感，避免回归）。
                    old_ids = {n["id"] for n in seg if n["op"] == "ld"}
                    head_reads = _old_spill_reads(head, cut_base, n_regions,
                                                  half, old_ids)
                    tail_reads = _old_spill_reads(tail, cut_base, n_regions,
                                                  half, old_ids)
                    old_new = (head_reads | tail_reads | queued_reads |
                               (seg_reads - released)) - released
                    if r not in old_new:
                        carry = ((tail_reads | queued_reads) - released) | {r}
                        if accept(r, lo_r, head, tail, n_head, pairs, naddr,
                                  carry, old_new):
                            return True
                        continue
                    if fallback is None:
                        h_old = _old_spill_reads_legacy(head, cut_base, lo_r,
                                                        naddr, n_regions, half)
                        t_old = _old_spill_reads_legacy(tail, cut_base, lo_r,
                                                        naddr, n_regions, half)
                        old_legacy = (h_old | t_old | queued_reads |
                                      (seg_reads - released)) - released
                        if r not in old_legacy:
                            fallback = (r, lo_r, head, tail, n_head, pairs,
                                        naddr, old_legacy | {r}, old_legacy)
                    if __import__("os").environ.get("CGRA_DBG_CUT"):
                        print("[cut] 区%d 不安全(new)：old=%s" %
                              (r, old_new), flush=True)
                    continue
                # n_regions != 2：原始检查路径，保持既有内核切段逐字不变
                h_old = _old_spill_reads_legacy(head, cut_base, lo_r, naddr,
                                                n_regions, half)
                t_old = _old_spill_reads_legacy(tail, cut_base, lo_r, naddr,
                                                n_regions, half)
                old_legacy = (h_old | t_old | queued_reads |
                              (seg_reads - released)) - released
                if r in old_legacy:
                    if __import__("os").environ.get("CGRA_DBG_CUT"):
                        print("[cut] 区%d 不安全：old=%s" %
                              (r, old_legacy), flush=True)
                    continue
                if accept(r, lo_r, head, tail, n_head, pairs, naddr,
                          old_legacy | {r}, old_legacy):
                    return True
                continue
            if fallback is not None:
                return accept(*fallback)
            return False

        done = False
        last_box = [None]
        for cut in cuts:
            _check_deadline()
            if _try_cut(lambda s, lo, hi, _c=cut: cut_by_depth(s, _c, lo, hi,
                                                               const_addrs),
                        "h", "切在深度 %d" % cut, last_box):
                done = True
                break
        if not done:
            # 深度切兜不住宽图：64 个独立块同深度，怎么切头段都是全宽，
            # 长命值（基址/标量/跨块中间值）一直压着 8 个寄存器。按拓扑
            # 位置把并行块对半/四分/八分——长命值的消费者跟着后段走，
            # 前段里它们没有消费者就不再占寄存器。
            _fine = __import__("os").environ.get("CGRA_FINE_CUT") == "1"
            for frac in ((2, 4, 8, 16, 32, 64) if _fine else (2, 4, 8)):
                _check_deadline()
                if _try_cut(lambda s, lo, hi, _f=frac: cut_by_topo(
                        s, max(1, len(s) // _f), lo, hi),
                        "t", "按拓扑 1/%d 切" % frac, last_box):
                    done = True
                    break
        if not done:
            raise RuntimeError(
                f"{err}；试过切在深度 {cuts} 仍未通过：{last_box[0]}")
    return parts

def split_into_runs(nodes: list[dict], model, route: bool = True,
                    scheduler: str = "list", name: str = "prog",
                    const_addrs=None, n_regions: int = 4,
                    trip_count: int = 1) -> list[Part]:
    """切段入口：对 route 内核用「中转阈值(gap) × 负载上限系数(capmul)」多档
    各切一遍，取总拍数更小的一版。

    - 小 gap（默认 gap 与 gap=4）让更多同类边落 spad（寄存器活期更短），对
      大而寄存器压力重的图（wl_demap_qam64_blk 636 节点）会改变切点从而降拍。
    - capmul 是 coarse_map 的每 PE 负载上限系数：1.3（默认）均衡，1.6 允许
      热点 PE 多承负载、减少零 hop 边溢出，对 mmse/qam64 降拍显著，但对
      qam16/qpsk 略增——故逐核取更小者。
    每一版各自 check() 合法，取 min 保证**任何内核都不退化**（有效性护栏）。
    整个搜索受 CGRA_CUT_BUDGET_S 墙钟封顶：超时即停止开新档，返回当前最优；
    常规档全部失败时按 n_regions 4→8→12→16（≤CGRA_CUT_MAX_REGIONS）细化重试。
    硬件循环（trip_count>1）与不可路由内核只按默认档，避免破坏跨迭代语义。
    """
    budget_s = _env_float("CGRA_CUT_BUDGET_S", 20.0)
    max_regions = _env_int("CGRA_CUT_MAX_REGIONS", 16)
    deadline = _cut_deadline(budget_s, name)
    _orders = ("dfs", "cp")
    state = {"best": None, "last_err": None, "timed_out": False}

    def _expired() -> bool:
        if deadline is not None and time.monotonic() >= deadline:
            state["timed_out"] = True
            return True
        return False

    def _try(nr: int, gap: int | None, mul: float, ord_: str) -> bool:
        if _expired():
            return False
        try:
            cand = _split_into_runs_gap(
                nodes, model, route, scheduler, name, const_addrs,
                nr, trip_count, max_gap=gap, capmul=mul, order_mode=ord_,
                deadline=deadline)
        except SearchBudgetExceeded:
            state["timed_out"] = True
            return False
        except _CutBudgetExceeded:
            state["timed_out"] = True
            return False
        except RuntimeError as e:
            state["last_err"] = e
            return False
        best = state["best"]
        if best is None or sum(p.cycles for p in cand) < sum(p.cycles for p in best):
            state["best"] = cand
        return True

    _fast = __import__("os").environ.get("CGRA_CUT_FAST") == "1"
    # 第一层：每种放置顺序的默认档（gap=None,capmul=1.3），对无路由/硬件循环
    # 也生效——mesh 的 cp（关键路径优先）顺序对宽图/归约树明显更省拍，dfs 兜底。
    _any_ok = False
    for _ord in _orders:
        _any_ok = _try(n_regions, None, 1.3, _ord) or _any_ok
    # FAST：两种放置顺序的默认档都试完（2 次），能装下就返回，不再跑 143 档取优。
    if _fast and _any_ok and state["best"] is not None:
        return state["best"]
    if route and trip_count <= 1 and not state["timed_out"]:
        # FAST 只扫 6×2 档；完整模式扫 18×4 档（QoR 取优，代价高）
        _muls = ((0.05, 0.15, 0.3, 0.5, 1.0, 1.6) if _fast else
                 (0.02, 0.03, 0.05, 0.08, 0.1, 0.15, 0.2, 0.25, 0.3, 0.35,
                  0.4, 0.5, 0.55, 0.7, 0.85, 1.0, 1.3, 1.6))
        _gaps = ((None, 4) if _fast else (None, 3, 4, 8))
        for _ord in _orders:
            for _mul in _muls:
                for _gap in _gaps:
                    if _mul == 1.3 and _gap is None:
                        continue                    # 默认档已作为基线
                    _ok = _try(n_regions, _gap, _mul, _ord)
                    if _fast and _ok:
                        return state["best"]        # 找到可行即停
                    if state["timed_out"]:
                        break
                if state["timed_out"]:
                    break
            if state["timed_out"]:
                break
    if state["best"] is None and not state["timed_out"]:
        # 细化回退：常规档全败说明段间传递区/中转区在默认区数下不够，按
        # n_regions 递增细化（更多、更小的传递区）重试，受同一总预算约束。
        # 先试 2/3 区（链式 ping-pong，每区容量最大——私有 tile 数据区占满
        # 128 字时只有少区才放得下跨段值），再退回 8/12/16 细化。
        for _nr in (2, 3, 4, 8, 12, 16):
            if _nr > max_regions:
                continue
            for _ord in _orders:
                _try(_nr, None, 1.3, _ord)
                if state["timed_out"]:
                    break
            if state["timed_out"]:
                break
    if state["best"] is not None:
        return state["best"]
    last_err = state["last_err"]
    if last_err is not None:
        raise last_err
    if state["timed_out"]:
        raise _CutBudgetExceeded(
            "切段搜索超过预算（CGRA_CUT_BUDGET_S，name=%s）" % name)
    raise ResourceInfeasible("切段搜索在预算内未找到可行方案（name=%s）" % name)
