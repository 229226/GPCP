"""S1：全程序内存与搬运规划（DDR 生命周期分配 + SPAD 分块 staging + 搬运代价 + 双缓冲预取）。

在 S0 `Workload` 全局图之上做**全程序**（而非单核）的内存/搬运编排；只规划/预测，
**不改生成物**。

1. **buffer 生命周期与 DDR 放置**：按拓扑序给每个张量存活区间 ``[first, last]``
   （闭区间）；``const`` 张量钉在常驻区（从 ``ddr_base`` 起，不复用），``ddr`` 张量在
   动态区按区间复用做首次适应（first-fit）分配，输出 arena 峰值、无复用总量与复用节省。
2. **SPAD 分块 staging（tiling）**：``cgra`` 算子的 SPAD 工作区是 ``spad_words``/tile，
   单次可驻留的数据量 ``chunk = min(spad_words × tiles, dma_max_words)`` 字；每个跨
   DDR↔SPAD 的张量按该上限切块（块长按拍对齐），块内用 `xfer.plan_bulk` 在
   burst / single 间选更便宜的，累加预测拍数；``const`` 张量常驻、不计搬运。
3. **双缓冲 / 预取**：``2 × spad_words ≤ 每 tile 容量`` 时可分到 ping-pong 两页（交替
   page 0/1）；``pipeline=True`` 时按拓扑序线性化，用保守的 2 级流水模型（当前算子计算
   ‖ 下一算子输入预取）给 ``pipelined_cycles`` 与重叠节省；写回不建模重叠。
   ``io_included=True`` 的算子（阶段拍数本身已含 I/O 的整段快照）不叠加搬运、不建模
   重叠，其模型搬运只作对照预算。

几何参数（SPAD 容量 / tiles / DMA 拍宽与突发上限）一律来自 target 的 ``model.yaml``；
没有 model 时必须显式传入——编译器不内置任何芯片参数。
"""
from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
from typing import Any, Mapping

from .ir.workload import OpNode, Workload
from .xfer import DEFAULT_COST, XferCost, plan_bulk

DMA_MAX_WORDS = 1024        # 与 hostgen.DMA_MAX_WORDS 一致：单笔 DMA_LEN 上限


def _align_up(n: int, a: int) -> int:
    a = max(int(a), 1)
    return (n + a - 1) // a * a


