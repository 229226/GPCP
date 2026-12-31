"""代价模型：把 Schedule 折算成周期代价。

口径与检查器 R3 完全一致（总周期 = max(run_cycles, 流水/非流水折算)），
再加上模型里的 run 启动开销。搜索器用它给候选方案排序。

现在只估周期；面积/能耗要等 emitter 能给出资源占用后再加。
"""
from __future__ import annotations

from dataclasses import dataclass

from .ir.dfg import DFG
from .ir.model import MachineModel
from .ir.schedule import Schedule


@dataclass(frozen=True)
class Cost:
    cycles: int            # 总周期（含启动开销）
    compute_cycles: int    # 纯计算/循环周期（所有 run）
    overhead: int          # run 启动开销（来自模型，按 run 次数累加）
    span: int              # kernel 跨度
    ii: int | None
    ops: int               # 一次迭代的操作数
    slots_used: int        # 占用的 (unit, kernel 槽位) 数
    efficiency: float      # 占用率 = ops / (units × 槽位数)
    runs: int = 1
    trips_per_run: int | None = None

    def line(self) -> str:
        ii = f"{self.ii}" if self.ii else "-"
        extra = f"  runs {self.runs}x{self.trips_per_run}" if self.runs > 1 else ""
        return (f"{self.cycles:>6} cyc  (compute {self.compute_cycles} + ovh {self.overhead})"
                f"  span {self.span}  II {ii}  ops {self.ops}  eff {self.efficiency:.1%}{extra}")


def estimate(schedule: Schedule, dfg: DFG, model: MachineModel) -> Cost:
    span = schedule.cycles()
    compute = schedule.total_cycles(dfg.trip_count)
    runs = max(schedule.runs, 1)
    overhead = model.time.run_overhead_cycles * runs
    kernel = schedule.ii or span or 1
    used = len({(s.unit, s.cycle % kernel) for s in schedule.slots})
    denom = model.compute.units * kernel
    ops = len(schedule.slots)
    return Cost(
        cycles=compute + overhead,
        compute_cycles=compute,
        overhead=overhead,
        span=span,
        ii=schedule.ii,
        ops=ops,
        slots_used=used,
        efficiency=(ops / denom) if denom else 0.0,
        runs=runs,
        trips_per_run=schedule.trips_per_run,
    )


# ===========================================================================
# S2：SoC 级代价模型（带宽 / 容量 / 启动开销）+ Roofline + 标定参数回灌
# ===========================================================================
#
# 旧 `estimate()` 只把单个 Schedule 折算成周期（搜索器排序用）；这里是 S2 要求的
# **算子/阶段级** 代价模型：把 target 几何（SPAD 容量 / tile 数 / DMA 拍宽）与 S1
# 标定的搬运/启动参数（`XferCost` / `AguRunCost` / `KernelLaunchCost`）合成一份
# `SocCostModel`，给出每个算子在 CPU / CGRA 两侧的代价与 Roofline 下界。
# 标定参数由 `Calibration` 从仓库里的证据文件回灌（coverage ledger 的实测加速比、
# held-out 审计的 blocker/成功率、bench ladder 的 E0–E4 证据分布）。

from dataclasses import asdict
from pathlib import Path
from typing import Any, Mapping

DEFAULT_DDR_BYTES_PER_CYCLE = 8.0     # 总线峰值 8 B/拍（64-bit AXI 单向）


@dataclass(frozen=True)
class Roofline:
    """算子的 Roofline 下界（理想拍数）与实际/模型拍数的对比。"""

    compute_cycles: float        # 计算下界（纯算力拍数）
    memory_cycles: float         # 内存下界（DDR 字节 / 峰值带宽）
    ideal_cycles: float          # max(compute, memory)
    bottleneck: str              # "compute" | "memory" | "balanced"
    actual_cycles: float         # 模型/实测总拍（含启动、搬运开销）
    efficiency: float            # ideal / actual ∈ (0, 1]

    def to_dict(self) -> dict:
        return asdict(self)


