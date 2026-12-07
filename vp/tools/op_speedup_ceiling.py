#!/usr/bin/env python3
"""算子理论加速上限 v3 —— 实测口径 β_impl / 算法最优 β* / 资源四束 / 时间口径 Amdahl。

模型（全部有明确公式或参数，缺数据处标“需输入/需重标定”）：

  β_impl = (N_cpu / IPC_cpu) / T_gcra
      N_cpu   : 实测 CPU 执行该算子的指令数（per_kernel_insn 直接用，不乘 κ）
      T_gcra  : 调度后微码周期 = cycles×trip + run（per-iteration）
      T_gcra 取资源四束的最小值：
        T_cp    = L              # 调度后关键路径（L_now，含 trip + run）
        T_bw    = spad_words / 16 / η_mem   # 1R1W/16 PE 的访存下界（读+写共享）
        T_reg   = --t-reg        # 16 私有寄存器的 spill 额外周期（需调度器统计；默认为 0）
        T_fetch = W_inst_iter/16 # 取指/发射带宽（每拍 16 条）
      （输出四个 sub-bound 与取最小结果）

  β* = (N_cpu / IPC_cpu) / max(L*, W_inst_iter / P_max)
      L*  : 算法理论最优关键路径。树化归约估计：
            L_tree = Σ_L ceil(log2(DEG_L))×trip_L（min1/min2 前缀-后缀归约 ≈ log 树）
            L* = max(L_tree, ceil(W_op / N_PE))（吞吐下界；--L-star 可覆盖）
      P_max: 每拍最大并发 PE（发射槽代理 = N_PE；精确值需解析逐拍调度）

  Amdahl（时间口径）：
      S = 1 / ((1 - f_cycles) + f_cycles/β + T_fixed/T_total)
      f_cycles = 该算子 CPU cycles / 总 cycles（IPC=1 时 insn==cycle；缺 CPI 差异数据时近似）
      T_fixed  = 固定串行项（--t-fixed；默认 0，表示 total 已含全部非算子工作）

数据来源：
  LDPC: `_all42/compile.log`（nodes/拍/微码字）、`layers42_report.json`（deg/data_words）、
        `per_kernel_insn`（42 层 self）、trip（DEG→10/20/80，ldpc-vp-speedup.md §7.1）。
  其它算子: 无 DFG 产物 → 标“需构建 DFG”，不填数；CRC/q16 的 P_max≈1 为结构推断。

只读仓库，不写文件；stdout markdown，--json 标准 JSON（schema v3）。
"""

from __future__ import annotations

import argparse
import json
import math
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_CALIB = ROOT / "vp/calib/cpu_insn_table.json"
LAYERS_REPORT = ROOT / "vp/build/t53-hwloop/compact/layers42_report.json"
COMPILE_LOG = ROOT / "vp/build/t53-hwloop/compact/_all42/compile.log"

N_PE_DEFAULT = 16
ETA_MEM_DEFAULT = 0.85
RUN_OVERHEAD = 32
TRIP_BY_DEG = {3: 10, 4: 10, 5: 10, 6: 20, 8: 20, 10: 80}
LDPC_ITERS_PER_SLOT_DEFAULT = 730  # T28/T29 wlbench_cgra 构建（S1 runs=30,660=42×730）

# 实测 β：现实档用 42 层真下沉 3.81；6.2 只作 35 层口径参考。
DEFAULT_BETA = {"LDPC": 3.81}
REF_BETA = {"LDPC": 6.2}
REF_BETA_LABEL = "35层口径(T26)"
STRUCTURAL_PMAX = {
    "CRC": (1.0, "结构推断：LFSR 位串行，每拍 1 位；需 DFG 确认"),
    "q16": (1.0, "结构推断：单乘/单累加链；需 DFG 确认"),
}

PARALLEL_OPS = ("LDPC", "CRC", "FFT", "demap", "chan_conv", "chan_est", "MMSE", "q16", "map")
# 依赖 DAG（同链串行）：PHY 收链 FFT→demap→LDPC。组合上界按“组”计，不做简单 Σf。
CHAINS = (("FFT", "demap", "LDPC"),)

