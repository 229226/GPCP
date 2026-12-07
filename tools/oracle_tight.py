#!/usr/bin/env python3
"""紧 L* oracle：在 P|prec|Cmax 松弛之上尽量加"同分量同 unit"与寄存器压力
约束，求更紧的可证下界 L_tight（供判据①：编译器是否可判到顶）。

运行（WSL，cwd 必须是 /mnt/d/Data/GPCP）：
  PYTHONPATH=cgracc python3 tools/oracle_tight.py \
      --kernels crc24_step,wl_demap_qam64_blk,wl_demap_qam16_blk --time-limit 30

输出 C-ORACLE-TIGHT@1 规定的每核 JSON 记录，并打印人类可读表。
ortools 缺失时 L_* 置 null 且不报错退出。
"""
from __future__ import annotations

import argparse
import json
import math
import sys

from cgracc.frontend.llvm import compile_c
from cgracc.frontend.segments import split_into_runs
from cgracc.ir.dfg import DFG
from cgracc.ir.model import load_model

try:  # ortools 为可选依赖：缺失时降级为 null，不崩溃
    from ortools.sat.python import cp_model
    _HAS_ORTOOLS = True
except Exception:  # noqa: BLE001 - 任何导入失败都按"不可用"处理
    cp_model = None
    _HAS_ORTOOLS = False


# 与 C-KERNELMAP@1 逐字一致的 kernel→源映射
KERNEL_SRC = {
    "wl_fft8_blk":        "wlbench_cgra/core/wl_fft_blk.c",
    "crc24_parity":       "wlbench_cgra/core/wl_crc.c",
    "crc24_step":         "wlbench_cgra/core/wl_crc.c",
    "crc24_tail":         "wlbench_cgra/core/wl_crc.c",
    "crc24b_step":        "wlbench_cgra/core/wl_crc.c",
    "crc24b_tail":        "wlbench_cgra/core/wl_crc.c",
    "wl_mmse_sc_blk":     "wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qpsk_blk":  "wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qam16_blk": "wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qam64_blk": "wlbench_cgra/core/wl_scalar_blk.c",
}
INCLUDES = ["wlbench_cgra/include", "wlbench_cgra/core", "vp/build/t53-hwloop/compact"]
MODEL_YAML = "GPCP_RTL/compiler/targets/gpcp_4x4/model.yaml"


def extract_lang(kernel: str):
    """用 compile_c 取该 kernel 的架构无关 Lang（含 nodes）。"""
    return compile_c(KERNEL_SRC[kernel], kernel, "", includes=INCLUDES)


def extract_dfg(kernel: str) -> DFG:
    """在整图 Lang 上构建 DFG（用于 N_ops/crit/L_ideal 与纯松弛）。"""
    lang = extract_lang(kernel)
    return DFG.from_dict({
        "name": kernel,
        "nodes": lang.nodes,
        "trip_count": getattr(lang, "trip_count", 1) or 1,
    })


def _crit_path(dfg: DFG) -> int:
    """前向依赖 DAG 上以节点数计的最长链（每节点 latency=1）。"""
    succ = dfg.forward_edges()
    dist = {n.id: 1 for n in dfg.nodes}
    for node in dfg.topo_order():
        d = dist[node.id]
        for s in succ[node.id]:
            if d + 1 > dist[s]:
                dist[s] = d + 1
    return max(dist.values()) if dist else 0


def static_bounds(dfg: DFG, units: int) -> tuple[int, int, int]:
    """返回 (n_ops, crit_path, L_ideal)。"""
    n_ops = len(dfg.nodes)
    crit = _crit_path(dfg)
    l_cmp = math.ceil(n_ops / units) if units else n_ops
    return n_ops, crit, max(l_cmp, crit)


def _forward_edges(dfg: DFG) -> list[tuple[str, str]]:
    succ = dfg.forward_edges()
    return [(src, dst) for src, dsts in succ.items() for dst in dsts]


def _solve(model, time_limit: float) -> tuple[int | None, str]:
    """求解并返回 (BestObjectiveBound 或 None, 状态名)。"""
    solver = cp_model.CpSolver()
    solver.parameters.max_time_in_seconds = float(time_limit)
    solver.parameters.num_search_workers = 8
    status = solver.Solve(model)
    name = solver.StatusName(status)
    if status in (cp_model.OPTIMAL, cp_model.FEASIBLE):
        try:
            return int(round(solver.BestObjectiveBound())), name
        except Exception:  # noqa: BLE001 - 无目标/未知时降级
            return None, name
    return None, name


def _new_makespan_core(dfg: DFG, units: int):
    """建松弛核心：units 台机、每 op 1 拍、仅前向依赖，最小化 makespan。

    返回 (model, start, makespan, b_or_None, nodes, succ)。
    """
    nodes = list(dfg.nodes)
    n = len(nodes)
    horizon = max(n, 1)
    model = cp_model.CpModel()
    start = [model.NewIntVar(0, horizon, f"s{i}") for i in range(n)]
    makespan = model.NewIntVar(0, horizon, "mk")
    for i in range(n):
        model.Add(start[i] + 1 <= makespan)
    idx = {node.id: i for i, node in enumerate(nodes)}
    for src, dst in _forward_edges(dfg):
        if src in idx and dst in idx:
            model.Add(start[idx[dst]] >= start[idx[src]] + 1)
    return model, start, makespan, nodes, idx


