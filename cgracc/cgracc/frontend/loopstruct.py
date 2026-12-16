"""循环结构化（loop structuring）：把带循环携带依赖的循环变成可流水的三段。

背景：前端 `_hw_loop_once` 只接受「无跨越代 carried phi」的循环，真实内核
（点积 / CRC / FIR）全都有累加器式携带值。这里提供第一块、也是最关键的一块：
  把「寄存器携带」的迭代体改写成「spad 槽携带」的迭代体。

为什么走 spad 而不是寄存器携带：
  - 寄存器携带需要循环外初始化该寄存器，而主机 ABI 只提供 spad 的上传/下载，
    没有写 PE 寄存器的接口；
  - spad 的动态前缀在每次调用前由主机清零（hostgen 的 dyn_end 逻辑），
    所以 0 初值的累加器天然正确；
  - spad 跨迭代、跨 run 都保持，语义直接对。

变换（carry_via_spad）：
  输入迭代体里累加节点 `acc` 用自引用（`acc = phi(..., acc_next)` 折叠后的形态，
  即 `acc` 的输入里含有它自己的 id）。
  1. 头部插 `carry_ld = ld [carry_addr]`；
  2. 把 `acc` 的自引用输入改指向 `carry_ld`；
  3. 尾部插 `carry_st = st [carry_addr], acc`；
  4. 回边改成 `carry_st --(distance 1)--> carry_ld`（表达跨迭代 RAW，供 RecMII）。
结果：迭代体内不再有寄存器自环，携带值经 spad 传递，可直接进 ModuloScheduler。
"""
from __future__ import annotations

from dataclasses import dataclass, field

from ..ir.dfg import BackEdge


@dataclass
class LoopPlan:
    """一个已结构化的循环：主机按 prologue -> body×trip -> epilogue 驱动。"""
    body: list[dict]                 # 单迭代节点（dict，与 segments 同格式）
    back_edges: list[BackEdge] = field(default_factory=list)
    carry_addr: int | None = None    # spad 携带槽地址（主机需预置初值）
    trip: int = 1
    prologue: list[dict] = field(default_factory=list)
    epilogue: list[dict] = field(default_factory=list)
    jump: bool = False               # True = 分支循环（末行 jmp 回 0，tiled 用）


# 与发射器 SRC 关键字冲突的节点 id（"acc" 会被 _sel 当成累加器选择子 22，
# 而不是节点 id）。loop 体里累加节点常被命名成 acc，必须改名。
_SRC_RESERVED = ({"r%d" % i for i in range(16)}
                 | {"n", "e", "s", "w", "zero", "imm", "acc", "link"})


def _sanitize(nodes: list[dict], back_edges) -> tuple[list[dict], list]:
    """把与 SRC 关键字撞名的节点 id 改成 <id>_v，并同步 inputs / 回边。"""
    ren = {n["id"]: n["id"] + "_v" for n in nodes if n["id"] in _SRC_RESERVED}
    if not ren:
        return nodes, back_edges
    out = []
    for n in nodes:
        nn = dict(n)
        nn["id"] = ren.get(n["id"], n["id"])
        nn["inputs"] = [ren.get(x, x) for x in n["inputs"]]
        out.append(nn)
    be2 = []
    for e in (back_edges or ()):
        be2.append(BackEdge(ren.get(e.src, e.src), ren.get(e.dst, e.dst), e.distance))
    return out, be2


def carry_via_spad(nodes: list[dict], carry_id: str,
                   carry_addr: int) -> tuple[list[dict], list[BackEdge]]:
    """把 `carry_id` 节点的寄存器自环改写成 spad 槽携带。返回 (新节点, 回边)。

    要求：`carry_id` 节点的 `inputs` 里有一条等于它自己的 id（自引用 = phi 折叠）。
    其它形式的携带（多携带值、跨节点携带）暂不支持，抛 ValueError。
    """
    by_id = {n["id"]: n for n in nodes}
    if carry_id not in by_id:
        raise ValueError("carry_via_spad: 找不到节点 %r" % carry_id)
    acc = by_id[carry_id]
    if carry_id not in acc.get("inputs", ()):
        raise ValueError(
            "carry_via_spad: 节点 %r 没有自引用输入，不是可折叠的累加器形态" % carry_id)

    ld_id = "carry_ld"
    st_id = "carry_st"
    if ld_id in by_id or st_id in by_id:
        raise ValueError("carry_via_spad: 节点 id %r/%r 已被占用" % (ld_id, st_id))

    new_nodes: list[dict] = []
    for n in nodes:
        if n["id"] == carry_id:
            ins = [ld_id if s == carry_id else s for s in n["inputs"]]
            nn = dict(n)
            nn["inputs"] = ins
            new_nodes.append(nn)
        else:
            new_nodes.append(dict(n))
    # 头部 ld、尾部 st（st 依赖累加节点的结果）
    new_nodes.insert(0, {"id": ld_id, "op": "ld", "inputs": [], "imm": carry_addr,
                         "space": "spad"})
    new_nodes.append({"id": st_id, "op": "st", "inputs": [carry_id],
                      "imm": carry_addr, "space": "spad"})
    return new_nodes, [BackEdge(st_id, ld_id, 1)]


def build_loop_plan(nodes: list[dict], carry_id: str, carry_addr: int,
                    trip: int = 1, out_addr: int | None = None) -> LoopPlan:
    """一步到位：寄存器携带的迭代体 -> 完整 LoopPlan（body 走 spad 携带）。

    `out_addr` 给出时，自动生成尾声：`ld [carry]` -> `st [out]`，把循环结果
    写回输出数组（对应源码里 `out[0] = acc;`）。
    """
    body, be = carry_via_spad(nodes, carry_id, carry_addr)
    epi: list[dict] = []
    if out_addr is not None:
        epi = [
            {"id": "epi_ld", "op": "ld", "inputs": [], "imm": carry_addr,
             "space": "spad"},
            {"id": "epi_st", "op": "st", "inputs": ["epi_ld"], "imm": out_addr,
             "space": "spad"},
        ]
    return LoopPlan(body=body, back_edges=be, carry_addr=carry_addr,
                    trip=trip, epilogue=epi)


# ---------------------------------------------------------------- 重新卷回
# clang 已经把定长循环展开成一条重复链：
#   t_k = mul(ld[a0+k], ld[b0+k]);  acc_k = add(t_k, acc_{k-1})
# 这里把它卷回成"一次迭代 + trip"，携带值走 spad 槽（配合 carry_via_spad）。
# 识别条件保守：add 链 + 每轮的 mul 都是两条 ld、地址逐轮 +1、结构完全一致。

