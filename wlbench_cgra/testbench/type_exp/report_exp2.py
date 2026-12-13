#!/usr/bin/env python3
"""report_exp2.py —— S1 真字长精度实验报告 + 验收自检（契约 C-EXP2@1）

输入：driver_exp2.py 产出的 per-cell JSON 目录（+ grid JSON + 可选 full grid）。
输出：
  summary.json —— 全部 cell 的扁平记录、检查结果、全网格运行时间估计
  summary.md   —— 汇总表（sanity 全量行；full 超行数时按维度聚合）
"""
import argparse
import json
import math
import os
import statistics
import sys

PASS_EVM = 1e-3
PASS_OVER = 1e-3
PASS_FFT_SNR = 60.0
PASS_AGREE = 0.999
PASS_SAT = 1e-3


# ---------------- 加载 ----------------

def load_cells(cells_dir):
    out = {}
    for name in sorted(os.listdir(cells_dir)):
        if not name.endswith(".json"):
            continue
        with open(os.path.join(cells_dir, name), encoding="utf-8") as f:
            out[name[:-5]] = json.load(f)
    return out


def load_grid(path):
    if not path or not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def build_rows(cells_dir, grid=None):
    gmap = {}
    if grid:
        gmap = {c["id"]: c.get("params", {}) for c in grid.get("cells", [])}
    rows = []
    for cid, j in load_cells(cells_dir).items():
        m = j.get("metrics", {})
        p = dict(j.get("params", {}))
        if p.get("op") == "ldpc" or j.get("op") == "ldpc":
            p["mode"] = p.get("ldpc_mode", p.get("mode"))
        gp = gmap.get(cid, {})
        for k in ("mode", "point", "bler_target", "ref"):
            if k in gp:
                p[k] = gp[k]
        rows.append({
            "id": cid, "op": j.get("op", "?"),
            "fmt": p.get("fmt", "?"), "rnd": p.get("rnd", "?"),
            "params": {k: v for k, v in p.items()
                       if k not in ("fmt", "n", "seed", "rnd", "acc_bits")},
            "n": p.get("n"), "seed": p.get("seed"),
            "metrics": m, "pass": bool(j.get("pass")),
            "why": j.get("fail_reasons", ""),
            "elapsed_s": j.get("elapsed_s", 0.0),
        })
    return rows


# ---------------- 判定复算 ----------------

def _fin(v):
    return v is not None and math.isfinite(v)


def recompute_pass(row):
    m, op = row["metrics"], row["op"]
    if op in ("mmse", "channel"):
        return (m["over2e3_frac"] <= PASS_OVER) and (m["evm_rms"] <= PASS_EVM)
    if op == "fft":
        return m["snr_db"] >= PASS_FFT_SNR
    if op == "demap":
        return (m["bit_agree_ref"] >= PASS_AGREE) and (m["sat_frac"] <= PASS_SAT)
    if op == "ldpc":
        mode = row["params"].get("mode")
        if mode == "calib":
            return (bool(m.get("snr10_found")) and
                    m.get("snr30_db", -999) > -900 and
                    m.get("snr03_db", -999) > -900)
        if mode == "bler":
            return (bool(m.get("snr10_found")) and _fin(m.get("bler")) and
                    _fin(m.get("delta_snr_db")) and
                    _fin(m.get("bit_agree_ref")))
        ok = (_fin(m.get("bler")) and _fin(m.get("ber_info")) and
              _fin(m.get("bit_agree_ref")))
        if mode == "prec" and row["fmt"] not in ("double", "f32"):
            ok = ok and m.get("bit_agree_ref", 0.0) >= 0.95
        return ok
    return False


def med(vs):
    vs = [v for v in vs if v is not None and math.isfinite(v)]
    return statistics.median(vs) if vs else float("nan")


# ---------------- 检查 ----------------

