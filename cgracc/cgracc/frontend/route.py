"""两阶段路由：粗映射 → 插入逐跳 mov → 由 mesh 调度器重调度。

4x4 mesh 上，两个不相邻 PE 的值没有合法汇合点；真实做法是在中间 PE 上
放寄存器转发（每跳 1 拍）。这里的粗映射只决定 PE，路由按最短路径补 mov，
最终调度交给 MeshScheduler（所有边都已经变成邻居边）。
"""
from __future__ import annotations

from collections import deque


def _topo(nodes: list[dict]) -> list[dict]:
    by_id = {n["id"]: n for n in nodes}
    indeg = {n["id"]: 0 for n in nodes}
    succ: dict[str, list[str]] = {n["id"]: [] for n in nodes}
    for n in nodes:
        for s in n["inputs"]:
            if s in by_id:
                indeg[n["id"]] += 1
                succ[s].append(n["id"])
    ready = [k for k, v in indeg.items() if v == 0]
    order = []
    while ready:
        k = ready.pop(0)
        order.append(by_id[k])
        for s in succ[k]:
            indeg[s] -= 1
            if indeg[s] == 0:
                ready.append(s)
    if len(order) != len(nodes):
        raise ValueError("DFG 有环，无法路由")
    return order


def shortest_path(src: int, dst: int, ic) -> list[int]:
    """返回 src→dst 的中间与终点单元序列（不含 src）。"""
    prev = {src: None}
    q = deque([src])
    while q:
        u = q.popleft()
        if u == dst:
            break
        for v in ic.neighbors(u).values():
            if v not in prev:
                prev[v] = u
                q.append(v)
    if dst not in prev:
        raise RuntimeError(f"mesh 上 {src} 到 {dst} 不可达")
    path = []
    cur = dst
    while cur != src:
        path.append(cur)
        cur = prev[cur]
    path.reverse()
    return path


