"""S5：设计空间探索（DSE）/ auto-tuning 框架 + 配置库 + 预测误差报告。

在 S1–S4 的可标定模型之上做**自动配置搜索**（不内置芯片参数：几何/能力一律来自
target `model.yaml`）：

- `Knob` / `DesignSpace`：离散候选值 × 约束过滤的笛卡尔积（确定性顺序）；
- `EvalResult`（目标值 / 可行 / 指标 / issue）与三类评估器：
  * `fft256_chain_evaluator(nsym)`：FFT256 子链**搬运配置**（stage1/2/3 的
    ``auto|spair|tburst|single`` × stage2 W 是否常驻），目标 = 链总拍数预测；
  * `memplan_evaluator(wl, model)`：全程序**存储/搬运配置**（`pipeline` 双缓冲、
    tiling 块 `dma_max_words`、burst 上限 `max_burst_beats`、`dma_mode` auto|single），
    目标 = `MemPlan.pipelined_cycles`；
  * `schedule_evaluator(wl, model)`：再加 S3 调度能力（阵列/DMA 异步、DMA 通道数），
    目标 = `SchedPlan.makespan`；
- `search(space, evaluator, baseline=..., strategy="grid"|"coordinate"|"random")`：
  `grid` 穷举（受 budget 限制）、`coordinate` 坐标下降、`random` 有种子采样；
  产出 `SearchResult`（best / baseline / improvement / Pareto / 全部评估记录）；
- `ConfigLibrary`（JSON，`cgracc/configs/library.json`）：把一次搜索结果连同
  基线、knob 域、top 配置写入**配置库**（按 workload id 归并、可重复生成）；
- `prediction_error(rows)` + `anchors.json`：**预测误差报告**（pred vs meas →
  每行误差、MAPE、max；支持 ``include=False`` 的离群/校准项单独列出）。

两个验收整链/子链场景（详见 docs/reports/S5-DSE.md）：
1. **WiFi 11be FFT256 子链**（S1.4 标定模型）：手写单拍基线（stage1/2/3 全 single）
   → DSE 搜到 ``auto``（stage1/2 spair + stage3 tburst）且 stage2 W 常驻：
   预测 981,391 → **210,933** 拍；对照实测 stageprof 211,080（−0.07%）。
2. **LTE PDSCH 整链**（S1+S3 模型）：192 组存储/搬运/调度配置穷举全部等价于基线
   （阶段快照 io_included → 搬运/调度不改变预测；分区已由 S2 判优）→ 基线在配置
   空间内最优；另给链级上界（3 个 CGRA 阶段占 94.3%，CPU 阶段归零下界 1,994,414）。
"""
from __future__ import annotations

import argparse
import itertools
import json
import random
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Callable, Iterable, Mapping, Sequence

from .xfer import DEFAULT_COST, XferCost, fft256_chain_model

# ---------------------------------------------------------------------------
# 设计空间与评估结果
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class Knob:
    """一个离散配置旋钮（name → 候选值元组）。"""

    name: str
    values: tuple[Any, ...]
    note: str = ""


@dataclass(frozen=True)
class DesignSpace:
    """knob 笛卡尔积 + 可选约束过滤。"""

    knobs: tuple[Knob, ...]
    constraint: Callable[[Mapping[str, Any]], bool] | None = None

    def names(self) -> tuple[str, ...]:
        return tuple(k.name for k in self.knobs)

    def knob_dict(self) -> dict[str, dict]:
        return {k.name: {"values": list(k.values), "note": k.note}
                for k in self.knobs}

    def configs(self) -> list[dict[str, Any]]:
        out: list[dict[str, Any]] = []
        for combo in itertools.product(*(k.values for k in self.knobs)):
            cfg = {k.name: v for k, v in zip(self.knobs, combo)}
            if self.constraint is None or self.constraint(cfg):
                out.append(cfg)
        return out

    def size(self) -> int:
        return len(self.configs())