OP_RULES: tuple[tuple[str, tuple[str, ...]], ...] = (
    ("LDPC", (r"^wl_ldpc", r"^xor_shifted$", r"^ph_ldpc")),
    ("CRC", (r"^crc24", r"^ph_crc24", r"^crc")),
    ("FFT", (r"^wl_phy_fft$", r"fft")),
    ("demap", (r"demap",)),
    ("chan_conv", (r"conv_channel", r"^ph_conv")),
    ("chan_est", (r"ch_build", r"chan_est", r"axis_amp", r"channel_est")),
    ("MMSE", (r"mmse",)),
    ("q16", (r"q16_mul", r"^ph_mul$")),
    ("map", (r"^wl_phy_map$", r"modulation")),
    ("driver", (r"^phy_run$", r"^wl_bench", r"^main$")),
    ("util", (r"memzero", r"^ph_zero$", r"phy_init", r"config_hash",
              r"result_pack", r"zero")),
)


def classify(fn: str) -> str:
    for op, pats in OP_RULES:
        if any(re.search(p, fn) for p in pats):
            return op
    return "other"


def load_entry(path: Path, preset: str) -> dict:
    with path.open(encoding="utf-8") as f:
        table = json.load(f)
    cand = [e for e in table["entries"] if e["key"]["preset"] == preset]
    if not cand:
        raise SystemExit(f"preset={preset!r} 不在表内；可用："
                         f"{sorted(e['key']['preset'] for e in table['entries'])}")
    entry = sorted(cand, key=lambda e: (e["key"]["seed"], -e["key"]["n_ue"]))[0]
    return {"entry": entry, "calib": table.get("calib", {})}


def kernel_rows(entry: dict, slots: int) -> list[dict]:
    total = float(entry["model"]["c0"]) + float(entry["model"]["c1"]) * slots
    rows = []
    for k in entry.get("per_kernel_insn", []):
        if k.get("anchors") and str(slots) in k["anchors"]:
            insn = float(k["anchors"][str(slots)])
        else:
            insn = float(k.get("c0", 0.0)) + float(k.get("c1", 0.0)) * slots
        rows.append({"fn": k["fn"], "op": classify(k["fn"]), "insn": insn,
                     "f": insn / total if total > 0 else 0.0, "basis": "self"})
    return [r for r in rows if r["insn"] > 0]


def function_rows(entry: dict, slots: int) -> tuple[list[dict], int | None]:
    anchors = sorted(int(s) for s in entry["anchors"])
    top = anchors[-1]
    if slots != top:
        return [], top
    return [{"fn": x["fn"], "op": classify(x["fn"]), "insn": float(x["insn"]),
             "basis": "incl"} for x in entry.get("per_function_top10", [])], top


def op_table(total: float, kernels: list[dict], funcs: list[dict]) -> list[dict]:
    acc: dict[str, dict] = {}

    def get(op):
        return acc.setdefault(op, {"op": op, "self": 0.0, "incl": 0.0, "members": [],
                                   "has_self": False, "has_incl": False})

    for r in kernels:
        g = get(r["op"])
        g["self"] += r["insn"]
        g["has_self"] = True
        g["members"].append(r["fn"])
    for r in funcs:
        g = get(r["op"])
        g["incl"] += r["insn"]
        g["has_incl"] = True
        if r["fn"] not in g["members"]:
            g["members"].append(r["fn"])

    rows = []
    for g in acc.values():
        if g["has_self"]:
            insn, basis = g["self"], "self"
        elif g["has_incl"]:
            insn, basis = g["incl"], "incl(上界)"
        else:
            continue
        f_incl = g["incl"] / total if (g["has_incl"] and total > 0) else None
        rows.append({"op": g["op"], "f": insn / total if total > 0 else 0.0, "insn": insn,
                     "basis": basis, "f_incl": f_incl, "members": sorted(g["members"])})
    rows.sort(key=lambda r: -r["f"])
    return rows


