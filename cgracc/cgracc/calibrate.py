"""S6：校准回灌（profile 实测 → 代价模型 / 生成物）+ 预测 vs 实测自动报告。

把 S5 `configs/anchors.json` 里暴露的两个离群项（S4 `est` 未校准 ≈35×、
Viterbi `prep` 粗估 150 vs 实测 2 拍/步）**回灌到生成物与模型**，形成
「实测 → 校准表 → 生成物 → 预测误差」的闭环：

- **校准表** `cgracc/configs/calibration.json`（schema 1）：
  * `rtdesc.wifi_ldpc`：`est(shape, iter) = groups * (a + b*iter)`，
    `a_x10/b_x10`（放大 10 倍的整数，生成物无浮点）；`points` 是 S4 门禁
    9 组实测（3 码长 × iter 1/2/3），`fit` 记 OLS 拟合后的 MAPE/max；
  * `socsched.wifi_viterbi_step`：`op_overrides.prep = 2`（有效 CPU 占用 =
    实测净节省 2.0 拍/步，含 `s3_run` 派发开销抵消；S3.1 原为 150 粗估）；
  * `revisions`：回灌历史（收敛轨迹）。
- **拟合** `fit_calibration()`：对带 `points` 的 rtdesc 条目做最小二乘
  （`y = meas/groups` 对 `max_iter` 线性回归）→ 写回 `a_x10/b_x10/fit`；
  socsched 条目从锚点实测更新 `op_overrides`。
- **回灌生成物** `regen_generated()`：
  * `wlbench_cgra/core/rtdesc_wifi_ldpc.h`：`rd_shape_t` 增
    `est_base_x10/est_per_iter_x10`，`rd_job_est` 缺省走校准式
    `groups*(a_x10+b_x10*iter)/10`（`--calibration`）；
  * `wlbench_cgra/core/s3_viterbi_step.h`：`socsched_gen --calibration`
    覆盖 `prep` cycles（步骤表预测值随实测校准）。
- **预测 vs 实测报告** `build_report()`：校准前后合并 MAPE/max/离群数 +
  rtdesc 9 点逐项误差；`report` 子命令写 JSON/Markdown。

CLI::

    python3 -m cgracc.calibrate fit    [--calibration …] [--write]
    python3 -m cgracc.calibrate apply  [--calibration …] [--check]
    python3 -m cgracc.calibrate report [--anchors …] [--calibration …]
                                       [--json …] [--md …]
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any, Mapping, Sequence

from .dse import format_prediction_error, prediction_error

SCHEMA = 1
_WORKSPACE = Path(__file__).resolve().parents[2]   # <repo>
_CGRACC = Path(__file__).resolve().parents[1]      # <repo>/cgracc
DEFAULT_CALIBRATION = _CGRACC / "configs" / "calibration.json"
DEFAULT_ANCHORS = _CGRACC / "configs" / "anchors.json"


# ---------------------------------------------------------------------------
# 存取
# ---------------------------------------------------------------------------


def load_calibration(path: str | Path | None = None) -> dict:
    p = Path(path) if path is not None else DEFAULT_CALIBRATION
    d = json.loads(p.read_text(encoding="utf-8"))
    if int(d.get("schema", 0)) != SCHEMA:
        raise ValueError(f"校准表 schema 不支持: {d.get('schema')}")
    d.setdefault("rtdesc", {})
    d.setdefault("socsched", {})
    return d


def save_calibration(cal: Mapping[str, Any], path: str | Path | None = None) -> Path:
    p = Path(path) if path is not None else DEFAULT_CALIBRATION
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(json.dumps(cal, ensure_ascii=False, indent=1) + "\n",
                 encoding="utf-8")
    return p


def calibration_for_spec(cal: Mapping[str, Any], section: str,
                         spec: str | Path) -> tuple[str, dict] | tuple[None, None]:
    name = Path(spec).name
    for key, entry in (cal.get(section) or {}).items():
        if Path(str(entry.get("spec", ""))).name == name:
            return key, entry
    return None, None


# ---------------------------------------------------------------------------
# 拟合
# ---------------------------------------------------------------------------


def predict_rtdesc_est(entry: Mapping[str, Any], groups: int, max_iter: int,
                       n: int | None = None) -> int:
    """与生成物 C 代码一致的整数估算：`groups*(a_x10 + b_x10*iter) / 10`。

    entry 带 per_shape（C12 起按码长拟合）时须给 n；否则用全局 a/b（旧表）。
    """
    ps = entry.get("per_shape")
    if ps is not None:
        if n is None:
            raise ValueError("per_shape 校准需要 n 参数")
        row = ps[str(int(n))]
        a, b = int(row["a_x10"]), int(row["b_x10"])
    else:
        a = int(entry["a_x10"])
        b = int(entry["b_x10"])
    return int(groups) * (a + b * int(max_iter)) // 10


def fit_rtdesc_est(points: Sequence[Mapping[str, Any]]) -> dict:
    """最小二乘拟合 `meas/groups = a + b*max_iter`（返回 a/b + x10 整数 + 误差）。"""
    pts = [(int(p["groups"]), int(p["max_iter"]), float(p["meas"])) for p in points]
    if len(pts) < 2:
        raise ValueError("rtdesc 校准至少需要 2 个实测点")
    xs = [float(p[1]) for p in pts]
    ys = [p[2] / p[0] for p in pts]
    n = len(pts)
    xbar = sum(xs) / n
    ybar = sum(ys) / n
    denom = sum((x - xbar) ** 2 for x in xs)
    if denom == 0:
        raise ValueError("rtdesc 校准点的 max_iter 无变化，无法拟合斜率")
    b = sum((x - xbar) * (y - ybar) for x, y in zip(xs, ys)) / denom
    a = ybar - b * xbar
    a_x10 = int(round(a * 10.0))
    b_x10 = int(round(b * 10.0))
    if a_x10 < 0 or b_x10 <= 0:
        raise ValueError(f"拟合结果非法: a_x10={a_x10}, b_x10={b_x10}")
    errs = []
    for g, it, m in pts:
        pred = int(g) * (a_x10 + b_x10 * int(it)) // 10
        errs.append((pred - m) / m * 100.0 if m else 0.0)
    abs_e = [abs(e) for e in errs]
    return {
        "a": a, "b": b, "a_x10": a_x10, "b_x10": b_x10,
        "fit": {
            "method": "ols_per_group_linear",
            "n": n,
            "mape_pct": sum(abs_e) / len(abs_e),
            "max_abs_pct": max(abs_e),
        },
    }


def fit_rtdesc_est_per_shape(points: Sequence[Mapping[str, Any]]) -> dict:
    """按码长（n）分组的比例模型拟合：`meas/groups = b*max_iter`（a=0）。

    H-07 后三码长的每组每迭代拍数分叉（648 ≈1.76k / 1296 ≈1.58k / 1944 ≈1.69k），
    全局单式混拟合已失效；而组内线性拟合的截距为负（1296 iter=1 每组 1,584 低于
    增量 1,653 —— msg_zero 免清零使首轮特别便宜），且生成物 est_base_x10 是
    uint32 无法存负值 → 采用比例模型（est_base_x10=0，est = groups*b*iter），
    9 点 MAPE ≈0.7%。返回 per_shape（n 字符串键）+ merged 误差摘要。
    """
    by_n: dict[int, list[Mapping[str, Any]]] = {}
    for p in points:
        by_n.setdefault(int(p["n"]), []).append(p)
    if len(by_n) < 1:
        raise ValueError("rtdesc 校准点缺 n 字段")
    per_shape: dict[str, Any] = {}
    errs: list[float] = []
    for n in sorted(by_n):
        pts = by_n[n]
        xs = [float(p["max_iter"]) for p in pts]
        ys = [float(p["meas"]) / int(p["groups"]) for p in pts]
        denom = sum(x * x for x in xs)
        if denom == 0:
            raise ValueError(f"n={n} 校准点 max_iter 全为 0")
        b = sum(x * y for x, y in zip(xs, ys)) / denom
        b_x10 = int(round(b * 10.0))
        if b_x10 <= 0:
            raise ValueError(f"n={n} 比例拟合非法: b_x10={b_x10}")
        row_errs = []
        for p in pts:
            pred = int(p["groups"]) * b_x10 * int(p["max_iter"]) // 10
            m = float(p["meas"])
            row_errs.append((pred - m) / m * 100.0 if m else 0.0)
        abs_r = [abs(e) for e in row_errs]
        per_shape[str(n)] = {"a_x10": 0, "b_x10": b_x10,
                             "fit": {"method": "ols_per_group_ratio",
                                     "n": len(pts),
                                     "mape_pct": sum(abs_r) / len(abs_r),
                                     "max_abs_pct": max(abs_r)}}
        errs.extend(row_errs)
    abs_e = [abs(e) for e in errs]
    merged = {"method": "ols_per_group_ratio_per_shape",
              "n": len(errs),
              "mape_pct": sum(abs_e) / len(abs_e),
              "max_abs_pct": max(abs_e)}
    return {"per_shape": per_shape, "fit": merged}


def _anchor_by_key(anchors: Sequence[Mapping[str, Any]], key: str) -> dict:
    for row in anchors:
        if str(row.get("name", "")).startswith(key) or key in str(row.get("name", "")):
            return dict(row)
    raise KeyError(f"anchors 中未找到锚点: {key}")


def fit_calibration(cal: dict, anchors: Sequence[Mapping[str, Any]] | None = None) -> dict:
    """按校准表里的 points / 锚点键重拟合参数（就地更新 cal 并返回摘要）。"""
    summary: dict[str, Any] = {}
    for key, entry in (cal.get("rtdesc") or {}).items():
        pts = entry.get("points") or []
        if not pts:
            continue
        n_set = {int(p["n"]) for p in pts if "n" in p}
        if len(n_set) > 1:
            # C12 起按码长分别拟合（H-07 后各组拍数分叉；生成物本就 per-shape）
            fit = fit_rtdesc_est_per_shape(pts)
            entry["model"] = "est(shape, iter) = groups * (a_s + b_s * iter)（per-shape OLS）"
            entry["per_shape"] = fit["per_shape"]
            entry.pop("a_x10", None)
            entry.pop("b_x10", None)
            entry["fit"] = fit["fit"]
            summary[f"rtdesc.{key}"] = {
                "per_shape": {k: v["fit"]["mape_pct"]
                              for k, v in fit["per_shape"].items()},
                **fit["fit"]}
        else:
            fit = fit_rtdesc_est(pts)
            entry["a_x10"] = fit["a_x10"]
            entry["b_x10"] = fit["b_x10"]
            entry["fit"] = fit["fit"]
            summary[f"rtdesc.{key}"] = {
                "a": fit["a"], "b": fit["b"],
                "a_x10": fit["a_x10"], "b_x10": fit["b_x10"], **fit["fit"]}
    for key, entry in (cal.get("socsched") or {}).items():
        ref = entry.get("anchor")
        if not ref:
            continue
        row = _anchor_by_key(anchors or [], str(ref.get("key", "")))
        op = str(entry.get("calibrated_op", "prep"))
        v = float(row["meas"])
        iv = int(round(v))
        entry.setdefault("op_overrides", {})[op] = iv if abs(v - iv) < 1e-9 else v
        ref["meas"] = v
        summary[f"socsched.{key}"] = {op: entry["op_overrides"][op]}
    return summary


# ---------------------------------------------------------------------------
# 回灌：重生成生成物
# ---------------------------------------------------------------------------


def _regen_rtdesc(root: Path, cal: dict) -> tuple[Path, str, str]:
    from .rtdesc import emit_header, load_spec

    spec = root / "cgracc" / "workloads" / "wifi_ldpc_shapes.json"
    out = root / "wlbench_cgra" / "core" / "rtdesc_wifi_ldpc.h"
    reg = load_spec(spec, cal)
    text = emit_header(reg, source=spec.name)
    old = out.read_text(encoding="utf-8") if out.is_file() else ""
    return out, old, text


def _regen_s3(root: Path, cal: dict) -> tuple[Path, str, str]:
    from .archreg import load_arch
    from .ir.workload import Workload
    from .memplan_gen import _guard_for
    from .socsched import plan_schedule
    from .socsched_gen import apply_op_overrides, emit_header

    spec = root / "cgracc" / "workloads" / "viterbi_step.json"
    out = root / "wlbench_cgra" / "core" / "s3_viterbi_step.h"
    entry_key, entry = calibration_for_spec(cal, "socsched", spec)
    cal_note = ""
    wl = Workload.load(spec)
    if entry is not None:
        ov = dict(entry.get("op_overrides") or {})
        before = {o.id: o.cycles for o in wl.ops if o.id in ov}
        wl = apply_op_overrides(wl, ov)
        cal_note = ", ".join(
            f"{k}: {before.get(k, '?'):g} -> {float(ov[k]):g}" for k in sorted(ov))
    model, _ = load_arch(
        "gpcp_4x4_tiled", [root / "GPCP_RTL" / "compiler" / "targets"])
    plan = plan_schedule(wl, model)
    text = emit_header(plan, guard=_guard_for(out), source=spec.name,
                       cal_note=cal_note)
    old = out.read_text(encoding="utf-8") if out.is_file() else ""
    return out, old, text


def regen_generated(cal_path: str | Path | None = None, *,
                    root: str | Path | None = None,
                    write: bool = True) -> dict:
    """把校准表回灌到两个生成物（rtdesc 头 / s3 viterbi 步表）。

    返回 `{path: status}`，status ∈ ``written`` / ``unchanged`` / ``stale``
    （``write=False`` 时不落盘，供 `apply --check`）。
    """
    root_p = Path(root) if root is not None else _WORKSPACE
    cal = load_calibration(cal_path)
    out: dict[str, str] = {}
    for fn in (_regen_rtdesc, _regen_s3):
        path, old, new = fn(root_p, cal)
        rel = str(path.relative_to(root_p)).replace("\\", "/")
        if old == new:
            out[rel] = "unchanged"
        elif write:
            path.write_text(new, encoding="utf-8", newline="\n")
            out[rel] = "written"
        else:
            out[rel] = "stale"
    return {"files": out, "stale": sorted(k for k, v in out.items() if v == "stale")}


# ---------------------------------------------------------------------------
# 预测 vs 实测报告（校准前后）
# ---------------------------------------------------------------------------


def _after_pred(row: Mapping[str, Any], cal: Mapping[str, Any]) -> float:
    name = str(row.get("name", ""))
    if "viterbi" in name:
        entry = (cal.get("socsched") or {})["wifi_viterbi_step"]
        op = str(entry.get("calibrated_op", "prep"))
        return float((entry.get("op_overrides") or {})[op])
    if "9-job" in name or "makespan" in name:
        entry = (cal.get("rtdesc") or {})["wifi_ldpc"]
        pts = entry.get("points") or []
        return float(sum(predict_rtdesc_est(entry, p["groups"], p["max_iter"],
                                           n=int(p["n"]))
                         for p in pts))
    return float(row["pred"])


def build_report(anchors_path: str | Path | None = None,
                 cal_path: str | Path | None = None) -> dict:
    ap = Path(anchors_path) if anchors_path is not None else DEFAULT_ANCHORS
    cp = Path(cal_path) if cal_path is not None else DEFAULT_CALIBRATION
    raw = json.loads(ap.read_text(encoding="utf-8"))
    rows = list(raw.get("anchors", raw if isinstance(raw, list) else []))
    cal = load_calibration(cp)

    before = prediction_error(rows)
    after_rows = []
    for r in rows:
        rr = dict(r)
        if not rr.get("include", True):
            rr["pred"] = _after_pred(rr, cal)
            rr["include"] = True
            rr["note"] = (str(rr.get("note", "")) + "；S6 回灌后").strip("；")
        after_rows.append(rr)
    after = prediction_error(after_rows)

    entry = (cal.get("rtdesc") or {})["wifi_ldpc"]
    kcyc = int(entry.get("kernel_cycles", 353))
    points = []
    for p in entry.get("points") or []:
        g, it, m = int(p["groups"]), int(p["max_iter"]), float(p["meas"])
        pred = predict_rtdesc_est(entry, g, it, n=int(p.get("n", 0)))
        points.append({
            "n": int(p.get("n", 0)), "groups": g, "max_iter": it,
            "meas": m, "pred": pred,
            "err_pct": (pred - m) / m * 100.0 if m else 0.0,
            "uncal_pred": g * kcyc * it,
            "uncal_err_pct": (g * kcyc * it - m) / m * 100.0 if m else 0.0,
        })
    pe = [abs(x["err_pct"]) for x in points]
    rtdesc_fit = {
        "n": len(points),
        "mape_pct": sum(pe) / len(pe) if pe else 0.0,
        "max_abs_pct": max(pe) if pe else 0.0,
        "before_mape_pct": (sum(abs(x["uncal_err_pct"]) for x in points) / len(points)
                            if points else 0.0),
    }
    soc = (cal.get("socsched") or {}).get("wifi_viterbi_step", {})
    return {
        "schema": 1,
        "anchors": str(ap.name),
        "calibration": str(cp.name),
        "before": {"n": before["n"], "mape_pct": before["mape"],
                   "max_abs_pct": before["max_abs_pct"],
                   "excluded": before["excluded"]},
        "after": {"n": after["n"], "mape_pct": after["mape"],
                  "max_abs_pct": after["max_abs_pct"],
                  "excluded": after["excluded"]},
        "convergence": [
            {"stage": "S1–S5 模型（未回灌）", "n": before["n"],
             "mape_pct": before["mape"], "max_abs_pct": before["max_abs_pct"],
             "excluded": before["excluded"]},
            {"stage": "S6 回灌后", "n": after["n"],
             "mape_pct": after["mape"], "max_abs_pct": after["max_abs_pct"],
             "excluded": after["excluded"]},
        ],
        "rtdesc_points": points,
        "rtdesc_fit": rtdesc_fit,
        "rtdesc_est": {
            "per_shape": {k: {"a_x10": int(v["a_x10"]), "b_x10": int(v["b_x10"]),
                              "mape_pct": v["fit"]["mape_pct"]}
                          for k, v in (entry.get("per_shape") or {}).items()} or None,
            "a_x10": entry.get("a_x10"), "b_x10": entry.get("b_x10"),
            "a": (entry.get("a_x10") / 10.0) if entry.get("a_x10") is not None else None,
            "b": (entry.get("b_x10") / 10.0) if entry.get("b_x10") is not None else None},
        "socsched_cal": {"workload": "wifi_viterbi_step",
                         "op_overrides": dict(soc.get("op_overrides") or {})},
        "rows_after": after["rows"],
        "rows_before": before["rows"],
    }


def format_report_md(rep: Mapping[str, Any]) -> str:
    L: list[str] = []
    L.append("# S6 预测 vs 实测校准报告（自动生成）")
    L.append("")
    L.append(f"- anchors: `{rep['anchors']}`；calibration: `{rep['calibration']}`")
    L.append("")
    L.append("## 1. 收敛（合并锚点）")
    L.append("")
    L.append("| 阶段 | 有效锚点 n | MAPE | max abs | 离群(排除) |")
    L.append("|---|---:|---:|---:|---:|")
    for c in rep["convergence"]:
        L.append(f"| {c['stage']} | {c['n']} | {c['mape_pct']:.2f}% | "
                 f"{c['max_abs_pct']:.2f}% | {c['excluded']} |")
    L.append("")
    L.append("## 2. rtdesc est 回灌（WiFi LDPC 3 码长 × iter 1..3）")
    L.append("")
    e = rep["rtdesc_est"]
    if e.get("per_shape"):
        for k in sorted(e["per_shape"], key=int):
            row = e["per_shape"][k]
            L.append(f"校准式（n={k}）`est = groups * ({row['a_x10']}/10 * max_iter)`（比例模型 a=0；"
                     f"MAPE {row['mape_pct']:.2f}%）")
    else:
        L.append(f"校准式 `est = groups * ({e['a']} + {e['b']} * max_iter)`"
             f"（x10：{e['a_x10']}/{e['b_x10']}）；"
             f"未校准 `groups*353*iter` MAPE {rep['rtdesc_fit']['before_mape_pct']:.2f}%"
             f" → 校准后 MAPE {rep['rtdesc_fit']['mape_pct']:.2f}% / "
             f"max {rep['rtdesc_fit']['max_abs_pct']:.2f}%。")
    L.append("")
    L.append("| n | groups | iter | 实测 | 校准预测 | 误差 | 未校准预测 | 未校准误差 |")
    L.append("|---:|---:|---:|---:|---:|---:|---:|---:|")
    for p in rep["rtdesc_points"]:
        L.append(f"| {p['n']} | {p['groups']} | {p['max_iter']} | {p['meas']:,.0f} | "
                 f"{p['pred']:,} | {p['err_pct']:+.2f}% | "
                 f"{p['uncal_pred']:,} | {p['uncal_err_pct']:+.1f}% |")
    L.append("")
    L.append("## 3. 原离群锚点回灌后")
    L.append("")
    L.append("| 锚点 | 回灌前预测 | 实测 | 回灌后预测 | 回灌后误差 |")
    L.append("|---|---:|---:|---:|---:|")
    before_map = {r["name"]: r for r in rep["rows_before"]}
    for r in rep["rows_after"]:
        b = before_map.get(r["name"], r)
        if b.get("include", True):
            continue
        err = (r["pred"] - r["meas"]) / r["meas"] * 100.0 if r["meas"] else 0.0
        L.append(f"| {r['name']} | {b['pred']:,.0f} | {r['meas']:,.0f} | "
                 f"{r['pred']:,.0f} | {err:+.2f}% |")
    L.append("")
    L.append(f"（socsched 校准：`{rep['socsched_cal']}`）")
    L.append("")
    return "\n".join(L) + "\n"


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def _cmd_fit(args: argparse.Namespace) -> int:
    cal = load_calibration(args.calibration)
    anchors = None
    if Path(args.anchors).is_file():
        raw = json.loads(Path(args.anchors).read_text(encoding="utf-8"))
        anchors = raw.get("anchors", raw if isinstance(raw, list) else [])
    summary = fit_calibration(cal, anchors)
    for k, v in summary.items():
        print(f"[fit] {k}: {json.dumps(v, ensure_ascii=False)}")
    if args.write:
        p = save_calibration(cal, args.calibration)
        print(f"calibration -> {p}")
    return 0


def _cmd_apply(args: argparse.Namespace) -> int:
    res = regen_generated(args.calibration, write=not args.check)
    for f, st in res["files"].items():
        print(f"  {st:<9s} {f}")
    if args.check and res["stale"]:
        print(f"[FAIL] {len(res['stale'])} 个生成物与校准表不一致（请跑 calibrate apply）")
        return 1
    print("[OK] 生成物与校准表一致" if args.check else "[OK] 回灌完成")
    return 0


def _cmd_report(args: argparse.Namespace) -> int:
    rep = build_report(args.anchors, args.calibration)
    print(format_prediction_error(prediction_error(rep["rows_after"])))
    print(format_report_md(rep))
    if args.json:
        p = Path(args.json)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(rep, ensure_ascii=False, indent=1) + "\n",
                     encoding="utf-8")
    if args.md:
        p = Path(args.md)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(format_report_md(rep), encoding="utf-8", newline="\n")
    return 0


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)

    p1 = sub.add_parser("fit", help="按实测点重拟合校准参数")
    p1.add_argument("--calibration", default=str(DEFAULT_CALIBRATION))
    p1.add_argument("--anchors", default=str(DEFAULT_ANCHORS))
    p1.add_argument("--write", action="store_true", help="写回校准表")
    p1.set_defaults(func=_cmd_fit)

    p2 = sub.add_parser("apply", help="把校准表回灌到生成物（rtdesc 头 / s3 步表）")
    p2.add_argument("--calibration", default=str(DEFAULT_CALIBRATION))
    p2.add_argument("--check", action="store_true", help="只检查生成物是否最新，不落盘")
    p2.set_defaults(func=_cmd_apply)

    p3 = sub.add_parser("report", help="预测 vs 实测校准前后报告")
    p3.add_argument("--anchors", default=str(DEFAULT_ANCHORS))
    p3.add_argument("--calibration", default=str(DEFAULT_CALIBRATION))
    p3.add_argument("--json", default="")
    p3.add_argument("--md", default="")
    p3.set_defaults(func=_cmd_report)

    a = ap.parse_args(argv)
    return int(a.func(a))


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