@dataclass(frozen=True)
class EvalResult:
    """一次配置评估：目标函数值（越小越好）、是否可行、指标与 issue。"""

    objective: float
    feasible: bool = True
    metrics: Mapping[str, Any] = field(default_factory=dict)
    issues: tuple[str, ...] = ()

    def to_dict(self) -> dict:
        return {"objective": self.objective, "feasible": self.feasible,
                "metrics": dict(self.metrics), "issues": list(self.issues)}


def _cfg_key(cfg: Mapping[str, Any]) -> tuple:
    return tuple(sorted(((str(k), repr(v)) for k, v in cfg.items())))


def _cfg_json(cfg: Mapping[str, Any]) -> dict[str, Any]:
    return {str(k): (bool(v) if isinstance(v, bool) else v) for k, v in cfg.items()}


# ---------------------------------------------------------------------------
# 标注定/可替换的评估器
# ---------------------------------------------------------------------------

FFT256_KNOBS: tuple[Knob, ...] = (
    Knob("stage1_mode", ("auto", "spair", "tburst", "single"),
         "stage1 data/W 搬运模式（auto=规划器择优；single=手写单拍基线）"),
    Knob("stage2_mode", ("auto", "spair", "tburst", "single"),
         "stage2 数据搬运模式（auto/single/...）"),
    Knob("stage3_mode", ("auto", "tburst", "spair", "single"),
         "stage3 搬运模式（auto=规划器择优 tburst）"),
    Knob("w_resident", (True, False), "stage2 W 是否一次常驻（False=每 run 重装）"),
)
FFT256_BASELINE: dict[str, Any] = {
    "stage1_mode": "single", "stage2_mode": "single",
    "stage3_mode": "single", "w_resident": True,
}

MEM_KNOBS: tuple[Knob, ...] = (
    Knob("pipeline", (True, False), "双缓冲预取（S1 页模型）"),
    Knob("dma_max_words", (128, 256, 512, 1024), "tiling 块大小（单笔 DMA 上限内）"),
    Knob("max_burst_beats", (8, 16, 32), "burst 长度上限（≤ target max_burst_beats）"),
    Knob("dma_mode", ("auto", "single"), "DMA 模式（auto=burst 计价择优；single=强制单拍）"),
)
MEM_BASELINE: dict[str, Any] = {
    "pipeline": True, "dma_max_words": 1024, "max_burst_beats": 32,
    "dma_mode": "auto",
}
SCHED_KNOBS: tuple[Knob, ...] = MEM_KNOBS + (
    Knob("async_array", (True, False), "阵列异步启动（run_row_async）"),
    Knob("async_dma", (True, False), "DMA 下载异步（download_async）"),
    Knob("dma_channels", (1, 2), "DMA 通道数（调度器并发度）"),
)
SCHED_BASELINE: dict[str, Any] = dict(MEM_BASELINE, async_array=True,
                                      async_dma=True, dma_channels=1)


def _forced_cost(dma_mode: str) -> XferCost:
    """dma_mode=single：把 burst 固定开销抬到不可选，强制单拍计价。"""
    if str(dma_mode) == "single":
        return XferCost(single_cyc=DEFAULT_COST.single_cyc,
                        burst_base_cyc=1e12, burst_beat_cyc=1e12)
    return DEFAULT_COST


def fft256_chain_evaluator(nsym: int = 6):
    """FFT256 子链搬运配置评估器（目标 = 链总拍预测，经验证于 S1.4 标定模型）。"""
    def ev(cfg: Mapping[str, Any]) -> EvalResult:
        modes: dict[int, Any] = {}
        for st in (1, 2, 3):
            m = str(cfg.get(f"stage{st}_mode", "auto"))
            modes[st] = None if m == "auto" else (m,)
        model = fft256_chain_model(
            nsym, modes=modes, w_resident=bool(cfg.get("w_resident", True)))
        metrics = {
            "total": float(model["total"]),
            "transfer": float(model["transfer"]),
            "kernel": float(model["kernel"]),
            "framework": float(model["framework"]),
            "stage1": float(model["stage1"]["total"]),
            "stage2": float(model["stage2"]["total"]),
            "stage3": float(model["stage3"]["total"]),
            "plans": "|".join(str(model[k]["mode"]) for k in ("stage1", "stage2", "stage3")),
        }
        return EvalResult(objective=float(model["total"]), metrics=metrics)
    return ev