def split_chunks(words: int, cap: int, align: int = 2) -> tuple[int, ...]:
    """把 ``words`` 字切成每块 ≤ ``cap``、块长按 ``align`` 对齐的连续块。

    块数 = ceil(words / cap)；块长取 ``align_up(ceil(words/块数), align)``
    （受 cap 约束），最后一块可短。返回各块字数（和 = words）。
    """
    if words <= 0:
        return ()
    cap = max(int(cap), 1)
    n = (words + cap - 1) // cap
    cw = _align_up((words + n - 1) // n, align)
    if cw > cap:
        cw = cap - cap % align if cap >= align else cap
    chunks: list[int] = []
    rem = words
    while rem > cw:
        chunks.append(cw)
        rem -= cw
    chunks.append(rem)
    return tuple(chunks)


# ---------------------------------------------------------------------------
# 规划结果的数据结构
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class Alloc:
    """一个张量在 DDR 的放置（字偏移相对 ``ddr_base``）。"""

    tensor: str
    space: str                  # "const"（常驻区）| "ddr"（动态区）
    addr: int
    words: int
    first: int                  # 首次存活（拓扑序下标，闭区间）
    last: int                   # 最后存活

    def to_dict(self) -> dict:
        return {"tensor": self.tensor, "space": self.space, "addr": self.addr,
                "words": self.words, "first": self.first, "last": self.last}


@dataclass(frozen=True)
class Move:
    """一个算子对一个张量的 DDR↔SPAD 搬运计划（含 tiling 分块与 burst/single 选择）。"""

    op: str
    tensor: str
    direction: str              # "load"（DDR→SPAD）| "store"（SPAD→DDR）
    words: int
    chunks: tuple[int, ...]     # 各块字数（和 = words）
    beats: int                  # 8B 拍总数（逐块向上取整后求和）
    mode: str                   # burst | single | mixed | none
    burst_beats: int            # 每笔 burst 的最大 beats
    n_burst: int
    n_single: int
    pred_cycles: float
    page: int | None = None     # 所属双缓冲页号（无则 None）

    @property
    def n_chunks(self) -> int:
        return len(self.chunks)

    def to_dict(self) -> dict:
        return {"op": self.op, "tensor": self.tensor, "direction": self.direction,
                "words": self.words, "chunks": list(self.chunks), "beats": self.beats,
                "mode": self.mode, "burst_beats": self.burst_beats,
                "n_burst": self.n_burst, "n_single": self.n_single,
                "pred_cycles": self.pred_cycles, "page": self.page}


@dataclass(frozen=True)
class OpSlot:
    """一个算子在 SPAD 的槽位与模型搬运预算（``load/store_cycles`` 恒给出，作对照）。"""

    op: str
    engine: str
    cycles: float
    io_included: bool
    spad_words: int             # 每 tile 工作区字数
    pages: int                  # 1 或 2（双缓冲 ping-pong）
    page: int | None            # pages=2 时的页号 0/1
    load_cycles: float
    store_cycles: float

    def to_dict(self) -> dict:
        return {"op": self.op, "engine": self.engine, "cycles": self.cycles,
                "io_included": self.io_included, "spad_words": self.spad_words,
                "pages": self.pages, "page": self.page,
                "load_cycles": self.load_cycles, "store_cycles": self.store_cycles}


@dataclass(frozen=True)
class MemPlan:
    """全程序内存/搬运规划结果（见模块 docstring）。"""

    workload: str
    target: str
    spad_per_tile: int
    tiles: int
    beat_bits: int
    max_burst_beats: int
    pipeline: bool
    allocs: tuple[Alloc, ...]
    moves: tuple[Move, ...]
    slots: tuple[OpSlot, ...]
    ddr_total_words: int        # DDR arena 峰值（const 区 + 动态区复用后的峰值）
    ddr_sum_words: int          # 不复用时的张量总量（对照）
    const_words: int            # const 常驻区总字数
    spad_peak_per_tile: int     # 每 tile SPAD 峰值（spad_words × pages）
    stage_cycles: float         # Σ 阶段拍数（workload 声明）
    move_cycles: float          # Σ 模型搬运（含 io_included 的对照预算）
    modeled_extra_cycles: float  # 叠加进串行的模型搬运（仅 io_included=False 的算子）
    serial_cycles: float        # stage + modeled_extra
    pipelined_cycles: float     # 双缓冲预取重叠后的预测
    overlap_saved: float        # serial − pipelined
    issues: tuple[str, ...] = ()

    def to_dict(self) -> dict:
        return {
            "workload": self.workload, "target": self.target,
            "geometry": {"spad_per_tile": self.spad_per_tile, "tiles": self.tiles,
                         "beat_bits": self.beat_bits,
                         "max_burst_beats": self.max_burst_beats},
            "pipeline": self.pipeline,
            "allocs": [a.to_dict() for a in self.allocs],
            "moves": [m.to_dict() for m in self.moves],
            "slots": [s.to_dict() for s in self.slots],
            "totals": {"ddr_total_words": self.ddr_total_words,
                       "ddr_sum_words": self.ddr_sum_words,
                       "const_words": self.const_words,
                       "spad_peak_per_tile": self.spad_peak_per_tile,
                       "stage_cycles": self.stage_cycles,
                       "move_cycles": self.move_cycles,
                       "modeled_extra_cycles": self.modeled_extra_cycles,
                       "serial_cycles": self.serial_cycles,
                       "pipelined_cycles": self.pipelined_cycles,
                       "overlap_saved": self.overlap_saved},
            "issues": list(self.issues),
        }

    def save(self, path: str | Path) -> None:
        import json
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(self.to_dict(), ensure_ascii=False, indent=1) + "\n",
                     encoding="utf-8")

    def summary(self) -> str:
        lines = [f"memplan {self.workload}  target={self.target or '-'}  "
                 f"spad={self.spad_per_tile}/tile×{self.tiles}  "
                 f"dma={self.beat_bits}bit×{self.max_burst_beats}beats"]
        if self.allocs:
            w = max([len("tensor")] + [len(a.tensor) for a in self.allocs])
            lines.append("  DDR 分配（const 钉在常驻区；动态区按存活区间复用）")
            lines.append(f"    {'tensor':<{w}}  {'space':<5}  {'addr':>8}  "
                         f"{'words':>8}  live")
            for a in self.allocs:
                lines.append(f"    {a.tensor:<{w}}  {a.space:<5}  {a.addr:>8,}  "
                             f"{a.words:>8,}  [{a.first},{a.last}]")
        else:
            lines.append("  DDR 分配: （workload 无张量，跳过）")
        lines.append("  SPAD / 算子（chunk=min(spad_words×tiles, dma_max)；pages=双缓冲页数）")
        wop = max([len("op")] + [len(s.op) for s in self.slots]) if self.slots else 2
        lines.append(f"    {'op':<{wop}}  {'engine':<5}  {'spad/t':>6}  {'pages':>6}  "
                     f"{'load':>9}  {'store':>9}  {'stage':>10}  io含")
        for s in self.slots:
            pg = str(s.pages) + (f"(p{s.page})" if s.page is not None else "")
            lines.append(f"    {s.op:<{wop}}  {s.engine:<5}  {s.spad_words:>6,}  {pg:>6}  "
                         f"{s.load_cycles:>9,.0f}  {s.store_cycles:>9,.0f}  "
                         f"{s.cycles:>10,.0f}  {'yes' if s.io_included else 'no'}")
        if self.moves:
            wm = max([len("tensor")] + [len(m.tensor) for m in self.moves])
            wmo = max([len("op")] + [len(m.op) for m in self.moves])
            lines.append("  搬运计划（XferCost: burst=base+beat×beats / single=beats×single）")
            lines.append(f"    {'op':<{wmo}}  {'tensor':<{wm}}  {'dir':<5}  {'words':>7}  "
                         f"{'chunks':>6}  {'beats':>6}  {'mode':<5}  {'bursts':>6}  {'pred':>9}")
            for m in self.moves:
                lines.append(f"    {m.op:<{wmo}}  {m.tensor:<{wm}}  {m.direction:<5}  "
                             f"{m.words:>7,}  {m.n_chunks:>6}  {m.beats:>6,}  {m.mode:<5}  "
                             f"{m.n_burst:>6,}  {m.pred_cycles:>9,.0f}")
        if self.modeled_extra_cycles == 0 and self.move_cycles > 0:
            note = "io 已含 → 不叠加"
        elif self.modeled_extra_cycles == self.move_cycles:
            note = "全部叠加"
        else:
            note = "部分叠加"
        lines.append(f"  汇总：阶段 {self.stage_cycles:,.0f} 拍；模型搬运 {self.move_cycles:,.0f} 拍"
                     f"（叠加 {self.modeled_extra_cycles:,.0f}，{note}）；"
                     f"串行 {self.serial_cycles:,.0f}；流水 {self.pipelined_cycles:,.0f}"
                     f"（预取重叠 {self.overlap_saved:,.0f}）")
        dyn = self.ddr_total_words - self.const_words
        lines.append(f"  峰值：DDR {self.ddr_total_words:,} words（const {self.const_words:,}"
                     f" + 动态 {dyn:,}；无复用 {self.ddr_sum_words:,}，"
                     f"复用省 {self.ddr_sum_words - self.ddr_total_words:,}）；"
                     f"SPAD {self.spad_peak_per_tile:,}/{self.spad_per_tile:,} 每 tile")
        lines.append("  issues: " + ("OK" if not self.issues else "；".join(self.issues)))
        return "\n".join(lines)


