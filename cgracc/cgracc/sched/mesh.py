"""mesh 路由调度器：逐节点选址 + 邻域寄存器传递。

约束全部来自 model.interconnect：
  - 跨 PE 读的是**邻居的寄存器输出**，多付 hop_latency（默认 1 拍）；
  - 同 PE 的边不付额外延迟；
  - 每 PE 的活跃值 ≤ compute.registers；
  - 超过一跳的边本版直接拒绝（报错提示需要 spad 中转），不静默生成真机做不出的调度。
"""
from __future__ import annotations

from collections import defaultdict

from ..ir.dfg import DFG
from ..ir.model import MachineModel
from ..ir.schedule import Schedule, Slot, plan_trips
from .base import Scheduler
from .spad_bank import phys_bank, phys_word

# 2x2 块：无输入节点按地址簇落进同一块，保证下游汇合点有共同邻居
_CLUSTER = ((0, 1, 4, 5), (2, 3, 6, 7), (8, 9, 12, 13), (10, 11, 14, 15))

# hw-loop bank 约束的有界顺延上限：每个 LD/ST 最多向后找这么多拍。
_BANK_SCAN_LIMIT = 64


class BankConstraintError(RuntimeError):
    """hw-loop 的 LD/ST 在顺延上限内排不出全轮无 bank 冲突的 cycle。"""


def _places_ok(accesses, trip: int) -> bool:
    """一组 (base_addr, loop_idx) 访问在全部 r∈[0,trip) 下是否无同 bank 多字。

    只应传入同一端口（读或写）的访问：读、写是两组独立的 1R1W 端口。
    """
    for r in range(trip):
        seen: dict[int, int] = {}
        for base, shift in accesses:
            a = ((base + r) & 0x7FF) if shift else base
            bank = phys_bank(a)
            word = phys_word(a)
            prev = seen.get(bank)
            if prev is not None and prev != word:
                return False
            seen[bank] = word
    return True


def _priority_order(dfg: DFG, mode: str = "dfs", model=None) -> list[str]:
    """深度优先的后序拓扑序（从汇点往上游走，输入先于节点发射）。

    为什么要 DFS 而不是 FIFO 拓扑序：FIFO 会把所有 ld 排在最前面（它们入度为 0），
    500 多个输入值同时活着，8 个寄存器的 PE 必然打满。按「深度优先、用完即弃」
    的顺序，每个中间值紧挨着它的消费者发射（内积就是 ld_a[i], ld_b[i], mul, shr,
    add 交替），活跃值数量由图的**宽度**决定而不是输入个数。
    """
    by_id = {n.id: n for n in dfg.nodes}
    succ: dict[str, list[str]] = {n.id: [] for n in dfg.nodes}
    for n in dfg.nodes:
        for s in n.inputs:
            if s in by_id:
                succ[s].append(n.id)

    done: dict[str, int] = {}
    out: list[str] = []
    starts = [n.id for n in dfg.nodes if not succ[n.id]] or [n.id for n in dfg.nodes]
    for start in starts + [n.id for n in dfg.nodes]:
        if done.get(start):
            continue
        stack: list[tuple[str, int]] = [(start, 0)]
        while stack:
            nid, i = stack[-1]
            if done.get(nid):
                stack.pop()
                continue
            ins = [s for s in by_id[nid].inputs if s in by_id]
            if i < len(ins):
                stack[-1] = (nid, i + 1)
                if not done.get(ins[i]):
                    stack.append((ins[i], 0))
                continue
            done[nid] = 1
            out.append(nid)
            stack.pop()
    if len(out) != len(dfg.nodes):
        raise RuntimeError("DFG 有环，无法调度")
    if mode == "cp":
        # 关键路径优先：按「到汇点的最长延迟路径」(height) 降序做**稳定**排序。
        # out 已是拓扑序；对拓扑序做 stable sort 后仍是拓扑序（因 height(producer)
        # 必 ≥ height(consumer)，生产者不会排到消费者之后）。这样高 height 的长链
        # 先发射、尽早铺开，末尾归约树的消费者不会把中间值长时间压在寄存器里。
        by_id2 = {n.id: n for n in dfg.nodes}
        succ = defaultdict(list)
        for n in dfg.nodes:
            for s in n.inputs:
                if s in by_id2:
                    succ[s].append(n.id)
        if model is not None:
            lat = {n.id: model.compute.op(n.op).latency for n in dfg.nodes}
        else:
            lat = {n.id: 1 for n in dfg.nodes}
        hgt: dict[str, int] = {}
        for nid in reversed(out):            # out 是拓扑序，逆序保证消费者已算
            best = 0
            for s in succ.get(nid, ()):
                if hgt.get(s, 0) > best:
                    best = hgt[s]
            hgt[nid] = lat[nid] + best
        out = sorted(out, key=lambda x: -hgt[x])
    return out