def memplan_evaluator(wl: Any, model: Any = None, *,
                      objective: str = "pipelined_cycles", **geometry: Any):
    """全程序存储/搬运配置评估器（目标 = `pipelined_cycles` 或 `serial_cycles`）。

    ``geometry`` 透传给 `plan_workload`（无 model 时可显式给
    ``spad_words/tiles/beat_bits``；config 的 knob 覆盖同名字段）。
    """
    from .memplan import plan_workload

    def ev(cfg: Mapping[str, Any]) -> EvalResult:
        kw = dict(geometry)
        kw.update(
            pipeline=bool(cfg.get("pipeline", True)),
            dma_max_words=int(cfg.get("dma_max_words", 1024)),
            max_burst_beats=int(cfg.get("max_burst_beats", 32)),
            cost=_forced_cost(str(cfg.get("dma_mode", "auto"))))
        plan = plan_workload(wl, model, **kw)
        obj = (plan.pipelined_cycles if objective == "pipelined_cycles"
               else plan.serial_cycles)
        metrics = {
            "serial_cycles": float(plan.serial_cycles),
            "pipelined_cycles": float(plan.pipelined_cycles),
            "move_cycles": float(plan.move_cycles),
            "overlap_saved": float(plan.overlap_saved),
            "ddr_total_words": int(plan.ddr_total_words),
            "spad_peak_per_tile": int(plan.spad_peak_per_tile),
            "n_moves": len(plan.moves),
        }
        return EvalResult(objective=float(obj), feasible=not plan.issues,
                          metrics=metrics, issues=tuple(plan.issues))
    return ev


def schedule_evaluator(wl: Any, model: Any = None, **geometry: Any):
    """存储/搬运 + S3 任务图调度配置评估器（目标 = `SchedPlan.makespan`）。"""
    from .memplan import plan_workload
    from .socsched import Caps, plan_schedule

    def ev(cfg: Mapping[str, Any]) -> EvalResult:
        kw = dict(geometry)
        kw.update(
            pipeline=bool(cfg.get("pipeline", True)),
            dma_max_words=int(cfg.get("dma_max_words", 1024)),
            max_burst_beats=int(cfg.get("max_burst_beats", 32)),
            cost=_forced_cost(str(cfg.get("dma_mode", "auto"))))
        plan = plan_workload(wl, model, **kw)
        caps = Caps(array_async=bool(cfg.get("async_array", True)),
                    dma_upload_async=False,
                    dma_download_async=bool(cfg.get("async_dma", True)),
                    dma_channels=int(cfg.get("dma_channels", 1)))
        sp = plan_schedule(wl, model, memplan=plan, caps=caps)
        issues = tuple(plan.issues) + tuple(sp.issues)
        metrics = {
            "makespan": float(sp.makespan),
            "serial_cycles": float(sp.serial_cycles),
            "overlap_saved": float(sp.overlap_saved),
            "pipelined_cycles": float(plan.pipelined_cycles),
            "ddr_total_words": int(plan.ddr_total_words),
            "n_tasks": int(sp.n_tasks),
        }
        return EvalResult(objective=float(sp.makespan), feasible=not issues,
                          metrics=metrics, issues=issues)
    return ev


# ---------------------------------------------------------------------------
# 搜索
# ---------------------------------------------------------------------------