def coarse_map(nodes: list[dict], model, long_set: set[str] | None = None,
               cap_mul: float | None = None) -> dict[str, int]:
    """粗映射：优先选能同时读所有输入的 PE（同 PE 或邻居），累计负载轻者胜。

    实测：改成"活跃值生命周期"反而把节点压进少数 PE（ld 固定落两个 2x2 块），
    导致 PE 内串行、拍数上升；累计负载能让节点更早溢出到空闲 PE。

    long_set：长命值集合（调用方从一次已完成的调度里按周期域活跃区间
    提取，见 segments._long_values）。集合内的值每个 PE 最多 hosting
    regs-4 个——基址/标量/跨块中间值被「零 hop 优先」吸到同一个 PE 时，
    会永久占住寄存器，regalloc 在峰值拍报耗尽，推迟 def 无解（占用是
    结构性的）。超配额宁可落到别的 PE 多付跨 PE 中转。
    注意：不能用拓扑位置差近似活跃区间——宽图（64 块并行 + 末端归约树）
    里几乎每个值都会被误判成长命，配额饱和后等于没配额。
    """
    ic = model.interconnect
    units = model.compute.units
    placed: dict[str, int] = {}
    load = [0] * units

    def covers(u: int, srcs: list[int]) -> int:
        return sum(1 for s in srcs if u == s or u in ic.neighbors(s).values())

    # 两遍映射：计算节点先放（跟随输入），ld 数据入口最后放、跟随消费者。
    #
    # 原实现把 ld 轮流散布到 4 个块，这对「每个 ld 只有单一消费者」的图
    # 是白扔——消费者集中在一两个 PE 上，ld 却在别处，每个 ld 都要一次
    # 跨 PE 中转。实测 64 状态 ACS：128 个 pm 负载 → 753 个路由槽，直接
    # 撑爆 1024 窗口；改成跟随消费者后这些 ld 全部本地化。
    order = _topo(nodes)
    cons: dict[str, list[str]] = {}
    for n in order:
        for s_ in n["inputs"]:
            cons.setdefault(s_, []).append(n["id"])

    defer = [n for n in order if n["op"] == "ld"]
    rest = [n for n in order if n["op"] != "ld"]

    # 负载上限：少数节点（如 ACS 的 4 个分支度量）被一大片消费者依赖时，
    # 「跟随输入」会把整片消费者吸到度量所在的 4 个 PE 上（实测 PE0-7 满、
    # PE8-15 空闲），寄存器反而爆。超限就放到全局最轻的 PE，代价是度量值
    # 多几次跨 PE 中转（每度量 ~12 槽，合计 ~50，可接受）。
    _capmul = cap_mul if cap_mul is not None else \
        float(__import__("os").environ.get("CGRA_CAP_MUL", "1.3"))
    # 负载上限地板：默认 2（每 PE 至少能放 2 个非组节点，避免过度分散、中转爆增）。
    # 对极低 capmul（<0.05，极均衡档）放开地板到 1，让宽图能更极致地把节点摊到空 PE，
    # 突破此前 int(len/units*capmul) 恒落到地板 2 的钳制——这正是 capmul 维度收益收敛的根因。
    _floor = 1 if _capmul < 0.05 else 2
    _cap = max(_floor, int(len(nodes) / float(units) * _capmul)) if units else 1 << 30

    # 长命值配额（long_set 由调用方按真实周期域活跃区间给出）
    _lcap = max(2, int(__import__("os").environ.get(
        "CGRA_LCAP", model.compute.registers - 4)))
    long_cnt = [0] * units

    def _is_long(nid: str) -> bool:
        return long_set is not None and nid in long_set

    anchor: dict[int, int] = {}
    for n in rest:
        # hub 复制的组：同组节点锚定到同一个 PE（一条状态链全本地化）
        g = n.get("grp")
        if g is not None:
            # 组内节点必须跟锚点走（打散 = 链中段插 hop，寄存器更紧）。
            # 组的大小就是该 PE 的负载，16 组/16 PE 天然均衡，不吃 cap。
            if g in anchor:
                u = anchor[g]
            else:
                _free = [u2 for u2 in range(units) if load[u2] < _cap]
                u = min(_free or range(units), key=lambda x: load[x])
                if g not in anchor:
                    anchor[g] = u
            placed[n["id"]] = u
            load[u] += 1
            continue
        srcs = [placed[s] for s in n["inputs"] if s in placed]
        long_n = _is_long(n["id"])
        if srcs:
            full = [u for u in range(units)
                    if covers(u, srcs) == len(srcs) and load[u] < _cap]
            pool = full or [u for u in range(units) if load[u] < _cap] \
                or list(range(units))
            if long_n:
                pool2 = [u for u in pool if long_cnt[u] < _lcap]
                if pool2:
                    pool = pool2
            # 零 hop 优先：落在某个输入所在的 PE 上（链不跨 PE），负载其次。
            # 否则 max/st 会漂到「最轻邻居」，每条链平白多两次跨 PE 中转。
            u = min(pool, key=lambda x: (x not in srcs, load[x],
                                         -covers(x, srcs)))
        else:
            u = min(range(units), key=lambda x: load[x])
            if long_n:
                pool2 = [x for x in range(units) if long_cnt[x] < _lcap]
                if pool2:
                    u = min(pool2, key=lambda x: load[x])
        placed[n["id"]] = u
        load[u] += 1
        if long_n:
            long_cnt[u] += 1

    for n in defer:
        cs = [placed[c] for c in cons.get(n["id"], []) if c in placed]
        if cs:
            tally: dict[int, int] = {}
            for u in cs:
                tally[u] = tally.get(u, 0) + 1
            # 消费者最多的 PE 优先，但长命 ld 不能把某个 PE 的长命配额
            # 吃爆：配额满就退而求其次（次多消费者的 PE）。
            cands = sorted(tally, key=lambda x: (-tally[x], x))
            if _is_long(n["id"]):
                cands2 = [u for u in cands if long_cnt[u] < _lcap]
                if cands2:
                    cands = cands2
            u = cands[0]
        else:
            u = min(range(units), key=lambda x: load[x])
            if _is_long(n["id"]):
                pool2 = [x for x in range(units) if long_cnt[x] < _lcap]
                if pool2:
                    u = min(pool2, key=lambda x: load[x])
        placed[n["id"]] = u
        load[u] += 1
        if _is_long(n["id"]):
            long_cnt[u] += 1
    return placed