def check_checks(rows, out_dir):
    checks = []

    def add(name, ok, detail):
        checks.append({"check": name,
                       "pass": None if ok is None else bool(ok),
                       "detail": detail})

    ldpc = [r for r in rows if r["op"] == "ldpc"]

    # A1: f32 与 double 的差异应在数值噪声级（4x4 消元病态会放大到 ~3e-5）
    ev = [r["metrics"]["evm_rms"] for r in rows
          if r["fmt"] == "f32" and r["op"] in ("mmse", "channel")]
    fs = [r["metrics"]["snr_db"] for r in rows
          if r["fmt"] == "f32" and r["op"] == "fft"]
    ok = (not ev or max(ev) < 1e-4) and (not fs or min(fs) > 100.0)
    add("A1 f32≈double(数值噪声)", ok if (ev or fs) else None,
        "f32 evm_max=%.3g (n=%d), fft snr_min=%.1f dB (n=%d)"
        % (max(ev) if ev else float("nan"), len(ev),
           min(fs) if fs else float("nan"), len(fs)))

    # A2: 同一参数下 i16q15 误差应明显低于 i16q14（公共块定标 norm=on）
    def pairs(q14_only_norm_on):
        idx = {}
        for r in rows:
            if r["fmt"] not in ("i16q14", "i16q15"):
                continue
            if r["op"] not in ("mmse", "channel"):
                continue
            if q14_only_norm_on and r["op"] == "mmse" and r["params"].get("norm") != 1:
                continue
            key = (r["op"], r["rnd"],
                   tuple(sorted(r["params"].items())))
            idx.setdefault(key, {})[r["fmt"]] = r
        ratios = []
        for key, d in idx.items():
            if "i16q14" in d and "i16q15" in d:
                e14 = d["i16q14"]["metrics"]["evm_rms"]
                e15 = d["i16q15"]["metrics"]["evm_rms"]
                if e14 > 0:
                    ratios.append((e15 / e14, d["i16q14"]["id"]))
        return ratios

    r_on = pairs(True)
    r_all = pairs(False)
    ratios = [x[0] for x in r_on]
    ok = bool(ratios) and max(ratios) <= 1.05 and med(ratios) <= 0.8
    add("A2 i16q15 明显优于 i16q14(公共定标)",
        ok if ratios else None,
        "norm=on pairs=%d median=%.3f max=%.3f; all pairs=%d median=%.3f"
        % (len(ratios), med(ratios), max(ratios) if ratios else float("nan"),
           len(r_all), med([x[0] for x in r_all])))

    # A3: i4 -> i6 -> i8 LLR 误差单调下降（同 QAM/SNR、clip off；每个宽度在
    #     自己的 scale 扫描内取最小 NMSE，即"该宽度可达的最优工作点"）
    idx = {}
    for r in rows:
        if r["op"] != "demap" or r["fmt"] not in ("i4llr", "i6llr", "i8llr"):
            continue
        p = r["params"]
        if p.get("llr_clip", 0) != 0.0:
            continue
        d = idx.setdefault((p["qam"], p["snr_db"]), {})
        cur = d.get(r["fmt"])
        if cur is None or r["metrics"]["nmse"] < cur["metrics"]["nmse"]:
            d[r["fmt"]] = r
    triples = []
    for key in sorted(idx):
        d = idx[key]
        if all(f in d for f in ("i4llr", "i6llr", "i8llr")):
            triples.append((key, d["i4llr"]["metrics"]["nmse"],
                            d["i6llr"]["metrics"]["nmse"],
                            d["i8llr"]["metrics"]["nmse"]))
    bad = [t for t in triples
           if not (t[3] <= t[2] * 1.02 and t[2] <= t[1] * 1.02)]
    ratios = [t[1] / t[3] for t in triples if t[3] > 0]
    ok = bool(triples) and not bad and med(ratios) >= 1.5
    add("A3 i4→i6→i8 误差单调下降", ok if triples else None,
        "triples=%d bad=%d median(nmse_i4/nmse_i8)=%.2f"
        % (len(triples), len(bad), med(ratios)))

    # A4: bfp16 FFT N=64 backoff=0 与既有结果（69.3 dB）同量级
    ref = 69.3
    vals = [r["metrics"]["snr_db"] for r in rows
            if r["op"] == "fft" and r["fmt"] == "bfp16"
            and r["params"].get("nfft") == 64
            and r["params"].get("backoff_db") == 0.0]
    ok = bool(vals) and all(50.0 <= v <= 90.0 and abs(v - ref) <= 12.0
                            for v in vals)
    add("A4 bfp16 FFT N=64 与既有同量级", ok if vals else None,
        "snr=%s dB, ref=%.1f dB" % (["%.2f" % v for v in vals], ref))

    # ---------- S2 LDPC 检查 ----------
    cals = [r for r in ldpc if r["params"].get("mode") == "calib"]
    s10 = [r["metrics"].get("snr10_db", -999) for r in cals]
    ok = (bool(cals) and
          all(r["metrics"].get("snr10_found") and -6.0 < s <= 28.0
              for r, s in zip(cals, s10)))
    add("L1 校准覆盖 30/10/3% 且 SNR10 合理", ok if cals else None,
        "calib=%d snr10=[%.2f, %.2f] dB"
        % (len(cals), min(s10) if s10 else float("nan"),
           max(s10) if s10 else float("nan")))

    # L2: 验收指定配置的 double 瀑布曲线应落在 30/10/3% 附近且单调
    def waterfall(bg, zc, rate, fading):
        rs = [r for r in ldpc
              if r["params"].get("mode") == "prec" and r["fmt"] == "double"
              and r["params"].get("alpha") == 0.8125
              and r["params"].get("bg") == bg and r["params"].get("zc") == zc
              and abs(r["params"].get("rate", 0) - rate) < 1e-6
              and r["params"].get("fading") == fading]
        return sorted(((r["params"].get("point"), r["metrics"]["bler"])
                       for r in rs), key=lambda x: x[0])

    wf = waterfall(2, 64, 0.5, "awgn")
    if len(wf) >= 3:
        b = [x[1] for x in wf[:3]]
        ok = (b[0] >= b[1] - 0.01 and b[1] >= b[2] - 0.01 and
              abs(b[0] - 0.30) <= 0.12 and abs(b[1] - 0.10) <= 0.08 and
              abs(b[2] - 0.03) <= 0.04)
    else:
        ok = None
    add("L2 double BG2 Zc64 R1/2 AWGN 瀑布曲线合理",
        ok, "BLER(30/10/3%%)=%s" %
            (["%.3f" % x[1] for x in wf[:3]] if wf else "missing"))

    # L3: i4→i6→i8 精度逐级改善；i16 不差于 i8
    groups, bad = {}, []
    for r in ldpc:
        p = r["params"]
        if p.get("mode") != "bler" or p.get("alpha") != 0.8125:
            continue
        groups.setdefault((p["bg"], p["zc"], round(p["rate"], 6),
                           p["fading"]), {})[r["fmt"]] = \
            r["metrics"].get("delta_snr_db", -999)
    for key, d in groups.items():
        need = ("i4llr", "i6llr", "i8llr")
        if not all(f in d for f in need):
            bad.append((key, "missing"))
            continue
        if d["i4llr"] + 0.10 < d["i6llr"]:
            bad.append((key, "i4<i6"))
        if d["i6llr"] + 0.10 < d["i8llr"]:
            bad.append((key, "i6<i8"))
        if "i16q14" in d and d["i16q14"] > d["i8llr"] + 0.10:
            bad.append((key, "i16>i8"))
    add("L3 i4→i6→i8 ΔSNR 单调（i16 不差于 i8）",
        (not bad) if groups else None,
        "groups=%d bad=%d" % (len(groups), len(bad)))

    # L4: i8/i16 的 ΔSNR 应接近 double（≤0.3 dB 中位）
    d8 = [abs(r["metrics"].get("delta_snr_db", -999)) for r in ldpc
          if r["params"].get("mode") == "bler" and r["fmt"] == "i8llr"
          and r["params"].get("alpha") == 0.8125]
    d16 = [abs(r["metrics"].get("delta_snr_db", -999)) for r in ldpc
           if r["params"].get("mode") == "bler" and r["fmt"] == "i16q14"
           and r["params"].get("alpha") == 0.8125]
    ok = (bool(d8) and med(d8) <= 0.3 and
          (not d16 or med(d16) <= 0.3))
    add("L4 i8/i16 ΔSNR≈double", ok if d8 else None,
        "i8 n=%d median=%.3f dB; i16 n=%d median=%.3f dB"
        % (len(d8), med(d8), len(d16), med(d16)))

    # L5: 同 seed 复现（与 A5 同源，LDPC 专属陈述）
    rc_path = os.path.join(out_dir, "repeat_check.json")
    if os.path.exists(rc_path):
        with open(rc_path, encoding="utf-8") as f:
            rc = json.load(f)
        ok = rc.get("identical", False) if ldpc else None
        detail = "checked=%d diffs=%d" % (rc.get("checked", 0),
                                          rc.get("n_diffs", 0))
    else:
        ok, detail = None, "SKIP: --repeat 1"
    add("L5 LDPC 同 seed 可复现", ok, detail)

    # L6: Monte Carlo 规模（每点 ≥1e6 信息位；≥90% 点达到 100 块错误）
    mc = [r for r in ldpc if r["params"].get("mode") in ("prec", "bler")]
    bits = [r["metrics"].get("info_bits", 0) for r in mc]
    errs = [r["metrics"].get("block_errors", 0) for r in mc]
    ok = (bool(mc) and all(b >= 1000000 for b in bits) and
          sum(1 for e in errs if e >= 100) >= 0.9 * len(errs))
    add("L6 Monte Carlo 规模达标", ok if mc else None,
        "cells=%d min_bits=%d min_errors=%d hit100=%d/%d"
        % (len(mc), min(bits) if bits else 0, min(errs) if errs else 0,
           sum(1 for e in errs if e >= 100), len(errs)))

    # A5: 同 seed 重复运行逐 cell 一致
    if os.path.exists(rc_path):
        with open(rc_path, encoding="utf-8") as f:
            rc = json.load(f)
        add("A5 同 seed 可复现", rc.get("identical", False),
            "checked=%d diffs=%d" % (rc.get("checked", 0), rc.get("n_diffs", 0)))
    else:
        add("A5 同 seed 可复现", None,
            "SKIP: repeat_check.json 不存在（--repeat 1）")

    # A6: PASS/FAIL 标记与阈值一致，且两类标记都出现过
    mism = [r["id"] for r in rows if recompute_pass(r) != r["pass"]]
    npass = sum(1 for r in rows if r["pass"])
    nfail = len(rows) - npass
    ok = not mism and npass > 0 and nfail > 0
    add("A6 PASS/FAIL 标记正确且两类均出现", ok,
        "cells=%d pass=%d fail=%d mismatch=%d"
        % (len(rows), npass, nfail, len(mism)))
    return checks, mism