@dataclass
class SearchResult:
    workload: str
    strategy: str
    knobs: dict
    space_size: int
    evaluated: int
    feasible: int
    baseline_config: dict | None
    baseline: EvalResult | None
    best_config: dict | None
    best: EvalResult | None
    results: list[tuple[dict, EvalResult]] = field(default_factory=list)
    pareto: list[dict] = field(default_factory=list)

    @property
    def improvement(self) -> float | None:
        if self.best is None or self.baseline is None:
            return None
        if not (self.best.feasible and self.baseline.feasible):
            return None
        return float(self.baseline.objective - self.best.objective)

    def top(self, n: int = 8) -> list[dict]:
        feas = [(c, r) for c, r in self.results if r.feasible]
        feas.sort(key=lambda cr: (cr[1].objective, repr(sorted(cr[0].items()))))
        return [{"config": _cfg_json(c), "objective": r.objective,
                 "metrics": dict(r.metrics)} for c, r in feas[:n]]

    def to_dict(self, top: int = 8) -> dict:
        return {
            "workload": self.workload, "strategy": self.strategy,
            "knobs": self.knobs, "space_size": self.space_size,
            "evaluated": self.evaluated, "feasible": self.feasible,
            "baseline": ({"config": _cfg_json(self.baseline_config),
                          "objective": self.baseline.objective,
                          "metrics": dict(self.baseline.metrics)}
                         if self.baseline is not None and self.baseline_config else None),
            "best": ({"config": _cfg_json(self.best_config),
                      "objective": self.best.objective,
                      "metrics": dict(self.best.metrics)}
                     if self.best is not None and self.best_config else None),
            "improvement": self.improvement,
            "top": self.top(top),
            "pareto": self.pareto,
        }

    def summary(self) -> str:
        lines = [f"DSE {self.workload}: strategy={self.strategy} "
                 f"space={self.space_size} evaluated={self.evaluated} "
                 f"feasible={self.feasible}"]
        if self.baseline is not None and self.baseline_config is not None:
            lines.append(f"  baseline: obj={self.baseline.objective:,.1f}  "
                         f"cfg={json.dumps(_cfg_json(self.baseline_config), ensure_ascii=False)}")
        if self.best is not None and self.best_config is not None:
            lines.append(f"  best    : obj={self.best.objective:,.1f}  "
                         f"cfg={json.dumps(_cfg_json(self.best_config), ensure_ascii=False)}")
        if self.improvement is not None:
            lines.append(f"  improvement vs baseline = {self.improvement:,.1f}")
        if self.pareto:
            lines.append(f"  pareto ({len(self.pareto)}): " + ", ".join(
                f"{p['objective']:,.0f}" for p in self.pareto[:6]))
        return "\n".join(lines)


def _pareto_front(points: list[tuple[dict, EvalResult]],
                  keys: Sequence[str]) -> list[dict]:
    """非支配前沿（最小化 objective 与 metrics[keys]）。"""
    if not keys or not points:
        return []
    seen: set[tuple] = set()
    dedup: list[tuple[dict, EvalResult]] = []
    for c, r in points:
        sig = (round(float(r.objective), 6),
               tuple(round(float(r.metrics.get(k, 0)), 6) for k in keys))
        if sig in seen:
            continue
        seen.add(sig)
        dedup.append((c, r))
    points = dedup
    front: list[tuple[dict, EvalResult]] = []
    for i, (ci, ri) in enumerate(points):
        dominated = False
        for j, (cj, rj) in enumerate(points):
            if i == j:
                continue
            le = (rj.objective <= ri.objective
                  and all(float(rj.metrics.get(k, 0)) <= float(ri.metrics.get(k, 0))
                          for k in keys))
            lt = (rj.objective < ri.objective
                  or any(float(rj.metrics.get(k, 0)) < float(ri.metrics.get(k, 0))
                         for k in keys))
            if le and lt:
                dominated = True
                break
        if not dominated:
            front.append((ci, ri))
    front.sort(key=lambda cr: cr[1].objective)
    return [{"config": _cfg_json(c), "objective": r.objective,
             "metrics": {k: r.metrics.get(k) for k in keys}} for c, r in front]


