"""S3：全 SoC 任务图调度（kernel 级软件流水 + 多引擎并发/重叠 + 事件/屏障）。

在 S0 `Workload`、S1 `MemPlan`（分块/页/双缓冲）与 S2 `PartitionPlan`（引擎选择）之上，
把整条链展开成**资源受限任务图**并给出时序；只规划/预测，不改生成物。

- **任务**：`load`（DDR→SPAD 块）、`store`（SPAD→DDR 块）、`cgra`（阵列内核，含无搬运
  的 `io_included` 阶段）、`cpu`（主机算子）、`dma`（engine=dma 的搬运算子）。
- **资源**：`array`（CGRA 阵列 1 个）、`cpu`（主机核 1 个）、`dma`（DMA 引擎
  `dma_channels` 个，默认 1）。任务可占用多个资源：同步搬运/同步内核占 `cpu` 整个时长。
- **能力（target 相关，默认取自 target `model.yaml`，`Caps.from_model`）**：
  - `array_async`（`time_model.async_launch`，tiled=true）：阵列可非阻塞启动
    （`run_row_async` + `array_wait`）→ CPU 只占 `cgra_launch_cyc`，其后可与阵列/DMA 重叠；
    false 时 CGRA 内核占 CPU 直到完成；
  - `dma_upload_async` / `dma_download_async`（`move.engines.dma.*`，tiled=false/true）：
    异步 DMA 只占 CPU `dma_issue_cyc`（发起），同步 DMA 占 CPU 整个搬运；
  - `dma.overlap_compute=false` 表示目标不支持搬运∥计算并发 → 全部按同步（能力关闭）。
- **依赖（事件/屏障）**：张量数据流（`op_done:<op>`）、`after` 控制边、同页复用
  （`page_free:<page>`，双缓冲 ping-pong 的页互斥；单页算子共享 0 号窗）、op 内块序列
  （`load:...:i` / `store:...:i`）、compute 等待本 op 全部输入装载事件。
- **调度算法**：事件驱动 list scheduling。维护「就绪任务堆」（键 = 当前可行开工时间，
  同刻按任务创建序=拓扑序），`start = max(前置任务 end, 所占整资源空闲, cpu 空闲)`；
  之后整资源保留到 `start+dur`，`cpu` 只保留到 `start+cpu_hold`（异步启动只占
  launch/issue）。与 `memplan.pipelined_cycles`（保守 2 级模型）相比，本调度同时刻画
  多级流水、store 与下一算子 compute 重叠、CPU 算子与阵列/DMA 并发等。

输出 `SchedPlan`：任务表（start/end/资源/页/等待与置位事件）、makespan、串行基准
（任务时长之和 = 无重叠口径）、`overlap_saved`、资源忙碌率/利用率、关键路径、与
`MemPlan` 的 `serial_cycles`/`pipelined_cycles` 对照、issues。
"""
from __future__ import annotations

import heapq
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Mapping, Sequence

from .ir.workload import OpNode, Workload
from .memplan import MemPlan, _resolve_geometry, plan_workload
from .xfer import DEFAULT_COST, XferCost, plan_bulk

# S1.4 KernelLaunchCost.call_overhead_cyc：一次 run_row 除微码外的 CPU 侧开销
DEFAULT_CGRA_LAUNCH_CYC = 117.0
# 异步 DMA 的 CPU 侧发起开销（约 3 次 MMIO 写 + start 确认；target 可用 issue_cycles 覆盖）
DEFAULT_DMA_ISSUE_CYC = 24.0

_EPS = 1e-9