def _chain_order(nodes: list[dict]):
    """返回 add 累加链（按迭代顺序）与链头。只认「单输入是 add」的链。"""
    by_id = {n["id"]: n for n in nodes}
    add_ids = {n["id"] for n in nodes if n["op"] == "add"}
    nxt: dict[str, dict] = {}
    roots: list[dict] = []
    for n in nodes:
        if n["id"] not in add_ids:
            continue
        ain = [s for s in n["inputs"] if s in add_ids]
        if not ain:
            roots.append(n)
        elif len(ain) == 1:
            nxt[ain[0]] = n
    if not roots:
        return [], None
    # 可能有多条 add 链（比如别的加法），取最长的一条
    best: list[dict] = []
    for r in roots:
        ch = [r]
        cur = r["id"]
        while cur in nxt and nxt[cur]["id"] not in {x["id"] for x in ch}:
            cur = nxt[cur]["id"]
            ch.append(by_id[cur])
        if len(ch) > len(best):
            best = ch
    return best, (best[0] if best else None)


def reroll_reduction(nodes: list[dict], carry_addr: int, out_addr: int):
    """把展开的"点积式归约链"卷回成 LoopPlan。失败抛 ValueError。"""
    chain, head = _chain_order(nodes)
    if head is None or len(chain) < 2:
        raise ValueError("reroll: 没找到累加链")
    by_id = {n["id"]: n for n in nodes}

    strides: list[tuple[int, int]] = []
    t_ids: list[str] = []
    for accn in chain:
        mul_ins = [s for s in accn["inputs"]
                   if by_id.get(s, {}).get("op") == "mul"]
        if len(mul_ins) != 1:
            raise ValueError("reroll: 累加节点不是「乘法项 + 累加值」两路")
        t = by_id[mul_ins[0]]
        lds = [by_id[s] for s in t["inputs"]]
        if any(x["op"] != "ld" or x.get("imm") is None for x in lds):
            raise ValueError("reroll: 乘数不是两条定址 ld")
        strides.append((lds[0]["imm"], lds[1]["imm"]))
        t_ids.append(t["id"])
    # 安全性：所有乘法都必须被某轮累加节点消费。clang 常把最后一轮改写成
    # "先做 Q 转换/缩放再累加"的形态（多出一个不在链上的乘法），这时宁可拒绝，
    # 也不能只卷回前 K-1 轮而漏算一次。
    all_muls = {n["id"] for n in nodes if n["op"] == "mul"}
    leftover = all_muls - set(t_ids)
    # 地址必须逐轮 +1
    a0, b0 = strides[0]
    for k, (a, b) in enumerate(strides):
        if a != a0 + k or b != b0 + k:
            raise ValueError("reroll: 地址步长不是 +1")
    # 链头的非乘法输入 = 初值（前导子图）
    _nonmul = [s for s in head["inputs"]
               if by_id.get(s, {}).get("op") != "mul"]
    if len(_nonmul) != 1:
        raise ValueError("reroll: 链头初值输入不唯一")
    init_src = _nonmul[0]

    # 前导子图：从 init_src 逆向收集（只含常量/算术，不含 ld/st）
    pro: list[dict] = []
    seen: set[str] = set()

    def collect(nid: str):
        if nid in seen or nid not in by_id:
            return
        n = by_id[nid]
        if n["op"] == "st":
            raise ValueError("reroll: 初值子图里有写操作，暂不支持")
        if n["op"] == "ld" and n.get("loop_idx"):
            raise ValueError("reroll: 初值子图里有按轮平移的读，暂不支持")
        for s in n["inputs"]:
            collect(s)
        seen.add(nid)
        pro.append(dict(n))

    collect(init_src)
    trip = len(chain)
    # 迭代体：spad 携带
    body = [
        {"id": "carry_ld", "op": "ld", "inputs": [], "imm": carry_addr, "space": "spad"},
        {"id": "lda", "op": "ld", "inputs": [], "imm": a0, "loop_idx": True, "space": "spad"},
        {"id": "ldb", "op": "ld", "inputs": [], "imm": b0, "loop_idx": True, "space": "spad"},
        {"id": "mul", "op": "mul", "inputs": ["lda", "ldb"]},
        {"id": "acc", "op": "add", "inputs": ["carry_ld", "mul"]},
        {"id": "carry_st", "op": "st", "inputs": ["acc"], "imm": carry_addr, "space": "spad"},
    ]
    be = [BackEdge("carry_st", "carry_ld", 1)]
    # 前导结束后把初值写进携带槽
    pro = pro + [{"id": "pro_st", "op": "st", "inputs": [init_src],
                  "imm": carry_addr, "space": "spad"}]
    users: dict[str, list[str]] = {}
    for n in nodes:
        for s2 in n["inputs"]:
            users.setdefault(s2, []).append(n["id"])
    if not leftover:
        # 普通尾声：把携带值写回输出
        epi = [
            {"id": "epi_ld", "op": "ld", "inputs": [], "imm": carry_addr, "space": "spad"},
            {"id": "epi_st", "op": "st", "inputs": ["epi_ld"], "imm": out_addr, "space": "spad"},
        ]
    elif len(leftover) == 1:
        # 缩放缓尾：最后一段被编译器改写成 out = (acc_prev + mul_last) >> sh
        lm = by_id[next(iter(leftover))]
        lds = [by_id[s2] for s2 in lm["inputs"]]
        if (lm["op"] != "mul" or len(lds) != 2
                or any(x["op"] != "ld" for x in lds)
                or lds[0]["imm"] != a0 + trip or lds[1]["imm"] != b0 + trip):
            raise ValueError("reroll: 尾轮的乘法形态不匹配")
        sh = None                 # 找 shr(lm) 与 shr(last_acc)，再 add，再 st
        for u in users.get(lm["id"], []):
            un = by_id[u]
            if un["op"] == "shr" and un.get("imm") is not None:
                sh = int(un["imm"])
                shr_mul = un
        if sh is None:
            raise ValueError("reroll: 尾轮缺 shr 缩放")
        last_acc = chain[-1]["id"]
        shr_acc = next((by_id[u] for u in users.get(last_acc, [])
                        if by_id[u]["op"] == "shr"), None)
        if shr_acc is None:
            raise ValueError("reroll: 尾轮缺 acc 侧缩放")
        add_tail = next((by_id[u] for u in users.get(shr_mul["id"], [])
                         if by_id[u]["op"] == "add"), None)
        epi = [
            {"id": "epi_ldc", "op": "ld", "inputs": [], "imm": carry_addr, "space": "spad"},
            {"id": "epi_la", "op": "ld", "inputs": [], "imm": a0 + trip, "space": "spad"},
            {"id": "epi_lb", "op": "ld", "inputs": [], "imm": b0 + trip, "space": "spad"},
            {"id": "epi_m", "op": "mul", "inputs": ["epi_la", "epi_lb"]},
            {"id": "epi_a", "op": "add", "inputs": ["epi_ldc", "epi_m"]},
            {"id": "epi_s", "op": "shr", "inputs": ["epi_a"], "imm": sh},
            {"id": "epi_st", "op": "st", "inputs": ["epi_s"], "imm": out_addr, "space": "spad"},
        ]
    else:
        raise ValueError("reroll: 尾轮有 %d 个未覆盖乘法，暂不支持" % len(leftover))
    return LoopPlan(body=body, back_edges=be, carry_addr=carry_addr, trip=trip,
                    prologue=pro, epilogue=epi)


