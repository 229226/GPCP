"""把 lower 合成的 `or` 链重平衡成平衡树（降低关键路径）。

硬件只有 and/xor，`a|b` 在 lower.bit_or 里被合成为

    total = add(a, b)          # 顶多 1 拍
    both  = and(a, b)          # 与 total 并行
    y     = sub(total, both)   # 1 拍

也就是一个「三元组」。LLVM 的 reassociate 会把长 `or` 归约（判决位内核里是
64 个 `w` 位拼 64 位判决字）线性化成**左深链**：`((w0|w1)|w2)|w3…`，落到
DFG 上就是 31 层串行三元组。实测该链是段 2 的关键路径（161 拍 / 304 拍总
拍数），而整段的理论下限只有 46 拍。

`|` 满足结合律，本模块把**同一个最大 or 链**里的三元组拆成叶子重建成平衡
树：链深 31 层 → 5 层（×2 拍/层）。语义完全不变（每层还是 `a+b-(a&b)`），
只改依赖形状。

判据（全部必需，缺一不退）：
  * 形态是 `sub(add(p,q), and(p,q))` —— 正是 bit_or 的唯一合成式；
  * `add`/`and` 两个中间值都只有一个消费者（就是那个 `sub`），
    否则它们还被别的路径用，重排会改变共享结构；
  * 链上父子关系只认「上一个三元组的 sub 输出是本三元组 add 的唯一操作数」，
    单消费者才连，多消费者一律当叶子（宁可不重排，也不能把 DAG 拆错）。
"""
from __future__ import annotations

import os as _os
from collections import defaultdict


def _triple(by: dict, users: dict, nid: str):
    """`nid` 是 bit_or 三元组的 sub 时返回 (p, q, add_id, and_id)。"""
    n = by.get(nid)
    if n is None or n["op"] != "sub" or len(n["inputs"]) != 2:
        return None
    a1, a2 = n["inputs"]
    t, m = by.get(a1), by.get(a2)
    if t is None or m is None:
        return None
    if t["op"] != "add" or m["op"] != "and":
        return None
    if len(t["inputs"]) != 2 or sorted(t["inputs"]) != sorted(m["inputs"]):
        return None
    if users.get(a1) != [nid] or users.get(a2) != [nid]:
        return None
    return (t["inputs"][0], t["inputs"][1], a1, a2)


def rebalance_or_chains(nodes: list[dict]) -> list[dict]:
    """把左深 or 链重建成平衡树；返回新的节点列表（拓扑序不变）。"""
    by = {n["id"]: n for n in nodes}
    users: dict[str, list[str]] = defaultdict(list)
    for n in nodes:
        for s in n["inputs"]:
            if s in by:
                users[s].append(n["id"])

    tri: dict[str, tuple] = {}
    for n in nodes:
        if n["op"] != "sub":
            continue
        t = _triple(by, users, n["id"])
        if t is not None:
            tri[n["id"]] = t

    if len(tri) < 3:
        return nodes

    # 父子关系：x（三元组输出）只被本三元组的 add/and 读 → 同一棵 or 树。
    # 注意一个值必然被父层的 add 和 and **各读一次**（`a+b` 与 `a&b`），
    # 所以「单消费者」要放宽成「消费者集合 ⊆ {add, and}」。
    child: dict[str, list[str]] = defaultdict(list)
    parent: dict[str, str] = {}
    for nid, (p, q, add_id, and_id) in tri.items():
        allow = {add_id, and_id}
        for x in (p, q):
            if x in tri and set(users.get(x, ())) <= allow:
                child[nid].append(x)
                parent[x] = nid

    roots = [nid for nid in tri if nid not in parent]
    if not roots:
        return nodes

    removed: set[str] = set()
    out: list[dict] = list(nodes)
    fresh = [0]

    def leaves_of(nid: str) -> list[str]:
        """按原顺序展开成叶子（叶子可能被多处共享，不去重也不复制）。"""
        p, q, add_id, and_id = tri[nid]
        removed.update((nid, add_id, and_id))
        res: list[str] = []
        for x in (p, q):
            res.extend(leaves_of(x) if x in child.get(nid, ()) else [x])
        return res

    def build(ids: list[str], reuse: str | None = None) -> str:
        """把叶子列表搭成平衡树；reuse 给定时就地改写那个旧节点当树根。"""
        if len(ids) == 1:
            return ids[0]
        mid = len(ids) // 2
        left, right = build(ids[:mid]), build(ids[mid:])
        k = fresh[0]
        fresh[0] += 1
        a = "orb%d_add" % k
        m = "orb%d_and" % k
        out.append({"id": a, "op": "add", "inputs": [left, right]})
        out.append({"id": m, "op": "and", "inputs": [left, right]})
        if reuse is not None:
            old = by[reuse]
            old["op"], old["inputs"] = "sub", [a, m]
            return reuse
        s = "orb%d_sub" % k
        out.append({"id": s, "op": "sub", "inputs": [a, m]})
        return s

    for root in roots:
        group = []
        stack = [root]
        while stack:
            cur = stack.pop()
            group.append(cur)
            stack.extend(child.get(cur, ()))
        if len(group) < 2:          # 单层 or 无需重排
            continue
        leaves = leaves_of(root)
        removed.discard(root)       # 树根沿用旧节点（就地改写），不能当死节点删掉
        build(leaves, reuse=root)

    # 拓扑序：原有的顺序对剩余节点仍然有效（新节点只依赖更早的叶子或
    # 刚刚追加的节点），被替换掉的三元组节点必须删掉，否则会成为死节点
    # 被调度器当成真实算子发射。
    return [n for n in out if n["id"] not in removed]