class MeshScheduler(Scheduler):
    name = "mesh"

    def __init__(self, fixed: dict[str, int] | None = None,
                 min_cycle: dict[str, int] | None = None,
                 order_mode: str | None = None):
        self.fixed = fixed          # 路由阶段已经定好的 PE；给定时不再自由选址
        # 压力感知重试的下限：regalloc 发现某拍峰值超了，把肇事 def 推迟到
        # 占用者释放之后再排（见 frontend/regalloc.RegPressureError）。
        self.min_cycle = min_cycle or {}
        # 放置顺序策略：dfs（默认，深度优先后序）/ cp（关键路径高度优先）。
        self.order_mode = order_mode or __import__("os").environ.get("CGRA_MESH_ORDER", "dfs")

    def schedule(self, dfg: DFG, model: MachineModel) -> Schedule:
        ic = model.interconnect
        if ic is None:
            raise RuntimeError("架构缺少 interconnect 契约，无法做 mesh 路由")
        by_id = {n.id: n for n in dfg.nodes}
        units = model.compute.units
        regs = model.compute.registers

        consumers: dict[str, int] = defaultdict(int)
        for n in dfg.nodes:
            for s in n.inputs:
                if s in by_id:
                    consumers[s] += 1
        remaining = dict(consumers)

        placed: dict[str, tuple[int, int]] = {}
        issue: dict[tuple[int, int], int] = defaultdict(int)
        live: dict[int, set[str]] = defaultdict(set)
        # 周期域活跃区间：值 v 占用它所在 PE 的一个寄存器，区间是
        # [def 拍, 最后一个消费者的拍]。消费者全部落位后区间才封闭，
        # 封闭区间记进 fin[pe]（value -> last_use 拍），供后续 def 检查
        # 「这一拍还有多少寄存器被占」——顺序域的 live 集合数不出这个。
        last_use: dict[str, int] = {}
        fin: dict[int, dict[str, int]] = defaultdict(dict)
        order = _priority_order(dfg, self.order_mode, model)
        if __import__("os").environ.get("CGRA_DBG_ORDER"):
            _by2 = {n.id: n for n in dfg.nodes}
            print("[order] 前24: " + " ".join(
                "%s(%s)" % (i, _by2[i].op) for i in order[:24]), flush=True)
        ld_i = 0
        # 诊断：统计落位被资源推迟的情况（CGRA_DBG_SCHED=1）
        import os as _os
        _dbg = bool(_os.environ.get("CGRA_DBG_SCHED"))
        _delay = defaultdict(int)
        _late = []

        # 未落位消费者的值按「估计寿命」占寄存器（默认开启，CGRA_OCC_EST=0 关闭）：
        # DFS 后序下消费者的拍号还不知道，旧实现一律当「一直活着」，8 个
        # 寄存器很快判满，route 模式只能一拍一拍往后挪。估计寿命用图深度差
        # 近似，密集调度时能显著压拍（实测 64 状态判决内核 s4 段 380 → 更短；
        # T53 全量：crc 512→462、scalar 766→711，总 1340→1235，零退化）。
        # 估计偏短会让 regalloc 失败，但 _mesh_alloc 的 allocate() 会真正校验，
        # 失败时由 segments 的周期域补洞兜底，不会静默出错。
        _cons = _os.environ.get("CGRA_OCC_EST", "1") != "0"
        # link-only 路由：跨 PE 用邻居 link 逐跳转发。link 是**单条 32-bit
        # 寄存器**，每次写寄存器都会覆盖它；因此转发 mov 必须严格落在生产者
        # 结果可见的那一拍（生产者拍 + 生产者延迟 + hop_latency），被推迟就
        # 会读到后续写覆盖的新值。这里用 resv[(unit,cycle)] 预先占住转发链
        # 需要的精确拍位：普通节点不得占用；转发 mov 到点时消费自己的预留。
        _link_only = _os.environ.get("CGRA_ROUTE_LINK_ONLY") == "1"
        from ..frontend.split import node_depth
        _depth = node_depth([{"id": n.id, "op": n.op, "inputs": list(n.inputs)}
                             for n in dfg.nodes]) if _cons else {}
        _maxcdepth = {}
        for _n in dfg.nodes:
            for _s in _n.inputs:
                if _s in _depth:
                    _maxcdepth[_s] = max(_maxcdepth.get(_s, 0), _depth[_n.id])
        est_end: dict[str, int] = {}

        # 物理 spad 的 1R1W 端口：每 bank 每拍只能读/写一个不同的字。
        # 逻辑地址经转置散列后，不同 PE 的 ld/st 可能撞到同一物理 bank，必须串开。
        wr_used: dict[tuple[int, int], set[int]] = {}
        rd_used: dict[tuple[int, int], set[int]] = {}
        space = next(iter(model.store), None)
        spad = model.store.get(space) if space else None

        # hw-loop（trip>1）每 (cycle, 端口) 已排访问 (base_addr, loop_idx)：
        # 必须对全部 r∈[0,hw_trip) 都无同 bank 多字，只保证 r=0 不够。
        hw_trip = max(int(dfg.trip_count), 1)
        bank_aware = spad is not None and hw_trip > 1
        bank_acc: dict[tuple[int, str], list[tuple[int, bool]]] = defaultdict(list)

        def _occ(u: int, c: int) -> int:
            """PE u 在拍 c 被活跃值占用的寄存器数（周期域）。"""
            n = 0
            for v in live[u]:
                c0 = placed[v][1]
                if c0 > c:
                    continue
                if _cons and c > est_end.get(v, c0 + regs):
                    continue        # 估计寿命已过：不再占该拍的寄存器
                n += 1
            for lu in fin[u].values():
                if lu >= c:
                    n += 1          # 区间已封闭但延伸到 c 之后
            return n

        # ---- link-only 路由的精确时序预留 ----
        # resv[(unit, cycle)] = 必须在该拍发射的 link_hop mov 节点 id。
        # 普通节点候选时避开这些槽；link_hop 自身到点必须拿到自己的槽。
        resv: dict[tuple[int, int], str] = {}
        _succ_all: dict[str, list[str]] = defaultdict(list)
        for _n in dfg.nodes:
            for _s in _n.inputs:
                if _s in by_id:
                    _succ_all[_s].append(_n.id)

        def _is_hop_node(nid2: str) -> bool:
            n2 = by_id.get(nid2)
            return bool(_link_only and n2 is not None and n2.link_hop)

        def _try_reserve(nid2: str, c2: int) -> list[tuple[int, int]] | None:
            """从节点 nid2 在拍 c2 的结果出发，递归预留其所有 link_hop 后继
            需要的精确拍位。成功返回新占的槽列表（供回滚）；失败返回 None。"""
            added: list[tuple[int, int]] = []

            def rec(pid: str, pc: int) -> bool:
                lat = model.compute.op(by_id[pid].op).latency
                for s2 in _succ_all.get(pid, ()):
                    if not _is_hop_node(s2):
                        continue
                    su = int(self.fixed[s2]) if (self.fixed and s2 in self.fixed) else None
                    if su is None:
                        return False
                    sc = pc + lat + ic.hop_latency
                    owner = resv.get((su, sc))
                    if owner == s2:
                        if not rec(s2, sc):
                            return False
                        continue
                    if owner is not None or issue.get((su, sc), 0) > 0:
                        return False
                    resv[(su, sc)] = s2
                    added.append((su, sc))
                    if not rec(s2, sc):
                        return False
                return True

            ok = rec(nid2, c2)
            if not ok:
                for k in added:
                    resv.pop(k, None)
                return None
            return added

        for nid in order:
            node = by_id[nid]

            op = model.compute.op(node.op)
            best: tuple | None = None
            any_reachable = False
            if self.fixed is not None and node.id in self.fixed:
                candidates = (self.fixed[node.id],)
                forced = True
            elif not node.inputs and node.imm is not None:
                # 无输入的 ld 轮流落进 4 个 2x2 块：全塞进一个块会让该块
                # 的 8 个寄存器在头几拍就被输入值占满。
                candidates = _CLUSTER[ld_i % 4]
                ld_i += 1
                forced = False
            else:
                candidates = range(units)
                forced = False
            mc = self.min_cycle.get(node.id, 0)
            _hop_self = _is_hop_node(node.id)
            for u in candidates:
                earliest = 0
                reachable = True
                same = 0
                first = None
                for s in node.inputs:
                    if s not in placed:
                        continue
                    su, sc = placed[s]
                    if "mem" in model.compute.op(by_id[s].op).writes:
                        # 存储依赖走 spad：st 同步写、下一拍可见，不要求同 PE 或相邻
                        h = 1
                    elif su == u:
                        h = 0
                        same = 1
                    elif u in ic.neighbors(su).values():
                        h = ic.hop_latency
                    else:
                        reachable = False
                        break
                    earliest = max(earliest, sc + model.compute.op(by_id[s].op).latency + h)
                    if first is None:
                        first = su
                if not reachable:
                    continue
                any_reachable = True
                need_reg = 1 if consumers[node.id] > 0 and "dst" in op.writes else 0
                # 寄存器压力检查（周期域）：在候选拍上数 PE 的真实占用。
                # 旧版只在自由选址时按「顺序域」数 live 集合，route 模式
                # （PE 被 coarse_map 钉死）干脆不查——regalloc 才发现 8 个
                # 寄存器被长命值占满，整趟调度白跑。
                if _hop_self:
                    # link_hop：必须精确落在生产者可用拍，不能被推迟（link 单寄存器）
                    c = max(earliest, mc)
                    if c >= model.time.max_run_cycles:
                        continue
                    if resv.get((u, c)) != node.id:
                        # 该拍未预留（可能被普通节点先占）→ 本候选不可用
                        continue
                    if issue[(u, c)] >= model.compute.issue_per_unit_per_cycle:
                        continue
                else:
                    c = max(earliest, mc)
                    while _occ(u, c) + need_reg > regs:
                        if not forced:
                            c = -1
                            break           # 自由选址：换一个 PE
                        if c + 1 >= model.time.max_run_cycles or c - earliest > 1024:
                            c = -1
                            break           # 等不到：照旧放，交给 min_cycle 重试
                        c += 1              # 强制 PE：等一个占用者释放
                    if c < 0:
                        if not forced:
                            continue
                        c = max(earliest, mc)
                    # 普通节点不得占用 link_hop 预留槽
                    while (issue[(u, c)] >= model.compute.issue_per_unit_per_cycle
                           or (u, c) in resv):
                        c += 1
                        if c >= model.time.max_run_cycles:
                            break
                    if c >= model.time.max_run_cycles:
                        continue
                    # 若本节点是某条 link 链的起点（有 link_hop 后继），
                    # 试探整条链的精确拍位能否预留；冲突就把本节点顺延到
                    # 更晚的拍再试（link 链必须严格连续，不能靠推迟 hop 解决）。
                    _has_hop_succ = any(_is_hop_node(x) for x in _succ_all.get(node.id, ()))
                    if _has_hop_succ and "mem" not in op.writes and "mem" not in op.reads:
                        _scan = 0
                        while True:
                            _add = _try_reserve(node.id, c)
                            if _add is not None:
                                for k in _add:
                                    resv.pop(k, None)   # 候选试探完立刻回滚
                                break
                            c += 1
                            _scan += 1
                            if (c >= model.time.max_run_cycles
                                    or _scan > _BANK_SCAN_LIMIT):
                                c = -1
                                break
                            while (issue[(u, c)] >= model.compute.issue_per_unit_per_cycle
                                   or (u, c) in resv):
                                c += 1
                        if c < 0:
                            if not forced:
                                continue
                            raise RuntimeError(
                                "节点 '%s' 在 PE%d 的后继 link_hop 无法预留"
                                "（link 只保留最近一次写）" % (node.id, u))
                key = (c, 0 if same else 1, _occ(u, c), u)
                if best is None or key < best[0]:
                    best = (key, u, c)

            if best is None:
                srcs = ", ".join(
                    f"{s}@u{placed[s][0]}" for s in node.inputs if s in placed) or "无"
                why = "候选 PE 的寄存器/发射槽不足" if any_reachable else "没有共同邻居"
                if _dbg:
                    _cnt = defaultdict(int)
                    for _u, _c in placed.values():
                        _cnt[_u] += 1
                    _cyc = {}
                    for _u, _c in placed.values():
                        if _u == placed.get(node.inputs[0], (None, None))[0] if node.inputs else False:
                            _cyc[_u] = max(_cyc.get(_u, -1), _c)
                    print("[sched] 放置失败 %s（%s）：各 PE 已放节点数 %s"
                          % (node.id, node.op, dict(sorted(_cnt.items()))),
                          flush=True)
                raise RuntimeError(
                    f"节点 '{node.id}'（{node.op}）放置失败：{why}；输入 {srcs}")

            _, u, c = best
            _e0 = 0
            if _dbg:
                _e0 = 0
                for _s in node.inputs:
                    if _s in placed:
                        _su, _sc = placed[_s]
                        _h = (1 if "mem" in model.compute.op(by_id[_s].op).writes
                              else (0 if _su == u else ic.hop_latency))
                        _e0 = max(_e0, _sc + model.compute.op(by_id[_s].op).latency + _h)
                _e0 = max(_e0, mc)
                if c > _e0:
                    _delay["起排晚"] += 1
                    _delay["起排晚_拍数和"] += c - _e0
                    if len(_late) < 12:
                        _late.append((nid, node.op, c, _e0))
            if spad is not None and node.imm is not None:
                if "mem" in op.writes:
                    kind = "wr"
                elif "mem" in op.reads:        # ld
                    kind = "rd"
                else:
                    kind = None
                if kind is not None and bank_aware:
                    # 全轮约束：候选 cycle 必须在每个 r 下读/写口都无同 bank 多字。
                    base = node.imm & 0x7FF
                    shift = bool(node.loop_idx)
                    scan = 0
                    while (not _places_ok(bank_acc[(c, kind)] + [(base, shift)], hw_trip)
                           or issue[(u, c)] >= model.compute.issue_per_unit_per_cycle
                           or (u, c) in resv):
                        c += 1
                        scan += 1
                        if c >= model.time.max_run_cycles or scan > _BANK_SCAN_LIMIT:
                            raise BankConstraintError(
                                "节点 '%s'（%s）的 spad 读/写口在全部 %d 轮内排不出"
                                "无 bank 冲突的 cycle（顺延 %d 拍超限）"
                                % (node.id, node.op, hw_trip, scan))
                    bank_acc[(c, kind)].append((base, shift))
                elif kind is not None:
                    # trip=1：沿用既有的单拍检查（行为保持不变）
                    pb, pw = spad.phys_bank(node.imm), spad.phys_word(node.imm)
                    table = wr_used if kind == "wr" else rd_used
                    while True:
                        have = table.get((c, pb), set())
                        if ((not have or have == {pw})
                                and issue[(u, c)] < model.compute.issue_per_unit_per_cycle
                                and (u, c) not in resv):
                            break
                        c += 1
                        if c >= model.time.max_run_cycles:
                            raise RuntimeError(
                                f"节点 '{node.id}' 的 spad 端口排不下（物理 bank {pb}）")
                    table.setdefault((c, pb), set()).add(pw)
            # link_hop 到点：消费自己的预留槽（若没有/被占则失败，交给上层重试）
            placed[node.id] = (u, c)
            if _hop_self:
                if resv.pop((u, c), None) != node.id:
                    raise RuntimeError(
                        "跨 PE link 路由 mov '%s' 在 PE%d 第 %d 拍没有自己的预留槽"
                        "（link 只保留最近一次写，不能推迟）" % (node.id, u, c))
                issue[(u, c)] += 1
            else:
                if (u, c) in resv:
                    raise RuntimeError(
                        "节点 '%s' 落进了跨 PE link 路由 mov 的预留槽 (PE%d 第 %d 拍)"
                        % (node.id, u, c))
                issue[(u, c)] += 1
                # 非 link_hop 节点若链在 link_hop 后继上（含被 bank 顺延的访存
                # 节点），在最终拍位确定后把整条链的精确拍位预留出来。
                if any(_is_hop_node(x) for x in _succ_all.get(node.id, ())):
                    if _try_reserve(node.id, c) is None:
                        raise RuntimeError(
                            "节点 '%s' 在 PE%d 第 %d 拍的后继 link_hop 无法预留"
                            "（link 只保留最近一次写）" % (node.id, u, c))
            if consumers[node.id] > 0 and "dst" in op.writes:
                live[u].add(node.id)
                _gap = _maxcdepth.get(node.id, 0) - _depth.get(node.id, 0)
                est_end[node.id] = c + max(2, min(regs, _gap + 2))
            # 消费者落位后才知道输入值的真实最后使用拍：这里封区间。
            # 释放必须在落位之后做（旧版在选址前做，last_use 缺当前拍，
            # 封出来的区间偏短，周期域占用被低估）。
            for s in node.inputs:
                if s not in remaining or s not in placed or s == node.id:
                    continue
                if last_use.get(s, -1) < c:
                    last_use[s] = c
                remaining[s] -= 1
                if remaining[s] <= 0:
                    su = placed[s][0]
                    live[su].discard(s)
                    fin[su][s] = last_use.get(s, placed[s][1])
            if len(fin[u]) > 2048:
                fin[u] = {v: lu for v, lu in fin[u].items() if lu >= c}

        # 后处理：ld 尽量贴着自己的消费者（spad 读是随机的，什么时候读都行）。
        # 否则几百个输入值会在寄存器里躺几百拍，8 个寄存器必被打满。
        succ: dict[str, list[str]] = defaultdict(list)
        for n in dfg.nodes:
            for s in n.inputs:
                if s in by_id:
                    succ[s].append(n.id)
        rd_at: dict[int, set[tuple[int, int]]] = defaultdict(set)
        rd_bank_at: dict[int, list[tuple[int, bool, str]]] = defaultdict(list)
        for nid, (u0, c0) in placed.items():
            n0 = by_id[nid]
            if (spad is not None and "mem" in model.compute.op(n0.op).reads
                    and n0.imm is not None):
                if bank_aware:
                    rd_bank_at[c0].append((n0.imm & 0x7FF, bool(n0.loop_idx), nid))
                else:
                    rd_at[c0].add((spad.phys_bank(n0.imm), spad.phys_word(n0.imm)))

        def rd_ok(t: int, pb: int, pw: int) -> bool:
            for b0, w0 in rd_at[t]:
                if b0 == pb and w0 != pw:
                    return False
            return True

        def rd_bank_ok(t: int, base: int, shift: bool, nid: str) -> bool:
            acc = [(b, s) for b, s, n2 in rd_bank_at[t] if n2 != nid] + [(base, shift)]
            return _places_ok(acc, hw_trip)

        for nid in reversed(order):
            node = by_id[nid]
            if "mem" not in model.compute.op(node.op).reads or nid not in placed:
                continue
            # 有 link_hop 后继的 ld 不能事后挪拍：它的拍位已经决定了整条
            # link 链的精确时序（resv 预留），挪走会让链错拍读到覆盖值。
            if any(_is_hop_node(x) for x in succ.get(nid, ())):
                continue
            u, c = placed[nid]
            pb = pw = None
            if spad is not None and node.imm is not None:
                pb, pw = spad.phys_bank(node.imm), spad.phys_word(node.imm)
            hi = None
            for x in succ[nid]:
                if x not in placed:
                    continue
                cu, cc = placed[x]
                hop = 0 if cu == u else (
                    ic.hop_latency if cu in ic.neighbors(u).values() else None)
                if hop is None:
                    hi = None
                    break
                t = cc - model.compute.op(node.op).latency - hop
                hi = t if hi is None else min(hi, t)
            if hi is None:
                continue
            lo = max([placed[s][1] + 1 for s in node.inputs if s in placed] or [0])
            floor = max(c, self.min_cycle.get(nid, 0))
            t = hi
            while t > floor:
                if t < lo or issue[(u, t)] >= model.compute.issue_per_unit_per_cycle:
                    t -= 1
                    continue
                if bank_aware:
                    ok = node.imm is None or rd_bank_ok(
                        t, node.imm & 0x7FF, bool(node.loop_idx), nid)
                else:
                    ok = pb is None or rd_ok(t, pb, pw)
                if ok:
                    break
                t -= 1
            if t > floor:
                issue[(u, c)] -= 1
                issue[(u, t)] += 1
                if bank_aware:
                    if node.imm is not None:
                        rd_bank_at[c] = [e for e in rd_bank_at[c] if e[2] != nid]
                        rd_bank_at[t].append((node.imm & 0x7FF, bool(node.loop_idx), nid))
                elif pb is not None:
                    rd_at[c].discard((pb, pw))
                    rd_at[t].add((pb, pw))
                placed[nid] = (u, t)

        span = max((c for _, c in placed.values()), default=-1) + 1
        if span > model.time.max_run_cycles:
            raise RuntimeError(
                f"mesh 调度需要 {span} 拍，超过单次 run 上限 {model.time.max_run_cycles}")
        slots = tuple(
            Slot(node=n.id, op=n.op, unit=placed[n.id][0], cycle=placed[n.id][1],
                 dst=n.dst, addr=n.imm,
                 space=n.space if n.space is not None
                 else (next(iter(model.store), None)
                       if ("mem" in model.compute.op(n.op).writes
                           or "mem" in model.compute.op(n.op).reads) else None))
            for n in dfg.nodes
        )
        trip = max(dfg.trip_count, 1)
        if trip > 1:
            # 硬件循环：机身只填一轮，剩余轮次由 loop_idx 平移（emitter 的 loop
            # 分支也只展开 it=0）。run_cycles 必须是单轮跨度；若沿用 plan_trips
            # 把 trip 拆成 tpr 份，机身会被拉成 span*tpr 行但只填一轮，其余全是
            # NOP（实测 layer0 360 拍里仅 72 拍有效，80% 拍数是空转）。
            tpr, runs = 1, 1
        else:
            tpr, runs = plan_trips(trip, None, span,
                                   model.time.max_run_cycles)
        return Schedule(name=dfg.name, run_cycles=span * tpr, slots=slots,
                        trips_per_run=tpr, runs=runs)