# ---------------------------------------------------------------- 三段发射
def _prep_segment(nodes: list[dict], back_edges, trip: int, model,
                  sched_trip: int | None = None, jump: bool = False):
    """节点 dict -> (回填 dst 的 DFG, Schedule)。有回边走 modulo，否则 list。"""
    from ..sched.modulo import ModuloScheduler
    from ..sched.list_sched import ListScheduler
    from .regalloc import allocate
    from ..ir.dfg import DFG, Node

    nodes, back_edges = _sanitize(nodes, back_edges)
    _st = max(int(sched_trip if sched_trip is not None else trip), 1)
    dfg = DFG(name="seg", nodes=tuple(
        Node(id=n["id"], op=n["op"], inputs=tuple(n["inputs"]), imm=n.get("imm"),
             unit=n.get("unit"), space=n.get("space"),
             indirect=bool(n.get("indirect")),
             loop_idx=bool(n.get("loop_idx")))
        for n in nodes), back_edges=tuple(back_edges or ()),
        trip_count=_st, jump=jump)
    sched = (ModuloScheduler() if back_edges else ListScheduler()).schedule(dfg, model)
    dst = allocate(dfg, sched, model)
    dfg2 = DFG(name="seg", nodes=tuple(
        Node(id=n.id, op=n.op, inputs=n.inputs, imm=n.imm, dst=dst.get(n.id),
             unit=n.unit, space=n.space, indirect=n.indirect,
             loop_idx=n.loop_idx) for n in dfg.nodes),
        trip_count=max(int(trip), 1), jump=jump)
    return dfg2, sched


def emit_loop_plan(plan: "LoopPlan", model, emitter, name: str = "kern"):
    """把 LoopPlan 发成三段可装载的微码头文件 + 驱动步骤。

    返回 (header_c, steps)。steps 是 [(段名, 每 run 周期, 每 run 迭代数, run 次数)]，
    主机按 steps 顺序装载/执行即可（prologue 1 次 -> body 重复 -> epilogue 1 次）。
    """
    from ..ir.dfg import DFG

    # prologue/epilogue 是"一次性小段"，钉到 PE0（私有 spad 下访存必须属于
    # 执行它的 tile；钉 PE0 后地址 <128 就合法）。
    pro = [dict(n, unit=0) for n in plan.prologue]
    epi = [dict(n, unit=0) for n in plan.epilogue]
    segs = [("prologue", pro, (), 1),
            ("body", plan.body, plan.back_edges, plan.trip),
            ("epilogue", epi, (), 1)]
    out: list[str] = []
    steps: list[tuple[str, int, int, int]] = []
    for tag, nodes, be, trip in segs:
        if not nodes:
            steps.append((tag, 0, 1, 1))
            continue
        dfg, sched = _prep_segment(nodes, be, trip, model,
                                   sched_trip=(1 if tag == "body" else None))
        dfg = DFG(name="%s_%s" % (name, tag), nodes=dfg.nodes,
                  back_edges=tuple(be or ()), trip_count=max(int(trip), 1))
        out.append(emitter.emit(sched, dfg, model))
        tpr = sched.trips_per_run or (trip if not be else trip)
        steps.append((tag, sched.run_cycles or sched.cycles(), tpr, sched.runs))
    return "\n".join(out), steps


def loop_parts(plan: "LoopPlan", model):
    """LoopPlan -> [(DFG, Schedule), ...]（已做寄存器分配），供 emit_segments 用。

    prologue/epilogue 钉 PE0；body 走 modulo（携带依赖 + II）。
    """
    out = []
    for nodes, be, trip, tag in (
            (plan.prologue, (), 1, "prologue"),
            (plan.body, plan.back_edges, plan.trip, "body"),
            (plan.epilogue, (), 1, "epilogue")):
        if not nodes:
            continue
        if tag == "body":
            # 硬件循环模型：按「1 次迭代」调度（microcode=一轮，地址由 loop_idx
            # 平移），发射时 trip 交给 loop_ctrl，硬件重复 trip 次。若按 trip 调度
            # 会既展开成多份又打 HW_LOOP，导致双倍执行。
            dfg, sched = _prep_segment(nodes, be, trip, model, sched_trip=1,
                                       jump=getattr(plan, "jump", False))
        else:
            dfg, sched = _prep_segment([dict(n, unit=0) for n in nodes], (), 1, model)
        out.append((dfg, sched))
    return out


def emit_loop_program(plan: "LoopPlan", model, emitter, name: str = "kern"):
    """把 LoopPlan 发成一个「多段内核」头（prog + seg_cycles + seg_offset）。

    这正是 hostgen.render 消费的格式：一个内核、N 段顺序装载运行，段间 spad 保持。
    返回 (header_c, seg_cycles)。prologue 先跑一次、body 覆盖全部迭代、epilogue 一次。
    """
    import re
    parts = loop_parts(plan, model)
    header = emitter.emit_segments(parts, model, name)
    sym = "".join(c if c.isalnum() else "_" for c in name).lower()
    mr = re.search(r"%s_seg_rows\[\d+\] = \{([^}]*)\}" % re.escape(sym), header)
    mc = re.search(r"%s_seg_cycles\[\d+\] = \{([^}]*)\}" % re.escape(sym), header)
    rows = [int(x) for x in mr.group(1).replace(" ", "").split(",") if x] if mr else []
    segs = [int(x) for x in mc.group(1).replace(" ", "").split(",") if x] if mc else []
    return header, segs