@dataclass(frozen=True)
class Caps:
    """S3 调度能力开关（默认全关 = 同步串行；由 target `model.yaml` 填充）。"""

    array_async: bool = False
    dma_upload_async: bool = False
    dma_download_async: bool = False
    dma_channels: int = 1
    cgra_launch_cyc: float = DEFAULT_CGRA_LAUNCH_CYC
    dma_issue_cyc: float = DEFAULT_DMA_ISSUE_CYC

    @classmethod
    def from_model(cls, model: Any = None, **overrides: Any) -> "Caps":
        kw: dict[str, Any] = {}
        if model is not None:
            t = getattr(model, "time", None)
            if t is not None:
                kw["array_async"] = bool(getattr(t, "async_launch", False))
            dma = (getattr(model, "move", None) or {}).get("dma")
            if dma is not None:
                kw["dma_upload_async"] = bool(getattr(dma, "upload_async", False))
                kw["dma_download_async"] = bool(getattr(dma, "download_async", False))
                ic = getattr(dma, "issue_cycles", 0.0) or 0.0
                if ic > 0:
                    kw["dma_issue_cyc"] = float(ic)
                if not bool(getattr(dma, "overlap_compute", True)):
                    # 目标声明搬运不能与计算并发 → 全部按同步
                    kw["array_async"] = False
                    kw["dma_upload_async"] = False
                    kw["dma_download_async"] = False
        for k, v in overrides.items():
            if v is not None:
                kw[k] = v
        return cls(**kw)

    @property
    def serial_only(self) -> bool:
        return not (self.array_async or self.dma_upload_async
                    or self.dma_download_async)

    def to_dict(self) -> dict:
        return {"array_async": self.array_async,
                "dma_upload_async": self.dma_upload_async,
                "dma_download_async": self.dma_download_async,
                "dma_channels": self.dma_channels,
                "cgra_launch_cyc": self.cgra_launch_cyc,
                "dma_issue_cyc": self.dma_issue_cyc}

    def summary(self) -> str:
        return (f"array_async={int(self.array_async)} "
                f"upload_async={int(self.dma_upload_async)} "
                f"download_async={int(self.dma_download_async)} "
                f"dma_ch={self.dma_channels} "
                f"launch={self.cgra_launch_cyc:.0f} issue={self.dma_issue_cyc:.0f}")


@dataclass(frozen=True)
class SchedTask:
    """调度后的一个任务（时间与资源已定）。"""

    id: str
    kind: str                      # load | store | cgra | cpu | dma
    op: str
    resource: str                  # array | cpu | dma
    dur: float
    start: float
    end: float
    page: int | None = None
    tensor: str = ""
    chunk: int = -1
    words: int = 0
    move: int = -1                 # memplan.moves 下标（load/store）
    cpu_hold: float = 0.0          # 占用 CPU 的时长（异步启动只占 launch/issue）
    launch_async: bool = False     # 调度按异步发起（CPU 只占 cpu_hold）
    waits: tuple[str, ...] = ()    # 开工前必须已完成的事件
    signals: tuple[str, ...] = ()  # 完成后置位的事件

    def to_dict(self) -> dict:
        return {"id": self.id, "kind": self.kind, "op": self.op,
                "resource": self.resource, "dur": self.dur,
                "start": self.start, "end": self.end, "page": self.page,
                "tensor": self.tensor, "chunk": self.chunk, "words": self.words,
                "move": self.move, "cpu_hold": self.cpu_hold,
                "launch_async": self.launch_async,
                "waits": list(self.waits), "signals": list(self.signals)}