def search(space: DesignSpace, evaluator: Callable[[Mapping[str, Any]], EvalResult],
           *, baseline: Mapping[str, Any] | None = None,
           strategy: str = "grid", budget: int | None = None,
           seed: int = 0, coordinate_rounds: int = 4,
           pareto_keys: Sequence[str] = (), name: str = "workload") -> SearchResult:
    """在 `space` 上搜索使 `evaluator(config).objective` 最小的可行配置。

    - ``grid``：穷举全部配置（`budget` 必须 ≥ 配置数，否则报错防静默截断）；
    - ``coordinate``：从 `baseline`（缺省 = 首个配置）出发坐标下降到不动点；
    - ``random``：有种子无放回采样（默认取 ``budget`` 或空间大小）。
    评估器抛异常视为不可行（issues 记录）；同配置只评估一次（缓存）。
    """
    knobs_meta = space.knob_dict()
    cache: dict[tuple, EvalResult] = {}
    order: list[tuple[dict, EvalResult]] = []

    def ev(cfg: Mapping[str, Any]) -> EvalResult:
        key = _cfg_key(cfg)
        if key in cache:
            return cache[key]
        c = _cfg_json(cfg)
        try:
            r = evaluator(c)
            if not isinstance(r, EvalResult):
                r = EvalResult(objective=float(r))
        except Exception as e:  # noqa: BLE001 - 非法配置按不可行记（如非法搬运模式）
            r = EvalResult(objective=float("inf"), feasible=False,
                           issues=(f"{type(e).__name__}: {e}",))
        cache[key] = r
        order.append((c, r))
        return r

    configs = space.configs()
    if not configs and strategy != "random":
        raise ValueError("设计空间为空（constraint 过滤掉全部配置？）")

    base_cfg_json: dict | None = None
    base_res: EvalResult | None = None
    if baseline is not None:
        base_cfg_json = _cfg_json(baseline)
        base_res = ev(baseline)

    if strategy == "grid":
        if budget is not None and len(configs) > budget:
            raise ValueError(f"grid 穷举 {len(configs)} 个配置超过 budget={budget}")
        for c in configs:
            ev(c)
    elif strategy == "random":
        n = min(len(configs), budget if budget is not None else len(configs))
        rng = random.Random(seed)
        for c in rng.sample(configs, n):
            ev(c)
    elif strategy == "coordinate":
        cur = dict(baseline) if baseline is not None else dict(configs[0])
        # 起始配置按空间补齐（若 baseline 缺 knob 则用 knob 第一个值）
        for k in space.knobs:
            if k.name not in cur:
                cur[k.name] = k.values[0]
        cur_r = ev(cur)
        for _ in range(max(1, int(coordinate_rounds))):
            improved = False
            for k in space.knobs:
                best_v, best_r = cur[k.name], cur_r
                for v in k.values:
                    if v == cur[k.name]:
                        continue
                    cand = dict(cur)
                    cand[k.name] = v
                    if space.constraint is not None and not space.constraint(cand):
                        continue
                    r = ev(cand)
                    if (r.feasible and (not best_r.feasible
                                        or r.objective < best_r.objective)):
                        best_v, best_r = v, r
                if best_v != cur[k.name] and best_r.feasible:
                    cur[k.name] = best_v
                    cur_r = best_r
                    improved = True
            if not improved:
                break
    else:
        raise ValueError(f"未知 strategy: {strategy}")

    feasible = [(c, r) for c, r in order if r.feasible and r.objective < float("inf")]
    best_cfg: dict | None = None
    best_res: EvalResult | None = None
    if feasible:
        def _rank(cr: tuple[dict, EvalResult]) -> tuple:
            c, r = cr
            is_base = 0 if (base_cfg_json is not None and c == base_cfg_json) else 1
            return (r.objective, is_base, repr(sorted(c.items())))
        feasible_sorted = sorted(feasible, key=_rank)
        best_cfg, best_res = feasible_sorted[0]
    pareto = _pareto_front(feasible, pareto_keys) if pareto_keys else []
    return SearchResult(workload=name, strategy=strategy, knobs=knobs_meta,
                        space_size=len(configs), evaluated=len(order),
                        feasible=len(feasible), baseline_config=base_cfg_json,
                        baseline=base_res, best_config=best_cfg, best=best_res,
                        results=order, pareto=pareto)


# ---------------------------------------------------------------------------
# 配置库
# ---------------------------------------------------------------------------


