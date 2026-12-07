#!/usr/bin/env python3
"""下界与 CP-SAT oracle 工具（C-ORACLE@1）。

对指定 kernel 复算：N_ops / DFG 关键路径 / 计算下界 L_cmp / 理想下界 L_ideal /
P|prec|Cmax 松弛下的 CP-SAT 可证下界 L_cpsat / 实测拍数 T，并输出
T−L_ideal、T−L_cpsat（软件浪费上界）。cgracc 只读，不修改源树。
"""
from __future__ import annotations

import argparse
import json
import math
import os
import sys

# C-KERNELMAP@1：kernel → 源文件/函数映射与运行约定。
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
INCLUDES = ["wlbench_cgra/include", "wlbench_cgra/core",
            "vp/build/t53-hwloop/compact"]
MODEL_YAML = "GPCP_RTL/compiler/targets/gpcp_4x4/model.yaml"

WASTE_NOTE = "T−L_cpsat 是软件浪费上界（L_cpsat ≤ L*）"


def extract_dfg(lang):
    """从 Lang.nodes 抽取 DFG：返回 (nodes, edges, crit_path)。

    前向数据依赖：node.inputs 中等于其他 node.id 的元素即为一条依赖边。
    关键路径 = DAG 上以节点数计的最长链（每节点 latency=1）。
    """
    nodes = list(lang.nodes)
    ids = {n["id"] for n in nodes}
    edges = []
    for n in nodes:
        for inp in n.get("inputs", []):
            if inp in ids and inp != n["id"]:
                edges.append((inp, n["id"]))

    succ = {nid: [] for nid in ids}
    for a, b in edges:
        succ[a].append(b)

    memo = {}
    visiting = set()

    def longest(nid):
        if nid in memo:
            return memo[nid]
        if nid in visiting:                 # 防御性：非 DAG 时退化为不递归
            return 1
        visiting.add(nid)
        best = 1
        for nxt in succ.get(nid, ()):
            best = max(best, 1 + longest(nxt))
        visiting.discard(nid)
        memo[nid] = best
        return best

    crit = 0
    for nid in ids:
        crit = max(crit, longest(nid))
    return nodes, edges, crit


def static_bounds(nodes, crit_path, units):
    """计算 N_ops、L_cmp=ceil(N_ops/units)、L_ideal=max(L_cmp, crit_path)。"""
    n_ops = len(nodes)
    l_cmp = (n_ops + units - 1) // units if units > 0 else 0
    l_ideal = max(l_cmp, crit_path)
    return n_ops, l_cmp, l_ideal


def cpsat_lower_bound(nodes, edges, units, time_limit=30.0):
    """P|prec|Cmax 松弛的 CP-SAT 可证下界。

    units 台同构机、每 op 1 拍、仅前向依赖，最小化 makespan。返回
    (L_cpsat:int|None, notes:list[str])。ortools 不可用或无可证界时返回 None。
    """
    notes = []
    try:
        from ortools.sat.python import cp_model
    except Exception:
        return None, ["ortools unavailable"]

    n = len(nodes)
    if n == 0:
        return 0, notes

    horizon = n                            # 串行执行上界：每 op 1 拍
    model = cp_model.CpModel()
    start, end, intervals = [], [], []
    for i in range(n):
        s = model.NewIntVar(0, horizon, "s%d" % i)
        e = model.NewIntVar(1, horizon, "e%d" % i)
        model.Add(e == s + 1)
        start.append(s)
        end.append(e)
        intervals.append(model.NewIntervalVar(s, 1, e, "iv%d" % i))

    idx = {node["id"]: i for i, node in enumerate(nodes)}
    for a, b in edges:
        if a in idx and b in idx:
            model.Add(end[idx[a]] <= start[idx[b]])

    model.AddCumulative(intervals, [1] * n, units)
    makespan = model.NewIntVar(0, horizon, "makespan")
    for e in end:
        model.Add(makespan >= e)
    model.Minimize(makespan)

    solver = cp_model.CpSolver()
    solver.parameters.max_time_in_seconds = float(time_limit)
    status = solver.Solve(model)

    if status in (cp_model.OPTIMAL, cp_model.FEASIBLE):
        # BestObjectiveBound 在时限内也是"已证明的下界"，可用作 L_cpsat
        bound = solver.BestObjectiveBound()
        l_cpsat = int(math.ceil(bound - 1e-6))
        l_cpsat = max(l_cpsat, 0)
        if status != cp_model.OPTIMAL:
            notes.append("cpsat time-limit reached; value is proven LB")
        return l_cpsat, notes
    notes.append("cpsat: no proven bound (status=%s)" % solver.StatusName(status))
    return None, notes