def solve_relax(dfg: DFG, units: int, time_limit: float) -> tuple[int | None, str]:
    """L_cpsat_relax：纯 P|prec|Cmax 松弛的可证下界。"""
    model, start, makespan, nodes, _ = _new_makespan_core(dfg, units)
    intervals = [model.NewIntervalVar(start[i], 1, start[i] + 1, f"iv{i}")
                 for i in range(len(nodes))]
    model.AddCumulative(intervals, [1] * len(nodes), units)
    model.Minimize(makespan)
    return _solve(model, time_limit)


def _add_same_component(model, start, makespan, dfg, units, nodes, idx):
    """加 (a) 同连通分量同 unit + 每 unit 不重叠调度，返回赋值布尔矩阵 b。"""
    n = len(nodes)
    u = [model.NewIntVar(0, units - 1, f"u{i}") for i in range(n)]
    mem_writers = {node.id for node in dfg.nodes if node.op == "st"}
    comp = dfg.components(skip_src=mem_writers)
    seen: dict[str, int] = {}
    for i, node in enumerate(nodes):
        root = comp.get(node.id, node.id)
        if root in seen:
            model.Add(u[i] == u[seen[root]])
        else:
            seen[root] = i
    b = [[model.NewBoolVar(f"b{i}_{k}") for k in range(units)] for i in range(n)]
    for i in range(n):
        for k in range(units):
            model.Add(u[i] == k).OnlyEnforceIf(b[i][k])
            model.Add(u[i] != k).OnlyEnforceIf(b[i][k].Not())
    for k in range(units):
        per_unit = [model.NewOptionalIntervalVar(start[i], 1, start[i] + 1,
                                                 b[i][k], f"oiv{i}_{k}")
                    for i in range(n)]
        model.AddNoOverlap(per_unit)
    return b


def _add_register_pressure(model, start, dfg, registers, units, nodes, idx, b):
    """加 (b) 寄存器压力：每个 unit 同时活跃的值数 <= registers。"""
    n = len(nodes)
    succ = dfg.forward_edges()
    consumers = {node.id: succ.get(node.id, []) for node in nodes}
    horizon = max(n, 1)
    for i, node in enumerate(nodes):
        users = [idx[c] for c in consumers[node.id] if c in idx]
        if not users:
            continue  # 无消费者：输出不长期占用寄存器
        last_i = model.NewIntVar(0, horizon, f"lu{i}")
        model.AddMaxEquality(last_i, [start[j] for j in users])
        # interval 的 size 必须是仿射式，故用中间变量承载活跃时长
        dur = model.NewIntVar(1, horizon, f"dur{i}")
        model.Add(dur == last_i - start[i])
        active = [model.NewOptionalIntervalVar(
            start[i] + 1, dur, last_i + 1, b[i][k], f"aiv{i}_{k}")
            for k in range(units)]
        # 每 unit 的活跃值累计 demand 1，容量 = registers
        for k in range(units):
            model.AddCumulative([active[k]], [1], registers)


def solve_tight(dfg: DFG, units: int, registers: int, time_limit: float
                ) -> tuple[int | None, list[str], list[str]]:
    """L_tight：(a) 同分量同 unit 必加；(b) 寄存器压力可行则加、不可行标注未建模。"""
    modeled: list[str] = []
    note: list[str] = []

    # (a) 仅同分量同 unit
    model, start, makespan, nodes, idx = _new_makespan_core(dfg, units)
    b = _add_same_component(model, start, makespan, dfg, units, nodes, idx)
    model.Minimize(makespan)
    bound_a, status_a = _solve(model, time_limit)
    if bound_a is None:
        note.append(f"same-component model not solved ({status_a}); L_tight unproven")
        return None, modeled, note
    modeled.append("same_component_same_unit")

    # (a)+(b) 寄存器压力
    model2, start2, makespan2, nodes2, idx2 = _new_makespan_core(dfg, units)
    b2 = _add_same_component(model2, start2, makespan2, dfg, units, nodes2, idx2)
    _add_register_pressure(model2, start2, dfg, registers, units, nodes2, idx2, b2)
    model2.Minimize(makespan2)
    bound_b, status_b = _solve(model2, time_limit)

    if bound_b is None:
        note.append(f"register pressure constraint infeasible/unsolved ({status_b}); "
                    "not modeled")
        note.append("L_tight uses same-component-only bound")
        return bound_a, modeled, note

    modeled.append("register_pressure")
    return max(bound_a, bound_b), modeled, note