# ---------------- 运行时间估计 ----------------

def cost(c):
    op, p, n = c["op"], c["params"], c["n"]
    if op == "mmse":
        return n * (p["nant"] ** 3) * (1.2 if p["norm"] else 1.0)
    if op == "demap":
        return n * 2 * (int(math.log2(p["qam"]))) * p["qam"]
    if op == "fft":
        return n * p["nfft"] * math.log2(p["nfft"])
    if op == "channel":
        return n * (32 * 32 if p["est"] == "lmmse" else 32)
    return 1.0


def estimate_runtime(rows, full_grid, jobs):
    if not full_grid:
        return None
    if any(c["op"] == "ldpc" for c in full_grid["cells"]):
        return None      # LDPC 成本由校准/搜索/蒙特卡洛混合决定，直接报实测墙钟
    by_op = {}
    for r in rows:
        if r["elapsed_s"] > 0:
            by_op.setdefault(r["op"], []).append(
                r["elapsed_s"] / cost({"op": r["op"], "params": r["params"],
                                       "n": r["n"]}))
    rate, total, per_op = {}, 0.0, {}
    for c in full_grid["cells"]:
        op = c["op"]
        if op not in rate:
            v = med(by_op.get(op, []))
            rate[op] = v if math.isfinite(v) and v > 0 else 1e-9
        t = rate[op] * cost(c)
        total += t
        per_op[op] = per_op.get(op, 0.0) + t
    return {
        "full_cells": len(full_grid["cells"]),
        "full_by_op": full_grid.get("counts", {}).get("by_op", {}),
        "serial_est_s": total,
        "wall_est_s": total / max(1, jobs) * 1.15,
        "per_op_serial_s": per_op,
        "method": "median(elapsed/cost) per op from measured sanity cells; "
                  "cost models: mmse n·nant³, demap n·2·log2(M)·M, "
                  "fft n·N·log2N, channel n·32²(lmmse)/32(ls); "
                  "wall = serial/jobs·1.15",
    }