def to_branch_loop(plan: "LoopPlan", ptr_a: int, ptr_b: int) -> "LoopPlan":
    """把「直接寻址+loop_idx」的迭代体改写成「指针+间接访存+jmp」的分支循环。

    指针和累加值都放 spad，跨回跳自然保持（RF 不依赖）。返回新 LoopPlan，jump=True。
    仅支持单累加器点积形态（当前前端唯一支持的形态）。
    """
    by = {n["id"]: n for n in plan.body}
    a0 = by["lda"].get("imm")
    b0 = by["ldb"].get("imm")
    if a0 is None or b0 is None:
        raise ValueError("to_branch_loop: 迭代体没有直接寻址的 lda/ldb")
    carry = plan.carry_addr
    body = [
        {"id": "ld_pa", "op": "ld", "inputs": [], "imm": ptr_a, "space": "spad"},
        {"id": "ld_pb", "op": "ld", "inputs": [], "imm": ptr_b, "space": "spad"},
        {"id": "one_a", "op": "mov", "inputs": ["imm"], "imm": 1},
        {"id": "one_b", "op": "mov", "inputs": ["imm"], "imm": 1},
        {"id": "lda", "op": "ld", "inputs": ["ld_pa"], "indirect": True},
        {"id": "ldb", "op": "ld", "inputs": ["ld_pb"], "indirect": True},
        {"id": "mul", "op": "mul", "inputs": ["lda", "ldb"]},
        {"id": "carry_ld", "op": "ld", "inputs": [], "imm": carry, "space": "spad"},
        {"id": "acc", "op": "add", "inputs": ["carry_ld", "mul"]},
        {"id": "carry_st", "op": "st", "inputs": ["acc"], "imm": carry, "space": "spad"},
        {"id": "inc_pa", "op": "add", "inputs": ["ld_pa", "one_a"]},
        {"id": "st_pa", "op": "st", "inputs": ["inc_pa"], "imm": ptr_a, "space": "spad"},
        {"id": "inc_pb", "op": "add", "inputs": ["ld_pb", "one_b"]},
        {"id": "st_pb", "op": "st", "inputs": ["inc_pb"], "imm": ptr_b, "space": "spad"},
    ]
    pro = list(plan.prologue) + [
        {"id": "mov_a", "op": "mov", "inputs": ["imm"], "imm": a0},
        {"id": "st_pa0", "op": "st", "inputs": ["mov_a"], "imm": ptr_a, "space": "spad"},
        {"id": "mov_b", "op": "mov", "inputs": ["imm"], "imm": b0},
        {"id": "st_pb0", "op": "st", "inputs": ["mov_b"], "imm": ptr_b, "space": "spad"},
    ]
    for _n in body:
        _n["unit"] = 0            # 单 PE：私有 spad 与 HAL 上传都按 tile0
    return LoopPlan(body=body, back_edges=[], carry_addr=carry, trip=plan.trip,
                    prologue=pro, epilogue=list(plan.epilogue), jump=True)


def _base_unary(nid: str, by_id: dict) -> str:
    """沿一元 Q 转换链（shr/shl/mov）找底层节点 id。

    展开后的归约链常在两轮之间夹一层（或多层）缩放，例如
    `add(shr(mul_k,1), shr(acc_{k-1},1))`。识别链时要把这层剥掉，
    否则链会在 Q 变化处断开、尾轮乘法被当成"链外乘法"。
    """
    cur = nid
    seen: set[str] = set()
    while cur in by_id:
        n = by_id[cur]
        if n.get("op") not in ("shr", "shl", "mov"):
            return cur
        ins = [s for s in n.get("inputs", ()) if s in by_id]
        if len(ins) != 1 or cur in seen:
            return cur
        seen.add(cur)
        cur = ins[0]
    return cur


def _all_chains(nodes: list[dict]) -> list[list[dict]]:
    """找出所有「单输入是 add」的累加链，按长度降序返回。"""
    by_id = {n["id"]: n for n in nodes}
    add_ids = {n["id"] for n in nodes if n["op"] == "add"}
    nxt: dict[str, dict] = {}
    roots: list[dict] = []
    def _prev_add(n):
        """链上一条 add：直接输入，或经过任意层 shr/shl/mov（Q 重缩放）后的 add。"""
        for s in n["inputs"]:
            b = _base_unary(s, by_id) if s in by_id else s
            if b in add_ids:
                return b
        return None

    for n in nodes:
        if n["id"] not in add_ids:
            continue
        pv = _prev_add(n)
        if pv is None:
            roots.append(n)
        else:
            nxt[pv] = n
    out = []
    for r in roots:
        ch = [r]
        cur = r["id"]
        seen = {cur}
        while cur in nxt and nxt[cur]["id"] not in seen:
            cur = nxt[cur]["id"]
            seen.add(cur)
            ch.append(by_id[cur])
        if len(ch) >= 2:
            out.append(ch)
    out.sort(key=len, reverse=True)
    return out


def _tail_store(chain_tail: str, by_id: dict, users: dict):
    """从链尾沿一元 Q 转换（shr/shl/mov）找输出写回。

    返回 (地址或 None, 覆盖到的直接 st 节点 id 集合)。有多个不同地址时返回 None。
    """
    seen: set[str] = set()
    stack = [chain_tail]
    addrs: set[int] = set()
    st_ids: set[str] = set()
    while stack:
        cur = stack.pop()
        if cur in seen:
            continue
        seen.add(cur)
        for u in users.get(cur, ()):
            un = by_id[u]
            if un["op"] == "st":
                if un.get("imm") is None or un.get("indirect"):
                    return None, st_ids
                addrs.add(int(un["imm"]))
                st_ids.add(u)
            elif un["op"] in ("shr", "shl", "mov"):
                stack.append(u)
    if len(addrs) != 1:
        return None, st_ids
    return next(iter(addrs)), st_ids


def _ld_operand(nid: str, by_id: dict):
    """定址直接读（非间接、有 imm）的 ld 节点；否则 None。"""
    n = by_id.get(nid)
    if n is None or n["op"] != "ld":
        return None
    if n.get("indirect") or n.get("imm") is None:
        return None
    return n


