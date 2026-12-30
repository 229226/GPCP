"""Workload 全局图 IR（SoC 级编译器 S0：全程序数据流 + 内存足迹 + 并发域）。

这一层位于 `DFG` / `Schedule`（单核微码）之上：节点是**算子/阶段**（一个 C 内核、
一个主机阶段），边是**张量依赖**（谁产出、谁消费）；每个算子带 DDR/SPAD 足迹、
执行引擎、并发域与拍数；每个张量带最小布局描述符（CB-03）。

本层只做描述 / 查询 / 校验，**不改变任何生成物**（S0 验收口径）。

来源：
- `manifest.json`（`compile-c --emit-host` 产物）→ `Workload.from_manifest`
- `partition.json`（`compile-c --auto --partition` 产物）→ `Workload.from_partition`
- 整链描述符 JSON（如 `workloads/lte_pdsch_chain.json`）→ `Workload.from_dict` / `load`

用法::

    python -m cgracc workload --spec cgracc/workloads/lte_pdsch_chain.json
    python -m cgracc workload --partition build/partition.json \
        --manifest build/host/manifest.json
    python -m cgracc workload --spec ... --arch gpcp_4x4_tiled \
        --target-path GPCP_RTL/compiler/targets
"""
from __future__ import annotations

import json
from dataclasses import dataclass, field, replace
from pathlib import Path
from typing import Any, Callable, Mapping, Sequence

SCHEMA = 1

#: 布局种类：一维 / 复数交错 / 复数分平面
LAYOUT_KINDS = ("linear", "interleaved", "planar")
#: 张量驻留层级：DDR / SPAD / 常量（常驻）
TENSOR_KINDS = ("ddr", "spad", "const")
#: 算子执行引擎（与 hostgen 的「谁在算」一致）
ENGINES = ("cgra", "cpu", "dma", "engine")


# ---------------------------------------------------------------------------
# 最小布局描述符（CB-03：buffer layout 声明 + 访问矩阵推导）
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class BufferLayout:
    """一个 buffer 在存储里的字排布（最小布局描述符，对应 CB-03）。

    - ``linear``      : ``offset(e) = e * stride``
    - ``interleaved`` : 复数 re/im 交错，``offset(e, c) = e * stride + c``（stride 通常 2）
    - ``planar``      : re/im 分平面，``offset(e, c) = e * stride + c * plane_words``

    ``words`` 是 buffer 总字数（DDR 足迹）；``align_words`` 是起始字对齐。
    """

    kind: str = "linear"
    words: int = 0
    stride: int = 1
    plane_words: int = 0
    align_words: int = 1

    def offset(self, elem: int, comp: int = 0) -> int:
        """第 ``elem`` 个元素的第 ``comp`` 个分量所在字地址（相对 buffer 基址）。"""
        if elem < 0 or comp < 0:
            raise ValueError(f"下标不能为负: elem={elem} comp={comp}")
        if self.kind == "linear":
            return elem * self.stride
        if self.kind == "interleaved":
            return elem * self.stride + comp
        if self.kind == "planar":
            return comp * self.plane_words + elem * self.stride
        raise ValueError(f"未知布局 kind='{self.kind}'（可用：{', '.join(LAYOUT_KINDS)}）")

    def span(self, elems: int, comps: int = 1) -> int:
        """前 ``elems`` 个元素、``comps`` 个分量占用的最高字地址 + 1。"""
        if elems <= 0:
            return 0
        return max(self.offset(elems - 1, c) for c in range(max(comps, 1))) + 1

    def access_matrix(self, elems: int, comps: int = 1) -> tuple[tuple[int, ...], ...]:
        """访问矩阵：行 = 元素、列 = 分量 → 字地址（搬运规划的访问表雏形）。"""
        return tuple(tuple(self.offset(e, c) for c in range(comps)) for e in range(elems))

    def validate(self) -> list[str]:
        issues: list[str] = []
        if self.kind not in LAYOUT_KINDS:
            issues.append(f"layout.kind='{self.kind}' 未知（可用：{', '.join(LAYOUT_KINDS)}）")
        if self.words < 0:
            issues.append(f"layout.words={self.words} 不能为负")
        if self.stride < 1:
            issues.append(f"layout.stride={self.stride} 必须 ≥1")
        if self.plane_words < 0:
            issues.append(f"layout.plane_words={self.plane_words} 不能为负")
        if self.kind == "planar" and self.words > 0 and self.plane_words == 0:
            issues.append("planar 布局要求 plane_words>0（否则两个平面重叠）")
        if self.kind == "interleaved" and self.stride < 2:
            issues.append(f"interleaved 布局要求 stride≥2（re/im 交错），当前 {self.stride}")
        if self.align_words < 1 or (self.align_words & (self.align_words - 1)):
            issues.append(f"layout.align_words={self.align_words} 必须是 2 的幂")
        return issues

    def to_dict(self) -> dict:
        return {"kind": self.kind, "words": self.words, "stride": self.stride,
                "plane_words": self.plane_words, "align_words": self.align_words}

    @classmethod
    def from_dict(cls, d: Mapping[str, Any]) -> "BufferLayout":
        kind = str(d.get("kind", "linear"))
        return cls(kind=kind, words=int(d.get("words", 0)),
                   stride=int(d.get("stride", 2 if kind == "interleaved" else 1)),
                   plane_words=int(d.get("plane_words", 0)),
                   align_words=int(d.get("align_words", 1)))