# ---------------- 表格 ----------------

HDR = {
    "mmse": ["fmt", "rnd", "nant", "corr", "norm", "snr", "evm", "over2e3",
             "p99", "sat", "pass"],
    "demap": ["fmt", "qam", "snr", "scale", "clip", "nmse", "agree_ref",
              "sat%", "clip%", "pass"],
    "fft": ["fmt", "arith", "N", "backoff", "snr_db", "evm", "max_rel",
            "pass"],
    "channel": ["fmt", "est", "chan", "doppler", "snr", "evm", "over2e3",
                "p99", "sat", "pass"],
}


def row_cells(r):
    p, m = r["params"], r["metrics"]
    if r["op"] == "mmse":
        return [r["fmt"], r["rnd"], p["nant"], p["corr"], p["norm"],
                p["snr_db"], "%.3g" % m["evm_rms"], "%.2g" % m["over2e3_frac"],
                "%.2g" % m["p99_rel"], m["sat_cnt"],
                "PASS" if r["pass"] else "FAIL"]
    if r["op"] == "demap":
        return [r["fmt"], p["qam"], p["snr_db"], "%.4g" % p["llr_scale"],
                "%.4g" % p["llr_clip"], "%.3g" % m["nmse"],
                "%.6f" % m["bit_agree_ref"], "%.2g" % (100 * m["sat_frac"]),
                "%.2g" % (100 * m["clip_frac"]),
                "PASS" if r["pass"] else "FAIL"]
    if r["op"] == "fft":
        return [r["fmt"], p["arith"], p["nfft"], p["backoff_db"],
                "%.2f" % m["snr_db"], "%.3g" % m["evm_rms"],
                "%.3g" % m["max_rel"], "PASS" if r["pass"] else "FAIL"]
    return [r["fmt"], p["est"], p["chan"], p["doppler"], p["snr_db"],
            "%.3g" % m["evm_rms"], "%.2g" % m["over2e3_frac"],
            "%.2g" % m["p99_rel"], m["sat_cnt"],
            "PASS" if r["pass"] else "FAIL"]


