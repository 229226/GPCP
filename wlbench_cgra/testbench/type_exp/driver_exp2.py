#!/usr/bin/env python3
"""driver_exp2.py —— S1 真字长精度实验驱动（契约 C-EXP2@1）

1) 编译 exp2_* -> build/exp2（gcc -O2 -std=c11 -Wall -Wextra，仅 -lm）；
2) 按 grid_exp2.py 的网格逐 cell 起子进程（线程池并行）；
3) 每个 cell 写一份 JSON（--out），失败留 stderr 日志；
4) --repeat k>1 时整批跑 k 次并逐 cell 比较（同 seed 应逐字节一致，
   只忽略 elapsed_s），结果写 repeat_check.json；
5) 调用 report_exp2.py 聚合。

必须在有 gcc 的环境运行（本项目在 WSL 内）：
  wsl -e bash -lc 'cd /mnt/d/Data/GPCP/wlbench_cgra/testbench/type_exp && \
      python3 driver_exp2.py --grid results2/grid_sanity.json \
      --out results2/sanity --jobs 8 --repeat 2'
"""
import argparse
import concurrent.futures as cf
import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCES = ["exp2_main.c", "exp2_common.c", "exp2_mmse.c", "exp2_demap.c",
           "exp2_fft.c", "exp2_channel.c", "exp2_ldpc.c"]
CFLAGS = ["-O2", "-std=c11", "-Wall", "-Wextra"]
LDLIBS = ["-lm"]


def num(v):
    return format(float(v), ".17g")


def build(binary, force=False):
    cc = shutil.which("gcc")
    if not cc:
        raise SystemExit("gcc not found; run under WSL")
    srcs = [os.path.join(HERE, s) for s in SOURCES]
    if not force and os.path.exists(binary):
        old = os.path.getmtime(binary)
        if all(os.path.getmtime(s) < old for s in srcs + [os.path.join(HERE, "itypes.h"),
                                                          os.path.join(HERE, "exp2.h"),
                                                          os.path.join(HERE, "qtypes.h"),
                                                          os.path.join(HERE, "exp2_ldpc_tables.h")]):
            return cc, "cached"
    cmd = [cc] + CFLAGS + ["-o", binary] + srcs + LDLIBS
    print("build:", " ".join(cmd))
    subprocess.run(cmd, check=True)
    return cc, " ".join(CFLAGS)


def argv_for(cell, binary, out_path):
    p, op = cell["params"], cell["op"]
    a = [binary, "--op", op, "--fmt", cell["fmt"], "--rnd", cell["rnd"],
         "--n", str(cell["n"]), "--seed", str(cell["seed"]),
         "--out", out_path]
    if op == "mmse":
        a += ["--nant", str(p["nant"]), "--nlay", str(p["nlay"]),
              "--snr", num(p["snr_db"]), "--corr", p["corr"],
              "--norm", str(p["norm"])]
    elif op == "demap":
        a += ["--qam", str(p["qam"]), "--snr", num(p["snr_db"]),
              "--llr-scale", num(p["llr_scale"]),
              "--llr-clip", num(p["llr_clip"])]
    elif op == "fft":
        a += ["--nfft", str(p["nfft"]), "--arith", p["arith"],
              "--backoff", num(p["backoff_db"])]
    elif op == "channel":
        a += ["--snr", num(p["snr_db"]), "--est", p["est"],
              "--chan", p["chan"], "--doppler", p["doppler"]]
    elif op == "ldpc":
        a += ["--bg", str(p["bg"]), "--zc", str(p["zc"]),
              "--rate", num(p["rate"]), "--fading", p["fading"],
              "--alpha", num(p["alpha"]), "--ldpc-mode", p["mode"],
              "--max-iter", str(p["max_iter"]),
              "--early-stop", "1" if p.get("early_stop") else "0",
              "--min-errors", str(p["min_errors"]),
              "--min-bits", str(p["min_bits"]),
              "--max-bits", str(p["max_bits"]),
              "--agree-blocks", str(p["agree_blocks"]),
              "--llr-scale", num(p["llr_scale"]),
              "--llr-clip", num(p.get("llr_clip", 0.0))]
        if p["mode"] == "bler":
            a += ["--ref-snr", num(p["ref_snr_db"]),
                  "--offset", num(p.get("offset_db", 0.0))]
        elif p["mode"] in ("prec", "iter"):
            a += ["--snr", num(p["snr_db"]),
                  "--offset", num(p.get("offset_db", 0.0))]
            if "ref_snr_db" in p:
                a += ["--ref-snr", num(p["ref_snr_db"])]
    else:
        raise ValueError("unknown op %r" % op)
    return a