def _stream_info(addrs: list[int]) -> dict:
    """地址序列 -> 流形态：全相同=inv（循环不变），否则必须严格等差=var。"""
    if len(set(addrs)) == 1:
        return {"form": "inv", "base": int(addrs[0]), "step": 0}
    d = int(addrs[1]) - int(addrs[0])
    if d == 0:
        raise ValueError("地址序列不是等差")
    for k, a in enumerate(addrs):
        if int(a) != int(addrs[0]) + k * d:
            raise ValueError("地址序列不是等差")
    return {"form": "var", "base": int(addrs[0]), "step": d}


def _parse_from_root(s_term: str, s_init: str, kind: str,
                     terms: list, ch: list, by_id: dict, users: dict,
                     scales: dict | None, qmap: dict | None,
                     out_base: int | None, chain_idx: int,
                     prev_wrapped: bool) -> dict:
    """给定链头「累加项 / 初值」划分，解析整条链的规格。"""
    tb0 = _base_unary(s_term, by_id) if s_term in by_id else s_term
    tn0 = by_id.get(tb0)
    if tn0 is None or tn0["op"] != kind:
        raise ValueError("链头累加项形态不符")
    wrapped = prev_wrapped or (s_term != tb0)
    if s_init not in by_id:
        raise ValueError("链头初值不是图内节点")

    term_nodes = [tn0] + [t[2] for t in terms]
    if kind == "mul":
        addrs = []
        for tn in term_nodes:
            if len(tn["inputs"]) != 2:
                raise ValueError("乘数不是二元")
            lds = [_ld_operand(x, by_id) for x in tn["inputs"]]
            if any(x is None for x in lds):
                raise ValueError("乘数不是两条定址 ld")
            addrs.append([int(lds[0]["imm"]), int(lds[1]["imm"])])
        try:
            streams = [_stream_info([a[0] for a in addrs]),
                       _stream_info([a[1] for a in addrs])]
        except ValueError:
            # 乘法可交换：整体换一路操作数顺序再试
            try:
                streams = [_stream_info([a[1] for a in addrs]),
                           _stream_info([a[0] for a in addrs])]
            except ValueError:
                raise ValueError("乘数两路地址都不是等差/不变")
    else:
        lds = [_ld_operand(tn["id"], by_id) for tn in term_nodes]
        if any(x is None for x in lds):
            raise ValueError("累加项不是定址 ld")
        streams = [_stream_info([int(x["imm"]) for x in lds])]

    if scales is not None:
        qs = [qmap.get(tn["id"]) for tn in term_nodes]
        if any(q is None for q in qs) or len(set(qs)) != 1:
            raise ValueError("各轮累加项 Q 不一致：%s" % qs)
        q_prod = int(qs[0])
        out_addr, st_ids = _tail_store(ch[-1]["id"], by_id, users)
        if out_addr is None:
            if out_base is None:
                raise ValueError("找不到链尾的输出写回")
            out_addr = int(out_base) + chain_idx
            st_ids = set()
        q_out = int(scales.get(out_addr, q_prod))
        shift = q_prod - q_out
        q_init = qmap.get(s_init)
        if q_init is None:
            raise ValueError("链头初值 Q 未知")
        init_shift = int(q_init) - q_prod
    else:
        if wrapped:
            raise ValueError("链含 Q 缩放尾轮，需提供 scales 才能归一化")
        q_prod = 0
        shift = 0
        init_shift = 0
        out_addr, st_ids = _tail_store(ch[-1]["id"], by_id, users)
        if out_addr is None:
            if out_base is None:
                raise ValueError("找不到链尾的输出写回")
            out_addr = int(out_base) + chain_idx
            st_ids = set()

    return {
        "trip": len(ch),
        "kind": kind,
        "streams": streams,
        "init_src": s_init,
        "init_shift": init_shift,
        "shift": shift,
        "out_addr": int(out_addr),
        "q_prod": q_prod,
        "term_muls": {tn["id"] for tn in term_nodes} if kind == "mul" else set(),
        "st_ids": set(st_ids),
    }


def _parse_chain(ch: list[dict], chain_idx: int, by_id: dict, users: dict,
                 scales: dict | None, qmap: dict | None,
                 out_base: int | None) -> dict:
    chain_ids = {n["id"] for n in ch}
    if len(ch) < 2:
        raise ValueError("累加链长度不足 2")
    prev_links = []
    terms = []
    for k in range(1, len(ch)):
        n = ch[k]
        prev = None
        term_raw = None
        for s in n["inputs"]:
            b = _base_unary(s, by_id) if s in by_id else s
            if b in chain_ids:
                if prev is not None:
                    raise ValueError("累加节点有多个链上输入")
                prev = (s, b)
            else:
                if term_raw is not None:
                    raise ValueError("累加节点输入不唯一")
                term_raw = s
        if prev is None or term_raw is None:
            raise ValueError("累加节点形态不符")
        if prev[1] != ch[k - 1]["id"]:
            raise ValueError("累加链顺序不连续")
        tb = _base_unary(term_raw, by_id) if term_raw in by_id else term_raw
        tn = by_id.get(tb)
        if tn is None:
            raise ValueError("累加项不是图内节点")
        prev_links.append(prev)
        terms.append((term_raw, tb, tn))

    kind = terms[0][2]["op"]
    if kind not in ("mul", "ld"):
        raise ValueError("累加项形态 %r 不支持" % kind)
    wrapped = False
    for prev, term in zip(prev_links, terms):
        wrapped |= (prev[0] != prev[1]) or (term[0] != term[1])
        if term[2]["op"] != kind:
            raise ValueError("各轮累加项形态不一致")

    root = ch[0]
    if len(root["inputs"]) != 2:
        raise ValueError("链头不是二路 add")
    ok_specs = []
    last_err = None
    for ti in (0, 1):
        try:
            sp = _parse_from_root(root["inputs"][ti],
                                  root["inputs"][1 - ti], kind, terms, ch,
                                  by_id, users, scales, qmap, out_base,
                                  chain_idx, wrapped)
            ok_specs.append(sp)
        except ValueError as e:
            last_err = e
    if not ok_specs:
        raise last_err if last_err is not None else ValueError("累加链形态不符")
    if len(ok_specs) > 1:
        raise ValueError("链头初值与累加项无法区分")
    return ok_specs[0]


