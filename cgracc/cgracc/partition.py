"""S2：代价驱动的全局 offload 划分 + Roofline 分析。

在 S0 `Workload` 全局图 + `cost.SocCostModel`（带宽/容量/启动开销）+ `Calibration`
（E0–E4 / coverage ledger / held-out 审计回灌的先验）之上，替掉「能编译就下沉」的
规则划分：每个算子比较 **CPU 侧代价** 与 **CGRA 侧代价**（微码计算 + 搬运 + 首装/调用
开销），给出可解释的去留决策与全局指标（Amdahl 覆盖上限、预测加速比、关键路径）。

决策规则（每个算子都有 `reason`）：

1. **blocker 门**：算子带 `blockers`（或 `spad_words > 每 tile 容量`）→ 留主机；
2. **缺数据**：没有 CPU 侧代价（或没有 CGRA 微码拍数）→ 保留原引擎（不瞎猜）；
3. **净收益门**（原 AGENTS §2 ④，2026-12-31 规则精简前）：`savings = cpu_total − cgra_total > 0` → 下沉 CGRA；
   否则留主机（净亏），并给出**临界调用次数** `breakeven_runs`（调用多次后是否划算）。
   `cgra_total = install_cyc（首装一次） + runs × (compute + transfer) + runs × call_overhead`。

搜索：目标函数 = DAG **makespan**（按选定引擎代价重算关键路径），并在相邻两个 CGRA 算子上
计入**双缓冲预取重叠**（`min(前驱计算, 后继输入装载)`，条件同 memplan 的双页规则）。
在「单算子翻转 + 相邻算子成对翻转」邻域上做坐标下降，记录每一步收益（`search_steps`）——
可找出「单个算子净亏、但成对下沉可被重叠掩盖而净赚」的组合。

CLI：`python -m cgracc workload --spec <json> --arch <target> --target-path <dir> --offload
      [--offload-json OUT] [--no-prior]`。
"""
from __future__ import annotations

from dataclasses import dataclass, replace
from pathlib import Path
from typing import Any, Mapping, Sequence

from .cost import Calibration, Roofline, SocCostModel
from .ir.workload import OpNode, Workload


# ---------------------------------------------------------------------------
# 结果数据结构
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class OpDecision:
    """单个算子的代价与划分决策（决策可解释：所有数字都在这里）。"""

    op: str
    engine_in: str
    engine_out: str               # "cgra" | "cpu"
    eligible: bool                # 通过 blocker / 容量门
    reason: str
    runs: int
    cpu_cycles: float | None      # 单次调用 CPU 拍数（None=未知）
    cpu_src: str                  # measured | prior | none
    cgra_compute: float           # 单次微码拍数
    cgra_transfer: float          # 单次搬运代价（io_included → 0）
    cgra_overhead: float          # 首装 + runs×调用开销
    cgra_total: float
    cpu_total: float | None
    savings: float | None         # cpu_total − cgra_total（正=下沉净收益）
    breakeven_runs: int | None    # 净收益临界调用次数（None=不会回本/无需）
    roofline: dict
    search_note: str = ""

    def line(self, w: int = 18) -> str:
        cpu = "—" if self.cpu_total is None else f"{self.cpu_total:,.0f}"
        cg = ("—" if self.cgra_compute <= 0 else
              f"{self.cgra_total:,.0f} ({self.cgra_compute:,.0f}+"
              f"{self.cgra_transfer:,.0f}+{self.cgra_overhead:,.0f})")
        rf = self.roofline or {}
        rfs = ("—" if not rf else
               f"{rf.get('bottleneck', '-')[:3]} {rf.get('ideal_cycles', 0):,.0f}/"
               f"{rf.get('actual_cycles', 0):,.0f}={rf.get('efficiency', 0):.0%}")
        note = f" {self.search_note}" if self.search_note else ""
        return (f"  {self.op:<{w}}  {self.engine_in:<4}->{self.engine_out:<4}  "
                f"cpu {cpu:>10}  cgra {cg:<28}  {rfs:<22}  {self.reason}{note}")

    def to_dict(self) -> dict:
        return {
            "op": self.op, "engine_in": self.engine_in, "engine_out": self.engine_out,
            "eligible": self.eligible, "reason": self.reason, "runs": self.runs,
            "cpu_cycles": self.cpu_cycles, "cpu_src": self.cpu_src,
            "cgra_compute": self.cgra_compute, "cgra_transfer": self.cgra_transfer,
            "cgra_overhead": self.cgra_overhead, "cgra_total": self.cgra_total,
            "cpu_total": self.cpu_total, "savings": self.savings,
            "breakeven_runs": self.breakeven_runs, "roofline": self.roofline,
            "search_note": self.search_note,
        }