def coarse_key(r):
    p = r["params"]
    if r["op"] == "mmse":
        return (r["fmt"], r["rnd"], p["nant"], p["corr"], p["norm"])
    if r["op"] == "demap":
        return (r["fmt"], p["qam"], p["llr_scale"], p["llr_clip"])
    if r["op"] == "fft":
        return (r["fmt"], p["arith"], p["nfft"])
    return (r["fmt"], p["est"], p["chan"], p["doppler"])


def aggregate_group(g):
    """对 sanity 无重复组：正常一轮即可；full 模式用中位数压缩。"""
    rg = g[0]
    ms = [r["metrics"] for r in g]
    p = rg["params"]
    def mm(k):
        return med([m.get(k) for m in ms])
    sat = sum(m.get("sat_cnt", 0) for m in ms)
    pf = sum(1 for r in g if r["pass"])
    if rg["op"] == "mmse":
        vals = [rg["fmt"], rg["rnd"], p["nant"], p["corr"], p["norm"],
                "%d..%d" % (min(r["params"]["snr_db"] for r in g),
                            max(r["params"]["snr_db"] for r in g)),
                "%.3g" % mm("evm_rms"), "%.2g" % max(m["over2e3_frac"] for m in ms),
                "%.2g" % mm("p99_rel"), sat, "%d/%d" % (pf, len(g))]
    elif rg["op"] == "demap":
        vals = [rg["fmt"], p["qam"],
                "%d..%d" % (min(r["params"]["snr_db"] for r in g),
                            max(r["params"]["snr_db"] for r in g)),
                "%.4g" % p["llr_scale"], "%.4g" % p["llr_clip"],
                "%.3g" % mm("nmse"), "%.6f" % mm("bit_agree_ref"),
                "%.2g" % (100 * max(m["sat_frac"] for m in ms)),
                "%.2g" % (100 * max(m["clip_frac"] for m in ms)),
                "%d/%d" % (pf, len(g))]
    elif rg["op"] == "fft":
        vals = [rg["fmt"], p["arith"], p["nfft"],
                "%g..%g" % (min(r["params"]["backoff_db"] for r in g),
                            max(r["params"]["backoff_db"] for r in g)),
                "%.2f" % mm("snr_db"), "%.3g" % mm("evm_rms"),
                "%.3g" % max(m["max_rel"] for m in ms), "%d/%d" % (pf, len(g))]
    else:
        vals = [rg["fmt"], p["est"], p["chan"], p["doppler"],
                "%d..%d" % (min(r["params"]["snr_db"] for r in g),
                            max(r["params"]["snr_db"] for r in g)),
                "%.3g" % mm("evm_rms"), "%.2g" % max(m["over2e3_frac"] for m in ms),
                "%.2g" % mm("p99_rel"), sat, "%d/%d" % (pf, len(g))]
    return vals


