#!/usr/bin/env python3
"""wlbench 规模扫描：在多组配置上跑同一份 benchmark，输出"规模-工作量-周期"曲线。

用途：单个 8 UE / 51 PRB 的定点评不出体系结构的拐点，扫描能把拐点暴露出来。

两种用法：
  1) 主机版（只产出工作量特征，便于确认扫描轴生效）：
       python3 eval/sweep.py --host build/wlbench_host \
           --base "--scenario nr-only --slots 200 --seed 1" \
           --param ues=2,4,8,16 --param nr-prb=25,51,100
  2) 任意硬件后端（额外拿到周期）：
       python3 eval/sweep.py --runner \
         "my_backend --args '{args}' --result {result} --cycles {cycles}" \
         --base "..." --param ues=4,8 --csv build/sweep.csv

占位符：{args} 展开后的完整参数串；{result} 结果字文件；{cycles} 逐时隙周期文件。
后端不写 {cycles} 时只报告工作量，不报告周期。
加 --heavy 时每个点追加重负载，CSV 里附 FFT/LDPC/MIMO 校验和与误码率。
"""
import argparse
import csv
import itertools
import os
import shlex
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "testbench"))
import result_spec as S  # noqa: E402

C = S.C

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


def rd64(words, lo):
    if lo not in words or lo + 1 not in words:
        return 0
    return words[lo] | (words[lo + 1] << 32)


def run_one(host, runner, base, args, workdir, heavy=False):
    result_path = os.path.join(workdir, "result.txt")
    cycles_path = os.path.join(workdir, "cycles.txt")
    heavy_path = os.path.join(workdir, "heavy.txt")
    for p in (result_path, cycles_path, heavy_path):
        if os.path.exists(p):
            os.remove(p)

    full = (base + " " + args).strip()
    if heavy:
        full += " --heavy on --heavy-result %s" % heavy_path
    if runner:
        cmd = runner.replace("{args}", full).replace("{result}", result_path)
        cmd = cmd.replace("{cycles}", cycles_path)
        proc = subprocess.run(cmd, shell=True, capture_output=True, text=True)
    else:
        cmd = [host] + shlex.split(full) + ["--quiet", "--result", result_path]
        proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        raise SystemExit("运行失败（exit %d）：%s" % (proc.returncode, cmd))

    words = parse_words(result_path)
    cycles = read_cycles(cycles_path)
    L = C.LAYOUT
    metrics = {
        "nr_dl_tb": words.get(L["nr_dl_tb"], 0),
        "nr_ul_tb": words.get(L["nr_ul_tb"], 0),
        "bits": rd64(words, L["nr_dl_bits_lo"]) + rd64(words, L["nr_ul_bits_lo"]),
        "phy_links": words.get(L["phy_links"], 0),
        "prb_avg": words.get(L["phy_prb_milli"], 0) / 1000.0,
        "fft_ops": words.get(L["phy_fft_ops"], 0),
        "ldpc_ops": words.get(L["phy_ldpc_ops"], 0),
        "ldpc_iters": words.get(L["phy_ldpc_iters"], 0),
        "slots": words.get(L["slots"], 0),
    }
    if cycles:
        total = sum(cycles)
        metrics["cycles_total"] = total
        metrics["cycles_mean"] = total / float(len(cycles))
        metrics["cycles_worst"] = max(cycles)
        metrics["cycles_per_bit"] = (total / float(metrics["bits"])
                                     if metrics["bits"] else None)
        metrics["cycles_per_link"] = (total / float(metrics["phy_links"])
                                      if metrics["phy_links"] else None)
    else:
        metrics.update(cycles_total=None, cycles_mean=None, cycles_worst=None,
                       cycles_per_bit=None, cycles_per_link=None)

    if heavy and os.path.exists(heavy_path):
        h = parse_words(heavy_path)
        H = C.HEAVY_LAYOUT
        hb = rd64(h, H["ldpc_bits_lo"])
        hs = h.get(H["mimo_syms"], 0)
        err = h.get(H["ldpc_errors"], 0)
        merr = h.get(H["mimo_errors"], 0)
        metrics.update(
            heavy_fft_checksum=h.get(H["fft_checksum"]),
            heavy_ldpc_checksum=h.get(H["ldpc_checksum"]),
            heavy_mimo_checksum=h.get(H["mimo_checksum"]),
            heavy_ldpc_edges=rd64(h, H["ldpc_edges_lo"]),
            heavy_ldpc_iters=rd64(h, H["ldpc_iters_lo"]),
            heavy_ldpc_errors=err,
            heavy_ldpc_bits=hb,
            heavy_ldpc_ber=(err / float(hb)) if hb else None,
            heavy_mimo_errors=merr,
            heavy_mimo_syms=hs,
            heavy_mimo_ser=(merr / float(2 * hs)) if hs else None,
        )
    return metrics