@dataclass(frozen=True)
class SchedPlan:
    """全 SoC 任务图调度结果。"""

    workload: str
    target: str
    caps: dict
    tasks: tuple[SchedTask, ...]
    makespan: float
    serial_cycles: float           # Σ 任务时长（无重叠基准）
    overlap_saved: float           # serial_cycles − makespan
    critical_path_cycles: float
    critical_path: tuple[str, ...]
    resource_busy: dict
    utilization: dict
    memplan_serial: float | None = None
    memplan_pipelined: float | None = None
    issues: tuple[str, ...] = ()

    @property
    def n_tasks(self) -> int:
        return len(self.tasks)

    def by_kind(self) -> dict[str, float]:
        out: dict[str, float] = {}
        for t in self.tasks:
            out[t.kind] = out.get(t.kind, 0.0) + t.dur
        return out

    def to_dict(self) -> dict:
        return {
            "workload": self.workload, "target": self.target,
            "caps": dict(self.caps),
            "tasks": [t.to_dict() for t in self.tasks],
            "totals": {
                "makespan": self.makespan, "serial_cycles": self.serial_cycles,
                "overlap_saved": self.overlap_saved,
                "critical_path_cycles": self.critical_path_cycles,
                "critical_path": list(self.critical_path),
                "resource_busy": dict(self.resource_busy),
                "utilization": dict(self.utilization),
                "memplan_serial": self.memplan_serial,
                "memplan_pipelined": self.memplan_pipelined,
            },
            "issues": list(self.issues),
        }

    def save(self, path: str | Path) -> None:
        import json
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(self.to_dict(), ensure_ascii=False, indent=1) + "\n",
                     encoding="utf-8")

    def summary(self) -> str:
        c = self.caps
        lines = [f"sched {self.workload}  target={self.target or '-'}  "
                 f"caps[{self._caps_str(c)}]"]
        pct = (100.0 * self.overlap_saved / self.serial_cycles) if self.serial_cycles else 0.0
        k = self.by_kind()
        kb = " ".join(f"{n}={k[n]:,.0f}" for n in sorted(k))
        lines.append(f"  makespan {self.makespan:,.0f} 拍；串行基准 {self.serial_cycles:,.0f}"
                     f"（{kb}）；重叠省 {self.overlap_saved:,.0f}（{pct:.1f}%）")
        if self.memplan_serial is not None:
            lines.append(f"  对照 MemPlan：serial={self.memplan_serial:,.0f}  "
                         f"pipelined={self.memplan_pipelined:,.0f}  "
                         f"（本调度 − serial "
                         f"{self.memplan_serial - self.makespan:+,.0f}，"
                         f"− pipelined "
                         f"{self.memplan_pipelined - self.makespan:+,.0f}）")
        busy = self.resource_busy
        ut = self.utilization
        parts = [f"{r} {busy.get(r, 0.0):,.0f} ({100.0 * ut.get(r, 0.0):.1f}%)"
                 for r in ("array", "cpu", "dma") if r in busy]
        lines.append("  资源忙/利用率：" + "  ".join(parts))
        lines.append(f"  关键路径 {self.critical_path_cycles:,.0f} 拍"
                     f"（{len(self.critical_path)} 任务）："
                     + " → ".join(self.critical_path[:12])
                     + (" …" if len(self.critical_path) > 12 else ""))
        if self.tasks:
            w = max(len("wait") if False else min(
                40, max(len(", ".join(t.waits)) for t in self.tasks) or 2), 4)
            lines.append(f"    {'task':<28} {'res':<5} {'pg':<2} {'start':>9} "
                         f"{'end':>9} {'dur':>8}  waits")
            for t in self.tasks:
                pg = "-" if t.page is None else str(t.page)
                ws = ",".join(t.waits)
                lines.append(f"    {t.id:<28} {t.resource:<5} {pg:<2} "
                             f"{t.start:>9,.0f} {t.end:>9,.0f} {t.dur:>8,.0f}  {ws}")
        lines.append("  issues: " + ("OK" if not self.issues else "；".join(self.issues)))
        return "\n".join(lines)

    @staticmethod
    def _caps_str(c: Mapping[str, Any]) -> str:
        return (f"array_async={int(c.get('array_async', 0))} "
                f"upload_async={int(c.get('dma_upload_async', 0))} "
                f"download_async={int(c.get('dma_download_async', 0))} "
                f"dma_ch={c.get('dma_channels', 1)}")


# ---------------------------------------------------------------------------
# 任务图构建 + list scheduling
# ---------------------------------------------------------------------------

def _chunk_cycles(words: int, xdir: str, beat_bits: int, max_burst_beats: int,
                  cost: XferCost) -> float:
    return plan_bulk(words, xdir, beat_bits=beat_bits,
                     max_burst_beats=max_burst_beats, cost=cost).pred_cycles


def _engine_dur(op: OpNode, engine: str) -> float:
    """算子在该引擎上的时长（单次调用拍数 × runs）。"""
    runs = max(int(op.runs), 1)
    if engine == op.engine:
        return op.total_cycles()
    if engine == "cpu" and op.cpu_cycles > 0:
        return runs * op.cpu_cycles
    if engine == "cgra" and op.cgra_cycles > 0:
        return runs * (op.cgra_cycles + op.launch_cycles)
    return op.total_cycles()