def replicate(nodes: list[dict], n: int, stride: int = 512) -> list[dict]:
    """复制成 n 份独立副本（地址错开）：单 RE 的图宽只有 5.9，靠多份填满 PE。

    常量区 [128,256) 共享；输入/输出区按 stride 偏移。
    """
    if n <= 1:
        return nodes
    ids = {nd["id"] for nd in nodes}
    out = []
    for k in range(n):
        off = k * stride
        for nd in nodes:
            d = {
                "id": "r%d_%s" % (k, nd["id"]),
                "op": nd["op"],
                "inputs": [("r%d_%s" % (k, s)) if s in ids else s for s in nd["inputs"]],
            }
            if "imm" in nd:
                imm = nd["imm"]
                if nd["op"] in ("ld", "st") and not (128 <= imm < 256):
                    imm += off
                d["imm"] = imm
            # 副本共享同一访存契约：硬件循环的按轮平移/间接寻址标记必须
            # 跟着复制，否则副本在第 1 轮起读错地址。
            for _k in ("loop_idx", "indirect", "space"):
                if nd.get(_k):
                    d[_k] = nd[_k]
            out.append(d)
    return out


def _bfs_tree(src: int, ic) -> tuple[dict[int, int | None], list[int]]:
    """从 src 做一次 BFS，返回最短路树（parent 表）与 BFS 顺序。"""
    parent: dict[int, int | None] = {src: None}
    order = [src]
    q = deque([src])
    while q:
        u = q.popleft()
        for v in ic.neighbors(u).values():
            if v not in parent:
                parent[v] = u
                order.append(v)
                q.append(v)
    return parent, order


BASE_ROUTE = 512           # 路由中转用的 spad 区（字索引；输入/输出/常量都在 1 KB 内）


def pending_edges(nodes: list[dict], model, units: dict[str, int],
                  max_gap: int | None = None,
                  forced: set | None = None) -> list[tuple]:
    """收集所有需要 spad 中转的边及其活跃深度区间（已按 START 排序）。

    `forced` 是「必须中转」的边集合（(消费者 id, 输入序号)）：按**周期域**
    活跃区间算出来长命边——调度后某条边跨了 regs 拍以上，值就必然在寄存器里
    压满一整张 PE，无论深度差看起来多小。深度差只是周期差的近似，密集调度
    （occ 估计版）下两者会差很多，所以重度压力时需要按真实拍号补洞。
    """
    from .split import node_depth

    by_id = {n["id"]: n for n in nodes}
    depth = node_depth(nodes)
    if max_gap is None:
        max_gap = model.compute.registers
    pending: list[tuple[int, int, str, int, str, int, int]] = []
    for n in nodes:
        for k, s in enumerate(list(n["inputs"])):
            if s not in by_id:
                continue
            su, du = units[s], units[n["id"]]
            d_start = depth.get(s, 0)
            d_end = depth.get(n["id"], 0)
            _f = forced is not None and (n["id"], k) in forced
            if not _f and su == du and d_end - d_start <= max_gap:
                continue
            pending.append((d_start, d_end, n["id"], k, s, su, du))
    pending.sort(key=lambda e: (e[0], e[1]))
    return pending


def relay_groups(pending: list[tuple]) -> list[list[tuple]]:
    """把待中转边按 (源值, 目标 PE) 分组：同组共用一次 st + 一次 ld。

    为什么要分组：`pending_edges` 是**逐消费者边**产生的，一个值被同一颗
    远程 PE 上的 3 个消费者读，就会插 3 组 st+ld——同一个字被写 3 遍、
    读 3 遍，白吃 6 个节点和 6 次 spad 端口。实测 64 状态判决位内核
    280 条待中转边只有 181 个 (值,目标 PE) 组（90 组是 2 条边、4 组 3~4 条），
    也就是 35% 的中转节点是重复的。

    安全性：spad 里的值是持久的，一个 st 写一次、一条 ld 读回后放在目标
    PE 的寄存器里，可以被该 PE 上所有消费者读——和调度器给任何值做多消费者
    的寄存器分配是同一件事。唯一的代价是共享 ld 的活期从「最早消费者」
    延伸到「最晚消费者」。同组消费者的深度差实测都在 8 以内（逐值核对
    (值,目标PE,深度桶) 分组数和 (值,目标PE) 分组数相同），所以这条活期
    一定装得进 8 个寄存器；真装不下时 regalloc 会把 ld 往后推（min_cycle），
    不会静默出错。
    """
    order: dict[tuple[str, int], int] = {}
    out: list[list[tuple]] = []
    if __import__("os").environ.get("CGRA_RELAY_DEDUP") == "0":
        return [[e] for e in pending]      # 对照组：逐边中转（旧行为）
    for e in pending:
        s, du = e[4], e[6]
        k = (s, du)
        i = order.get(k)
        if i is None:
            order[k] = len(out)
            out.append([e])
        else:
            out[i].append(e)
    return out