def emit_table(md, rows, max_rows):
    by_op = {}
    for r in rows:
        by_op.setdefault(r["op"], []).append(r)
    for op in ("mmse", "demap", "fft", "channel"):
        rs = by_op.get(op)
        if not rs:
            continue
        md.append("### %s (%d cells)" % (op.upper(), len(rs)))
        md.append("")
        md.append("| " + " | ".join(HDR[op]) + " |")
        md.append("|" + "|".join(["---"] * len(HDR[op])) + "|")
        if len(rs) <= max_rows:
            for r in rs:
                md.append("| " + " | ".join(str(v) for v in row_cells(r)) + " |")
        else:
            groups = {}
            for r in rs:
                groups.setdefault(coarse_key(r), []).append(r)
            md.append("")
            md.append("_full 模式表格已聚合：中位数/最大值 + 通过数（行数 %d > %d）_"
                      % (len(rs), max_rows))
            md.append("")
            md.append("| " + " | ".join(HDR[op]) + " |")
            md.append("|" + "|".join(["---"] * len(HDR[op])) + "|")
            for key in sorted(groups, key=lambda k: tuple(str(x) for x in k)):
                md.append("| " + " | ".join(
                    str(v) for v in aggregate_group(groups[key])) + " |")
        md.append("")


def _sat_pct(m):
    n = (m.get("msg_samples", 0) or 0) + (m.get("llr_samples", 0) or 0)
    if n <= 0:
        return float("nan")
    return 100.0 * ((m.get("msg_sat_cnt", 0) or 0) +
                    (m.get("llr_sat_cnt", 0) or 0)) / n


