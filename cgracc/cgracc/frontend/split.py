"""图切分：按深度周期插入 spad 中转（st→ld），切断私有寄存器依赖。

GPCP 的每个 PE 只有 8 个寄存器，一条 184 节点的连通链无法只靠寄存器
跨 PE 传递；把中间值落 spad 再读回，才能让不同子树落到不同 PE。
代价是每处切分多 2 拍（st + ld），所以切分周期需要权衡。
"""
from __future__ import annotations

from collections import defaultdict

BASE_SPLIT = 1024


def node_depth(nodes: list[dict]) -> dict[str, int]:
    by_id = {n["id"]: n for n in nodes}
    memo: dict[str, int] = {}

    def d(nid: str) -> int:
        if nid in memo:
            return memo[nid]
        ins = [s for s in by_id[nid]["inputs"] if s in by_id]
        memo[nid] = 1 + max([d(s) for s in ins] or [0])
        return memo[nid]

    for n in nodes:
        d(n["id"])
    return memo


def split_by_depth(nodes: list[dict], period: int, base_addr: int = BASE_SPLIT) -> list[dict]:
    """每 period 层，把该层节点的输出落到 spad，再读回给消费者。"""
    if period <= 0:
        return nodes
    depth = node_depth(nodes)
    consumers = defaultdict(int)
    for n in nodes:
        for s in n["inputs"]:
            consumers[s] += 1

    new_nodes = list(nodes)
    spill: dict[str, str] = {}
    addr = base_addr
    for n in nodes:
        if n["op"] in ("st", "ld"):
            continue
        d = depth[n["id"]]
        if d == 0 or d % period != 0 or consumers[n["id"]] == 0:
            continue
        st_id = "sp_%d" % len(new_nodes)
        new_nodes.append({"id": st_id, "op": "st", "inputs": [n["id"]], "imm": addr})
        ld_id = "ld_%d" % len(new_nodes)
        new_nodes.append({"id": ld_id, "op": "ld", "inputs": [st_id], "imm": addr})
        spill[n["id"]] = ld_id
        addr += 4

    for n in nodes:                    # 只改原节点；新加的 st 读原值
        n["inputs"] = [spill.get(s, s) for s in n["inputs"]]
    return new_nodes