def _group_by_source(pending: list[tuple]):
    """把待中转边按**源值**一级、目标 PE 二级分组（用于合并重复 st）。

    返回 [(s, su, {du: [edges]}, d_start, d_end)]，按首次出现顺序。

    与 relay_groups 的区别：relay_groups 按 (源值, 目标PE) 分组，同一源值发往
    多个目标 PE 时每个目标 PE 各插一个 st——同一个字被写 N 遍。这里把同一源
    值的所有目标 PE 合并成一组：st 只插一次（写在源 PE），各目标 PE 各插一个
    ld 读同一 spad 字（spad 同字多读 broadcast 免费），减少 (n_du-1) 个 st 节点
    与相应拍数。寄存器占用不变（ld 数不变；st 不写 dst）。CGRA_RELAY_DEDUP=0
    时退化为逐边（旧对照组语义）。
    """
    if __import__("os").environ.get("CGRA_RELAY_DEDUP") == "0":
        return [(e[4], e[5], {e[6]: [e]}, e[0], e[1]) for e in pending]
    order: dict[str, int] = {}
    out: list[list] = []
    for e in pending:
        s = e[4]
        i = order.get(s)
        if i is None:
            order[s] = len(out)
            out.append([s, e[5], {}, e[0], e[1]])
        g = out[order[s]]
        g[2].setdefault(e[6], []).append(e)
        if e[0] < g[3]:
            g[3] = e[0]
        if e[1] > g[4]:
            g[4] = e[1]
    return [(g[0], g[1], g[2], g[3], g[4]) for g in out]


def route_slots(nodes: list[dict], model, units: dict[str, int] | None = None,
                max_gap: int | None = None) -> int:
    """中转区需要多少个字。

    中转字是「写后读一次」的暂存，活跃区间不重叠的边可以复用同一字。
    分段器必须先把这笔账算出来，才能把段间传递区排在它后面 —— 否则中转
    区会一路长到 spad 的 10 位寻址窗口（1024 字）之外，地址回绕后盖掉常量表。
    """
    if units is None:
        units = coarse_map(nodes, model)
    pending = pending_edges(nodes, model, units, max_gap)
    if __import__("os").environ.get("CGRA_DBG_HOPS"):
        from collections import Counter
        _c = Counter()
        for d_start, d_end, nid, k, s_, su, du in pending:
            _c["su!=du" if su != du else "同PE长gap"] += 1
        _ops = Counter()
        _by = {n["id"]: n for n in nodes}
        for d_start, d_end, nid, k, s_, su, du in pending:
            _ops[_by[nid]["op"]] += 1
        print("[hops] pending=%d %s 消费者op=%s" % (len(pending), dict(_c), dict(_ops)),
              flush=True)
        _lf = Counter(units.values())
        print("[hops] PE负载: %s" % sorted(_lf.items()), flush=True)
        _prod = Counter()
        for d_start, d_end, nid, k, s_, su, du in pending:
            _prod[_by[s_]["op"]] += 1
        print("[hops] 生产者op=%s" % dict(_prod), flush=True)
    free_at: list[int] = []
    noreuse = not __import__("os").environ.get("CGRA_ROUTE_REUSE")
    for _s, _su, _by_du, d_start, d_end in _group_by_source(pending):
        slot = None
        if not noreuse:
            for si, end in enumerate(free_at):
                if end < d_start:
                    slot = si
                    break
        if slot is None:
            slot = len(free_at)
            free_at.append(0)
        free_at[slot] = d_end
    return len(free_at)