# ---------------------------------------------------------------------------
# 规划主入口
# ---------------------------------------------------------------------------

def _resolve_geometry(model: Any, spad_words: int | None, tiles: int | None,
                      beat_bits: int | None, max_burst_beats: int | None
                      ) -> tuple[int, int, int, int]:
    if model is not None:
        spad = model.store.get("spad")
        if spad is not None:
            if spad_words is None:
                spad_words = (spad.words_per_tile if spad.private
                              else spad.banks * spad.words_per_bank)
            if tiles is None:
                tiles = spad.tiles if spad.private else 1
        dma = model.move.get("dma") or next(iter(model.move.values()), None)
        if dma is not None:
            if beat_bits is None:
                beat_bits = dma.beat_bits
            if max_burst_beats is None:
                max_burst_beats = dma.max_burst_beats
    missing = [n for n, v in (("spad_words", spad_words), ("tiles", tiles),
                              ("beat_bits", beat_bits),
                              ("max_burst_beats", max_burst_beats)) if v is None]
    if missing:
        raise ValueError("缺少目标几何参数 %s：需要 model（target 插件）或显式传入"
                         % "、".join(missing))
    spad_words, tiles = int(spad_words), int(tiles)
    beat_bits, max_burst_beats = int(beat_bits), int(max_burst_beats)
    if (spad_words <= 0 or tiles <= 0 or beat_bits < 32 or beat_bits % 32
            or max_burst_beats <= 0):
        raise ValueError(f"非法目标几何: spad_words={spad_words} tiles={tiles} "
                         f"beat_bits={beat_bits} max_burst_beats={max_burst_beats}")
    return spad_words, tiles, beat_bits, max_burst_beats


