#!/usr/bin/env python3
"""wlbench 多种子 × 多场景统计。

单 seed 单场景的结果只是"一次抽样"：既可能被针对性过拟合，也看不出尾延迟。
本脚本把 (preset, seed) 网格跑一遍，按场景聚合逐时隙周期，输出
mean / P50 / P95 / P99 / worst / 按时率 / cycles-per-bit。

分集约定（防止在调参集上过拟合）：
  --split tune     seeds 1-4，presets default,overload,phy-heavy
  --split holdout  seeds 101-104，presets cell-edge,high-mobility,overload
显式的 --seeds / --presets 会覆盖 --split。

后端计时：
  --runner "my_backend --args '{args}' --result {result} --cycles {cycles}"
不给 --runner 时只统计工作量（host 自身不产周期）。
"""
import argparse
import csv
import json
import os
import shlex
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "testbench"))
import check as TBCheck  # noqa: E402

C = TBCheck.C

PRESETS = ["default", "overload", "cell-edge", "high-mobility", "phy-heavy",
           "nr-full"]
SPLITS = {
    "tune": (list(range(1, 5)), ["default", "overload", "phy-heavy"]),
    "holdout": (list(range(101, 105)), ["cell-edge", "high-mobility", "overload"]),
}


def parse_seeds(spec):
    out = []
    for tok in spec.replace(" ", ",").split(","):
        if not tok:
            continue
        if "-" in tok:
            a, b = tok.split("-", 1)
            out.extend(range(int(a), int(b) + 1))
        else:
            out.append(int(tok))
    return out


def parse_words(path):
    vals = {}
    if not path or not os.path.exists(path):
        return vals
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) < 2:
                continue
            try:
                vals[int(parts[0], 0)] = int(parts[1], 0) & 0xFFFFFFFF
            except ValueError:
                continue
    return vals


def read_cycles(path):
    if not path or not os.path.exists(path):
        return []
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            for tok in line.replace(",", " ").split():
                try:
                    out.append(int(tok))
                except ValueError:
                    pass
    return out


def rd64(w, lo):
    if lo not in w or lo + 1 not in w:
        return 0
    return w[lo] | (w[lo + 1] << 32)


def pct(sorted_vals, frac):
    if not sorted_vals:
        return 0
    idx = int(frac * (len(sorted_vals) - 1))
    return sorted_vals[max(0, min(len(sorted_vals) - 1, idx))]


def run_one(host, runner, base, preset, seed, slots, workdir,
            heavy=False, golden=None):
    result_path = os.path.join(workdir, "result.txt")
    cycles_path = os.path.join(workdir, "cycles.txt")
    heavy_path = os.path.join(workdir, "heavy.txt")
    for p in (result_path, cycles_path, heavy_path):
        if os.path.exists(p):
            os.remove(p)

    args = "%s --preset %s --seed %d" % (base, preset, seed)
    if slots:
        args += " --slots %d" % slots
    if heavy:
        args += " --heavy on --heavy-result %s" % heavy_path
    if runner:
        cmd = runner.replace("{args}", args).replace("{result}", result_path)
        cmd = cmd.replace("{cycles}", cycles_path)
        proc = subprocess.run(cmd, shell=True, capture_output=True, text=True)
    else:
        cmd = [host] + shlex.split(args) + ["--quiet", "--result", result_path]
        proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        raise SystemExit("运行失败（exit %d）：%s" % (proc.returncode, cmd))

    w = parse_words(result_path)
    hv = parse_words(heavy_path) if heavy else {}
    bad = len(TBCheck.compare(golden, w)) if golden is not None else None
    return {
        "slots": w.get(C.LAYOUT["slots"], 0),
        "tb": w.get(C.LAYOUT["nr_dl_tb"], 0) + w.get(C.LAYOUT["nr_ul_tb"], 0),
        "bits": rd64(w, C.LAYOUT["nr_dl_bits_lo"]) +
                rd64(w, C.LAYOUT["nr_ul_bits_lo"]),
        "links": w.get(C.LAYOUT["phy_links"], 0),
        "cycles": read_cycles(cycles_path),
        "ldpc_err": hv.get(C.HEAVY_LAYOUT["ldpc_errors"], 0) if hv else 0,
        "ldpc_bits": rd64(hv, C.HEAVY_LAYOUT["ldpc_bits_lo"]) if hv else 0,
        "mimo_err": hv.get(C.HEAVY_LAYOUT["mimo_errors"], 0) if hv else 0,
        "mimo_syms": hv.get(C.HEAVY_LAYOUT["mimo_syms"], 0) if hv else 0,
        "bad": bad,
        "words": w,
        "heavy_words": hv,
    }