def _chain_specs(nodes: list[dict], scales: dict | None = None,
                 out_base: int | None = None) -> list[dict]:
    """解析图中所有累加链 -> 规格列表（流顺序、初值、Q 缩放、输出地址）。"""
    chains = _all_chains(nodes)
    if not chains:
        raise ValueError("没有找到累加链")
    by_id = {n["id"]: n for n in nodes}
    users: dict[str, list[str]] = {}
    for n in nodes:
        for s in n.get("inputs", ()):
            users.setdefault(s, []).append(n["id"])
    qmap = node_q_map(nodes, scales) if scales is not None else None
    specs = []
    for idx, ch in enumerate(chains):
        specs.append(_parse_chain(ch, idx, by_id, users, scales, qmap, out_base))

    # 安全性：图中所有乘法与直接写回都必须被这些链覆盖，防止嵌套/多级归约
    # 只卷回一部分而静默算错（如组内点积再乘组常数）。
    covered_muls: set[str] = set()
    covered_sts: set[str] = set()
    out_addrs: set[int] = set()
    for sp in specs:
        covered_muls |= sp["term_muls"]
        covered_sts |= sp["st_ids"]
        out_addrs.add(sp["out_addr"])
    all_muls = {n["id"] for n in nodes if n["op"] == "mul"}
    left_muls = all_muls - covered_muls
    if left_muls:
        raise ValueError("链外还有 %d 个乘法未覆盖，暂不支持" % len(left_muls))
    all_sts = {n["id"] for n in nodes
               if n["op"] == "st" and n.get("imm") is not None
               and not n.get("indirect")}
    left_sts = all_sts - covered_sts
    if left_sts:
        raise ValueError("还有 %d 个写回未被累加链覆盖，暂不支持" % len(left_sts))
    if len(out_addrs) != len(specs):
        raise ValueError("多条链写回同一输出地址，暂不支持")
    return specs


def _build_chain_plan(specs: list[dict], by_id: dict) -> LoopPlan:
    """按规格生成一个 jump=True 的多链分支循环 LoopPlan（prologue/body/epilogue）。

    迭代体统一用 spad 携带槽 + 指针槽（变址流）+ 直接读（不变流）；指针自增用
    SRC_IMM 立即数操作数，省寄存器以降低多链寄存器压力。
    """
    trip = int(specs[0]["trip"])
    body: list[dict] = []
    pro: list[dict] = []
    epi: list[dict] = []
    seen: set[str] = set()

    def collect(nid: str):
        if nid in seen or nid not in by_id:
            return
        n = by_id[nid]
        if n["op"] == "st":
            raise ValueError("初值子图里有写操作，暂不支持")
        if n["op"] == "ld" and (n.get("loop_idx") or n.get("indirect")):
            raise ValueError("初值子图里有按轮平移/间接读，暂不支持")
        for s in n.get("inputs", ()):
            if s in by_id:
                collect(s)
        seen.add(nid)
        pro.append(dict(n))

    for k, sp in enumerate(specs):
        uid = int(sp.get("uid", k))
        p = "ls%d_" % uid
        # ---- prologue：初值写进携带槽，指针槽置起始地址
        init_src = sp.get("init_src")
        if init_src is None or init_src not in by_id:
            pro.append({"id": p + "z", "op": "mov", "inputs": ["imm"], "imm": 0})
            init_val = p + "z"
        else:
            collect(init_src)
            init_val = init_src
        delta = int(sp.get("init_shift", 0))
        if delta > 0:
            pro.append({"id": p + "is", "op": "shr", "inputs": [init_val], "imm": delta})
            init_val = p + "is"
        elif delta < 0:
            pro.append({"id": p + "is", "op": "shl", "inputs": [init_val], "imm": -delta})
            init_val = p + "is"
        pro.append({"id": p + "c0", "op": "st", "inputs": [init_val],
                    "imm": sp["carry"], "space": "spad"})
        for j, stm in enumerate(sp["streams"]):
            if stm["form"] != "var":
                continue
            pro.append({"id": p + "m%d" % j, "op": "mov", "inputs": ["imm"],
                        "imm": stm["base"]})
            pro.append({"id": p + "p0%d" % j, "op": "st", "inputs": [p + "m%d" % j],
                        "imm": stm["ptr"], "space": "spad"})

        # ---- body：每链读操作数 -> 乘/加 -> 携带槽更新；指针每轮加步长
        terms: list[str] = []
        for j, stm in enumerate(sp["streams"]):
            lv = p + "v%d" % j
            if stm["form"] == "var":
                lp = p + "lp%d" % j
                body.append({"id": lp, "op": "ld", "inputs": [], "imm": stm["ptr"],
                             "space": "spad"})
                body.append({"id": lv, "op": "ld", "inputs": [lp], "indirect": True})
                inc = p + "i%d" % j
                body.append({"id": inc, "op": "add", "inputs": [lp, "imm"],
                             "imm": int(stm["step"])})
                body.append({"id": p + "s%d" % j, "op": "st", "inputs": [inc],
                             "imm": stm["ptr"], "space": "spad"})
            else:
                body.append({"id": lv, "op": "ld", "inputs": [],
                             "imm": int(stm["base"]), "space": "spad"})
            terms.append(lv)
        if sp["kind"] == "mul":
            body.append({"id": p + "mul", "op": "mul",
                         "inputs": [terms[0], terms[1]]})
            term_id = p + "mul"
        else:
            term_id = terms[0]
        body.append({"id": p + "cl", "op": "ld", "inputs": [],
                     "imm": sp["carry"], "space": "spad"})
        body.append({"id": p + "acc", "op": "add", "inputs": [p + "cl", term_id]})
        body.append({"id": p + "cs", "op": "st", "inputs": [p + "acc"],
                     "imm": sp["carry"], "space": "spad"})

        # ---- epilogue：携带值按 Q 差缩放后写回输出
        epi.append({"id": p + "el", "op": "ld", "inputs": [], "imm": sp["carry"],
                    "space": "spad"})
        val = p + "el"
        sh = int(sp.get("shift", 0))
        if sh > 0:
            epi.append({"id": p + "es", "op": "shr", "inputs": [val], "imm": sh})
            val = p + "es"
        elif sh < 0:
            epi.append({"id": p + "es", "op": "shl", "inputs": [val], "imm": -sh})
            val = p + "es"
        epi.append({"id": p + "eo", "op": "st", "inputs": [val],
                    "imm": sp["out_addr"], "space": "spad"})

    for n in body:
        n["unit"] = 0
    return LoopPlan(body=body, back_edges=[], carry_addr=specs[0]["carry"],
                    trip=trip, prologue=pro, epilogue=epi, jump=True)