def emit_ldpc_tables(md, rows, max_rows):
    ld = [r for r in rows if r["op"] == "ldpc"]
    if not ld:
        return
    cal = [r for r in ld if r["params"].get("mode") == "calib"]
    prec = [r for r in ld if r["params"].get("mode") == "prec"]
    bler = [r for r in ld if r["params"].get("mode") == "bler"]
    iters = [r for r in ld if r["params"].get("mode") == "iter"]

    def table(title, hdr, body, count=None):
        md.append("### %s (%d cells)" % (title,
                                         len(body) if count is None else count))
        md.append("")
        md.append("| " + " | ".join(hdr) + " |")
        md.append("|" + "|".join(["---"] * len(hdr)) + "|")
        for line in body:
            md.append("| " + " | ".join(str(v) for v in line) + " |")
        md.append("")

    if cal:
        body = []
        for r in sorted(cal, key=lambda x: (x["params"]["bg"],
                                            x["params"]["zc"],
                                            x["params"]["rate"],
                                            x["params"]["fading"])):
            p, m = r["params"], r["metrics"]
            body.append([p["bg"], p["zc"], "%.3f" % p["rate"], p["fading"],
                         "%.3f" % m.get("snr30_db", -999),
                         "%.3f" % m.get("snr10_db", -999),
                         "%.3f" % m.get("snr03_db", -999),
                         "PASS" if r["pass"] else "FAIL"])
        table("LDPC 校准（double，BLER 30/10/3%）",
              ["bg", "zc", "rate", "fading", "snr30", "snr10", "snr03",
               "pass"], body)

    if prec:
        if len(prec) <= max_rows:
            body = []
            for r in sorted(prec, key=lambda x: (x["params"]["bg"],
                                                 x["params"]["zc"],
                                                 x["params"]["rate"],
                                                 x["params"]["fading"],
                                                 x["params"]["alpha"],
                                                 x["params"]["point"],
                                                 x["fmt"])):
                p, m = r["params"], r["metrics"]
                body.append([r["fmt"], p["bg"], p["zc"], "%.3f" % p["rate"],
                             p["fading"], p["alpha"],
                             "%d(%.2f)" % (p["point"], p["bler_target"]),
                             "%.3f" % m.get("snr_db", 0),
                             "%.3g" % m.get("bler", 1),
                             "%.5f" % m.get("bit_agree_ref", 0),
                             "%.2g" % _sat_pct(m),
                             "%d/%d" % (m.get("block_errors", 0),
                                        m.get("blocks", 0)),
                             "PASS" if r["pass"] else "FAIL"])
            table("LDPC 精度点（固定 SNR，max_iter=30，早停关）",
                  ["fmt", "bg", "zc", "rate", "fading", "alpha",
                   "point(target)", "snr", "bler", "agree", "sat%",
                   "err/blocks", "pass"], body)
        else:
            groups = {}
            for r in prec:
                p = r["params"]
                key = (r["fmt"], p["bg"], p["alpha"], p["point"],
                       p["bler_target"])
                groups.setdefault(key, []).append(r)
            body = []
            for key in sorted(groups, key=lambda k: tuple(str(x) for x in k)):
                g = groups[key]
                ms = [r["metrics"] for r in g]
                sat = med([_sat_pct(m) for m in ms])
                body.append(list(key[:2]) + [
                    "%d pts" % len(g), key[2], key[3],
                    "%.2f" % key[4],
                    "%.2f" % med([m.get("snr_db", 0) for m in ms]),
                    "%.3g" % med([m.get("bler", 1) for m in ms]),
                    "%.5f" % med([m.get("bit_agree_ref", 0) for m in ms]),
                    "%.2g" % sat,
                    "%d/%d" % (sum(m.get("block_errors", 0) for m in ms),
                               sum(m.get("blocks", 0) for m in ms)),
                    "%d/%d" % (sum(1 for r in g if r["pass"]), len(g))])
            table("LDPC 精度点（全网格按 fmt/bg/alpha/point 聚合为 %d 行）"
                  % len(body),
                  ["fmt", "bg", "configs", "alpha", "point", "target",
                   "snr", "bler", "agree", "sat%", "err/blocks",
                   "pass"], body, count=len(prec))

    if bler:
        body = []
        for r in sorted(bler, key=lambda x: (x["params"]["bg"],
                                             x["params"]["zc"],
                                             x["params"]["rate"],
                                             x["params"]["fading"],
                                             x["fmt"])):
            p, m = r["params"], r["metrics"]
            body.append([r["fmt"], p["bg"], p["zc"], "%.3f" % p["rate"],
                         p["fading"], p["alpha"],
                         "%.3f" % m.get("ref_snr_db", -999),
                         "%.3f" % m.get("snr10_db", -999),
                         "%.3f" % m.get("delta_snr_db", -999),
                         "%.3g" % m.get("bler", 1),
                         "%d/%d" % (m.get("block_errors", 0),
                                    m.get("blocks", 0)),
                         "PASS" if r["pass"] else "FAIL"])
        table("LDPC ΔSNR@BLER=10%（自适应搜索）",
              ["fmt", "bg", "zc", "rate", "fading", "alpha", "ref_snr",
               "snr10", "delta", "bler@snr10", "err/blocks", "pass"],
              body)

    if iters:
        body = []
        for r in sorted(iters, key=lambda x: (x["fmt"],
                                              x["params"]["max_iter"])):
            p, m = r["params"], r["metrics"]
            blocks = m.get("blocks", 0) or 0
            ms_blk = (1000.0 * r.get("elapsed_s", 0.0) / blocks
                      if blocks else float("nan"))
            body.append([r["fmt"], p["alpha"], p["max_iter"],
                         "%.3f" % m.get("snr_db", 0),
                         "%.3g" % m.get("bler", 1),
                         "%.2f" % m.get("iters_mean", float("nan")),
                         "%.2f" % ms_blk,
                         "%.5f" % m.get("bit_agree_ref", 0),
                         "%d/%d" % (m.get("block_errors", 0), blocks),
                         "PASS" if r["pass"] else "FAIL"])
        table("LDPC 迭代/吞吐（早停开，不计入精度判定）",
              ["fmt", "alpha", "max_iter", "snr", "bler", "iters",
               "ms/blk", "agree", "err/blocks", "pass"], body)


# ---------------- main ----------------