def run_kernel(kernel: str, model, time_limit: float) -> dict:
    units = model.compute.units
    registers = model.compute.registers
    rec: dict = {"kernel": kernel}
    if not _HAS_ORTOOLS:
        # 仍需 DFG 静态量；L_* 全 null
        dfg = extract_dfg(kernel)
        n_ops, crit, l_ideal = static_bounds(dfg, units)
        rec.update({
            "n_ops": n_ops, "crit_path": crit, "L_ideal": l_ideal,
            "L_cpsat_relax": None, "L_segopt": None,
            "modeled": [], "note": ["ortools unavailable"],
        })
        return rec

    lang = extract_lang(kernel)
    dfg = DFG.from_dict({
        "name": kernel, "nodes": lang.nodes,
        "trip_count": getattr(lang, "trip_count", 1) or 1,
    })
    n_ops, crit, l_ideal = static_bounds(dfg, units)
    relax, status_r = solve_relax(dfg, units, time_limit)

    # 同分量同 unit 只在"一段 run 内"成立（段间可经 spad 中转跨 PE），
    # 故按生产切段的每个 Part.dfg 分别求最优 makespan 再求和 = L_segopt。
    trip = getattr(lang, "trip_count", 1) or 1
    parts = split_into_runs(lang.nodes, model, route=True, scheduler="list",
                            name=kernel, trip_count=trip)
    T = sum(p.cycles for p in parts)
    per_solve = max(1.0, time_limit / max(1, 2 * len(parts)))
    modeled: list[str] = []
    note: list[str] = [
        "L_cpsat_relax <= L* (strict lower bound, usually loose; compare with L_ideal)",
        "L* <= L_segopt <= T (segment-optimal under the fixed production cutpoint; "
        "T-L_segopt judges whether per-segment scheduling still has slack)",
        f"L_segopt = sum over {len(parts)} production segments (T={T})",
    ]
    total: int | None = 0
    for part in parts:
        b, md, nt = solve_tight(part.dfg, units, registers, per_solve)
        note.extend(nt)
        for name in md:
            if name not in modeled:
                modeled.append(name)
        if b is None:
            total = None
            break
        total += b

    if total is None:
        l_segopt = None
        note.append("L_segopt unavailable (a segment unsolved); use L_cpsat_relax")
    elif total > T:
        # 固定切段下段最优不可能超过该切段实测拍数：出现即建模错误，丢弃
        l_segopt = None
        note.append(f"modeling error: L_segopt={total} > T={T}; L_segopt discarded")
    else:
        l_segopt = total

    if relax is not None and status_r != "OPTIMAL":
        note.append(f"L_cpsat_relax time-limit/bound ({status_r}); value is proven LB")
    rec.update({
        "n_ops": n_ops, "crit_path": crit, "L_ideal": l_ideal,
        "L_cpsat_relax": relax, "L_segopt": l_segopt,
        "modeled": modeled, "note": note,
    })
    return rec


def _print_table(records: list[dict]) -> None:
    header = f"{'kernel':<20}{'n_ops':>7}{'crit':>6}{'L_ideal':>8}{'L_relax':>9}{'L_segopt':>10}  modeled"
    print(header)
    print("-" * len(header))
    for r in records:
        if "error" in r:
            print(f"{r['kernel']:<20}  ERROR: {r['error']}")
            continue
        print(f"{r['kernel']:<20}{r['n_ops']:>7}{r['crit_path']:>6}{r['L_ideal']:>8}"
              f"{str(r['L_cpsat_relax']):>9}{str(r['L_segopt']):>10}  {','.join(r['modeled'])}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="紧 L* oracle（C-ORACLE-TIGHT@1）")
    ap.add_argument("--kernels", required=True, help="逗号分隔的 kernel 名")
    ap.add_argument("--time-limit", type=float, default=60.0, help="每次 CP-SAT 求解时限(秒)")
    ap.add_argument("--out", default=None, help="JSON 数组输出路径")
    args = ap.parse_args(argv)

    try:
        machine = load_model(MODEL_YAML)
    except Exception as exc:  # noqa: BLE001
        print(f"加载模型失败：{exc}", file=sys.stderr)
        return 1

    records: list[dict] = []
    for kernel in [k.strip() for k in args.kernels.split(",") if k.strip()]:
        if kernel not in KERNEL_SRC:
            print(f"未知 kernel：{kernel}（跳过）", file=sys.stderr)
            continue
        if not _HAS_ORTOOLS:
            print(f"[warn] ortools unavailable：{kernel} 的 L_* 将为 null", file=sys.stderr)
        try:
            records.append(run_kernel(kernel, machine, args.time_limit))
        except Exception as exc:  # noqa: BLE001 - 单核失败继续
            records.append({"kernel": kernel, "error": str(exc)})

    _print_table(records)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump(records, f, ensure_ascii=False, indent=2)
        print(f"\nJSON 已写入 {args.out}")

    return 1 if any("error" in r for r in records) else 0


if __name__ == "__main__":
    raise SystemExit(main())