def rebalance_add_chains(nodes: list[dict], marked) -> list[dict]:
    """把「位不重叠的 or 折成的 add」链重平衡成平衡树。

    `lower.bit_or` 把 `a|b`（a、b 的位互不重叠）直接降成一条 `add`：节点数
    3→1、算子链也短了 2/3。但 LLVM 的 reassociate 同样会把 `w0+w1+…+w63`
    线性化成左深链，段的关键路径反而变成 31 层。整数加在 32 位字上按模 2^32
    结合，重排语义完全不变，所以这里只对 `marked`（确实是 or 折出来的 add）
    的链做重排，不去动别处（例如 FFT 累加树）已经调好的形状。

    marked: 由 lower 记录的节点 id 集合（Lang.bitadd）。
    """
    marked = set(marked or ())
    if not marked:
        return nodes
    by = {n["id"]: n for n in nodes}
    users: dict[str, list[str]] = defaultdict(list)
    for n in nodes:
        for s in n["inputs"]:
            if s in by:
                users[s].append(n["id"])

    chain = {nid for nid in marked
             if nid in by and by[nid]["op"] == "add"
             and len(by[nid]["inputs"]) == 2}
    if len(chain) < 3:
        return nodes

    child: dict[str, list[str]] = defaultdict(list)
    parent: dict[str, str] = {}
    for nid in chain:
        for x in by[nid]["inputs"]:
            if x in chain and set(users.get(x, ())) <= {nid}:
                child[nid].append(x)
                parent[x] = nid
    roots = [n["id"] for n in nodes if n["id"] in chain and n["id"] not in parent]
    if not roots:
        return nodes

    removed: set[str] = set()
    fresh_list: list[dict] = []
    # 组内宽度：前 GROUP 个叶子用顺序累加（宽度 1），往上一层层平衡合并。
    # 全平衡树在归约底部会同时压住 32 个活跃值，8 个私有寄存器的 PE 直接爆
    # （GROUP=2/3 实测分段失败）；顺序累加的组把宽度压到 leaves/GROUP，
    # 深度只多 GROUP-1 拍。判决位内核实测 GROUP=4/6 都是 167 拍，GROUP=8
    # 是 173、GROUP=16 又回到寄存器耗尽——4 是拐点。
    GROUP = max(2, int(_os.environ.get("CGRA_ADDBAL_GROUP", "4")))

    def leaves_of(nid: str) -> list[str]:
        removed.add(nid)
        res: list[str] = []
        for x in by[nid]["inputs"]:
            res.extend(leaves_of(x) if x in child.get(nid, ()) else [x])
        return res

    def _add(l: str, r: str) -> str:
        nid = "adb%d" % len(fresh_list)
        fresh_list.append({"id": nid, "op": "add", "inputs": [l, r]})
        return nid

    def build(ids: list[str]) -> str:
        if len(ids) == 1:
            return ids[0]
        if len(ids) <= GROUP:
            cur = ids[0]
            for x in ids[1:]:
                cur = _add(cur, x)
            return cur
        mid = len(ids) // 2
        return _add(build(ids[:mid]), build(ids[mid:]))

    for root in roots:
        group = []
        stack = [root]
        while stack:
            cur = stack.pop()
            group.append(cur)
            stack.extend(child.get(cur, ()))
        if len(group) < 2:
            continue
        leaves = leaves_of(root)
        removed.discard(root)
        top = build(leaves)
        old = by[root]
        src = next((n for n in fresh_list if n["id"] == top), None)
        if src is not None:               # 树根是新建节点：就地改写旧根，省一个节点
            old["op"], old["inputs"] = "add", list(src["inputs"])
            fresh_list.remove(src)
        else:                             # 只剩一个叶子（不会发生），保守成 mov
            old["op"], old["inputs"] = "mov", [top]
    out = list(nodes) + fresh_list
    return [n for n in out if n["id"] not in removed]