# ---------------------------------------------------------------------------
# 张量 / 算子
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class Tensor:
    """一个 buffer：谁产出、多大、什么布局、驻留在哪。"""

    id: str
    layout: BufferLayout = field(default_factory=BufferLayout)
    kind: str = "spad"              # ddr | spad | const
    elem_bits: int = 32
    producer: str = ""              # 产出它的算子 id；空 = 外部输入
    note: str = ""

    @property
    def words(self) -> int:
        return self.layout.words

    def to_dict(self) -> dict:
        return {"id": self.id, "kind": self.kind, "elem_bits": self.elem_bits,
                "layout": self.layout.to_dict(), "producer": self.producer,
                "note": self.note}

    @classmethod
    def from_dict(cls, d: Mapping[str, Any]) -> "Tensor":
        if "layout" in d:
            layout = BufferLayout.from_dict(d["layout"])
        else:  # 便捷：只给 words 时按一维顺序布局
            layout = BufferLayout(words=int(d.get("words", 0)))
        return cls(id=str(d["id"]), layout=layout, kind=str(d.get("kind", "spad")),
                   elem_bits=int(d.get("elem_bits", 32)),
                   producer=str(d.get("producer", "")), note=str(d.get("note", "")))


@dataclass(frozen=True)
class OpNode:
    """workload 图上的一个算子/阶段。

    - ``engine``：``cgra``（阵列内核）/ ``cpu``（主机标量）/ ``dma``（搬运）等；
    - ``domain``：并发域。``serial`` = 按依赖序串行；其它名字（如 ``par:config``）
      表示与主链无数据依赖、可与主链并发（仍需满足数据边）；
    - ``cycles`` 是**单次调用**拍数（整段快照则 ``runs=1``）；``total_cycles``
      = ``runs * (cycles + launch_cycles)``；
    - ``io_included``：``cycles`` 是否**已经包含**该算子自身的 DDR↔SPAD 搬运
      （整段 profile 快照为 True；manifest 反填的纯计算内核为 False）；
    - ``after``：显式顺序/控制依赖（数据依赖由张量自动推出，如 host 调用 kernel）；
    - ``ddr_in_words`` / ``ddr_out_words``：该次调用读/写 DDR 的字数；
    - ``spad_words``：该算子在 SPAD 的工作区字数（私有 tile 架构按每 tile 计）；
    - ``cpu_cycles`` / ``cgra_cycles``（S2）：两侧**单次调用**拍数（反事实代价）。
      ``cycles`` 是当前引擎的实测；缺少一侧时由 S2 划分器用 coverage ledger 先验估计。
    """

    id: str
    name: str = ""
    engine: str = "cpu"
    kernel: str = ""                # engine=cgra 时的 C 符号
    domain: str = "serial"
    inputs: tuple[str, ...] = ()
    outputs: tuple[str, ...] = ()
    cycles: float = 0.0
    cpu_cycles: float = 0.0        # S2：CPU 侧单次调用拍数（0=未知）
    cgra_cycles: float = 0.0       # S2：CGRA 侧微码拍数（0=未知）
    launch_async: bool = False     # S3.1：io_included 的 CGRA 算子按异步阵列启动建模
                                   #       （单次内核 run_row_async：CPU 只占 launch 开销）
    runs: int = 1
    launch_cycles: float = 0.0
    io_included: bool = False
    ddr_in_words: int = 0
    ddr_out_words: int = 0
    spad_words: int = 0
    segments: tuple[float, ...] = ()
    features: tuple[str, ...] = ()
    blockers: tuple[str, ...] = ()
    reason: str = ""
    after: tuple[str, ...] = ()
    note: str = ""

    def __post_init__(self) -> None:
        for f in ("inputs", "outputs", "segments", "features", "blockers", "after"):
            object.__setattr__(self, f, tuple(getattr(self, f)))

    def total_cycles(self) -> float:
        return max(self.runs, 1) * (self.cycles + self.launch_cycles)

    def to_dict(self) -> dict:
        return {
            "id": self.id, "name": self.name or self.id, "engine": self.engine,
            "kernel": self.kernel, "domain": self.domain,
            "inputs": list(self.inputs), "outputs": list(self.outputs),
            "cycles": self.cycles, "cpu_cycles": self.cpu_cycles,
            "cgra_cycles": self.cgra_cycles, "launch_async": self.launch_async,
            "runs": self.runs,
            "launch_cycles": self.launch_cycles,
            "io_included": self.io_included,
            "ddr_in_words": self.ddr_in_words, "ddr_out_words": self.ddr_out_words,
            "spad_words": self.spad_words, "segments": list(self.segments),
            "features": list(self.features), "blockers": list(self.blockers),
            "reason": self.reason, "after": list(self.after), "note": self.note,
        }

    @classmethod
    def from_dict(cls, d: Mapping[str, Any]) -> "OpNode":
        oid = str(d["id"])
        return cls(
            id=oid, name=str(d.get("name", oid)), engine=str(d.get("engine", "cpu")),
            kernel=str(d.get("kernel", "")), domain=str(d.get("domain", "serial")),
            inputs=tuple(str(x) for x in d.get("inputs", ())),
            outputs=tuple(str(x) for x in d.get("outputs", ())),
            cycles=float(d.get("cycles", 0.0)),
            cpu_cycles=float(d.get("cpu_cycles", 0.0)),
            cgra_cycles=float(d.get("cgra_cycles", 0.0)),
            launch_async=bool(d.get("launch_async", False)),
            runs=int(d.get("runs", 1)),
            launch_cycles=float(d.get("launch_cycles", 0.0)),
            io_included=bool(d.get("io_included", False)),
            ddr_in_words=int(d.get("ddr_in_words", 0)),
            ddr_out_words=int(d.get("ddr_out_words", 0)),
            spad_words=int(d.get("spad_words", 0)),
            segments=tuple(float(x) for x in d.get("segments", ())),
            features=tuple(str(x) for x in d.get("features", ())),
            blockers=tuple(str(x) for x in d.get("blockers", ())),
            reason=str(d.get("reason", "")),
            after=tuple(str(x) for x in d.get("after", ())),
            note=str(d.get("note", "")),
        )