def main():
    ap = argparse.ArgumentParser(description="S1 exp2 report")
    ap.add_argument("--cells", required=True)
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--grid", default="")
    ap.add_argument("--full-grid", default="")
    ap.add_argument("--accept", action="store_true")
    ap.add_argument("--max-rows", type=int, default=400)
    args = ap.parse_args()

    grid = load_grid(args.grid)
    full = load_grid(args.full_grid)
    rows = build_rows(args.cells, grid)
    if not rows:
        raise SystemExit("no cell JSON under %s" % args.cells)
    mode = (grid or {}).get("mode", "?")

    checks, mism = check_checks(rows, os.path.abspath(args.out_dir))
    jobs = 1
    man = {}
    man_path = os.path.join(args.out_dir, "manifest.json")
    if os.path.exists(man_path):
        with open(man_path, encoding="utf-8") as f:
            man = json.load(f)
        jobs = man.get("jobs", 1)
    est = estimate_runtime(rows, full, jobs)
    has_ldpc = any(r["op"] == "ldpc" for r in rows)
    wall = sum(r.get("wall_s", 0.0) for r in man.get("runs", []))

    npass = sum(1 for r in rows if r["pass"])
    md = []
    md.append("# 真字长精度实验报告（%s，mode=%s）" %
              ("S1+S2" if has_ldpc else "S1", mode))
    md.append("")
    md.append("- cells: **%d**（pass %d / fail %d）" %
              (len(rows), npass, len(rows) - npass))
    if grid:
        c = grid.get("counts", {})
        md.append("- 网格: %d %r；full 网格规模 %s %r" %
                  (c.get("total", 0), c.get("by_op", {}),
                   c.get("full_total", "?"), c.get("full_by_op", {})))
        if c.get("ldpc_by_mode"):
            md.append("- LDPC 模式: %r；full: %r" %
                      (c.get("ldpc_by_mode"), c.get("ldpc_full_by_mode")))
    if wall:
        md.append("- 本批实测墙钟: **%.1f s**（%d 并行，"
                  "含编译 %.1fs）" %
                  (wall, jobs, man.get("build", {}).get("seconds", 0.0)))
    if est:
        md.append("- 全网格运行时间估计（基于本批实测速率）: "
                  "串行 **%.1f s**，%d 并行 **%.1f s**（+15%% 开销）" %
                  (est["serial_est_s"], jobs, est["wall_est_s"]))
        md.append("- 分算子串行估计: " + ", ".join(
            "%s %.1fs" % (k, v) for k, v in sorted(est["per_op_serial_s"].items())))
    md.append("- 判定阈值: MMSE/channel evm≤%.0e 且 over2e3≤%.0e；FFT SNR≥%.0f dB；"
              "demap agree≥%.3f 且 sat≤%.0e" %
              (PASS_EVM, PASS_OVER, PASS_FFT_SNR, PASS_AGREE, PASS_SAT))
    if has_ldpc:
        md.append("- LDPC 阈值: prec 与 double 同 seed 硬判 agree≥0.95；"
                  "bler 自适应搜索到 BLER≈10%（参考 |Δ|≤0.3 dB）；"
                  "calib 30/10/3% 三点均找到")
    md.append("")
    md.append("## 验收自检")
    md.append("")
    md.append("| 检查 | 结果 | 证据 |")
    md.append("|---|---|---|")
    for c in checks:
        res = "PASS" if c["pass"] else ("SKIP" if c["pass"] is None else "FAIL")
        md.append("| %s | %s | %s |" % (c["check"], res, c["detail"]))
    md.append("")
    if mism:
        md.append("判定复算不一致: %s" % ", ".join(mism[:20]))
        md.append("")
    all_ok = all(c["pass"] is not False for c in checks)
    if args.accept:
        md.append("**验收结论: %s**" % ("PASS" if all_ok else "FAIL"))
    else:
        md.append("_非 sanity 模式：自检仅供参考，不作验收结论。_")
    md.append("")
    md.append("## 明细")
    md.append("")
    emit_table(md, rows, args.max_rows)
    emit_ldpc_tables(md, rows, args.max_rows)

    md_path = os.path.join(args.out_dir, "summary.md")
    with open(md_path, "w", encoding="utf-8") as f:
        f.write("\n".join(md) + "\n")

    doc = {
        "mode": mode,
        "counts": {"total": len(rows), "pass": npass,
                   "fail": len(rows) - npass,
                   "by_op": grid.get("counts", {}).get("by_op") if grid else None},
        "checks": checks,
        "judge_mismatch": mism,
        "estimate": est,
        "accept": bool(args.accept),
        "accept_result": (None if not args.accept else all_ok),
        "rows": rows,
    }
    with open(os.path.join(args.out_dir, "summary.json"), "w",
              encoding="utf-8") as f:
        json.dump(doc, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("report -> %s" % md_path)
    if args.accept and not all_ok:
        sys.exit(1)


if __name__ == "__main__":
    main()
