"""DFG：架构无关的数据流图。

节点 = 一次算子求值；边 = 值依赖（输入可以是另一个节点的 id，或寄存器名 / 常量）。

循环用 `back_edges` 表达：`BackEdge(src, dst, distance)` 表示"第 i 次迭代的
dst 读第 i-distance 次迭代的 src"。回边**不**参与前向拓扑排序，因此 DFG 本身
仍然是 DAG；它只影响 modulo 调度的 RecMII 与合法性检查（R7）。

这一层不允许出现任何物理地址、bank、拍号——那些属于 Schedule。
"""
from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path


@dataclass(frozen=True)
class Node:
    id: str
    op: str
    inputs: tuple[str, ...] = ()
    imm: int | None = None            # 立即数（LD/ST 的地址、移位的位数）
    dst: str | None = None            # 期望写回的位置：rN / acc / link；None = 由调度器分配
    space: str | None = None          # 逻辑存储空间名（架构无关，物理地址由调度器决定）
    unit: int | None = None           # 钉到指定 PE；私有 SPAD 下地址属于该 tile，必须钉
    loop_idx: bool = False            # ld/st 地址随硬件循环迭代号平移（仅 ld/st 有意义）
    indirect: bool = False            # ld/st 地址来自操作数寄存器（ISA imm[13]=1）
    link_hop: bool = False            # link-only 路由的跨 PE 逐跳 mov（时序必须精确）

    @property
    def indirect_mem(self) -> bool:
        """地址来自操作数的 ld/st：显式标记，或中转后只剩原始形状（无 imm）。"""
        return bool(self.indirect) or _shaped_indirect(self.op, self.inputs, self.imm)

    def to_dict(self) -> dict:
        d = {"id": self.id, "op": self.op, "inputs": list(self.inputs)}
        if self.imm is not None:
            d["imm"] = self.imm
        if self.dst is not None:
            d["dst"] = self.dst
        if self.space is not None:
            d["space"] = self.space
        if self.unit is not None:
            d["unit"] = self.unit
        if self.loop_idx and self.op in ("ld", "st"):
            d["loop_idx"] = True
        if self.indirect and self.op in ("ld", "st"):
            d["indirect"] = True
        if self.link_hop:
            d["link_hop"] = True
        return d


def _shaped_indirect(op: str, inputs: tuple, imm) -> bool:
    """无立即数地址的 ld(st) 只能是间接访问：ld=(addr)、st=(val, addr)。"""
    if imm is not None:
        return False
    return ((op == "ld" and len(inputs) == 1)
            or (op == "st" and len(inputs) == 2))


@dataclass(frozen=True)
class BackEdge:
    src: str                          # 生产者的节点 id
    dst: str                          # 消费者的节点 id
    distance: int = 1                 # 迭代距离 d：dst 在第 i 次迭代读 src 的第 i-d 次


@dataclass(frozen=True)
class DFG:
    name: str
    nodes: tuple[Node, ...] = field(default_factory=tuple)
    back_edges: tuple[BackEdge, ...] = field(default_factory=tuple)
    jump: bool = False            # True = 分支循环：最后一行 jmp 回 0
    trip_count: int = 1               # 循环迭代次数（非循环 kernel = 1）

    @classmethod
    def from_dict(cls, raw: dict) -> "DFG":
        nodes = tuple(
            Node(
                id=str(n["id"]),
                op=str(n["op"]),
                inputs=tuple(n.get("inputs", ())),
                imm=n.get("imm"),
                dst=n.get("dst"),
                space=n.get("space"),
                loop_idx=bool(n.get("loop_idx", False)) and str(n["op"]) in ("ld", "st"),
                # 切段/路由的中间表示只搬 inputs/imm，会丢掉 indirect 键；
                # 间接 ld/st 的判别形状（无立即数地址）是等价的，因此兜底推导。
                indirect=bool(n.get("indirect", False)) or _shaped_indirect(
                    str(n["op"]), tuple(n.get("inputs", ())), n.get("imm")),
                link_hop=bool(n.get("link_hop", False)),
            )
            for n in raw["nodes"]
        )
        ids = [n.id for n in nodes]
        if len(ids) != len(set(ids)):
            raise ValueError(f"DFG '{raw['name']}' 有重复节点 id")
        back = tuple(
            BackEdge(str(e["src"]), str(e["dst"]), int(e.get("distance", 1)))
            for e in raw.get("back_edges", ())
        )
        for e in back:
            if e.distance < 1:
                raise ValueError(f"回边 {e.src}->{e.dst} 的 distance 必须 ≥ 1")
            if e.src not in ids or e.dst not in ids:
                raise ValueError(f"回边 {e.src}->{e.dst} 引用了不存在的节点")
        return cls(name=str(raw["name"]), nodes=nodes, back_edges=back,
                   trip_count=int(raw.get("trip_count", 1)))

    def node(self, nid: str) -> Node:
        for n in self.nodes:
            if n.id == nid:
                return n
        raise KeyError(f"DFG 里没有节点 '{nid}'")

    def back_edge_pairs(self) -> set[tuple[str, str]]:
        """(src, dst) 集合：这些输入不是前向边。"""
        return {(e.src, e.dst) for e in self.back_edges}

    def forward_edges(self) -> dict[str, list[str]]:
        ids = {n.id for n in self.nodes}
        back = self.back_edge_pairs()
        succ: dict[str, list[str]] = {n.id: [] for n in self.nodes}
        for n in self.nodes:
            for src in n.inputs:
                if src in ids and (src, n.id) not in back:
                    succ[src].append(n.id)
        return succ

    def components(self, skip_src: set[str] | None = None) -> dict[str, str]:
        """按节点间依赖（含回边）做连通分量：私有寄存器堆的机器上，
        同一分量的节点必须落在同一个执行单元。

        skip_src：这些生产者的边是**存储依赖**（st→ld），不是寄存器依赖，
        不参与分量合并 —— 否则 spad 中转无法把长链切开。
        """
        ids = {n.id for n in self.nodes}
        parent = {n: n for n in ids}

        def find(x: str) -> str:
            while parent[x] != x:
                parent[x] = parent[parent[x]]
                x = parent[x]
            return x

        for n in self.nodes:
            for src in n.inputs:
                if src not in ids:
                    continue
                if skip_src and src in skip_src:
                    continue
                ra, rb = find(src), find(n.id)
                if ra != rb:
                    parent[rb] = ra
        return {n: find(n) for n in ids}

    def topo_order(self) -> list[Node]:
        succ = self.forward_edges()
        indeg = {n.id: 0 for n in self.nodes}
        for src, outs in succ.items():
            for s in outs:
                indeg[s] += 1
        ready = [nid for nid, d in indeg.items() if d == 0]
        by_id = {n.id: n for n in self.nodes}
        out: list[Node] = []
        while ready:
            nid = ready.pop(0)
            out.append(by_id[nid])
            for s in succ[nid]:
                indeg[s] -= 1
                if indeg[s] == 0:
                    ready.append(s)
        if len(out) != len(self.nodes):
            raise ValueError(f"DFG '{self.name}' 的前向边有环（循环请用 back_edges）")
        return out


def load_dfg(path: str | Path) -> DFG:
    return DFG.from_dict(json.loads(Path(path).read_text(encoding="utf-8")))