# ---------------------------------------------------------------------------
# Workload 图
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class Workload:
    """全程序算子图：算子节点 + 张量（含布局/足迹）+ 查询/校验。

    数据边由张量自动推出（``tensor.producer → op.inputs`` 里引用该张量的算子）；
    控制/顺序边来自 ``OpNode.after``。
    """

    name: str
    target: str = ""
    ops: tuple[OpNode, ...] = ()
    tensors: tuple[Tensor, ...] = ()
    schema: int = SCHEMA
    meta: dict[str, Any] = field(default_factory=dict)

    def __post_init__(self) -> None:
        object.__setattr__(self, "ops", tuple(self.ops))
        object.__setattr__(self, "tensors", tuple(self.tensors))

    # -- 索引 -------------------------------------------------------------
    def op(self, oid: str) -> OpNode:
        for o in self.ops:
            if o.id == oid:
                return o
        raise KeyError(f"workload '{self.name}' 里没有算子 '{oid}'")

    def tensor(self, tid: str) -> Tensor:
        for t in self.tensors:
            if t.id == tid:
                return t
        raise KeyError(f"workload '{self.name}' 里没有张量 '{tid}'")

    # -- 图结构 -----------------------------------------------------------
    def data_edges(self) -> list[tuple[str, str, str]]:
        """数据边 ``(tensor_id, producer_op, consumer_op)``。"""
        known = {o.id for o in self.ops}
        consumers: dict[str, list[str]] = {}
        for op in self.ops:
            for tid in op.inputs:
                consumers.setdefault(tid, []).append(op.id)
        out: list[tuple[str, str, str]] = []
        for t in self.tensors:
            if not t.producer or t.producer not in known:
                continue
            for cid in consumers.get(t.id, ()):
                out.append((t.id, t.producer, cid))
        return out

    def predecessors(self) -> dict[str, tuple[str, ...]]:
        """每个算子的前驱（数据边 + after 控制边），保持声明序、去重。"""
        preds: dict[str, list[str]] = {o.id: [] for o in self.ops}
        for op in self.ops:
            for p in op.after:
                if p in preds and p != op.id and p not in preds[op.id]:
                    preds[op.id].append(p)
        for _tid, src, dst in self.data_edges():
            if dst in preds and src != dst and src not in preds[dst]:
                preds[dst].append(src)
        return {k: tuple(v) for k, v in preds.items()}

    def successors(self) -> dict[str, tuple[str, ...]]:
        succ: dict[str, list[str]] = {o.id: [] for o in self.ops}
        for _tid, src, dst in self.data_edges():
            if src in succ and dst not in succ[src]:
                succ[src].append(dst)
        for op in self.ops:
            for a in op.after:
                if a in succ and a != op.id and op.id not in succ[a]:
                    succ[a].append(op.id)
        return {k: tuple(v) for k, v in succ.items()}

    def topo_order(self) -> tuple[str, ...]:
        """拓扑序（同层按声明序，稳定）；有环则抛 ``ValueError``。"""
        preds = self.predecessors()
        succ = self.successors()
        indeg = {o.id: len(preds[o.id]) for o in self.ops}
        ready = [o.id for o in self.ops if indeg[o.id] == 0]
        out: list[str] = []
        pos = 0
        while pos < len(ready):
            nid = ready[pos]
            pos += 1
            out.append(nid)
            for s in succ[nid]:
                indeg[s] -= 1
                if indeg[s] == 0:
                    ready.append(s)
        if len(out) != len(self.ops):
            done = set(out)
            left = [o.id for o in self.ops if o.id not in done]
            raise ValueError(f"workload '{self.name}' 有环（未排序算子：{', '.join(left)}）")
        return tuple(out)

    def levels(self) -> dict[str, int]:
        """依赖层级：无前驱 = 0，随前驱递增。"""
        preds = self.predecessors()
        lv: dict[str, int] = {}
        for nid in self.topo_order():
            lv[nid] = 1 + max((lv[p] for p in preds[nid]), default=-1)
        return lv

    # -- 代价 / 足迹查询 ---------------------------------------------------
    def serial_cycles(self) -> float:
        """全部算子串行执行的总拍数（不做任何重叠，保守上界）。"""
        return sum(o.total_cycles() for o in self.ops)

    def critical_path(self) -> tuple[float, tuple[str, ...]]:
        """关键路径（考虑数据/控制依赖，节点权重 = total_cycles）。"""
        preds = self.predecessors()
        ops = {o.id: o for o in self.ops}
        best: dict[str, float] = {}
        prev: dict[str, str | None] = {}
        for nid in self.topo_order():
            w = ops[nid].total_cycles()
            cands = [(best[p], p) for p in preds[nid]]
            if cands:
                bw, bp = max(cands, key=lambda x: x[0])
                best[nid], prev[nid] = bw + w, bp
            else:
                best[nid], prev[nid] = w, None
        if not best:
            return 0.0, ()
        end = max(best, key=lambda k: best[k])
        path: list[str] = []
        cur: str | None = end
        while cur is not None:
            path.append(cur)
            cur = prev[cur]
        path.reverse()
        return best[end], tuple(path)

    def overlappable_cycles(self) -> float:
        """串行总拍数 − 关键路径：不受依赖约束、可被并发掩盖的拍数。"""
        cp, _ = self.critical_path()
        return self.serial_cycles() - cp

    def domains(self) -> dict[str, tuple[str, ...]]:
        """并发域 → 该域算子 id 列表。"""
        out: dict[str, list[str]] = {}
        for o in self.ops:
            out.setdefault(o.domain, []).append(o.id)
        return {k: tuple(v) for k, v in out.items()}

    def parallel_width(self) -> int:
        """同一依赖层级、同一并行域内的算子数上限（serial 域每层按 1 计）。"""
        lv = self.levels()
        groups: dict[tuple[int, str], int] = {}
        for o in self.ops:
            key = (lv[o.id], o.domain)
            groups[key] = groups.get(key, 0) + 1
        return max((n if dom != "serial" else 1 for (_l, dom), n in groups.items()), default=0)

    def ddr_traffic_words(self) -> int:
        """动态 DDR 流量（算子声明的读/写字数 × runs 之和）。"""
        return sum((o.ddr_in_words + o.ddr_out_words) * max(o.runs, 1) for o in self.ops)

    def io_words(self, kind: str = "ddr") -> tuple[int, int]:
        """外部输入/输出张量的字数（producer 为空 = 输入；无消费者 = 输出）。"""
        consumed = {tid for o in self.ops for tid in o.inputs}
        return (sum(t.words for t in self.tensors
                    if t.kind == kind and not t.producer and t.id in consumed),
                sum(t.words for t in self.tensors
                    if t.kind == kind and t.id not in consumed))

    def const_words(self) -> int:
        """常驻常量张量的字数之和。"""
        return sum(t.words for t in self.tensors if t.kind == "const")

    def peak_spad_words(self) -> int:
        """峰值 SPAD 占用：拓扑序模拟张量生命周期 + 算子声明的 ``spad_words`` 工作区。

        外部输入从一开始存活；张量在其最后一个消费者执行后释放；算子执行期间
        计入其 ``spad_words`` 工作区。
        """
        order = self.topo_order()
        ops = {o.id: o for o in self.ops}
        consumers: dict[str, int] = {}
        for o in self.ops:
            for tid in o.inputs:
                consumers[tid] = consumers.get(tid, 0) + 1
        words: dict[str, int] = {}
        alive: set[str] = set()
        for t in self.tensors:
            if t.kind == "spad":
                words[t.id] = t.words
                if not t.producer and consumers.get(t.id, 0) > 0:
                    alive.add(t.id)

        def live() -> int:
            return sum(words[t] for t in alive)

        peak = live()
        for nid in order:
            op = ops[nid]
            peak = max(peak, live() + op.spad_words)
            for tid in op.inputs:
                if tid in consumers:
                    consumers[tid] -= 1
                    if consumers[tid] == 0:
                        alive.discard(tid)
            for tid in op.outputs:
                if tid in words:
                    alive.add(tid)
            peak = max(peak, live())
        return peak

    # -- 校验 -------------------------------------------------------------
    def validate(self, model: Any = None) -> list[str]:
        """结构/引用/环校验；给 ``model`` 时再校验 SPAD 容量。返回问题列表（空 = OK）。"""
        issues: list[str] = []
        if self.schema != SCHEMA:
            issues.append(f"schema={self.schema}，期望 {SCHEMA}")
        if not self.ops:
            issues.append("workload 没有任何算子")

        op_ids = [o.id for o in self.ops]
        for oid in sorted({i for i in op_ids if op_ids.count(i) > 1}):
            issues.append(f"算子 id 重复: {oid}")
        tids = [t.id for t in self.tensors]
        for tid in sorted({i for i in tids if tids.count(i) > 1}):
            issues.append(f"张量 id 重复: {tid}")

        op_map = {o.id: o for o in self.ops}
        tmap = {t.id: t for t in self.tensors}
        for t in self.tensors:
            for msg in t.layout.validate():
                issues.append(f"张量 {t.id}: {msg}")
            if t.kind not in TENSOR_KINDS:
                issues.append(f"张量 {t.id}: 未知 kind '{t.kind}'（可用：{', '.join(TENSOR_KINDS)}）")
            if t.producer and t.producer not in op_map:
                issues.append(f"张量 {t.id}: producer '{t.producer}' 不存在")

        for o in self.ops:
            if o.engine not in ENGINES:
                issues.append(f"算子 {o.id}: 未知 engine '{o.engine}'（可用：{', '.join(ENGINES)}）")
            if o.runs < 1:
                issues.append(f"算子 {o.id}: runs={o.runs} 必须 ≥1")
            if o.cycles < 0 or o.launch_cycles < 0:
                issues.append(f"算子 {o.id}: 拍数不能为负")
            if min(o.ddr_in_words, o.ddr_out_words, o.spad_words) < 0:
                issues.append(f"算子 {o.id}: 足迹不能为负")
            if not o.domain:
                issues.append(f"算子 {o.id}: domain 不能为空")
            for tid in o.inputs:
                if tid not in tmap:
                    issues.append(f"算子 {o.id}: 输入张量 '{tid}' 不存在")
            for tid in o.outputs:
                if tid not in tmap:
                    issues.append(f"算子 {o.id}: 输出张量 '{tid}' 不存在")
                elif tmap[tid].producer != o.id:
                    issues.append(f"算子 {o.id}: 输出张量 '{tid}' 的 producer="
                                  f"{tmap[tid].producer!r} 不一致")
            for p in o.after:
                if p not in op_map:
                    issues.append(f"算子 {o.id}: after '{p}' 不存在")
                elif p == o.id:
                    issues.append(f"算子 {o.id}: after 不能指向自己")

        if not issues:
            try:
                self.topo_order()
            except ValueError as e:
                issues.append(str(e))

        if model is not None:
            spad = model.store.get("spad")
            if spad is not None:
                cap = (spad.words_per_tile if spad.private
                       else spad.banks * spad.words_per_bank)
                for o in self.ops:
                    if o.spad_words > cap:
                        issues.append(f"算子 {o.id}: spad_words={o.spad_words} "
                                      f"超过目标 SPAD 容量 {cap}")
                if not issues:
                    peak = self.peak_spad_words()
                    if peak > cap:
                        issues.append(f"峰值 SPAD={peak} 超过目标容量 {cap}")
        return issues

    # -- 报告 -------------------------------------------------------------
    def summary(self) -> str:
        try:
            ordered: tuple[str, ...] = self.topo_order()
            cyclic = False
        except ValueError:
            ordered = tuple(o.id for o in self.ops)
            cyclic = True
        ops = [self.op(i) for i in ordered]
        lines = [f"workload {self.name}  target={self.target or '-'}  "
                 f"ops={len(self.ops)}  tensors={len(self.tensors)}"]
        wid = max([len("id")] + [len(o.id) for o in ops])
        wdom = max([len("domain")] + [len(o.domain) for o in ops])
        lines.append(f"  {'id':<{wid}}  {'engine':<6}  {'domain':<{wdom}}  {'cycles':>10}  "
                     f"{'runs':>4}  {'total':>11}  {'ddr in/out':>15}  {'spad':>5}")
        for o in ops:
            lines.append(
                f"  {o.id:<{wid}}  {o.engine:<6}  {o.domain:<{wdom}}  {o.cycles:>10,.0f}  "
                f"{o.runs:>4}  {o.total_cycles():>11,.0f}  "
                f"{o.ddr_in_words:>7,}/{o.ddr_out_words:<7,}  {o.spad_words:>5,}")
        serial = self.serial_cycles()
        if cyclic:
            lines.append(f"  串行总拍数 {serial:,.0f}；关键路径: 不可用（有环）")
        else:
            cp, path = self.critical_path()
            lines.append(f"  串行总拍数 {serial:,.0f}；关键路径 {cp:,.0f} 拍"
                         f"（{len(path)} 算子，可并发掩盖 {serial - cp:,.0f} 拍）")
            if len(path) <= 12:
                lines.append("  关键路径: " + " → ".join(path))
            else:
                lines.append("  关键路径: " + " → ".join(path[:4]) + " → … → "
                             + " → ".join(path[-2:]))
        io_in, io_out = self.io_words("ddr")
        peak = 0 if cyclic else self.peak_spad_words()
        lines.append(f"  DDR 流量 {self.ddr_traffic_words():,} words；"
                     f"外部输入 {io_in:,} / 输出 {io_out:,} words；"
                     f"常量 {self.const_words():,} words；峰值 SPAD {peak:,} words")
        dom_txt = ", ".join(f"{k}={len(v)}" for k, v in self.domains().items())
        width = 0 if cyclic else self.parallel_width()
        lines.append(f"  并发域: {dom_txt}；并行宽度 {width}")
        return "\n".join(lines)

    # -- 序列化 -----------------------------------------------------------
    def to_dict(self) -> dict:
        return {"schema": self.schema, "name": self.name, "target": self.target,
                "meta": dict(self.meta),
                "tensors": [t.to_dict() for t in self.tensors],
                "ops": [o.to_dict() for o in self.ops]}

    @classmethod
    def from_dict(cls, data: Mapping[str, Any], *, name: str | None = None,
                  target: str | None = None) -> "Workload":
        return cls(
            name=str(name or data.get("name") or "workload"),
            target=str(target if target is not None else data.get("target", "")),
            ops=tuple(OpNode.from_dict(o) for o in data.get("ops", ())),
            tensors=tuple(Tensor.from_dict(t) for t in data.get("tensors", ())),
            schema=int(data.get("schema", SCHEMA)),
            meta=dict(data.get("meta", {}) or {}),
        )

    def save(self, path: str | Path) -> None:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(self.to_dict(), ensure_ascii=False, indent=1) + "\n",
                     encoding="utf-8")

    @classmethod
    def load(cls, path: str | Path, **kw: Any) -> "Workload":
        return cls.from_dict(_load_json(path), **kw)

    # -- 从现有产物反填 ----------------------------------------------------
    @classmethod
    def from_manifest(cls, manifest: Any, *, name: str = "manifest",
                      target: str = "", meta: dict[str, Any] | None = None) -> "Workload":
        """从 ``manifest.json`` 反填：每个内核一个 ``cgra`` 算子（无跨核张量边）。

        ``cycles = sum(segments)``；足迹取 ``input_words`` / ``output_words`` /
        ``scalars``（SPAD 动态前缀）。
        """
        entries = _manifest_entries(_load_json(manifest))
        ops = [cls._op_from_manifest(e) for e in entries]
        m = {"source": "manifest", "kernels": len(ops)}
        m.update(meta or {})
        return cls(name=name, target=target, ops=tuple(ops), meta=m)

    @classmethod
    def from_partition(cls, partition: Any, manifest: Any = None, *,
                       name: str = "partition", target: str = "",
                       meta: dict[str, Any] | None = None) -> "Workload":
        """从 ``partition.json``（可叠加 ``manifest.json``）反填。

        - ``kind=kernel`` → ``cgra`` 算子；``kind=host`` → ``cpu`` 算子（带 blocker/reason）；
        - host 的 ``calls`` → 控制边：被调 kernel ``after += (host,)``；
        - 有 manifest 时合并同名内核的拍数/足迹。
        """
        part = _load_json(partition)
        man: dict[str, Mapping[str, Any]] = {}
        if manifest is not None:
            for e in _manifest_entries(_load_json(manifest)):
                man[str(e["name"])] = e
        functions = list(part.get("functions", ()))
        ops: dict[str, OpNode] = {}
        for f in functions:
            fname = str(f["name"])
            if f.get("kind") == "kernel":
                ops[fname] = cls._op_from_manifest(man.get(fname, {}), id=fname,
                                                   fallback_segments=f.get("segments"),
                                                   features=f.get("features"),
                                                   blockers=f.get("blockers"),
                                                   reason=f.get("reason", ""))
            else:
                ops[fname] = OpNode(
                    id=fname, name=fname, engine="cpu",
                    features=tuple(f.get("features", ()) or ()),
                    blockers=tuple(f.get("blockers", ()) or ()),
                    reason=str(f.get("reason", "") or ""), note="host")
        for f in functions:
            if f.get("kind") == "kernel":
                continue
            host = str(f["name"])
            for callee in f.get("calls", ()) or ():
                callee = str(callee)
                if callee in ops and callee != host and host not in ops[callee].after:
                    ops[callee] = replace(ops[callee], after=ops[callee].after + (host,))
        for kname, e in man.items():
            if kname not in ops:
                ops[kname] = cls._op_from_manifest(e, id=kname)
        m = {"source": "partition", "src": part.get("src", ""), "functions": len(functions)}
        m.update(meta or {})
        return cls(name=name, target=target or str(part.get("target", "")),
                   ops=tuple(ops.values()), meta=m)

    @classmethod
    def from_artifacts(cls, *, spec: Any = None, manifest: Any = None,
                       partition: Any = None, name: str | None = None,
                       target: str | None = None) -> "Workload":
        """统一入口：整链描述符优先，否则 manifest/partition 反填。"""
        if spec is not None:
            return cls.from_dict(_load_json(spec), name=name, target=target)
        if partition is not None:
            return cls.from_partition(partition, manifest, name=name or "partition",
                                      target=target or "")
        if manifest is not None:
            return cls.from_manifest(manifest, name=name or "manifest", target=target or "")
        raise ValueError("需要 spec / partition / manifest 之一才能构建 workload")

    @staticmethod
    def _op_from_manifest(e: Mapping[str, Any], *, id: str = "",
                          fallback_segments: Sequence[Any] | None = None,
                          features: Sequence[Any] | None = None,
                          blockers: Sequence[Any] | None = None,
                          reason: str = "") -> OpNode:
        kname = str(e.get("name", id))
        segs = tuple(float(s) for s in (e.get("segments") or fallback_segments or ()))
        iw = _sum_words(e.get("input_words"))
        ow = _sum_words(e.get("output_words"))
        scalars = e.get("scalars") or {}
        return OpNode(
            id=id or kname, name=kname, engine="cgra", kernel=kname,
            cycles=float(sum(segs)), segments=segs,
            ddr_in_words=iw, ddr_out_words=ow,
            spad_words=iw + ow + len(scalars),
            features=tuple(features if features is not None else e.get("features", ()) or ()),
            blockers=tuple(blockers if blockers is not None else e.get("blockers", ()) or ()),
            reason=reason or str(e.get("reason", "") or ""),
        )


# ---------------------------------------------------------------------------
# 小工具
# ---------------------------------------------------------------------------

def _load_json(x: Any) -> Any:
    """接受 dict/list 或文件路径（str / Path）。"""
    if isinstance(x, (str, Path)):
        return json.loads(Path(x).read_text(encoding="utf-8"))
    return x


def _manifest_entries(raw: Any) -> list[Mapping[str, Any]]:
    if isinstance(raw, Mapping):
        return list(raw.get("kernels", ()))
    return list(raw)


def _sum_words(m: Mapping[str, Any] | None) -> int:
    if not m:
        return 0
    return sum(int(v) for v in m.values())