@dataclass(frozen=True)
class PartitionPlan:
    """全程序代价驱动划分结果。"""

    workload: str
    target: str
    decisions: tuple[OpDecision, ...]
    cpu_baseline: float          # 可评估算子的 CPU 总拍（实测/先验）
    planned_serial: float        # 决策后串行总拍（可评估算子）
    planned_makespan: float      # 决策后 DAG makespan（含双缓冲重叠）
    cpu_makespan: float          # 全 CPU 的 makespan（对照）
    search_steps: tuple[dict, ...]
    amdahl_coverage: float       # 可下沉 CPU 拍 / 可评估 CPU 拍
    amdahl_max_speedup: float    # 1/(1−coverage)（Amdahl 上限）
    counts: dict
    evaluable: int               # 两侧代价可评估的算子数
    unknown_cpu: int             # 缺 CPU 代价的算子数（不计入加速比）
    cpu_measured: float = 0.0    # 其中 CPU 侧实测拍数
    cpu_prior: float = 0.0       # 其中 coverage ledger 先验估计拍数
    calibration: dict | None = None
    issues: tuple[str, ...] = ()

    def to_dict(self) -> dict:
        return {
            "workload": self.workload, "target": self.target,
            "decisions": [d.to_dict() for d in self.decisions],
            "totals": {
                "cpu_baseline": self.cpu_baseline,
                "planned_serial": self.planned_serial,
                "planned_makespan": self.planned_makespan,
                "cpu_makespan": self.cpu_makespan,
                "speedup_serial": (self.cpu_baseline / self.planned_serial
                                   if self.planned_serial > 0 else 0.0),
                "speedup_makespan": (self.cpu_makespan / self.planned_makespan
                                     if self.planned_makespan > 0 else 0.0),
                "amdahl_coverage": self.amdahl_coverage,
                "amdahl_max_speedup": self.amdahl_max_speedup,
                "counts": dict(self.counts),
                "evaluable": self.evaluable, "unknown_cpu": self.unknown_cpu,
                "cpu_measured": self.cpu_measured, "cpu_prior": self.cpu_prior,
            },
            "search_steps": list(self.search_steps),
            "calibration": self.calibration,
            "issues": list(self.issues),
        }

    def save(self, path: str | Path) -> None:
        import json

        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(self.to_dict(), ensure_ascii=False, indent=1) + "\n",
                     encoding="utf-8")

    def summary(self) -> str:
        w = max([len("op")] + [len(d.op) for d in self.decisions])
        lines = [f"partition {self.workload}  target={self.target or '-'}  "
                 f"(代价驱动：CPU vs CGRA(compute+transfer+overhead)，Roofline 下界)"]
        for d in self.decisions:
            lines.append(d.line(w))
        lines.append(f"  计数: {self.counts}")
        if self.evaluable:
            sp_s = (self.cpu_baseline / self.planned_serial) if self.planned_serial > 0 else 0.0
            sp_m = (self.cpu_makespan / self.planned_makespan) if self.planned_makespan > 0 else 0.0
            src = "实测" if self.cpu_prior <= 0 else (
                f"实测 {self.cpu_measured:,.0f} + 先验估计 {self.cpu_prior:,.0f}")
            est = "" if self.cpu_prior <= 0 else "，含先验（estimate）"
            lines.append(
                f"  可评估 {self.evaluable} 个算子（缺 CPU 代价 {self.unknown_cpu}）："
                f"CPU 基线 {self.cpu_baseline:,.0f}（{src}）→ 规划串行 "
                f"{self.planned_serial:,.0f}（{sp_s:.2f}×{est}），makespan "
                f"{self.cpu_makespan:,.0f} → {self.planned_makespan:,.0f}"
                f"（{sp_m:.2f}×）；Amdahl 覆盖 {self.amdahl_coverage:.1%}，"
                f"上限 {self.amdahl_max_speedup:.2f}×")
        else:
            lines.append("  无可评估算子（两侧代价均缺失）：仅给出 blocker/原引擎保留结论")
        if self.search_steps:
            gains = "；".join(f"翻转 {', '.join(s['ops'])} −{s['gain']:,.0f}"
                              for s in self.search_steps)
            lines.append(f"  搜索（单/成对翻转）{len(self.search_steps)} 步：{gains}")
        if self.calibration:
            sp = self.calibration.get("speedup_prior")
            if sp is not None:
                lines.append(f"  标定先验 speedup_prior={sp:.2f}×（coverage ledger 中位；"
                             f"仅用于缺 CPU 实测的算子）")
        lines.append("  issues: " + ("OK" if not self.issues else "；".join(self.issues)))
        return "\n".join(lines)