def reroll_chain_plans(nodes: list[dict], free_slots, out_base: int | None = None,
                       scales: dict | None = None, sched_parts=None):
    """通用多链卷回：每条链一个携带槽 + 每路变址流一个指针槽。

    按 trip 分组：同 trip 的链共用一个分支循环体；若 `sched_parts(plan)` 抛出
    异常（典型是单 PE 寄存器耗尽），把该组二分拆成多个 phase 递归重试。
    返回 list[LoopPlan]，按顺序执行各 phase 的 prologue/body/epilogue。
    """
    specs = _chain_specs(nodes, scales=scales, out_base=out_base)
    slots = [int(a) for a in free_slots]
    cursor = 0

    def take(what: str) -> int:
        nonlocal cursor
        if cursor >= len(slots):
            raise ValueError("空闲 spad 槽不足（分配 %s 时用尽）" % what)
        a = slots[cursor]
        cursor += 1
        return a

    for idx, sp in enumerate(specs):
        sp["uid"] = idx
        sp["carry"] = take("carry%d" % idx)
        for j, stm in enumerate(sp["streams"]):
            if stm["form"] == "var":
                stm["ptr"] = take("ptr%d_%d" % (idx, j))
            else:
                stm["ptr"] = None
    by_id = {n["id"]: n for n in nodes}

    groups: list[tuple[int, list[dict]]] = []
    for sp in specs:
        for g in groups:
            if g[0] == sp["trip"]:
                g[1].append(sp)
                break
        else:
            groups.append((sp["trip"], [sp]))

    plans: list[LoopPlan] = []

    def emit(group: list[dict]):
        plan = _build_chain_plan(group, by_id)
        if sched_parts is not None:
            try:
                sched_parts(plan)
            except Exception:
                if len(group) > 1:
                    mid = len(group) // 2
                    emit(group[:mid])
                    emit(group[mid:])
                    return
                raise
        plans.append(plan)

    for _trip, group in groups:
        emit(group)
    return plans


def reroll_multi(nodes: list[dict], carry_base: int, ptr_base: int,
                 out_base: int, scales: dict | None = None):
    """多累加器归约卷回（兼容旧 API）：每条链一个 spad 携带槽 + 每路指针。

    返回单个 jump=True 的 LoopPlan；要求所有链 trip 相同（不同 trip 用
    reroll_chain_plans 分 phase）。输出地址从链尾的 st 推断，缺失时回退
    out_base + 链序号。
    """
    specs = _chain_specs(nodes, scales=scales, out_base=out_base)
    if len(specs) < 2:
        raise ValueError("reroll_multi: 少于两条累加链")
    trip = specs[0]["trip"]
    if any(sp["trip"] != trip for sp in specs):
        raise ValueError("reroll_multi: 各链 trip 不一致")
    for k, sp in enumerate(specs):
        sp["uid"] = k
        sp["carry"] = carry_base + k
        pi = 0
        for stm in sp["streams"]:
            if stm["form"] == "var":
                stm["ptr"] = ptr_base + 2 * k + pi
                pi += 1
            else:
                stm["ptr"] = None
    by_id = {n["id"]: n for n in nodes}
    return _build_chain_plan(specs, by_id)


def _find_mul(root: str, by_id: dict, depth: int = 4):
    """从 acc 节点的输入子树里找唯一的 mul（允许中间夹 shr/shl 等 Q 转换）。"""
    stack = [root]
    seen = set()
    while stack:
        nid = stack.pop()
        if nid in seen or nid not in by_id:
            continue
        seen.add(nid)
        n = by_id[nid]
        if n["op"] == "mul":
            return n
        if depth <= 0:
            continue
        for s in n.get("inputs", ()):
            stack.append(s)
    return None


def _clone_tap(root: str, tag: str, by_id: dict, h_ld: str, x_ld: str,
               off_id: str):
    """克隆一个 tap 的表达式子树；h 的 ld 保持直接地址，x 的 ld 换成
    [指针+偏移] 的间接读。返回 (新节点列表, 新根 id)。"""
    out: list[dict] = []

    def rec(nid: str) -> str:
        if nid == x_ld:
            nn = {"id": "t%s_x" % tag, "op": "ld", "inputs": [off_id], "indirect": True}
            out.append(nn)
            return nn["id"]
        if nid == h_ld:
            n = by_id[nid]
            nn = {"id": "t%s_h" % tag, "op": "ld", "inputs": [], "imm": n["imm"],
                  "space": "spad"}
            out.append(nn)
            return nn["id"]
        n = by_id[nid]
        ins = [rec(s) if s in by_id else s for s in n["inputs"]]
        nn = dict(n)
        nn["id"] = "t%s_%s" % (tag, nid)
        nn["inputs"] = ins
        out.append(nn)
        return nn["id"]

    return out, rec(root)