class ConfigLibrary:
    """配置库（JSON）：按 id 记录 DSE 结果（基线/最优/top/Pareto/域）。"""

    SCHEMA = 1

    def __init__(self, path: str | Path, target: str = "gpcp_4x4_tiled"):
        self.path = Path(path)
        self.target = target
        self.entries: dict[str, dict] = {}
        if self.path.is_file():
            self.load()

    def load(self) -> None:
        d = json.loads(self.path.read_text(encoding="utf-8"))
        if int(d.get("schema", 0)) != self.SCHEMA:
            raise ValueError(f"配置库 schema 不支持: {d.get('schema')}")
        self.target = str(d.get("target", self.target))
        self.entries = dict(d.get("entries", {}))

    def save(self) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        d = {"schema": self.SCHEMA, "target": self.target,
             "entries": self.entries}
        self.path.write_text(json.dumps(d, ensure_ascii=False, indent=1) + "\n",
                             encoding="utf-8")

    def record(self, entry_id: str, result: SearchResult, *,
               note: str = "", evidence: Mapping[str, Any] | None = None,
               top: int = 8, save: bool = True) -> dict:
        entry = {
            "id": entry_id,
            "workload": result.workload,
            "target": self.target,
            "strategy": result.strategy,
            "knobs": result.knobs,
            "space_size": result.space_size,
            "evaluated": result.evaluated,
            "feasible": result.feasible,
            "baseline": ({"config": result.baseline_config,
                          "objective": result.baseline.objective,
                          "metrics": dict(result.baseline.metrics)}
                         if result.baseline is not None and result.baseline_config else None),
            "best": ({"config": result.best_config,
                      "objective": result.best.objective,
                      "metrics": dict(result.best.metrics)}
                     if result.best is not None and result.best_config else None),
            "improvement": result.improvement,
            "top": result.top(top),
            "note": note,
        }
        if evidence is not None:
            entry["evidence"] = dict(evidence)
        self.entries[entry_id] = entry
        if save:
            self.save()
        return entry

    def best(self, entry_id: str) -> dict:
        e = self.entries[entry_id]
        if "best" not in e:
            raise KeyError(f"配置库条目 {entry_id} 无 best")
        return e["best"]

    def list(self) -> list[str]:
        return sorted(self.entries)


# ---------------------------------------------------------------------------
# 预测误差报告
# ---------------------------------------------------------------------------


def prediction_error(rows: Iterable[Mapping[str, Any]]) -> dict:
    """预测 vs 实测：每行误差（pred−meas）/meas×100；``include=False`` 的不计入 MAPE。"""
    out: list[dict] = []
    for r in rows:
        p, m = float(r["pred"]), float(r["meas"])
        err = ((p - m) / m * 100.0) if m else 0.0
        out.append({"name": str(r.get("name", "")), "pred": p, "meas": m,
                    "err_pct": err, "include": bool(r.get("include", True)),
                    "note": str(r.get("note", ""))})
    inc = [abs(x["err_pct"]) for x in out if x["include"]]
    return {"rows": out,
            "n": len(inc),
            "mape": (sum(inc) / len(inc)) if inc else 0.0,
            "max_abs_pct": max(inc) if inc else 0.0,
            "excluded": sum(1 for x in out if not x["include"])}


def format_prediction_error(report: Mapping[str, Any]) -> str:
    lines = [f"prediction error: n={report['n']}  MAPE={report['mape']:.2f}%  "
             f"max={report['max_abs_pct']:.2f}%  (excluded {report['excluded']})"]
    for x in report["rows"]:
        flag = "" if x["include"] else "  [excluded]"
        lines.append(f"  {x['name']:<48s} pred={x['pred']:>12,.1f} "
                     f"meas={x['meas']:>12,.1f} err={x['err_pct']:+7.2f}%{flag}")
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def _roots(args: argparse.Namespace) -> list[Path]:
    if getattr(args, "target_path", ""):
        return [Path(p) for p in args.target_path.split(":") if p]
    return [Path("GPCP_RTL/compiler/targets")]