def insert_routes(nodes: list[dict], model, units: dict[str, int], tag: str = "",
                  base: int = BASE_ROUTE, cap: int = 1024, max_gap: int | None = None,
                  forced: set | None = None):
    """跨 PE 的边、以及活跃期过长的边都用 spad 中转（st + ld）。

    不能用邻居 link 做长距离传递：RTL 的 link 只保留**上一拍**写寄存器的结果，
    消费者晚几拍读就失效了。spad 是持久的，代价是每边约 2 拍。

    同 PE 的边一般不用中转，但如果生产者和消费者的深度差超过该 PE 的寄存器数，
    这个值就得在寄存器里躺过太多拍（例如 256 点内积：所有乘积在深度 2 就算完，
    却要等到深度 i+3 才被消费）。这种边也落 spad，否则 8 个寄存器必被打满。

    `base`/`cap` 决定中转区在 spad 里的位置与容量：调用方按数据区实际末尾
    （输入/输出/常量/返回值）动态上移，避免和写死的 512 重叠。
    """
    from .split import node_depth

    by_id = {n["id"]: n for n in nodes}
    depth = node_depth(nodes)
    if max_gap is None:
        max_gap = model.compute.registers
        # 实验旋钮：串行链内核（如 wl_sqrt 的 48 次 Newton 迭代）的中间值
        # 在等待链上轮次时占着寄存器，8 个全被长命值钉死。把 gap 阈值调小
        # （如 2）可让几乎全部边走 spad 中转，寄存器接近空闲，代价是
        # 更多的 st/ld 拍数与 spad 端口占用。
        import os as _os
        _env = _os.environ.get("CGRA_ROUTE_MAX_GAP")
        if _env:
            max_gap = int(_env)

    # 第一遍：收集所有需要 spad 中转的边及其活跃深度区间。
    # 中转字是「写后读一次」的暂存：生产者在 d_start 算出值，消费者在
    # d_end 之前读走。区间不重叠的边可以复用同一个字——旧实现每条边
    # 独占一个字，大图（如 64 点 FFT 的一整级）轻易撑爆 1024 字路由区，
    # 而实际上任意时刻活跃的边远没有那么多。
    pending = pending_edges(nodes, model, units, max_gap, forced)

    # 中转区必须落在数据区之后。原实现硬编码 BASE_ROUTE=512（注释假设
    # "输入/输出/常量都在 1KB 内"），但实测 FFT 内核的布局到 749
    # （s_o1@493..620、s_nx@621..748），中转 512..756 会踩掉常量表，
    # 内核读到的 twiddle 是路由垃圾 → 结果错乱。
    # 这里用节点的最大 imm 推断数据区末尾，保证中转区不重叠。
    # 只看「中转区之下」的 imm：段间传递（cut）的字本来就在中转区之上，
    # 若把它们也算进数据区末尾，base 会被一路推到 spad 窗口外（多段时实测
    # 出现 imm=1024 越界）。数据区的真实末尾由分段器算好并通过 base 传入。
    _data_end = -1
    for _n in nodes:
        if _n.get("op") in ("ld", "st"):
            _im = _n.get("imm")
            if isinstance(_im, int) and _im < base and _im > _data_end:
                _data_end = _im
    if __import__("os").environ.get("CGRA_ROUTE_LINK_ONLY") == "1":
        # 私有 tile 只有 words_per_tile 字：不预留 512 的路由区，
        # 本地 spill 紧贴数据区末尾分配
        base = _data_end + 1
    if base < _data_end + 1:
        base = _data_end + 1

    # 中转字默认**不复用**：曾经按「深度区间不重叠」复用同一字，但调度器
    # 实际发射顺序与图深度不一一对应，实测 64 点 FFT 出现 9 处「两次 st
    # 之间没有 ld」，值被后写的覆盖，结果错 6 个字。用 CGRA_ROUTE_REUSE=1
    # 可以打开复用（省 spad，但只能在确认调度顺序后才安全）。
    #
    if __import__("os").environ.get("CGRA_DBG_ROUTE"):
        print("[route] pending=%d base=%d cap=%d" %
              (len(pending), base, cap), flush=True)
    # 活跃区间贪心分配：free_at[slot] 是该字上次被读走（可复用）的深度。
    # 严格 < d_start 才算释放——同一深度的多条边可能同时活跃，不能复用。
    free_at: list[int] = []
    slot_of: list[int] = []
    new_nodes = list(nodes)
    new_units = dict(units)
    _noreuse = not __import__("os").environ.get("CGRA_ROUTE_REUSE")
    pairs = 0
    for s, su, by_du, d_start, d_end in _group_by_source(pending):
        # 源值本身就在 spad（常量/输入，imm 在数据区 < base）时，跨 PE 读不需要
        # st：目标 PE 直接 ld 同地址即可（spad 同字多读 broadcast 免费）。各目标
        # PE 各插一个 ld，不插 st。
        _src = by_id.get(s)
        if (_src is not None and _src.get("op") == "ld"
                and isinstance(_src.get("imm"), int) and _src["imm"] < base):
            for du, lst in by_du.items():
                ld_id = "rt%s%d_ld" % (tag, pairs)
                pairs += 1
                rep = {"id": ld_id, "op": "ld", "inputs": [],
                       "imm": _src["imm"]}
                # 复制数据区源的访存属性：硬件循环里源 ld 是按轮平移的
                # （imm[14]），跨 PE 的替代 ld 读同一地址也必须平移，否则
                # 第 1 轮起仍读第 0 轮地址（运行期 trip 数值全错）。
                if _src.get("loop_idx"):
                    rep["loop_idx"] = True
                if _src.get("indirect"):
                    rep["indirect"] = True
                new_nodes.append(rep)
                new_units[ld_id] = du
                for _e in lst:
                    by_id[_e[2]]["inputs"][_e[3]] = ld_id
            continue
        _link_only = __import__("os").environ.get("CGRA_ROUTE_LINK_ONLY") == "1"
        if _link_only:
            # 私有 per-tile spad：没有共享信箱，跨 PE 只能用 link 逐跳 mov。
            # link 只保留上一拍写入值，每跳正好隔 hop_latency 拍，链式 mov 天然满足。
            ic = model.interconnect
            _local = {}
            for du, lst in by_du.items():
                if du == su:
                    _local[du] = lst          # 同 PE：落本地 spad（自己的 tile）
                    continue
                prev = s
                for k, hop in enumerate(shortest_path(su, du, ic)):
                    mv_id = "rt%s%d_mv%d" % (tag, pairs, k)
                    new_nodes.append({"id": mv_id, "op": "mov", "inputs": [prev],
                                      "link_hop": True})
                    new_units[mv_id] = hop
                    prev = mv_id
                pairs += 1
                for _e in lst:
                    by_id[_e[2]]["inputs"][_e[3]] = prev
            if _local:
                by_du = _local                 # 同 PE 边按本地 spill 落到自己的 tile
            else:
                continue
        slot = None
        if not _noreuse:
            for si, end in enumerate(free_at):
                if end < d_start:
                    slot = si
                    break
        if slot is None:
            slot = len(free_at)
            free_at.append(0)
        if slot >= cap:
            raise RuntimeError(
                "路由中转区不足：需要 %d 字，容量 %d（数据区到 %d）"
                % (slot + 1, cap, base))
        free_at[slot] = d_end
        addr = base + slot
        # 同一源值只插一个 st（写在源 PE）；各目标 PE 各插一个 ld 读同一 spad 字，
        # 避免同一字被写 N 遍（旧实现每个目标 PE 各一个 st）。ld 落在各自目标 PE。
        st_id = "rt%s%d_st" % (tag, pairs)
        pairs += 1
        new_nodes.append({"id": st_id, "op": "st", "inputs": [s], "imm": addr})
        new_units[st_id] = su
        for du, lst in by_du.items():
            ld_id = "rt%s%d_ld" % (tag, pairs)
            pairs += 1
            new_nodes.append({"id": ld_id, "op": "ld", "inputs": [st_id],
                              "imm": addr})
            new_units[ld_id] = du
            for _e in lst:
                by_id[_e[2]]["inputs"][_e[3]] = ld_id
        slot_of.append(slot)
        if slot + 1 > cap:
            raise RuntimeError("路由中转区超过 %d 字（复用后仍需 %d 个槽），"
                               "需要先做图切分" % (cap, slot + 1))
    return new_nodes, new_units, len(slot_of) * 2