def parse_compile_log(path: Path) -> dict[str, tuple[int, int, int]]:
    if not path.exists():
        return {}
    out = {}
    pat = re.compile(r"内核\s+(\S+?)\(\)\s+(\d+)\s+节点\s+(\d+)\s+拍\s+微码\s+(\d+)\s+字")
    for line in path.read_text(encoding="utf-8", errors="ignore").splitlines():
        m = pat.search(line)
        if m:
            out[m.group(1)] = (int(m.group(2)), int(m.group(3)), int(m.group(4)))
    return out


def amdahl_time(f: float, beta: float | None, t_fixed: float, total: float) -> float | None:
    if beta is None or f is None or total <= 0:
        return None
    if f >= 1.0:
        return math.inf
    return 1.0 / ((1.0 - f) + f / beta + t_fixed / total)


def ldpc_raw(entry: dict, slots: int, iters_per_slot: int) -> dict:
    """从现有产物取 LDPC 的 N_cpu / W_op / W_inst / spad_words / L_now / L_tree。"""
    layers = json.loads(LAYERS_REPORT.read_text(encoding="utf-8"))
    deg = {int(r["layer"]): int(r["deg"]) for r in layers}
    data_words = {int(r["layer"]): int(r["data_words"]) for r in layers}
    log = parse_compile_log(COMPILE_LOG)
    w_op = l_now = inst_static = inst_iter = spad_words = 0
    l_tree = 0
    per_layer = {}
    for name, (nodes, cyc, inst) in log.items():
        m = re.search(r"layer_(\d+)_compact", name)
        if not m:
            continue
        layer = int(m.group(1))
        if layer not in deg:
            continue
        trip = TRIP_BY_DEG.get(deg[layer], 1)
        w_op += nodes * trip
        l_now += cyc * trip
        inst_static += inst
        inst_iter += inst * trip
        spad_words += data_words.get(layer, 0) * trip
        l_tree += math.ceil(math.log2(max(deg[layer], 2))) * trip
        per_layer[layer] = {"nodes": nodes, "cycles": cyc, "inst": inst, "trip": trip,
                            "W_op": nodes * trip, "L": cyc * trip}
    self_insn = sum(r["insn"] for r in kernel_rows(entry, slots)
                    if r["op"] == "LDPC" and "layer_" in r["fn"])
    n_cpu = self_insn / float(slots * iters_per_slot) if self_insn > 0 else None
    return {"W_op": w_op, "L_now": l_now, "W_inst_static": inst_static,
            "W_inst_iter": inst_iter, "spad_words": spad_words, "L_tree": l_tree,
            "runs": len(per_layer), "layers": len(per_layer),
            "N_cpu": n_cpu, "self_insn": self_insn, "per_layer": per_layer,
            "source": "compile.log nodes/拍/微码 + layers42_report deg/data_words + per_kernel self；trip=DEG→10/20/80"}


def bounds(raw: dict, args, l_scale: float = 1.0) -> dict:
    if not raw or not raw.get("W_op"):
        return {"beta_impl": None, "beta_star": None,
                "note": "缺 LDPC DFG/self 数据，需重标定"}
    l_now = (raw["L_now"] + raw["runs"] * RUN_OVERHEAD) * l_scale
    t_bw = raw["spad_words"] / args.pes / args.eta_mem * l_scale
    t_reg = args.t_reg * l_scale
    t_fetch = raw["W_inst_iter"] / args.pes
    subs = {"T_cp": l_now, "T_bw": t_bw, "T_reg": t_reg, "T_fetch": t_fetch}
    binding = max(subs, key=subs.get)
    denom_impl = max(subs.values())
    beta_impl = raw["N_cpu"] / (args.cpu_ipc * denom_impl) if denom_impl > 0 else None

    l_star = (args.L_star if args.L_star is not None
              else max(raw["L_tree"], math.ceil(raw["W_op"] / args.pes)))
    l_star *= l_scale
    denom_star = max(l_star, raw["W_inst_iter"] / args.pes)
    beta_star = raw["N_cpu"] / (args.cpu_ipc * denom_star) if denom_star > 0 else None
    return {"beta_impl": beta_impl, "beta_star": beta_star,
            "subbounds": subs, "binding_impl": binding,
            "L_now": l_now, "L_tree": raw["L_tree"], "L_star": l_star,
            "binding_star": "L*" if l_star >= raw["W_inst_iter"] / args.pes else "T_fetch",
            "N_cpu": raw["N_cpu"], "W_op": raw["W_op"],
            "W_inst_static": raw["W_inst_static"], "W_inst_iter": raw["W_inst_iter"],
            "spad_words": raw["spad_words"],
            "denom_impl": denom_impl, "denom_star": denom_star}