@dataclass(frozen=True)
class SocCostModel:
    """S2：SoC 级 offload 代价模型（几何 + 带宽 + 容量 + 启动开销 + 标定先验）。

    - **容量**：``spad_words``（每 tile 字数）与 ``tiles``；算子 ``spad_words`` 超过
      每 tile 容量即判不可下沉；
    - **带宽/事务**：``beat_bits`` × ``max_burst_beats``（target 的 DMA 几何）+
      ``single_cyc``/``burst_base_cyc``/``burst_beat_cyc``（`XferCost`，DDR-M 实测）+
      ``ddr_bytes_per_cycle``（峰值 8 B/拍，用于内存下界）；
    - **启动开销**：``install_cyc`` / ``call_overhead_cyc``（`KernelLaunchCost`，S1.4，
      内核首装/每次 run_row 开销）、``run_overhead_cyc``（`AguRunCost`，S1.3）；
    - **先验**：``speedup_prior``（coverage ledger 回灌的 CPU/CGRA 速度比中位数；只在
      算子缺 CPU 实测 ``cpu_cycles`` 时用于估计，结果标 ``cpu_src="prior"``）。
    """

    spad_words: int = 2048
    tiles: int = 1
    beat_bits: int = 64
    max_burst_beats: int = 32
    dma_max_words: int = 1024
    ddr_bytes_per_cycle: float = DEFAULT_DDR_BYTES_PER_CYCLE
    call_overhead_cyc: float = 117.0
    install_cyc: float = 1225.0
    const_word_cyc: float = 42.0
    loop_overhead_cyc: float = 92.0
    run_overhead_cyc: float = 140.0
    single_cyc: float = 43.7
    burst_base_cyc: float = 19.0
    burst_beat_cyc: float = 3.0
    speedup_prior: float | None = None

    @classmethod
    def from_target(cls, model: Any = None, **overrides: Any) -> "SocCostModel":
        """从 target `MachineModel` 抽几何（SPAD 容量 / tiles / DMA 拍宽与突发上限）。"""
        kw: dict[str, Any] = {}
        if model is not None:
            spad = getattr(model, "store", {}).get("spad") if isinstance(
                getattr(model, "store", None), dict) else None
            if spad is not None:
                kw["spad_words"] = int(
                    spad.words_per_tile if spad.private
                    else spad.banks * spad.words_per_bank)
                kw["tiles"] = int(spad.tiles if spad.private else 1)
            moves = getattr(model, "move", None) or {}
            dma = moves.get("dma") or next(iter(moves.values()), None) if isinstance(
                moves, dict) else None
            if dma is not None:
                kw["beat_bits"] = int(dma.beat_bits)
                kw["max_burst_beats"] = int(dma.max_burst_beats)
        kw.update(overrides)
        return cls(**kw)

    # ---- 搬运 ---- #
    def bulk_cycles(self, words: int, direction: str = "load") -> float:
        """连续字块 DDR↔SPAD 的 DMA 代价（按 ``dma_max_words`` 分块、`plan_bulk` 选型）。"""
        if words <= 0:
            return 0.0
        from .xfer import XferCost, plan_bulk

        xdir = {"load": "gather", "store": "scatter"}.get(direction, direction)
        cost = XferCost(single_cyc=self.single_cyc, burst_base_cyc=self.burst_base_cyc,
                        burst_beat_cyc=self.burst_beat_cyc)
        total = 0.0
        rem = int(words)
        cap = max(int(self.dma_max_words), 1)
        while rem > 0:
            c = min(rem, cap)
            total += plan_bulk(c, xdir, beat_bits=self.beat_bits,
                               max_burst_beats=self.max_burst_beats, cost=cost).pred_cycles
            rem -= c
        return total

    def cgra_op_cost(self, op: Any, *, cgra_compute: float | None = None) -> dict:
        """算子放 CGRA 的代价分解（微码 + 搬运 + 启动/首装）。"""
        compute = float(cgra_compute if cgra_compute is not None else
                        (getattr(op, "cgra_cycles", 0.0) or
                         (op.cycles if op.engine == "cgra" else 0.0)))
        runs = max(int(op.runs), 1)
        if compute <= 0:                        # 没有可用的 CGRA 微码代价 → 不构成选项
            return {"compute": 0.0, "transfer": 0.0, "call": 0.0,
                    "install": 0.0, "runs": runs, "total": 0.0}
        if op.io_included:
            transfer = 0.0                      # 阶段拍数已含自身 I/O
        else:
            transfer = (self.bulk_cycles(op.ddr_in_words, "load")
                        + self.bulk_cycles(op.ddr_out_words, "store"))
        call = runs * (self.call_overhead_cyc + float(op.launch_cycles))
        install = self.install_cyc
        total = install + runs * (compute + transfer) + call
        return {"compute": compute, "transfer": transfer, "call": call,
                "install": install, "runs": runs, "total": total}

    def cpu_op_cost(self, op: Any, *, cgra_compute: float | None = None,
                    allow_prior: bool = True) -> tuple[float | None, str]:
        """算子放 CPU 的单次调用拍数：实测优先，缺失时用 coverage ledger 先验估计。"""
        runs = max(int(op.runs), 1)
        if getattr(op, "cpu_cycles", 0.0) > 0:
            return float(op.cpu_cycles), "measured"
        if op.engine == "cpu" and op.cycles > 0:
            return float(op.cycles), "measured"
        if allow_prior and self.speedup_prior and self.speedup_prior > 0:
            compute = float(cgra_compute if cgra_compute is not None else
                            (getattr(op, "cgra_cycles", 0.0) or
                             (op.cycles if op.engine == "cgra" else 0.0)))
            if compute > 0:
                return compute * float(self.speedup_prior), "prior"
        return None, "none"

    # ---- Roofline ---- #
    def roofline(self, compute_cycles: float, ddr_in_words: int = 0,
                 ddr_out_words: int = 0, *, actual_cycles: float | None = None) -> Roofline:
        """Roofline 下界：``max(compute, bytes/峰值带宽)`` 与实际拍数对比。"""
        bytes_ = (int(ddr_in_words) + int(ddr_out_words)) * 4
        mem = (bytes_ / self.ddr_bytes_per_cycle) if self.ddr_bytes_per_cycle > 0 else 0.0
        comp = float(compute_cycles)
        ideal = max(comp, mem)
        if mem > comp:
            bn = "memory"
        elif comp > mem:
            bn = "compute"
        else:
            bn = "balanced"
        act = float(actual_cycles) if actual_cycles is not None else ideal
        eff = (ideal / act) if act > 0 else 0.0
        return Roofline(compute_cycles=comp, memory_cycles=mem, ideal_cycles=ideal,
                        bottleneck=bn, actual_cycles=act, efficiency=eff)