# ---------------------------------------------------------------------------
# 代价与门控
# ---------------------------------------------------------------------------

def _gate(op: OpNode, soc: SocCostModel) -> tuple[bool, str]:
    if op.blockers:
        return False, f"blocker: {op.blockers[0]}（留主机）"
    if op.spad_words > soc.spad_words:
        return False, (f"RESOURCE-SPAD容量: spad_words={op.spad_words} > "
                       f"{soc.spad_words}/tile（留主机）")
    return True, ""


def _rows(wl: Workload, soc: SocCostModel, *, allow_prior: bool) -> dict:
    rows: dict[str, dict] = {}
    for op in wl.ops:
        cg = soc.cgra_op_cost(op)
        comp = cg["compute"]
        cpu_pc, cpu_src = soc.cpu_op_cost(op, cgra_compute=comp, allow_prior=allow_prior)
        runs = max(int(op.runs), 1)
        cpu_total = (cpu_pc * runs) if cpu_pc is not None else None
        rf = (soc.roofline(comp * runs, op.ddr_in_words * runs, op.ddr_out_words * runs,
                           actual_cycles=cg["total"]) if comp > 0 else None)
        rows[op.id] = {"cg": cg, "cpu_pc": cpu_pc, "cpu_src": cpu_src,
                       "cpu_total": cpu_total, "roofline": rf}
    return rows


def _chosen_cost(row: Mapping[str, Any], engine: str) -> float | None:
    if engine == "cgra":
        return float(row["cg"]["total"])
    return row["cpu_total"]


def _overlap_bonus(p: OpNode, q: OpNode, soc: SocCostModel,
                   rp: Mapping[str, Any], rq: Mapping[str, Any]) -> float:
    """双缓冲预取重叠收益（p 计算 ∥ q 输入装载）；条件同 memplan 双页规则。"""
    if p.spad_words <= 0 or q.spad_words <= 0:
        return 0.0
    if 2 * p.spad_words > soc.spad_words or 2 * q.spad_words > soc.spad_words:
        return 0.0
    if p.io_included or q.io_included or q.ddr_in_words <= 0:
        return 0.0
    load_q = soc.bulk_cycles(q.ddr_in_words, "load") * max(int(q.runs), 1)
    comp_p = rp["cg"]["compute"] * max(int(p.runs), 1)
    return min(comp_p, load_q)


def _evaluate(wl: Workload, chosen: Mapping[str, str], rows: Mapping[str, Any],
              soc: SocCostModel, *, overlap: bool) -> tuple[float, float]:
    """给定划分的 (makespan, 总重叠收益)；缺代价的算子按 0 计（不计入 evaluable）。"""
    order = wl.topo_order()
    preds = wl.predecessors()
    omap = {o.id: o for o in wl.ops}
    finish: dict[str, float] = {}
    bonus_total = 0.0
    for nid in order:
        op = omap[nid]
        c = _chosen_cost(rows[nid], chosen[nid])
        if c is None:
            c = 0.0
        start = max((finish[p] for p in preds[nid]), default=0.0)
        b = 0.0
        if overlap and chosen[nid] == "cgra":
            for p in preds[nid]:
                if chosen.get(p) == "cgra":
                    b = max(b, _overlap_bonus(omap[p], op, soc, rows[p], rows[nid]))
        finish[nid] = start + c - b
        bonus_total += b
    return (max(finish.values(), default=0.0), bonus_total)


def _search(wl: Workload, choices: dict[str, str], allowed: Mapping[str, tuple[str, ...]],
            rows: Mapping[str, Any], soc: SocCostModel, *, overlap: bool,
            max_passes: int = 4) -> tuple[dict[str, str], list[dict], float]:
    """邻域搜索：单算子翻转 + 相邻算子成对转 CGRA（可吃到重叠收益）。"""
    cur = dict(choices)
    obj, _ = _evaluate(wl, cur, rows, soc, overlap=overlap)
    steps: list[dict] = []
    order = wl.topo_order()
    preds = wl.predecessors()
    succ = wl.successors()
    for _ in range(max_passes):
        moves: list[dict[str, str]] = []
        for nid in order:
            for alt in allowed[nid]:
                if alt != cur[nid]:
                    moves.append({nid: alt})
        for nid in order:
            if cur[nid] != "cgra" and "cgra" in allowed[nid]:
                for nb in list(preds[nid]) + list(succ[nid]):
                    if cur[nb] != "cgra" and "cgra" in allowed[nb]:
                        moves.append({nid: "cgra", nb: "cgra"})
        best_obj, best_delta = obj, None
        for delta in moves:
            trial = dict(cur)
            trial.update(delta)
            o, _ = _evaluate(wl, trial, rows, soc, overlap=overlap)
            if o < best_obj - 1e-9:
                best_obj, best_delta = o, delta
        if best_delta is None:
            break
        cur.update(best_delta)
        steps.append({"ops": sorted(best_delta), "makespan": best_obj,
                      "gain": obj - best_obj,
                      "choice": {k: v for k, v in sorted(best_delta.items())}})
        obj = best_obj
    return cur, steps, obj