def _compile(kernel):
    from cgracc.frontend.llvm import compile_c
    src = KERNEL_SRC[kernel]
    return compile_c(src, kernel, "", includes=tuple(INCLUDES))


def _measure(nodes, model, kernel, trip_count):
    from cgracc.frontend.segments import split_into_runs
    parts = split_into_runs(nodes, model, route=True, scheduler="list",
                            name=kernel, trip_count=trip_count)
    return sum(p.cycles for p in parts)


def process_kernel(kernel, model, cpsat_time_limit):
    """处理单核，返回 (record, compile_failed)。"""

    records_notes = []
    try:
        lang = _compile(kernel)
    except Exception as exc:                # 编译失败：记录错误并继续
        return {"kernel": kernel, "src": KERNEL_SRC[kernel],
                "error": "compile failed: %s" % exc}, True

    nodes, edges, crit_path = extract_dfg(lang)
    trip_count = int(getattr(lang, "trip_count", 1) or 1)
    units = int(model.compute.units)

    n_ops, l_cmp, l_ideal = static_bounds(nodes, crit_path, units)
    l_cpsat, cpsat_notes = cpsat_lower_bound(nodes, edges, units, cpsat_time_limit)
    records_notes.extend(cpsat_notes)

    try:
        t = _measure(nodes, model, kernel, trip_count)
    except Exception as exc:
        return {"kernel": kernel, "src": KERNEL_SRC[kernel],
                "error": "measure failed: %s" % exc}, False

    rec = {
        "kernel": kernel,
        "src": KERNEL_SRC[kernel],
        "n_ops": n_ops,
        "trip_count": trip_count,
        "crit_path": crit_path,
        "L_cmp": l_cmp,
        "L_ideal": l_ideal,
        "L_cpsat": l_cpsat,
        "T": t,
        "T_minus_Lideal": t - l_ideal,
        "T_minus_Lcpsat": (t - l_cpsat) if l_cpsat is not None else None,
        "waste_upper_bound_note": WASTE_NOTE,
        "notes": records_notes,
    }
    return rec, False


def _fmt(v):
    return "-" if v is None else str(v)


def print_table(records):
    cols = ["kernel", "n_ops", "trip", "crit", "L_cmp", "L_ideal", "L_cpsat",
            "T", "T-L_ideal", "T-L_cpsat"]
    rows = []
    for r in records:
        if "error" in r:
            rows.append([r["kernel"], "ERROR", "-", "-", "-", "-", "-", "-", "-", "-"])
            continue
        rows.append([r["kernel"], r["n_ops"], r["trip_count"], r["crit_path"],
                     r["L_cmp"], r["L_ideal"], _fmt(r["L_cpsat"]), r["T"],
                     r["T_minus_Lideal"], _fmt(r["T_minus_Lcpsat"])])
    widths = [max(len(str(cols[i])), *(len(str(row[i])) for row in rows)) if rows
              else len(str(cols[i])) for i in range(len(cols))]
    line = "  ".join(str(cols[i]).ljust(widths[i]) for i in range(len(cols)))
    print(line)
    print("-" * len(line))
    for row in rows:
        print("  ".join(str(row[i]).ljust(widths[i]) for i in range(len(cols))))
    for r in records:
        if "error" in r:
            print("  ! %s: %s" % (r["kernel"], r["error"]))
        elif r.get("notes"):
            print("  · %s: %s" % (r["kernel"], "; ".join(r["notes"])))


def main(argv=None):
    parser = argparse.ArgumentParser(description="下界与 CP-SAT oracle（C-ORACLE@1）")
    parser.add_argument("--kernels", required=True, help="逗号分隔的 kernel 名")
    parser.add_argument("--out", default=None, help="JSON 数组输出路径")
    parser.add_argument("--cpsat-time-limit", type=float, default=30.0,
                        help="CP-SAT 单核时限秒（默认 30）")
    args = parser.parse_args(argv)

    from cgracc.ir.model import load_model
    model = load_model(os.path.join(os.getcwd(), MODEL_YAML))

    names = [k.strip() for k in args.kernels.split(",") if k.strip()]
    records = []
    any_compile_failed = False
    for kernel in names:
        if kernel not in KERNEL_SRC:
            print("未知 kernel：%s（跳过）" % kernel, file=sys.stderr)
            continue
        rec, compile_failed = process_kernel(kernel, model, args.cpsat_time_limit)
        any_compile_failed = any_compile_failed or compile_failed
        records.append(rec)

    print_table(records)

    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump(records, f, ensure_ascii=False, indent=2)

    return 1 if any_compile_failed else 0


if __name__ == "__main__":
    sys.exit(main())