@dataclass(frozen=True)
class Calibration:
    """从仓库证据文件回灌的标定参数（S2）。

    - ``speedups``：coverage ledger 里 ``accelerated=True`` 且两端都有实测拍数的阶段，
      ``cpu_baseline_cycles / current_cycles``（实测 CGRA 加速比）；
    - ``speedup_prior``：上述加速比中位数（缺 CPU 实测的算子估计用，标 ``prior``）；
    - ``offload_coverage`` / ``amdahl_max``：各 workload 的
      ``可下沉 CPU 拍 / 净基带 CPU 拍`` 与 Amdahl 上限 ``1/(1-coverage)``；
    - ``heldout``：冻结 held-out 48 审计（P2.G4）的总量/blocker 计数；
    - ``evidence``：bench ladder 的 E0–E4 目标数/预算分布（证据级别覆盖）。
    """

    speedup_prior: float | None
    speedups: tuple[tuple[str, str, float], ...]
    offload_coverage: dict
    amdahl_max: dict
    heldout: dict
    evidence: dict
    sources: tuple[str, ...] = ()

    def to_dict(self) -> dict:
        return asdict(self)

    def summary(self) -> str:
        lines = ["calibration (E0–E4 / coverage ledger / held-out 回灌)"]
        if self.speedup_prior is not None:
            sp = ", ".join(f"{w}/{s}={v:.2f}x" for w, s, v in self.speedups)
            lines.append(f"  speedup_prior={self.speedup_prior:.2f}x  ({sp})")
        for w in sorted(self.offload_coverage):
            lines.append(f"  {w}: offload_coverage={self.offload_coverage[w]:.1%}  "
                         f"Amdahl 上限 {self.amdahl_max[w]:.2f}x")
        if self.heldout:
            h = self.heldout
            lines.append(f"  held-out 48: {h.get('passed')}/{h.get('suite_size')} 可编译 "
                         f"({float(h.get('compile_rate', 0.0)):.1%})；主 blocker: "
                         + ", ".join(f"{k}×{v}" for k, v in
                                     list((h.get("blocker_counts") or {}).items())[:3]))
        if self.evidence:
            ev = ", ".join(f"{k}×{v['targets']}" for k, v in sorted(self.evidence.items()))
            lines.append(f"  bench ladder 证据级别目标数: {ev}")
        if self.sources:
            lines.append("  来源: " + ", ".join(self.sources))
        return "\n".join(lines)

    @staticmethod
    def _default_root() -> Path:
        # cgracc/cgracc/cost.py -> 仓库根
        return Path(__file__).resolve().parents[2]

    @classmethod
    def load(cls, root: str | Path | None = None) -> "Calibration | None":
        """读取仓库证据文件（缺失时返回 None：不阻塞、不做假标定）。"""
        import json
        import statistics

        rootp = Path(root) if root is not None else cls._default_root()
        sources: list[str] = []
        speedups: list[tuple[str, str, float]] = []
        coverage: dict[str, float] = {}
        amdahl: dict[str, float] = {}
        heldout: dict = {}
        evidence: dict = {}

        # 1) coverage ledger：实测加速比 + Amdahl 覆盖率
        cl = rootp / "docs" / "coverage_ledger.json"
        if cl.is_file():
            try:
                d = json.loads(cl.read_text(encoding="utf-8"))
                for w in d.get("workloads", []):
                    wid = str(w.get("id", ""))
                    net_cpu = 0.0
                    acc_cpu = 0.0
                    for s in w.get("stages", []):
                        cur = s.get("current_cycles")
                        cpu = s.get("cpu_baseline_cycles")
                        if s.get("accelerated") and cpu and cur:
                            f = float(cpu) / float(cur)
                            speedups.append((wid, str(s.get("stage", "")), f))
                        if s.get("exclude_from_net_baseband") or not isinstance(cpu, (int, float)):
                            continue
                        net_cpu += float(cpu)
                        if s.get("accelerated"):
                            acc_cpu += float(cpu)
                    if net_cpu > 0:
                        cov = acc_cpu / net_cpu
                        coverage[wid] = cov
                        amdahl[wid] = (1.0 / (1.0 - cov)) if cov < 1.0 else float("inf")
                sources.append("docs/coverage_ledger.json")
            except (OSError, ValueError, KeyError, TypeError):
                pass
        prior = statistics.median([f for _, _, f in speedups]) if speedups else None

        # 2) held-out 48 审计（P2.G4；退 P2.G0）
        for dname in ("history", "reports"):   # 2026-12-31 起归档 docs/history/data/（兼容旧位）
            for name in ("P2.G4.json", "P2.G0-generality-audit.json"):
                p = rootp / "docs" / dname / "data" / name
                if p.is_file():
                    try:
                        d = json.loads(p.read_text(encoding="utf-8"))
                        heldout = {k: d.get(k) for k in
                                   ("suite_size", "passed", "compile_rate", "blocker_counts")}
                        sources.append(f"docs/{dname}/data/{name}")
                        break
                    except (OSError, ValueError):
                        pass
            if heldout:
                break

        # 3) bench ladder（E0–E4 证据级别分布；JSON 语法 YAML）
        bl = rootp / "docs" / "bench_ladder.yaml"
        if bl.is_file():
            try:
                d = json.loads(bl.read_text(encoding="utf-8"))
                for g in d.get("groups", []):
                    lvl = str(g.get("level", ""))
                    if not lvl:
                        continue
                    e = evidence.setdefault(lvl, {"targets": 0, "budget_s": 0.0})
                    e["targets"] += len(g.get("targets") or [])
                    e["budget_s"] += float(g.get("runtime_budget_s") or 0.0)
                sources.append("docs/bench_ladder.yaml")
            except (OSError, ValueError):
                pass

        if not sources:
            return None
        return cls(speedup_prior=prior, speedups=tuple(speedups),
                   offload_coverage=coverage, amdahl_max=amdahl,
                   heldout=heldout, evidence=evidence, sources=tuple(sources))