def _cmd_fft256(args: argparse.Namespace) -> int:
    space = DesignSpace(knobs=FFT256_KNOBS)
    res = search(space, fft256_chain_evaluator(args.nsym),
                 baseline=FFT256_BASELINE, strategy=args.strategy,
                 budget=args.budget, seed=args.seed, name="wifi_fft256_chain")
    print(res.summary())
    if args.json:
        Path(args.json).write_text(json.dumps(res.to_dict(), ensure_ascii=False,
                                              indent=1) + "\n", encoding="utf-8")
    if args.library:
        lib = ConfigLibrary(args.library, target="gpcp_4x4_tiled")
        lib.record(args.id, res, note=args.note or
                   "FFT256 子链搬运配置（S1.4 标定模型；baseline=手写全单拍）")
        print(f"library -> {args.library} [{args.id}]")
    return 0


def _cmd_chain(args: argparse.Namespace) -> int:
    from .archreg import load_arch
    from .ir.workload import Workload

    wl = Workload.load(args.spec)
    model = None
    if args.arch:
        model, _ = load_arch(args.arch, _roots(args))
    space = DesignSpace(knobs=SCHED_KNOBS)
    res = search(space, schedule_evaluator(wl, model), baseline=SCHED_BASELINE,
                 strategy=args.strategy, budget=args.budget, seed=args.seed,
                 pareto_keys=("ddr_total_words",), name=wl.name)
    print(res.summary())
    if args.json:
        Path(args.json).write_text(json.dumps(res.to_dict(), ensure_ascii=False,
                                              indent=1) + "\n", encoding="utf-8")
    if args.library:
        entry_id = args.id or wl.name
        lib = ConfigLibrary(args.library, target=wl.target or "gpcp_4x4_tiled")
        lib.record(entry_id, res, note=args.note or
                   "整链存储/搬运/调度配置（S1+S3 模型；baseline=默认规划配置）")
        print(f"library -> {args.library} [{entry_id}]")
    return 0


def _cmd_pred(args: argparse.Namespace) -> int:
    d = json.loads(Path(args.anchors).read_text(encoding="utf-8"))
    rep = prediction_error(d.get("anchors", d if isinstance(d, list) else []))
    print(format_prediction_error(rep))
    if args.json:
        Path(args.json).write_text(json.dumps(rep, ensure_ascii=False, indent=1) + "\n",
                                   encoding="utf-8")
    return 0


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)

    p1 = sub.add_parser("fft256", help="FFT256 子链搬运配置 DSE（S1.4 模型）")
    p1.add_argument("--nsym", type=int, default=6)
    p1.add_argument("--strategy", choices=("grid", "coordinate", "random"),
                    default="grid")
    p1.add_argument("--budget", type=int, default=None)
    p1.add_argument("--seed", type=int, default=0)
    p1.add_argument("--id", default="wifi_fft256_chain")
    p1.add_argument("--library", default="")
    p1.add_argument("--json", default="")
    p1.add_argument("--note", default="")
    p1.set_defaults(func=_cmd_fft256)

    p2 = sub.add_parser("chain", help="整链存储/搬运/调度配置 DSE（S1+S3 模型）")
    p2.add_argument("--spec", required=True)
    p2.add_argument("--arch", default="")
    p2.add_argument("--target-path", default="")
    p2.add_argument("--strategy", choices=("grid", "coordinate", "random"),
                    default="grid")
    p2.add_argument("--budget", type=int, default=None)
    p2.add_argument("--seed", type=int, default=0)
    p2.add_argument("--id", default="")
    p2.add_argument("--library", default="")
    p2.add_argument("--json", default="")
    p2.add_argument("--note", default="")
    p2.set_defaults(func=_cmd_chain)

    p3 = sub.add_parser("pred", help="预测误差报告（anchors.json → 误差表）")
    p3.add_argument("--anchors", required=True)
    p3.add_argument("--json", default="")
    p3.set_defaults(func=_cmd_pred)

    a = ap.parse_args(argv)
    return int(a.func(a))


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