def main(argv=None):
    ap = argparse.ArgumentParser(prog="wlbench-multiseed")
    ap.add_argument("--host", default="build/wlbench_host")
    ap.add_argument("--runner", help="后端命令模板（含 {args} {result} {cycles}）")
    ap.add_argument("--base", default="--scenario mixed",
                    help="固定参数（不含 preset/seed/slots）")
    ap.add_argument("--presets", help="逗号分隔，覆盖 --split")
    ap.add_argument("--seeds", help="如 1-8 或 1,2,3，覆盖 --split")
    ap.add_argument("--split", choices=sorted(SPLITS), help="tune / holdout")
    ap.add_argument("--slots", type=int, default=200)
    ap.add_argument("--slot-ms", type=float, default=1.0)
    ap.add_argument("--clock-mhz", help="给出后输出按时率")
    ap.add_argument("--csv", help="逐 (preset,seed) 明细写 CSV")
    ap.add_argument("--heavy", action="store_true",
                    help="每个 run 追加跑重负载（宽 FFT / LDPC / MIMO）")
    ap.add_argument("--golden", help="自描述结果字 golden；给出后逐 run 校验正确性")
    ap.add_argument("--gate", action="store_true",
                    help="按 P99 / 正确性 / LDPC BER / MIMO SER 给出总体 PASS/FAIL")
    ap.add_argument("--no-timing", action="store_true",
                    help="gate 时忽略周期（只查正确性与重负载）")
    ap.add_argument("--max-ldpc-ber", type=float, default=0.05,
                    help="gate 允许的 LDPC 译码误比特率上限")
    ap.add_argument("--max-mimo-ser", type=float, default=0.10,
                    help="gate 允许的 MIMO 误符号率上限")
    ap.add_argument("--repeat", type=int, default=1,
                    help="同一 (preset,seed) 重复次数；>1 时要求逐值一致")
    ap.add_argument("--json", help="把聚合结果与 gate 结论写成 JSON")
    a = ap.parse_args(argv)

    if a.runner:
        # 模板缺占位符会静默跑成默认配置，门禁变成空检查
        for ph in ("{args}", "{result}"):
            if ph not in a.runner:
                raise SystemExit("--runner 模板缺少 %s：%s" % (ph, a.runner))

    presets = [p.strip() for p in a.presets.split(",")] if a.presets else None
    seeds = parse_seeds(a.seeds) if a.seeds else None
    if a.split and (presets is None or seeds is None):
        s_seeds, s_presets = SPLITS[a.split]
        seeds = seeds or s_seeds
        presets = presets or s_presets
    if not presets:
        presets = ["default"]
    if not seeds:
        seeds = [1]

    budget = None
    if a.clock_mhz:
        budget = int(float(a.clock_mhz) * 1e6 * a.slot_ms / 1000.0 + 0.5)
    golden = parse_words(a.golden) if a.golden else None

    rows = []
    agg = {p: {"cycles": [], "bits": 0, "tb": 0, "slots": 0, "runs": 0,
               "ldpc_err": 0, "ldpc_bits": 0,
               "mimo_err": 0, "mimo_syms": 0,
               "bad_runs": 0, "nondet": 0}
           for p in presets}
    with tempfile.TemporaryDirectory() as workdir:
        for preset in presets:
            for seed in seeds:
                m = run_one(a.host, a.runner, a.base, preset, seed, a.slots,
                            workdir, heavy=a.heavy, golden=golden)
                det = True
                for _ in range(max(0, a.repeat - 1)):
                    again = run_one(a.host, a.runner, a.base, preset, seed,
                                    a.slots, workdir, heavy=a.heavy,
                                    golden=golden)
                    if (again["words"] != m["words"] or
                            again["heavy_words"] != m["heavy_words"]):
                        det = False
                m.pop("words", None)
                m.pop("heavy_words", None)
                m["det"] = det
                rows.append({"preset": preset, "seed": seed, **m})
                a_ = agg[preset]
                a_["cycles"].extend(m["cycles"])
                a_["bits"] += m["bits"]
                a_["tb"] += m["tb"]
                a_["slots"] += m["slots"]
                a_["ldpc_err"] += m["ldpc_err"]
                a_["ldpc_bits"] += m["ldpc_bits"]
                a_["mimo_err"] += m["mimo_err"]
                a_["mimo_syms"] += m["mimo_syms"]
                a_["bad_runs"] += 1 if m["bad"] else 0
                a_["nondet"] += 0 if det else 1
                a_["runs"] += 1

    if a.csv:
        cols = ["preset", "seed", "slots", "tb", "bits", "links", "cycles",
                "ldpc_err", "ldpc_bits", "mimo_err", "mimo_syms",
                "bad", "det"]
        with open(a.csv, "w", newline="", encoding="utf-8") as f:
            wr = csv.DictWriter(f, fieldnames=cols)
            wr.writeheader()
            for r in rows:
                wr.writerow({k: (len(r[k]) if k == "cycles" else r.get(k))
                             for k in cols})

    has_cycles = any(v["cycles"] for v in agg.values())
    has_heavy = any(v["ldpc_bits"] or v["mimo_syms"] for v in agg.values())
    head = ["preset", "runs", "slots", "tb", "bits"]
    if has_cycles:
        head += ["mean_cyc", "p50", "p95", "p99", "worst"]
        if budget:
            head += ["on_time%"]
        head += ["cyc/bit"]
    if golden is not None:
        head.append("correct")
    if has_heavy:
        head += ["ldpc_ber", "mimo_ser"]
    if a.repeat > 1:
        head.append("det")
    print(" | ".join(head))
    for p in presets:
        v = agg[p]
        line = [p, str(v["runs"]), str(v["slots"]), str(v["tb"]), str(v["bits"])]
        if has_cycles:
            c = sorted(v["cycles"])
            total = sum(c)
            mean = total / float(len(c)) if c else 0.0
            line += ["%.1f" % mean, str(pct(c, 0.50)), str(pct(c, 0.95)),
                     str(pct(c, 0.99)), str(c[-1] if c else 0)]
            if budget:
                on = sum(1 for x in c if x <= budget)
                line += ["%.2f%%" % (100.0 * on / len(c)) if c else "-"]
            line += ["%.3f" % (total / float(v["bits"])) if v["bits"] else "-"]
        if golden is not None:
            line.append("OK" if v["bad_runs"] == 0 else
                        "%d/%d" % (v["bad_runs"], v["runs"]))
        if has_heavy:
            line.append("%.4f" % (v["ldpc_err"] / float(v["ldpc_bits"]))
                        if v["ldpc_bits"] else "-")
            line.append("%.4f" % (v["mimo_err"] / float(2 * v["mimo_syms"]))
                        if v["mimo_syms"] else "-")
        if a.repeat > 1:
            line.append("OK" if v["nondet"] == 0 else
                        "%d/%d" % (v["nondet"], v["runs"]))
        print(" | ".join(line))

    if not has_cycles:
        print("note: 未提供周期（--runner 未写 {cycles}），本轮只统计工作量。")
    if a.heavy and not has_heavy:
        print("warning: 请求了 --heavy，但后端没有产生重负载统计")
    if a.split:
        print("note: split=%s，seeds=%s" % (a.split, ",".join(map(str, seeds))))

    failed = []
    gate_lines = []
    for p in presets:
        v = agg[p]
        why = []
        if a.heavy and not has_heavy:
            why.append("未产生重负载统计")
        if not a.no_timing:
            if not budget:
                why.append("缺 --clock-mhz")
            elif not v["cycles"]:
                why.append("无周期")
            else:
                p99 = pct(sorted(v["cycles"]), 0.99)
                if p99 > budget:
                    why.append("p99 %d > 预算 %d" % (p99, budget))
        if golden is not None and v["bad_runs"]:
            why.append("正确性失败 %d 次" % v["bad_runs"])
        if has_heavy and v["ldpc_bits"]:
            ber = v["ldpc_err"] / float(v["ldpc_bits"])
            if ber > a.max_ldpc_ber:
                why.append("LDPC BER %.3f > %.3f" % (ber, a.max_ldpc_ber))
        if has_heavy and v["mimo_syms"]:
            ser = v["mimo_err"] / float(2 * v["mimo_syms"])
            if ser > a.max_mimo_ser:
                why.append("MIMO SER %.3f > %.3f" % (ser, a.max_mimo_ser))
        if a.repeat > 1 and v["nondet"]:
            why.append("非确定性 %d 次" % v["nondet"])
        gate_lines.append("GATE %-14s %s%s" %
                          (p, "PASS" if not why else "FAIL",
                           "" if not why else "  (" + "; ".join(why) + ")"))
        if why:
            failed.append(p)

    if a.gate:
        for ln in gate_lines:
            print(ln)
        print("gate: %s" % ("PASS" if not failed else "FAIL"))

    if a.json:
        def rec(p):
            v = agg[p]
            c = sorted(v["cycles"])
            r = {"preset": p, "runs": v["runs"], "slots": v["slots"],
                 "tb": v["tb"], "bits": v["bits"],
                 "ldpc_err": v["ldpc_err"], "ldpc_bits": v["ldpc_bits"],
                 "mimo_err": v["mimo_err"], "mimo_syms": v["mimo_syms"],
                 "bad_runs": v["bad_runs"], "nondet": v["nondet"]}
            if c:
                r.update(cycles_mean=sum(c) / float(len(c)),
                         cycles_p50=pct(c, 0.50), cycles_p95=pct(c, 0.95),
                         cycles_p99=pct(c, 0.99), cycles_worst=c[-1],
                         cycles_per_bit=(sum(c) / float(v["bits"])
                                         if v["bits"] else None))
            if budget:
                r["on_time_rate"] = (sum(1 for x in c if x <= budget) /
                                     float(len(c))) if c else None
            if v["ldpc_bits"]:
                r["ldpc_ber"] = v["ldpc_err"] / float(v["ldpc_bits"])
            if v["mimo_syms"]:
                r["mimo_ser"] = v["mimo_err"] / float(2 * v["mimo_syms"])
            return r

        doc = {"schema": "wlbench-multiseed/1", "base": a.base,
               "presets": presets, "seeds": seeds, "repeat": a.repeat,
               "clock_mhz": a.clock_mhz, "heavy": a.heavy, "gate": a.gate,
               "verdict": ("PASS" if not failed else "FAIL") if a.gate else None,
               "results": [rec(p) for p in presets]}
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(doc, f, indent=2, ensure_ascii=False)
            f.write("\n")

    if a.gate:
        return 0 if not failed else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