def run_one(cell, binary, cells_dir, logs_dir, timeout):
    out_path = os.path.join(cells_dir, cell["id"] + ".json")
    t0 = time.time()
    try:
        r = subprocess.run(argv_for(cell, binary, out_path), cwd=HERE,
                           capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        with open(os.path.join(logs_dir, cell["id"] + ".err"), "w",
                  encoding="utf-8") as f:
            f.write("timeout after %ss\n" % timeout)
        return cell["id"], False, time.time() - t0, "timeout"
    if r.returncode != 0:
        with open(os.path.join(logs_dir, cell["id"] + ".err"), "w",
                  encoding="utf-8") as f:
            f.write("rc=%d\n--- stdout ---\n%s\n--- stderr ---\n%s\n"
                    % (r.returncode, r.stdout, r.stderr))
        return cell["id"], False, time.time() - t0, "rc=%d" % r.returncode
    return cell["id"], True, time.time() - t0, ""


def run_batch(cells, binary, run_dir, jobs, timeout):
    cells_dir = os.path.join(run_dir, "cells")
    logs_dir = os.path.join(run_dir, "logs")
    os.makedirs(cells_dir, exist_ok=True)
    os.makedirs(logs_dir, exist_ok=True)
    t0 = time.time()
    ok = done = 0
    failures = []
    with cf.ThreadPoolExecutor(max_workers=jobs) as ex:
        futs = {ex.submit(run_one, c, binary, cells_dir, logs_dir, timeout):
                c["id"] for c in cells}
        step = max(1, len(futs) // 20)
        for fut in cf.as_completed(futs):
            cid, good, dt, why = fut.result()
            done += 1
            if good:
                ok += 1
            else:
                failures.append({"id": cid, "why": why})
            if done % step == 0 or done == len(futs):
                print("  %d/%d cells (%.1fs)" % (done, len(futs),
                                                 time.time() - t0))
    return {"cells_ok": ok, "cells_failed": len(failures),
            "failures": failures, "wall_s": time.time() - t0}


def load_results(cells_dir):
    res = {}
    for name in os.listdir(cells_dir):
        if not name.endswith(".json"):
            continue
        with open(os.path.join(cells_dir, name), encoding="utf-8") as f:
            j = json.load(f)
        res[name[:-5]] = j
    return res


def is_calib(cell):
    return (cell.get("op") == "ldpc" and
            cell.get("params", {}).get("mode") == "calib")


def resolve_ldpc_deps(cells, cells_dir):
    """把 calib cell 的 double SNR10 注入依赖 cell 的 snr_db / ref_snr_db。

    prec/iter: snr_db = snr10 + offset_db；bler: ref_snr_db = snr10。
    校准失败或缺失时不静默退化为默认 SNR，直接记为失败。
    """
    ready, failures = [], []
    for c in cells:
        p = c["params"]
        ref = p.get("ref")
        if not ref:
            ready.append(c)
            continue
        path = os.path.join(cells_dir, ref + ".json")
        if not os.path.exists(path):
            failures.append({"id": c["id"], "why": "missing calib %s" % ref})
            continue
        with open(path, encoding="utf-8") as f:
            doc = json.load(f)
        m = doc.get("metrics", {})
        if not m.get("snr10_found"):
            failures.append({"id": c["id"], "why": "calib %s not found" % ref})
            continue
        s10 = float(m["snr10_db"])
        p["ref_snr_db"] = s10
        if p["mode"] == "bler":
            p.pop("snr_db", None)
        else:
            point = int(p.get("point", 1))
            key = {0: "snr30_db", 1: "snr10_db", 2: "snr03_db"}[point]
            val = m.get(key)
            if val is None or float(val) < -900.0:
                failures.append({"id": c["id"],
                                 "why": "calib %s missing %s" % (ref, key)})
                continue
            p["snr_db"] = float(val) + float(p.get("offset_db", 0.0))
        ready.append(c)
    return ready, failures


def repeat_check(cells, run_dirs, out_dir):
    base = load_results(os.path.join(run_dirs[0], "cells"))
    others = [(rd, load_results(os.path.join(rd, "cells")))
              for rd in run_dirs[1:]]
    diffs = []
    for c in cells:
        cid = c["id"]
        if cid not in base:
            continue
        for rd, other in others:
            if cid not in other:
                diffs.append({"id": cid, "why": "missing in %s" % rd})
                continue
            a = dict(base[cid])
            b = dict(other[cid])
            a.pop("elapsed_s", None)
            b.pop("elapsed_s", None)
            if a != b:
                diffs.append({"id": cid, "why": "metric drift vs %s" % rd})
    doc = {"checked": len(base), "identical": not diffs,
           "diffs": diffs[:50], "n_diffs": len(diffs)}
    with open(os.path.join(out_dir, "repeat_check.json"), "w",
              encoding="utf-8") as f:
        json.dump(doc, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("repeat check: identical=%s (%d diffs)" %
          (doc["identical"], doc["n_diffs"]))
    return doc


def main():
    ap = argparse.ArgumentParser(description="S1 exp2 parametric driver")
    ap.add_argument("--grid", required=True,
                    help="grid JSON produced by grid_exp2.py")
    ap.add_argument("--out", required=True, help="output directory")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--repeat", type=int, default=1)
    ap.add_argument("--timeout", type=int, default=1800)
    ap.add_argument("--rebuild", action="store_true")
    ap.add_argument("--no-report", action="store_true")
    ap.add_argument("--full-grid", default="",
                    help="full grid JSON (runtime estimate source)")
    args = ap.parse_args()

    with open(args.grid, encoding="utf-8") as f:
        grid = json.load(f)
    cells = grid["cells"]
    out_dir = os.path.abspath(args.out)
    os.makedirs(out_dir, exist_ok=True)

    build_dir = os.path.join(HERE, "build")
    os.makedirs(build_dir, exist_ok=True)
    binary = os.path.join(build_dir, "exp2")
    t_build = time.time()
    cc, cflags = build(binary, args.rebuild)
    build_s = time.time() - t_build
    print("binary:", binary)

    runs = []
    for k in range(1, args.repeat + 1):
        rd = os.path.join(out_dir, "run%d" % k)
        print("== run %d/%d -> %s" % (k, args.repeat, rd))
        calib = [c for c in cells if is_calib(c)]
        rest = [c for c in cells if not is_calib(c)]
        t0 = time.time()
        stats = []
        if calib:
            print("  phase 1: %d calibration cells" % len(calib))
            stats.append(run_batch(calib, binary, rd, args.jobs,
                                   args.timeout))
        ready, dep_fail = resolve_ldpc_deps(
            rest, os.path.join(rd, "cells"))
        if rest:
            print("  phase 2: %d measurement cells (%d unresolved)"
                  % (len(ready), len(dep_fail)))
            stats.append(run_batch(ready, binary, rd, args.jobs,
                                   args.timeout))
        stat = {
            "cells_ok": sum(s["cells_ok"] for s in stats),
            "cells_failed": sum(s["cells_failed"] for s in stats) +
                            len(dep_fail),
            "failures": sum((s["failures"] for s in stats), []) + dep_fail,
            "wall_s": time.time() - t0,
        }
        stat["dir"] = rd
        runs.append(stat)

    rep = None
    if args.repeat > 1:
        rep = repeat_check(cells, [r["dir"] for r in runs], out_dir)

    manifest = {
        "grid": os.path.abspath(args.grid),
        "grid_mode": grid.get("mode", "?"),
        "full_grid": os.path.abspath(args.full_grid) if args.full_grid else "",
        "out": out_dir,
        "jobs": args.jobs,
        "repeat": args.repeat,
        "build": {"cc": cc, "cflags": cflags, "seconds": build_s,
                  "binary": binary},
        "grid_counts": grid.get("counts", {}),
        "runs": runs,
        "repeat_check": rep,
        "finished": time.strftime("%Y-%m-%d %H:%M:%S"),
    }
    with open(os.path.join(out_dir, "manifest.json"), "w",
              encoding="utf-8") as f:
        json.dump(manifest, f, ensure_ascii=False, indent=1)
        f.write("\n")

    failures = sum(r["cells_failed"] for r in runs)
    if not args.no_report:
        report = os.path.join(HERE, "report_exp2.py")
        primary = os.path.join(out_dir, "run1", "cells")
        cmd = [sys.executable, report, "--cells", primary,
               "--out-dir", out_dir, "--grid", os.path.abspath(args.grid)]
        if args.full_grid:
            cmd += ["--full-grid", os.path.abspath(args.full_grid)]
        if grid.get("mode") in ("sanity", "ldpc-sanity"):
            cmd += ["--accept"]
        print("report:", " ".join(cmd))
        subprocess.run(cmd, check=False)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