def reroll_fir(nodes: list[dict], carry_base: int, ptr_base: int, out_base: int,
               scales: dict | None = None, out_q: int | None = None):
    """FIR（固定系数）卷回：每次迭代 K 个 tap，x 侧按步长 S 前进。

    识别形态：累加链上第 k 个 mul 的 h 地址按 0..K-1 循环重复，
    x 地址是等差（步长 S）。trip = 链长 / K。
    """
    chains = _all_chains(nodes)
    if not chains:
        raise ValueError("reroll_fir: 没有累加链")
    ch = chains[0]
    by_id = {n["id"]: n for n in nodes}
    h_addrs, x_addrs = [], []
    tap_muls: set[str] = set()
    for accn in ch:
        t = None
        for s in accn["inputs"]:
            if by_id.get(s, {}).get("op") == "add":
                continue                      # 链上的前一轮，跳过
            cand = _find_mul(s, by_id)
            if cand is not None:
                t = cand
                break
        if t is None:
            raise ValueError("reroll_fir: 累加节点子树里找不到 mul")
        tap_muls.add(t["id"])
        lds = [by_id[s] for s in t["inputs"]]
        if len(lds) != 2 or any(x["op"] != "ld" for x in lds):
            raise ValueError("reroll_fir: 乘数不是两条 ld")
        h_addrs.append(lds[0]["imm"])
        x_addrs.append(lds[1]["imm"])
    # 安全性：链外还有乘法说明这是「多级/多链」形态（例如组内点积再乘
    # 常数），固定 tap 的 FIR 模型无法复现，宁可拒绝也不能只卷回一部分。
    leftover = {n["id"] for n in nodes if n["op"] == "mul"} - tap_muls
    if leftover:
        raise ValueError("reroll_fir: 链外还有 %d 个乘法，暂不支持" % len(leftover))
    L = len(ch)
    h0 = h_addrs[0]
    K = None
    for cand in range(2, min(9, L) + 1):
        if L % cand:
            continue
        # h 数组不一定从 0 号字开始（前面还有别的输入），按 h0 偏移识别
        if all(h_addrs[i] == h0 + (i % cand) for i in range(L)):
            K = cand
            break
    if K is None:
        raise ValueError("reroll_fir: h 地址不是 h0..h0+K-1 循环")
    S = x_addrs[1] - x_addrs[0]
    if S <= 0 or any(x_addrs[i] != x_addrs[0] + i * S for i in range(L)):
        raise ValueError("reroll_fir: x 地址不是等差")
    trip = L // K
    x0 = x_addrs[0]
    carry = carry_base
    body: list[dict] = [
        {"id": "ld_xp", "op": "ld", "inputs": [], "imm": ptr_base, "space": "spad"},
        {"id": "carry_ld", "op": "ld", "inputs": [], "imm": carry, "space": "spad"},
    ]
    acc_prev = "carry_ld"
    for t in range(K):
        body += [
            {"id": f"coff{t}", "op": "mov", "inputs": ["imm"], "imm": t * S},
            {"id": f"off{t}", "op": "add", "inputs": ["ld_xp", f"coff{t}"]},
        ]
        if scales is not None:
            # loop-invariant Q：不克隆原展开链的位置相关转换，固定
            # h(Qa)*x(Qb) -> 乘积 Q=Qa+Qb，累加保持该 Q。
            body += [
                {"id": f"ldh{t}", "op": "ld", "inputs": [], "imm": h0 + t,
                 "space": "spad"},
                {"id": f"ldx{t}", "op": "ld", "inputs": [f"off{t}"], "indirect": True},
                {"id": f"mul{t}", "op": "mul", "inputs": [f"ldh{t}", f"ldx{t}"]},
                {"id": f"add{t}", "op": "add", "inputs": [acc_prev, f"mul{t}"]},
            ]
            acc_prev = f"add{t}"
            continue
        accn = ch[t]                      # group 0 的第 t 个 tap（含 Q 转换）
        nonadd = None
        for _s in accn["inputs"]:
            if by_id[_s]["op"] == "add":
                continue
            if _find_mul(_s, by_id) is not None:
                nonadd = _s
                break
        if nonadd is None:
            raise ValueError("reroll_fir: tap 子树里找不到 mul")
        mul = _find_mul(nonadd, by_id)
        h_ld, x_ld = mul["inputs"][0], mul["inputs"][1]
        cloned, root2 = _clone_tap(nonadd, str(t), by_id, h_ld, x_ld, f"off{t}")
        body += cloned
        body += [{"id": f"add{t}", "op": "add", "inputs": [acc_prev, root2]}]
        acc_prev = f"add{t}"
    body += [
        {"id": "carry_st", "op": "st", "inputs": [acc_prev], "imm": carry, "space": "spad"},
        {"id": "step", "op": "mov", "inputs": ["imm"], "imm": K * S},
        {"id": "inc_xp", "op": "add", "inputs": ["ld_xp", "step"]},
        {"id": "st_xp", "op": "st", "inputs": ["inc_xp"], "imm": ptr_base, "space": "spad"},
    ]
    pro = [
        {"id": "mov_x0", "op": "mov", "inputs": ["imm"], "imm": x0},
        {"id": "st_x0", "op": "st", "inputs": ["mov_x0"], "imm": ptr_base, "space": "spad"},
        {"id": "zero", "op": "mov", "inputs": ["imm"], "imm": 0},
        {"id": "st_c0", "op": "st", "inputs": ["zero"], "imm": carry, "space": "spad"},
    ]
    if scales is not None and out_q is not None:
        qa = int(scales.get(0, 15))
        qb = int(scales.get(x0, 15))
        sh = qa + qb - int(out_q)
        epi = [{"id": "epi_ld", "op": "ld", "inputs": [], "imm": carry, "space": "spad"}]
        if sh > 0:
            epi.append({"id": "epi_sh", "op": "shr", "inputs": ["epi_ld"], "imm": sh})
            src = "epi_sh"
        elif sh < 0:
            epi.append({"id": "epi_sh", "op": "shl", "inputs": ["epi_ld"], "imm": -sh})
            src = "epi_sh"
        else:
            src = "epi_ld"
        epi.append({"id": "epi_st", "op": "st", "inputs": [src], "imm": out_base,
                    "space": "spad"})
    else:
        epi = [
            {"id": "epi_ld", "op": "ld", "inputs": [], "imm": carry, "space": "spad"},
            {"id": "epi_st", "op": "st", "inputs": ["epi_ld"], "imm": out_base, "space": "spad"},
        ]
    for n in body:
        n["unit"] = 0
    return LoopPlan(body=body, back_edges=[], carry_addr=carry, trip=trip,
                    prologue=pro, epilogue=epi, jump=True)


def node_q_map(nodes: list[dict], scales: dict) -> dict:
    """从叶子（ld 的 spad 地址 scale）向上传播每个节点的定点 Q 指数。

    用于判断一个展开链能否用固定 K-tap 循环体复现：若各轮同位置的 tap Q
    不一致（非周期），说明原编译器的 Q 分配是逐节点贪心的，循环体无法复现。
    """
    by = {n["id"]: n for n in nodes}
    memo: dict[str, int] = {}

    def q(nid: str) -> int:
        if nid in memo:
            return memo[nid]
        n = by[nid]
        op = n["op"]
        if op == "ld":
            v = int(scales.get(n.get("imm"), 15)) if n.get("imm") is not None else 15
        elif op == "mov":
            ins = [s for s in n.get("inputs", ()) if s in by]
            v = q(ins[0]) if ins else 0
        elif op == "mul":
            v = q(n["inputs"][0]) + q(n["inputs"][1])
        elif op in ("add", "sub", "max", "min"):
            v = max(q(n["inputs"][0]), q(n["inputs"][1]))
        elif op == "shr":
            v = q(n["inputs"][0]) - int(n.get("imm") or 0)
        elif op == "shl":
            v = q(n["inputs"][0]) + int(n.get("imm") or 0)
        else:
            v = 15
        memo[nid] = v
        return v

    for n in nodes:
        q(n["id"])
    return memo