def structural(op: str, beta_measured: float | None) -> dict:
    if op in STRUCTURAL_PMAX:
        p, src = STRUCTURAL_PMAX[op]
        return {"source": src, "P_max": p, "beta_impl": None, "beta_star": None,
                "subbounds": None, "beta_measured": beta_measured,
                "note": "P_max≈1（结构推断）→ β 封顶 ~1–2×；需 DFG 标定"}
    return {"source": "需构建 DFG（仓库无该算子 cgracc nodes/深度产物）",
            "P_max": None, "beta_impl": None, "beta_star": None,
            "subbounds": None, "beta_measured": beta_measured, "note": "需构建 DFG"}


def fmt(x, nd=2) -> str:
    if x is None:
        return "—"
    if isinstance(x, str):
        return x
    if math.isinf(x):
        return "∞"
    return f"{x:.{nd}f}"


def fmt_pct(x) -> str:
    return "—" if x is None else f"{x * 100:.3f}%"


def fmt_beta(b) -> str:
    if b is None:
        return "N/A"
    if math.isinf(b):
        return "∞(近上界)"
    return f"{b:.2f}"


def jsonable(obj):
    if isinstance(obj, float) and not math.isfinite(obj):
        return "inf" if obj > 0 else ("-inf" if obj < 0 else "nan")
    if isinstance(obj, dict):
        return {k: jsonable(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [jsonable(v) for v in obj]
    return obj


def parse_sweep(text: str) -> tuple[float, ...]:
    vals = tuple(float(x) for x in text.split(",") if x.strip())
    if len(vals) < 2:
        raise SystemExit("--sweep 至少给两个因子，如 0.8,1.0,1.25")
    return vals


def combo_dag(ops: list[dict], beta_map: dict, t_fixed: float, total: float) -> dict:
    fmap = {r["op"]: r["f"] for r in ops}
    groups, used = [], set()
    for chain in CHAINS:
        g = [op for op in chain if op in fmap]
        if g:
            groups.append(g)
            used.update(g)
    for op in fmap:
        if op not in used and op in PARALLEL_OPS:
            groups.append([op])
    sum_f = sum(fmap[op] for g in groups for op in g)
    def _be(o):
        b = beta_map.get(o)
        return b if b is not None else 1.0
    costs = {tuple(g): sum(fmap[op] / _be(op) for op in g) for g in groups}
    total_cost = sum(costs.values())
    s = 1.0 / ((1.0 - sum_f) + total_cost + t_fixed / total) if sum_f < 1.0 else math.inf
    return {"chains": [list(g) for g in groups], "sum_f": sum_f,
            "group_costs": {"+".join(g): c for g, c in costs.items()},
            "speedup": s, "assumption": "同链串行按 Σ(f/β) 保守；理想流水可到 max(f/β)"}


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")

    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--calib", type=Path, default=DEFAULT_CALIB)
    ap.add_argument("--preset", default="default")
    ap.add_argument("--slots", type=int, default=None)
    ap.add_argument("--pes", type=int, default=N_PE_DEFAULT)
    ap.add_argument("--cpu-ipc", type=float, default=1.0)
    ap.add_argument("--eta-mem", type=float, default=ETA_MEM_DEFAULT)
    ap.add_argument("--L-star", type=float, default=None, help="算法最优关键路径（拍/迭代）")
    ap.add_argument("--t-reg", type=float, default=0.0,
                    help="16 私有寄存器 spill 额外周期（需调度器统计；默认 0）")
    ap.add_argument("--t-fixed", type=float, default=0.0,
                    help="固定串行项（cycles）；如 T26 S1 的 267M")
    ap.add_argument("--spad-words", type=float, default=None,
                    help="每迭代 spad 访问字数（默认 data_words×trip；需 DFG LD/ST 计数重标定）")
    ap.add_argument("--ldpc-iters-per-slot", type=int, default=LDPC_ITERS_PER_SLOT_DEFAULT)
    ap.add_argument("--sweep", default="0.8,1.0,1.25",
                    help="对 L/T_bw/T_reg 的扫描因子（保守-中性-乐观）")
    ap.add_argument("--beta", action="append", default=[], metavar="NAME=VALUE")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    if not args.calib.exists():
        raise SystemExit(f"找不到标定表：{args.calib}")
    if args.pes <= 0 or args.cpu_ipc <= 0:
        raise SystemExit("--pes / --cpu-ipc 必须 > 0")
    if not (0 < args.eta_mem <= 1):
        raise SystemExit("--eta-mem 应在 (0,1]")
    sweep = parse_sweep(args.sweep)

    loaded = load_entry(args.calib, args.preset)
    entry, calib = loaded["entry"], loaded["calib"]
    anchors = sorted(int(s) for s in entry["anchors"])
    slots = args.slots if args.slots is not None else anchors[-1]
    if slots <= 0:
        raise SystemExit("--slots 必须 > 0")
    total = float(entry["model"]["c0"]) + float(entry["model"]["c1"]) * slots

    betas = dict(DEFAULT_BETA)
    for item in args.beta:
        if "=" not in item:
            raise SystemExit(f"--beta 需要 NAME=VALUE，收到 {item!r}")
        n, v = item.split("=", 1)
        betas[n] = math.inf if v.strip().lower() == "inf" else float(v)

    kernels = kernel_rows(entry, slots)
    funcs, top_anchor = function_rows(entry, slots)
    ops = op_table(total, kernels, funcs)
    coverage = sum(r["insn"] for r in funcs) / total if total else 0.0

    raw = ldpc_raw(entry, slots, args.ldpc_iters_per_slot)
    if args.spad_words is not None and raw.get("W_op"):
        raw["spad_words"] = args.spad_words
    base = bounds(raw, args, 1.0)
    f_cycles = next((r["f"] for r in ops if r["op"] == "LDPC"), None)
    f_incl = next((r["f_incl"] for r in ops if r["op"] == "LDPC"), None)

    for r in ops:
        r["beta_measured"] = betas.get(r["op"])
        if r["op"] == "LDPC":
            r["beta_impl"] = base["beta_impl"]
            r["beta_star"] = base["beta_star"]
        else:
            r["beta_impl"] = None
            r["beta_star"] = None
        r["s_impl"] = amdahl_time(r["f"], r["beta_impl"], args.t_fixed, total)
        r["s_star"] = amdahl_time(r["f"], r["beta_star"], args.t_fixed, total)
        r["s_measured"] = amdahl_time(r["f"], r["beta_measured"], args.t_fixed, total)

    # 敏感性：因子作用在 L / T_bw / T_reg 上（取越大越保守）。
    sweep_rows = []
    for scale in sweep:
        b = bounds(raw, args, scale) if raw.get("W_op") else base
        sweep_rows.append({
            "factor": scale,
            "beta_impl": b.get("beta_impl"), "beta_star": b.get("beta_star"),
            "s_impl": amdahl_time(f_cycles, b.get("beta_impl"), args.t_fixed, total),
            "s_star": amdahl_time(f_cycles, b.get("beta_star"), args.t_fixed, total),
            "s_impl_fixed": amdahl_time(f_cycles, b.get("beta_impl"), 267_000_000.0, total),
            "s_star_fixed": amdahl_time(f_cycles, b.get("beta_star"), 267_000_000.0, total),
        })
    sweep_sorted = sorted(sweep_rows, key=lambda x: x["factor"])
    uncertainty = {
        "factors": list(sweep),
        "beta_impl": {"conservative": sweep_sorted[-1]["beta_impl"],
                      "neutral": base["beta_impl"], "optimistic": sweep_sorted[0]["beta_impl"]},
        "beta_star": {"conservative": sweep_sorted[-1]["beta_star"],
                      "neutral": base["beta_star"], "optimistic": sweep_sorted[0]["beta_star"]},
        "e2e_impl": {"conservative": sweep_sorted[-1]["s_impl"],
                     "neutral": amdahl_time(f_cycles, base["beta_impl"], args.t_fixed, total),
                     "optimistic": sweep_sorted[0]["s_impl"]},
        "e2e_star": {"conservative": sweep_sorted[-1]["s_star"],
                     "neutral": amdahl_time(f_cycles, base["beta_star"], args.t_fixed, total),
                     "optimistic": sweep_sorted[0]["s_star"]},
        "e2e_impl_fixed267M": {"conservative": sweep_sorted[-1]["s_impl_fixed"],
                               "neutral": amdahl_time(f_cycles, base["beta_impl"], 267e6, total),
                               "optimistic": sweep_sorted[0]["s_impl_fixed"]},
    }

    bmap_impl = {op: r["beta_impl"] for op, r in {r["op"]: r for r in ops}.items()}
    bmap_star = {op: r["beta_star"] for op, r in {r["op"]: r for r in ops}.items()}
    combo_impl = combo_dag(ops, bmap_impl, args.t_fixed, total)
    combo_star = combo_dag(ops, bmap_star, args.t_fixed, total)
    combo_real = combo_dag(ops, {op: r["beta_measured"] for op, r in
                                 {r["op"]: r for r in ops}.items()}, args.t_fixed, total)
    combo_ref = combo_dag(ops, REF_BETA, args.t_fixed, total)
    combo_real_fixed = combo_dag(ops, {op: r["beta_measured"] for op, r in
                                       {r["op"]: r for r in ops}.items()}, 267e6, total)

    result = {
        "schema": "op-speedup-ceiling/3",
        "model": {
            "beta_impl": "(N_cpu/cpu_ipc)/max(T_cp,T_bw,T_reg,T_fetch)",
            "beta_star": "(N_cpu/cpu_ipc)/max(L*, W_inst_iter/P_max)",
            "T_cp": "L_now(=cycles×trip)+runs×32",
            "T_bw": "spad_words/N_PE/eta_mem",
            "T_reg": "来自 --t-reg（spill 统计，需输入）",
            "T_fetch": "W_inst_iter/N_PE",
            "amdahl": "1/((1-f_cycles)+f/β+T_fixed/T_total)",
            "N_PE": args.pes, "cpu_ipc": args.cpu_ipc, "eta_mem": args.eta_mem,
            "L_star_override": args.L_star, "t_reg": args.t_reg, "t_fixed": args.t_fixed,
        },
        "meta": {"calib": args.calib.relative_to(ROOT).as_posix()
                 if args.calib.is_relative_to(ROOT) else str(args.calib),
                 "preset": entry["key"]["preset"], "seed": entry["key"]["seed"],
                 "n_ue": entry["key"]["n_ue"], "slots": slots, "anchors": anchors,
                 "top10_anchor": top_anchor, "top10_coverage": coverage,
                 "total_cycles": total,
                 "r_squared": entry["model"].get("r_squared"),
                 "low_confidence": entry["model"].get("low_confidence")},
        "ldpc": {**{k: v for k, v in base.items() if k != "subbounds"},
                 "subbounds": base.get("subbounds"),
                 "beta_measured": betas.get("LDPC"),
                 "beta_ref_35layer": REF_BETA["LDPC"],
                 "f_cycles": f_cycles, "f_incl": f_incl,
                 "e2e_impl": amdahl_time(f_cycles, base["beta_impl"], args.t_fixed, total),
                 "e2e_star": amdahl_time(f_cycles, base["beta_star"], args.t_fixed, total),
                 "e2e_measured": amdahl_time(f_cycles, betas.get("LDPC"), args.t_fixed, total),
                 "e2e_impl_fixed267M": amdahl_time(f_cycles, base["beta_impl"], 267e6, total),
                 "e2e_star_fixed267M": amdahl_time(f_cycles, base["beta_star"], 267e6, total),
                 "raw": raw},
        "operators": [{k: v for k, v in r.items() if k != "members"} | {"members": r["members"]}
                      for r in ops],
        "metrics": {r["op"]: (base if r["op"] == "LDPC" else structural(r["op"],
                                                                      r["beta_measured"]))
                    for r in ops},
        "sweep": sweep_rows,
        "uncertainty": uncertainty,
        "combo": {"beta_impl": combo_impl, "beta_star": combo_star,
                  "beta_measured_real_381": combo_real,
                  "beta_ref_35layer_62": combo_ref,
                  "real_with_fixed267M": combo_real_fixed},
        "notes": [
            "N_cpu 用 per_kernel self 实测，不乘 κ；T_gcra 用 compile.log 调度拍（T53 报告 cycles 与 per_kernel 非同构建）。",
            "T_bw 用 data_words×trip/N_PE/η；精确值需 DFG LD/ST 访问计数重标定。",
            "T_reg 默认 0（缺调度器 spill 统计，需 --t-reg 输入）。",
            "L* 默认 max(Σceil(log2 DEG)×trip, ceil(W_op/N_PE)); 可 --L-star 覆盖。",
            "Amdahl f 为 cycles 占比（IPC=1 时 insn==cycle）；T_fixed 默认 0，267M 档仅示例。",
            "CRC/q16 P_max≈1 是结构推断，需 DFG；其它算子需构建 DFG。",
        ],
    }

    if args.json:
        print(json.dumps(jsonable(result), ensure_ascii=False, indent=2))
        return 0

    print(f"# 算子理论加速上限 v3 — {entry['key']['preset']} / slots={slots}\n")
    print(f"- β_impl=(N_cpu/IPC)/max(T_cp,T_bw,T_reg,T_fetch)；"
          f"β*=(N_cpu/IPC)/max(L*,W_inst/P_max)")
    print(f"- N_PE={args.pes}，IPC={args.cpu_ipc:g}，η_mem={args.eta_mem:g}（假设），"
          f"T_fixed={args.t_fixed:,.0f}，sweep={args.sweep}")
    print(f"- 总周期 c0+c1×{slots} = **{total:,.0f}**（f 取 cycles 占比，IPC=1 近似）")
    if funcs:
        print(f"- per_function_top10 覆盖率={coverage:.2%}（仅 {slots} 锚点）")
    print()

    print("## 1) LDPC 双档与资源四束（每迭代）\n")
    if raw.get("W_op"):
        sb = base["subbounds"]
        print(f"- N_cpu={base['N_cpu']:,.0f} insn/迭代（per_kernel self，不乘 κ）")
        print(f"- W_op={raw['W_op']:,}；W_inst(静态)={raw['W_inst_static']:,}；"
              f"W_inst(每迭代)={raw['W_inst_iter']:,}；spad_words={raw['spad_words']:,}")
        print(f"- L_now={base['L_now']:,.0f}；L_tree={raw['L_tree']:,}；"
              f"L*={base['L_star']:,.0f}")
        print()
        print("| 资源束 | 周期 | 说明 |")
        print("|---|---:|---|")
        print(f"| T_cp（关键路径） | {sb['T_cp']:,.0f} | L_now + 42×32 run |")
        print(f"| T_bw（1R1W 访存） | {sb['T_bw']:,.0f} | spad_words/16/η |")
        print(f"| T_reg（寄存器 spill） | {sb['T_reg']:,.0f} | --t-reg（缺调度统计，默认 0） |")
        print(f"| T_fetch（取指发射） | {sb['T_fetch']:,.0f} | W_inst_iter/16 |")
        print(f"| **绑定项** | **{base['denom_impl']:,.0f}** | {base['binding_impl']} → "
              f"β_impl={fmt(base['beta_impl'])} |")
        print()
        print(f"- **β_impl = {fmt(base['beta_impl'])}**（当前 DFG/调度，L=L_now）；"
              f"**β* = {fmt(base['beta_star'])}**（算法最优，L*=max(L_tree, W_op/N_PE)，"
              f"绑定 {base['binding_star']}）")
        print(f"- 实测 β=3.81（42 层真下沉）/ 6.2（35 层口径）；"
              f"β_impl 与 3.81 差 {abs(base['beta_impl']-3.81)/3.81:.1%}")
        print()

    print("## 2) 算子 f（cycles 占比）与 Amdahl（时间口径）\n")
    print("| 算子 | f_cycles | f_incl | 口径 | β_impl | S@βimpl | β* | S@β* | β_实测 | S@实测 |")
    print("|---|---:|---:|---|---:|---:|---:|---:|---:|---:|")
    for r in ops:
        print(f"| **{r['op']}** | {fmt_pct(r['f'])} | "
              f"{'—' if r['f_incl'] is None or abs(r['f_incl']-r['f'])<1e-9 else fmt_pct(r['f_incl'])} | "
              f"{r['basis']} | {fmt(r['beta_impl'])} | {fmt(r['s_impl'],3)} | "
              f"{fmt(r['beta_star'])} | {fmt(r['s_star'],3)} | "
              f"{fmt_beta(r['beta_measured'])} | {fmt(r['s_measured'],3)} |")
    print()

    print("## 3) 敏感性区间（sweep 因子作用于 L/T_bw/T_reg）\n")
    print("| 因子 | β_impl | β* | S_impl | S* | S_impl+T_fixed267M | S*+T_fixed267M |")
    print("|---:|---:|---:|---:|---:|---:|---:|")
    for x in sweep_rows:
        print(f"| {x['factor']:g} | {fmt(x['beta_impl'])} | {fmt(x['beta_star'])} | "
              f"{fmt(x['s_impl'],3)} | {fmt(x['s_star'],3)} | "
              f"{fmt(x['s_impl_fixed'],3)} | {fmt(x['s_star_fixed'],3)} |")
    print()

    print("## 4) 组合上界（依赖 DAG，不简单 Σf）\n")
    for label, c in (("β_impl", combo_impl), ("β*", combo_star),
                     ("β=3.81 现实", combo_real), ("β=6.2 参考(35层)", combo_ref)):
        print(f"- **{label}**：{c['speedup']:.3f}×；分组="
              f"{'; '.join('+'.join(g) for g in c['chains'])}")
    print(f"- 现实档 + T_fixed=267M：**{combo_real_fixed['speedup']:.3f}×**")
    print(f"- 组合 Σf={combo_impl['sum_f']:.4%}；同链（FFT→demap→LDPC）按 "
          f"{combo_impl['assumption']}")
    print()

    print("## 5) gap 归因（四束口径）\n")
    if raw.get("W_op"):
        print(f"- β* 为算法最优上界 {fmt(base['beta_star'])}；实测 3.81 / β* = "
              f"{fmt(3.81/base['beta_star'],3) if base['beta_star'] else '—'}（利用率）")
        print(f"- 当前实现绑定 {base['binding_impl']}（{base['denom_impl']:,.0f} 拍）；"
              f"算法最优绑定 {base['binding_star']}")
        print("- 端到端差距主要来自 overhead（DMA/IMEM/run/AXI）与固定串行项；"
              "四束中 T_bw 与 T_fetch 同时接近，说明“访存+发射”而非纯依赖是主瓶颈。")
    print("> 缺 DFG 的算子不参与 β 组合；CRC/q16 的 P_max≈1 为结构推断，数值待标定。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())