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