def main(argv=None):
    ap = argparse.ArgumentParser(prog="wlbench-sweep")
    ap.add_argument("--host", default="build/wlbench_host", help="主机 runner")
    ap.add_argument("--runner",
                    help="后端命令模板（含 {args} {result} {cycles}）")
    ap.add_argument("--base", default="--scenario nr-only --slots 200 --seed 1",
                    help="固定参数")
    ap.add_argument("--param", action="append", default=[],
                    metavar="NAME=V1,V2,...",
                    help="扫描轴，可重复；NAME 直接用 host 的参数名（如 ues）")
    ap.add_argument("--csv", help="把结果写成 CSV")
    ap.add_argument("--heavy", action="store_true",
                    help="每个点追加重负载，并把校验和/误码并入 CSV")
    a = ap.parse_args(argv)

    if a.runner:
        for ph in ("{args}", "{result}"):
            if ph not in a.runner:
                raise SystemExit("--runner 模板缺少 %s：%s" % (ph, a.runner))

    axes = []
    for spec in a.param:
        if "=" not in spec:
            raise SystemExit("--param 需要 NAME=V1,V2,...：%s" % spec)
        name, vals = spec.split("=", 1)
        axes.append((name, vals.split(",")))

    if not axes:
        axes = [("ues", ["2", "4", "8", "16"])]

    names = [n for n, _ in axes]
    rows = []
    with tempfile.TemporaryDirectory() as workdir:
        for combo in itertools.product(*[v for _, v in axes]):
            arg = " ".join("--%s %s" % (n, v) for n, v in zip(names, combo))
            m = run_one(a.host, a.runner, a.base, arg, workdir, heavy=a.heavy)
            m.update(dict(zip(names, combo)))
            rows.append(m)

    cols = names + ["nr_dl_tb", "nr_ul_tb", "bits", "phy_links", "prb_avg",
                    "cycles_total", "cycles_mean", "cycles_worst",
                    "cycles_per_bit"]
    if a.heavy:
        cols += ["heavy_fft_checksum", "heavy_ldpc_checksum",
                 "heavy_mimo_checksum", "heavy_ldpc_edges", "heavy_ldpc_iters",
                 "heavy_ldpc_ber", "heavy_mimo_ser"]
    if a.csv:
        with open(a.csv, "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=cols)
            w.writeheader()
            for r in rows:
                w.writerow({k: r.get(k) for k in cols})

    def fmt(v):
        if v is None:
            return "-"
        if isinstance(v, float):
            return "%.3f" % v
        return str(v)

    head = names + ["dl_tb", "ul_tb", "bits", "links", "prb",
                    "cyc_total", "cyc/bit"]
    if a.heavy:
        head += ["ldpc_ber", "mimo_ser"]
    print(" | ".join(head))
    for r in rows:
        line = [fmt(r.get(k)) for k in
                names + ["nr_dl_tb", "nr_ul_tb", "bits",
                         "phy_links", "prb_avg", "cycles_total",
                         "cycles_per_bit"]]
        if a.heavy:
            line += [fmt(r.get("heavy_ldpc_ber")), fmt(r.get("heavy_mimo_ser"))]
        print(" | ".join(line))
    if not any(r.get("cycles_total") for r in rows):
        print("note: 未提供周期（--runner 未写 {cycles}），本轮只验证工作量轴。")
    if a.heavy and not any(r.get("heavy_ldpc_checksum") is not None
                           for r in rows):
        print("note: 请求了 --heavy，但后端没有产生重负载统计。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