def plan_schedule(wl: Workload, model: Any = None, *, memplan: MemPlan | None = None,
                  engines: Mapping[str, str] | None = None,
                  caps: Caps | None = None,
                  array_async: bool | None = None,
                  dma_upload_async: bool | None = None,
                  dma_download_async: bool | None = None,
                  dma_channels: int | None = None,
                  cgra_launch_cyc: float | None = None,
                  dma_issue_cyc: float | None = None,
                  cost: XferCost = DEFAULT_COST,
                  pipeline: bool = True) -> SchedPlan:
    """在 `Workload` 上做全 SoC 任务图调度（返回 `SchedPlan`）。

    `memplan` 缺省时先按 `model` 做 `plan_workload`；`engines` 可覆盖每算子的目标引擎
    （来自 S2 `PartitionPlan.engine_out`，缺 `cpu_cycles/cgra_cycles` 时沿用原时长）。
    能力开关缺省取自 target `model.yaml`（`Caps.from_model`）。
    """
    if memplan is None:
        memplan = plan_workload(wl, model, cost=cost, pipeline=pipeline)
    spad_words, tiles, beat_bits, max_burst_beats = _resolve_geometry(
        model, memplan.spad_per_tile, memplan.tiles,
        memplan.beat_bits, memplan.max_burst_beats)
    over = dict(array_async=array_async, dma_upload_async=dma_upload_async,
                dma_download_async=dma_download_async, dma_channels=dma_channels,
                cgra_launch_cyc=cgra_launch_cyc, dma_issue_cyc=dma_issue_cyc)
    if caps is not None:
        c = caps
    else:
        c = Caps.from_model(model, **{k: v for k, v in over.items() if v is not None})

    order = wl.topo_order()
    index = {oid: i for i, oid in enumerate(order)}
    ops = [wl.op(oid) for oid in order]
    same_engines = all((engines or {}).get(o.id, o.engine) == o.engine for o in ops)
    tmap = {t.id: t for t in wl.tensors}
    slot_of = {s.op: s for s in memplan.slots}
    moves_by_op: dict[str, list[int]] = {}
    for mi, m in enumerate(memplan.moves):
        moves_by_op.setdefault(m.op, []).append(mi)

    issues: list[str] = []
    recs: list[dict] = []
    ev_signals: dict[str, list[int]] = {}
    page_owner: dict[int, tuple[int, str]] = {}   # page -> (上一个用页算子末任务号, 算子 id)

    def add(kind: str, op: str, resource: str, dur: float, *, waits=(),
            signals=(), page=None, tensor="", chunk=-1, words=0, move=-1,
            cpu_hold=0.0, launch_async=False, tid: str = "") -> int:
        i = len(recs)
        recs.append({"id": tid or f"{kind}:{op}", "kind": kind, "op": op,
                     "resource": resource, "dur": float(dur),
                     "waits": tuple(waits), "signals": list(signals),
                     "page": page, "tensor": tensor, "chunk": chunk,
                     "words": int(words), "move": int(move),
                     "cpu_hold": float(cpu_hold), "launch_async": bool(launch_async)})
        for ev in signals:
            ev_signals.setdefault(ev, []).append(i)
        return i

    def mark_last(i: int, events: Sequence[str]) -> None:
        for ev in events:
            recs[i]["signals"].append(ev)
            ev_signals.setdefault(ev, []).append(i)

    for op in ops:
        engine = (engines or {}).get(op.id, op.engine)
        dur_op = _engine_dur(op, engine)
        runs = max(int(op.runs), 1)
        m_all = moves_by_op.get(op.id, [])
        m_in = [mi for mi in m_all if memplan.moves[mi].direction == "load"]
        m_out = [mi for mi in m_all if memplan.moves[mi].direction == "store"]
        ctrl_w = [f"op_done:{a}" for a in op.after if a in index]

        if engine == "cgra" and not op.io_included and (m_in or m_out):
            slot = slot_of.get(op.id)
            page = slot.page if (slot is not None and slot.page is not None) else 0
            prev = page_owner.get(page)

            load_events: list[str] = []
            loaded: set[str] = set()
            first = True
            for mi in m_in:
                mv = memplan.moves[mi]
                loaded.add(mv.tensor)
                prev_ev: str | None = None
                for ci, cw in enumerate(mv.chunks):
                    dur = _chunk_cycles(cw, "gather", beat_bits, max_burst_beats, cost)
                    ev = f"load:{op.id}:{mv.tensor}:{ci}"
                    waits: list[str] = []
                    if ci == 0:
                        prod = tmap[mv.tensor].producer if mv.tensor in tmap else ""
                        if prod:
                            waits.append(f"op_done:{prod}")
                        if first:
                            waits.extend(ctrl_w)
                            if prev is not None:
                                waits.append(f"page_free:{page}:{prev[1]}")
                    elif prev_ev is not None:
                        waits.append(prev_ev)
                    add("load", op.id, "dma", dur, waits=waits, signals=[ev],
                        page=page, tensor=mv.tensor, chunk=ci, words=cw, move=mi,
                        cpu_hold=(dur if not c.dma_upload_async else c.dma_issue_cyc),
                        launch_async=c.dma_upload_async,
                        tid=f"load:{op.id}:{mv.tensor}:{ci}")
                    prev_ev = ev
                    first = False
                    load_events.append(ev)

            extra_w: list[str] = []
            for tid_ in op.inputs:
                t = tmap.get(tid_)
                if t is not None and t.producer and tid_ not in loaded:
                    extra_w.append(f"op_done:{t.producer}")
            if not m_in:
                extra_w.extend(ctrl_w)
            # 去重保序
            c_waits: list[str] = []
            for w_ev in load_events + extra_w:
                if w_ev not in c_waits:
                    c_waits.append(w_ev)
            async_launch = bool(c.array_async)
            cpu_hold = min(c.cgra_launch_cyc * runs if async_launch else dur_op, dur_op)
            ck = add("cgra", op.id, "array", dur_op, waits=c_waits,
                     signals=[f"compute:{op.id}"], page=page,
                     words=op.spad_words, cpu_hold=cpu_hold,
                     launch_async=async_launch, tid=f"cgra:{op.id}")

            last_idx = ck
            store_n = 0
            for mi in m_out:
                mv = memplan.moves[mi]
                prev_ev = None
                for ci, cw in enumerate(mv.chunks):
                    dur = _chunk_cycles(cw, "scatter", beat_bits, max_burst_beats, cost)
                    ev = f"store:{op.id}:{mv.tensor}:{ci}"
                    waits = [f"compute:{op.id}"]
                    if prev_ev is not None:
                        waits.append(prev_ev)
                    i = add("store", op.id, "dma", dur, waits=waits, signals=[ev],
                            page=page, tensor=mv.tensor, chunk=ci, words=cw, move=mi,
                            cpu_hold=(c.dma_issue_cyc if c.dma_download_async else dur),
                            launch_async=c.dma_download_async,
                            tid=f"store:{op.id}:{mv.tensor}:{ci}")
                    prev_ev = ev
                    last_idx = i
                    store_n += 1
            tail = [f"op_done:{op.id}", f"page_free:{page}:{op.id}"]
            mark_last(last_idx, tail)
            page_owner[page] = (last_idx, op.id)
            if store_n == 0 and m_out:
                pass
            continue

        # 无搬运任务（io_included 阶段 / cpu / dma 算子）：单任务
        if engine == "cgra":
            kind, resource = "cgra", "array"
            # 只有显式标了 launch_async 的 io_included 内核才按异步启动建模
            # （否则按实测口径同步占满：阶段快照拍数已包含自身等待）
            launch_async = bool(c.array_async and op.launch_async)
            cpu_hold = min(c.cgra_launch_cyc * runs if launch_async else dur_op, dur_op)
        elif engine == "dma":
            kind, resource, launch_async = "dma", "dma", False
            cpu_hold = dur_op
        else:
            kind, resource, launch_async = "cpu", "cpu", False
            cpu_hold = dur_op
        waits = []
        for tid_ in op.inputs:
            t = tmap.get(tid_)
            if t is not None and t.producer and t.producer in index:
                waits.append(f"op_done:{t.producer}")
        for a in op.after:
            if a in index:
                waits.append(f"op_done:{a}")
        waits = list(dict.fromkeys(waits))
        add(kind, op.id, resource, dur_op, waits=waits,
            signals=[f"compute:{op.id}", f"op_done:{op.id}"],
            page=None, cpu_hold=cpu_hold, launch_async=launch_async,
            tid=f"{kind}:{op.id}")

    # ---- 依赖解析（事件 → 前置任务）----
    n = len(recs)
    preds: list[set[int]] = [set() for _ in range(n)]
    for i, r in enumerate(recs):
        for ev in r["waits"]:
            srcs = ev_signals.get(ev)
            if not srcs:
                issues.append(f"任务 {r['id']} 等待未知事件 {ev}")
                continue
            for s in srcs:
                if s < i:
                    preds[i].add(s)
                elif s > i:
                    issues.append(f"任务 {r['id']} 等待后置任务 {recs[s]['id']} 的事件 {ev}")

    # ---- list scheduling（可行开工时间最小优先，同刻按拓扑序）----
    succ: list[list[int]] = [[] for _ in range(n)]
    indeg = [0] * n
    for i in range(n):
        for p in preds[i]:
            succ[p].append(i)
            indeg[i] += 1
    ready_end = [0.0] * n
    remaining = list(indeg)
    free = {"array": 0.0, "cpu": 0.0}
    ch = max(int(c.dma_channels), 1)
    dma_free = [0.0] * ch
    starts = [0.0] * n
    ends = [0.0] * n

    def feasible(i: int) -> float:
        r = recs[i]
        st = ready_end[i]
        if r["cpu_hold"] > 0:
            st = max(st, free["cpu"])
        if r["resource"] == "array":
            st = max(st, free["array"])
        elif r["resource"] == "dma":
            st = max(st, min(dma_free))
        return st

    heap: list[tuple[float, int]] = []
    for i in range(n):
        if remaining[i] == 0:
            heapq.heappush(heap, (ready_end[i], i))
    scheduled = [False] * n
    done = 0
    while heap:
        key, i = heapq.heappop(heap)
        if scheduled[i]:
            continue
        st = feasible(i)
        if st > key + _EPS:
            heapq.heappush(heap, (st, i))
            continue
        r = recs[i]
        starts[i] = st
        ends[i] = st + r["dur"]
        if r["cpu_hold"] > 0:
            free["cpu"] = st + r["cpu_hold"]
        if r["resource"] == "array":
            free["array"] = ends[i]
        elif r["resource"] == "dma":
            k = min(range(ch), key=lambda j: dma_free[j])
            dma_free[k] = ends[i]
        scheduled[i] = True
        done += 1
        for s in succ[i]:
            remaining[s] -= 1
            ready_end[s] = max(ready_end[s], ends[i])
            if remaining[s] == 0:
                heapq.heappush(heap, (ready_end[s], s))
    if done != n:
        issues.append(f"调度未完成 {done}/{n}（任务图有环？）")

    tasks = tuple(
        SchedTask(id=r["id"], kind=r["kind"], op=r["op"], resource=r["resource"],
                  dur=r["dur"], start=starts[i], end=ends[i], page=r["page"],
                  tensor=r["tensor"], chunk=r["chunk"], words=r["words"],
                  move=r["move"], cpu_hold=r["cpu_hold"],
                  launch_async=r["launch_async"], waits=r["waits"],
                  signals=tuple(r["signals"]))
        for i, r in enumerate(recs))

    makespan = max(ends, default=0.0)
    serial = sum(r["dur"] for r in recs)

    busy = {"array": 0.0, "cpu": 0.0, "dma": 0.0}
    for t in tasks:
        busy[t.resource] = busy.get(t.resource, 0.0) + t.dur
        busy["cpu"] += t.cpu_hold if t.resource != "cpu" else 0.0
    # 注：cpu 的忙拍 = 全部任务的 cpu_hold（含 cpu 任务自身 dur）
    util = {k: (v / makespan if makespan > 0 else 0.0) for k, v in busy.items()}

    # 关键路径（任务时长最长链）
    cp = [0.0] * n
    prev = [-1] * n
    for i in sorted(range(n), key=lambda x: ends[x]):
        best = 0.0
        bp = -1
        for p in preds[i]:
            if cp[p] > best:
                best, bp = cp[p], p
        cp[i] = best + recs[i]["dur"]
        prev[i] = bp
    if n:
        end_i = max(range(n), key=lambda x: cp[x])
        path: list[str] = []
        k = end_i
        while k >= 0:
            path.append(recs[k]["id"])
            k = prev[k]
        path.reverse()
        cp_cycles = cp[end_i]
    else:
        path, cp_cycles = [], 0.0

    return SchedPlan(
        workload=wl.name, target=wl.target, caps=c.to_dict(), tasks=tasks,
        makespan=makespan, serial_cycles=serial, overlap_saved=serial - makespan,
        critical_path_cycles=cp_cycles, critical_path=tuple(path),
        resource_busy=busy, utilization=util,
        memplan_serial=memplan.serial_cycles if same_engines else None,
        memplan_pipelined=memplan.pipelined_cycles if same_engines else None,
        issues=tuple(issues))