def plan_workload(wl: Workload, model: Any = None, *,
                  cost: XferCost = DEFAULT_COST,
                  spad_words: int | None = None,
                  tiles: int | None = None,
                  beat_bits: int | None = None,
                  max_burst_beats: int | None = None,
                  dma_max_words: int = DMA_MAX_WORDS,
                  pipeline: bool = True,
                  ddr_capacity_words: int | None = None,
                  ddr_base: int = 0) -> MemPlan:
    """在 `Workload` 图上做全程序内存/搬运规划（返回值见 `MemPlan`）。

    ``model`` 给出目标几何（SPAD 容量/tiles、DMA 拍宽/突发上限）；没有 model 时必须显式
    传入 ``spad_words/tiles/beat_bits/max_burst_beats``。``io_included`` 的算子不叠加搬运。
    """
    spad_words, tiles, beat_bits, max_burst_beats = _resolve_geometry(
        model, spad_words, tiles, beat_bits, max_burst_beats)
    wpb = beat_bits // 32
    issues: list[str] = []

    order = wl.topo_order()
    index = {oid: i for i, oid in enumerate(order)}
    ops = [wl.op(oid) for oid in order]
    tmap = {t.id: t for t in wl.tensors}

    # ---- 1) 张量存活区间 [first, last]（拓扑序下标，闭区间）----
    consumers: dict[str, list[int]] = {}
    for i, op in enumerate(ops):
        for tid in op.inputs:
            consumers.setdefault(tid, []).append(i)
    life: dict[str, tuple[int, int]] = {}
    for t in wl.tensors:
        cidx = consumers.get(t.id, [])
        pidx = index.get(t.producer) if t.producer else None
        if pidx is None and not cidx:
            first, last = 0, 0
        else:
            first = pidx if pidx is not None else min(cidx)
            last = max(cidx) if cidx else pidx
        life[t.id] = (first, last)

    # ---- 2) DDR 分配：const 钉在常驻区；ddr 动态区按区间复用 ----
    allocs: list[Alloc] = []
    const_tensors = [t for t in wl.tensors if t.kind == "const"]
    ddr_tensors = [t for t in wl.tensors if t.kind == "ddr"]
    addr = _align_up(int(ddr_base), 1)
    for t in const_tensors:
        addr = _align_up(addr, t.layout.align_words)
        f, l = life[t.id]
        allocs.append(Alloc(t.id, "const", addr, t.words, f, l))
        addr += t.words
    # 隐式 I/O 缓冲：算子只有 ddr_in/out_words、没有显式张量（manifest 反填的
    # workload 常见）时，为其建一个存活 [i,i] 的动态区缓冲 `<op>:in` / `<op>:out`，
    # 与 add_move 的命名一致——这样 DDR 分配与代码生成都有完整地址。
    implicit: list[tuple[str, int, int]] = []
    for i, op in enumerate(ops):
        in_t = [tid for tid in op.inputs if tid in tmap and tmap[tid].kind != "const"]
        out_t = [tid for tid in op.outputs if tid in tmap and tmap[tid].kind != "const"]
        if not in_t and op.ddr_in_words > 0:
            implicit.append((f"{op.id}:in", int(op.ddr_in_words), i))
        if not out_t and op.ddr_out_words > 0:
            implicit.append((f"{op.id}:out", int(op.ddr_out_words), i))
    # 动态区条目：(id, words, align, first, last, 排序稳定键)
    dyn: list[tuple[str, int, int, int, int, int]] = []
    for ti, t in enumerate(ddr_tensors):
        f, l = life[t.id]
        dyn.append((t.id, int(t.words), max(t.layout.align_words, 1), f, l, ti))
    for k, (name, words, i) in enumerate(implicit):
        dyn.append((name, words, wpb, i, i, len(wl.tensors) + k))
    dyn.sort(key=lambda it: (it[3], it[5]))

    dyn_base = addr
    active: list[Alloc] = []
    for name, words, al, f, l, _ in dyn:
        active = [a for a in active if a.last >= f]
        al = max(al, 1)
        if words <= 0:
            allocs.append(Alloc(name, "ddr", dyn_base, 0, f, l))
            continue
        cand = _align_up(dyn_base, al)
        for a in sorted(active, key=lambda x: x.addr):
            if cand + words <= a.addr:
                break
            cand = _align_up(max(cand, a.addr + a.words), al)
        a_new = Alloc(name, "ddr", cand, words, f, l)
        allocs.append(a_new)
        active.append(a_new)

    ddr_total = max((a.addr + a.words for a in allocs), default=int(ddr_base))
    ddr_sum = (sum(t.words for t in wl.tensors if t.kind in ("ddr", "const"))
               + sum(w for _, w, _ in implicit))
    const_words = sum(t.words for t in const_tensors)
    if ddr_capacity_words is not None and ddr_total - ddr_base > ddr_capacity_words:
        issues.append(f"DDR 需求 {ddr_total - ddr_base} 字超过容量 {ddr_capacity_words}")

    # ---- 3) SPAD 槽位 + 搬运计划 ----
    moves: list[Move] = []
    slots: list[OpSlot] = []
    spad_peak = 0
    db_counter = 0

    def add_move(op: OpNode, tensor_name: str, direction: str, words: int,
                 chunk_cap: int, page: int | None) -> float:
        if words <= 0:
            return 0.0
        chunks = split_chunks(words, max(chunk_cap, wpb), align=wpb)
        pred = 0.0
        beats = n_burst = n_single = 0
        bburst = 0
        modes: set[str] = set()
        xdir = "gather" if direction == "load" else "scatter"
        for c in chunks:
            bp = plan_bulk(c, xdir, beat_bits=beat_bits,
                           max_burst_beats=max_burst_beats, cost=cost)
            pred += bp.pred_cycles
            beats += bp.beats
            n_burst += bp.n_burst
            n_single += bp.n_single
            bburst = max(bburst, bp.burst_beats)
            modes.add(bp.mode)
        mode = next(iter(modes)) if len(modes) == 1 else ("mixed" if modes else "none")
        moves.append(Move(op.id, tensor_name, direction, words, chunks, beats, mode,
                          bburst, n_burst, n_single, pred, page))
        return pred

    for op in ops:
        if op.engine != "cgra":
            slots.append(OpSlot(op.id, op.engine, op.total_cycles(), op.io_included,
                                op.spad_words, 1, None, 0.0, 0.0))
            continue
        w = op.spad_words
        if w > spad_words:
            issues.append(f"算子 {op.id}: spad_words={w} 超过每 tile 容量 {spad_words}")
        pages = 2 if (pipeline and w > 0 and 2 * w <= spad_words) else 1
        page = None
        if pages == 2:
            page = db_counter % 2
            db_counter += 1
        spad_peak = max(spad_peak, w * pages)
        chunk_cap = min(w * tiles, dma_max_words) if w > 0 else dma_max_words

        load_c = 0.0
        in_t = [tmap[tid] for tid in op.inputs if tid in tmap and tmap[tid].kind != "const"]
        if in_t:
            for t in in_t:
                load_c += add_move(op, t.id, "load", t.words, chunk_cap, page)
        elif op.ddr_in_words > 0:
            load_c += add_move(op, f"{op.id}:in", "load", op.ddr_in_words, chunk_cap, page)

        store_c = 0.0
        out_t = [tmap[tid] for tid in op.outputs if tid in tmap and tmap[tid].kind != "const"]
        if out_t:
            for t in out_t:
                store_c += add_move(op, t.id, "store", t.words, chunk_cap, page)
        elif op.ddr_out_words > 0:
            store_c += add_move(op, f"{op.id}:out", "store", op.ddr_out_words, chunk_cap, page)

        slots.append(OpSlot(op.id, op.engine, op.total_cycles(), op.io_included,
                            w, pages, page, load_c, store_c))

    # ---- 4) 串行 / 流水预测 ----
    stage_cycles = sum(s.cycles for s in slots)
    move_cycles = sum(m.pred_cycles for m in moves)
    modeled_extra = sum(0.0 if s.io_included else s.load_cycles + s.store_cycles
                        for s in slots)
    serial = stage_cycles + modeled_extra

    if not pipeline or not slots:
        pipelined = serial
    else:
        total = 0.0
        if not slots[0].io_included:
            total += slots[0].load_cycles          # 首算子输入装载（无前序可掩盖）
        for i, s in enumerate(slots):
            nxt = slots[i + 1] if i + 1 < len(slots) else None
            prefetch = bool(nxt is not None and not nxt.io_included
                            and s.pages == 2 and nxt.pages == 2
                            and s.page != nxt.page and nxt.load_cycles > 0)
            if prefetch:
                total += max(s.cycles, nxt.load_cycles)
            else:
                total += s.cycles
                if (nxt is not None and not nxt.io_included
                        and nxt.load_cycles > 0):
                    total += nxt.load_cycles
            if not s.io_included:
                total += s.store_cycles
        pipelined = total
    overlap_saved = serial - pipelined

    return MemPlan(
        workload=wl.name, target=wl.target, spad_per_tile=spad_words, tiles=tiles,
        beat_bits=beat_bits, max_burst_beats=max_burst_beats, pipeline=pipeline,
        allocs=tuple(allocs), moves=tuple(moves), slots=tuple(slots),
        ddr_total_words=ddr_total, ddr_sum_words=ddr_sum, const_words=const_words,
        spad_peak_per_tile=spad_peak, stage_cycles=stage_cycles,
        move_cycles=move_cycles, modeled_extra_cycles=modeled_extra,
        serial_cycles=serial, pipelined_cycles=pipelined,
        overlap_saved=overlap_saved, issues=tuple(issues))