# ---------------------------------------------------------------------------
# 主入口
# ---------------------------------------------------------------------------

def plan_partition(wl: Workload, model: Any = None, *,
                   soc: SocCostModel | None = None,
                   calibration: Calibration | None = None,
                   root: str | Path | None = None,
                   allow_prior: bool = True,
                   search: bool = True,
                   overlap: bool = True) -> PartitionPlan:
    """代价驱动的全局划分（详见模块 docstring）。

    ``model`` 给出 target 几何；也可直接传 ``soc``。``calibration`` 缺省从仓库证据
    文件加载（`Calibration.load(root)`）；``allow_prior=False`` 时不用先验估计 CPU 代价。
    """
    if soc is None:
        soc = SocCostModel.from_target(model)
    if calibration is None:
        try:
            calibration = Calibration.load(root)
        except Exception:  # noqa: BLE001 - 标定缺失不阻塞划分
            calibration = None
    if allow_prior and soc.speedup_prior is None and calibration is not None:
        soc = replace(soc, speedup_prior=calibration.speedup_prior)

    rows = _rows(wl, soc, allow_prior=allow_prior)
    order = wl.topo_order()
    omap = {o.id: o for o in wl.ops}

    # 1) 门控 + 允许的引擎集合
    allowed: dict[str, tuple[str, ...]] = {}
    gates: dict[str, str] = {}
    for nid in order:
        op = omap[nid]
        ok, why = _gate(op, soc)
        gates[nid] = why
        if not ok:
            allowed[nid] = ("cpu",)
            continue
        r = rows[nid]
        has_cgra = r["cg"]["compute"] > 0
        has_cpu = r["cpu_total"] is not None
        if has_cgra and has_cpu:
            allowed[nid] = ("cpu", "cgra")
        elif has_cgra and not has_cpu:            # 缺 CPU 代价：保留原引擎
            allowed[nid] = (op.engine if op.engine in ("cpu", "cgra") else "cgra",)
        elif has_cpu and not has_cgra:            # 缺 CGRA 微码代价：保留原引擎
            allowed[nid] = (op.engine if op.engine in ("cpu", "cgra") else "cpu",)
        else:
            allowed[nid] = (op.engine if op.engine in ("cpu", "cgra") else "cpu",)

    # 2) 初始解：逐算子选代价更小者
    choices: dict[str, str] = {}
    for nid in order:
        opts = allowed[nid]
        if len(opts) == 1:
            choices[nid] = opts[0]
        else:
            choices[nid] = min(opts, key=lambda e: _chosen_cost(rows[nid], e))
    init_choices = dict(choices)

    # 3) 邻域搜索（成对翻转可吃重叠收益）
    steps: list[dict] = []
    if search and len(wl.ops) > 1:
        choices, steps, _ = _search(wl, choices, allowed, rows, soc, overlap=overlap)

    # 4) 组装决策（reason 可解释）+ 全局指标
    notes: dict[str, str] = {}
    for s in steps:
        for nid, eng in s["choice"].items():
            notes[nid] = f"search: 成对/邻域翻转（+{s['gain']:,.0f} 拍）"

    decisions: list[OpDecision] = []
    counts = {"cgra": 0, "host_blocked": 0, "host_netloss": 0, "kept_original": 0}
    cpu_base = 0.0
    planned_serial = 0.0
    amdahl_num = 0.0
    evaluable = 0
    unknown_cpu = 0
    cpu_measured = 0.0
    cpu_prior = 0.0

    for nid in order:
        op = omap[nid]
        r = rows[nid]
        cg = r["cg"]
        eng_out = choices[nid]
        runs = max(int(op.runs), 1)
        cpu_total = r["cpu_total"]
        savings = (cpu_total - cg["total"]) if cpu_total is not None else None
        cpu_pc = r["cpu_pc"]

        # 临界调用次数：r*(cpu_pc − compute − transfer − call_ovh) > install
        call_pc = soc.call_overhead_cyc + float(op.launch_cycles)
        be = None
        if (cpu_pc is not None and cg["compute"] > 0):
            denom = cpu_pc - (cg["compute"] + cg["transfer"] + call_pc)
            if denom > 0:
                be = int(soc.install_cyc // denom) + 1

        # reason（可解释）
        if gates[nid]:
            counts["host_blocked"] += 1
            reason = gates[nid]
        elif "cgra" in allowed[nid] and "cpu" in allowed[nid]:
            if eng_out == "cgra":
                counts["cgra"] += 1
                spd = (cpu_total / cg["total"]) if cg["total"] > 0 else 0.0
                reason = (f"净收益 +{savings:,.0f} 拍（{spd:.2f}×；"
                          f"cpu_src={r['cpu_src']}）")
            else:
                counts["host_netloss"] += 1
                be_s = f"，临界 runs={be}" if be is not None else ""
                reason = (f"净亏 {(-savings):,.0f} 拍（cgra 含首装 "
                          f"{soc.install_cyc:,.0f} + 搬运 {cg['transfer'] * runs:,.0f}；"
                          f"cpu_src={r['cpu_src']}{be_s}）")
        else:
            counts["kept_original"] += 1
            if cg["compute"] <= 0:
                reason = f"无 CGRA 微码代价（cgra_cycles=0），保留原引擎 {op.engine}"
            elif cpu_total is None:
                reason = f"缺 CPU 代价（cpu_src={r['cpu_src']}），保留原引擎 {op.engine}"
            elif eng_out != op.engine:
                reason = f"原引擎 {op.engine} 不可用，改选 {eng_out}"
            else:
                reason = f"仅单一引擎可用（{eng_out}），保留原引擎 {op.engine}" 

        # 指标
        if eng_out == "cgra" and gates[nid] == "":
            amdahl_num += (cpu_total if cpu_total is not None else 0.0)
        if cpu_total is not None and (cg["compute"] > 0 or op.engine == "cpu"):
            evaluable += 1
            cpu_base += cpu_total
            if r["cpu_src"] == "prior":
                cpu_prior += cpu_total
            else:
                cpu_measured += cpu_total
            chosen = _chosen_cost(r, eng_out)
            planned_serial += (chosen if chosen is not None else 0.0)
        elif cpu_total is None:
            unknown_cpu += 1

        decisions.append(OpDecision(
            op=nid, engine_in=op.engine, engine_out=eng_out,
            eligible=gates[nid] == "", reason=reason, runs=runs,
            cpu_cycles=cpu_pc, cpu_src=r["cpu_src"],
            cgra_compute=cg["compute"], cgra_transfer=cg["transfer"],
            cgra_overhead=cg["install"] + cg["call"],
            cgra_total=cg["total"], cpu_total=cpu_total, savings=savings,
            breakeven_runs=be,
            roofline=(r["roofline"].to_dict() if r["roofline"] else {}),
            search_note=notes.get(nid, "")))

    mk_plan, _ = _evaluate(wl, choices, rows, soc, overlap=overlap)
    all_cpu = {nid: "cpu" for nid in order}
    mk_cpu, _ = _evaluate(wl, all_cpu, rows, soc, overlap=False)

    cov = (amdahl_num / cpu_base) if cpu_base > 0 else 0.0
    amdahl_max = (1.0 / (1.0 - cov)) if 0.0 < cov < 1.0 else (1.0 if cov <= 0.0 else float("inf"))

    issues: list[str] = []
    for nid, why in gates.items():
        if why and omap[nid].engine == "cgra":
            issues.append(f"{nid}: 原为 cgra 但被门控留主机（{why}）")

    cal_dict = None
    if calibration is not None:
        cal_dict = {"speedup_prior": soc.speedup_prior, "speedup_prior_src": "coverage_ledger",
                    "sources": list(calibration.sources)}

    return PartitionPlan(
        workload=wl.name, target=wl.target, decisions=tuple(decisions),
        cpu_baseline=cpu_base, planned_serial=planned_serial,
        planned_makespan=mk_plan, cpu_makespan=mk_cpu,
        search_steps=tuple(steps),
        amdahl_coverage=cov, amdahl_max_speedup=amdahl_max,
        counts=counts, evaluable=evaluable, unknown_cpu=unknown_cpu,
        cpu_measured=cpu_measured, cpu_prior=cpu_prior,
        calibration=cal_dict, issues=tuple(issues))