def validate_schedule(plan: SchedPlan) -> list[str]:
    """校验调度不变量：资源互斥、依赖先于使用、事件有生产者。"""
    msgs: list[str] = []
    tasks = plan.tasks
    by_res: dict[str, list[SchedTask]] = {}
    for t in tasks:
        if t.dur < 0 or t.start < -_EPS or abs((t.start + t.dur) - t.end) > 1e-6:
            msgs.append(f"{t.id}: 非法区间 [{t.start}, {t.end}] dur={t.dur}")
        by_res.setdefault(t.resource, []).append(t)
        if t.resource == "cpu" and abs(t.cpu_hold - t.dur) > 1e-6:
            msgs.append(f"{t.id}: cpu 任务 cpu_hold={t.cpu_hold} 应等于 dur")
    for res, lst in by_res.items():
        lst2 = sorted(lst, key=lambda x: (x.start, x.id))
        if res == "cpu":
            # CPU 占用区间为 [start, start+cpu_hold]（任意任务的 cpu_hold）
            iv = []
            for t in tasks:
                if t.cpu_hold > 0:
                    iv.append((t.start, t.start + t.cpu_hold, t.id))
            iv.sort()
            for a, b in zip(iv, iv[1:]):
                if b[0] < a[1] - 1e-6:
                    msgs.append(f"cpu 重叠：{a[2]} [{a[0]:.0f},{a[1]:.0f}] "
                                f"与 {b[2]} [{b[0]:.0f},{b[1]:.0f}]")
            continue
        if res == "dma" and int(plan.caps.get("dma_channels", 1)) > 1:
            continue                    # 多通道：允许重叠（容量检查省略）
        for a, b in zip(lst2, lst2[1:]):
            if b.start < a.end - 1e-6:
                msgs.append(f"{res} 重叠：{a.id} [{a.start:.0f},{a.end:.0f}] "
                            f"与 {b.id} [{b.start:.0f},{b.end:.0f}]")
    # 事件：等待的任务必须晚于所有置位任务
    sig_end: dict[str, list[tuple[float, str]]] = {}
    for t in tasks:
        for ev in t.signals:
            sig_end.setdefault(ev, []).append((t.end, t.id))
    for t in tasks:
        for ev in t.waits:
            srcs = sig_end.get(ev)
            if not srcs:
                msgs.append(f"{t.id}: 等待事件 {ev} 无生产任务")
                continue
            for e, sid in srcs:
                if t.start < e - 1e-6:
                    msgs.append(f"{t.id} 在 {sid} 完成前开始（事件 {ev}："
                                f"{t.start:.0f} < {e:.0f}）")
    return msgs
