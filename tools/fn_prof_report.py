#!/usr/bin/env python3
"""把 tb_soc `--fn-prof` 产出的 CSV 整理成函数级占比与硬件利用率表。

用法：
    python3 tools/fn_prof_report.py <dump.txt.fnprof.csv> [--top 25] [--min-share 0.5]

CSV（C-FNPROF@1）列：name,start,cycles,cycles,array_busy,inst_issued,inst_nop,
dma_beats,shuf,state_dma,state_cpu,agu_busy,bus_busy,entries
口径（与 cgra_util_report 一致，分母=该函数归因拍数）：
    CGRA 利用率 = array_busy / cycles   （函数口径；整链口径仍用门禁 dump）
    运行中利用率 = (inst_issued - inst_nop) / inst_issued
    AGU 占用率   = agu_busy / cycles
    总线事务占用 = bus_busy / cycles
"""
from __future__ import annotations

import argparse
import csv
import sys
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("csvfile")
    ap.add_argument("--top", type=int, default=25)
    ap.add_argument("--min-share", type=float, default=0.0,
                    help="只显示占整链 >= 该百分比的行")
    args = ap.parse_args()

    path = Path(args.csvfile)
    header_cycles = 0
    lines = path.read_text().splitlines()
    meta = lines[0] if lines and lines[0].startswith("#") else ""
    if "cycles=" in meta:
        try:
            header_cycles = int(meta.split("cycles=")[1].split()[0])
        except (ValueError, IndexError):
            header_cycles = 0
    body = [ln for ln in lines if ln and not ln.startswith("#")]
    rows: list[dict] = []
    for r in csv.DictReader(body):
        rows.append({
            "name": r["name"], "start": r["start"],
            "cycles": int(r["cycles"]),
            "array_busy": int(r["array_busy"]),
            "inst_issued": int(r["inst_issued"]),
            "inst_nop": int(r["inst_nop"]),
            "dma_beats": int(r["dma_beats"]),
            "shuf": int(r["shuf"]),
            "state_dma": int(r["state_dma"]),
            "state_cpu": int(r["state_cpu"]),
            "agu_busy": int(r["agu_busy"]),
            "bus_busy": int(r["bus_busy"]),
            "entries": int(r["entries"]),
        })

    total = header_cycles or sum(int(r["cycles"]) for r in rows)
    sum_cyc = sum(int(r["cycles"]) for r in rows)
    if header_cycles and sum_cyc != header_cycles:
        print(f"WARN: sum(cycles)={sum_cyc} != header cycles={header_cycles} "
              f"(diff {sum_cyc - header_cycles})", file=sys.stderr)
    if not total:
        print("fn_prof_report: empty profile", file=sys.stderr)
        return 1
    rows.sort(key=lambda r: int(r["cycles"]), reverse=True)
    print(f"# {path}  total_cycles={total}  rows={len(rows)}")
    hdr = (f"{'share':>7} {'cycles':>10} {'array%':>7} {'run%':>6} {'agu%':>6} "
           f"{'bus%':>6} {'entries':>7}  function")
    print(hdr)
    shown = 0
    for r in rows:
        cyc = int(r["cycles"])
        share = 100.0 * cyc / total
        if share < args.min_share:
            continue
        ab = int(r["array_busy"])
        iss = int(r["inst_issued"])
        nop = int(r["inst_nop"])
        agu = int(r["agu_busy"])
        bus = int(r["bus_busy"])
        run_pct = (100.0 * (iss - nop) / iss) if iss else 0.0
        print(f"{share:6.2f}% {cyc:10d} {100.0 * ab / cyc if cyc else 0:6.2f}% "
              f"{run_pct:5.1f}% {100.0 * agu / cyc if cyc else 0:5.2f}% "
              f"{100.0 * bus / cyc if cyc else 0:5.2f}% {int(r['entries']):7d}  {r['name']}")
        shown += 1
        if shown >= args.top:
            break
    if shown < len(rows):
        rest = sum(int(r["cycles"]) for r in rows[shown:])
        print(f"... 其余 {len(rows) - shown} 个函数/位置 {rest} 拍（{100.0 * rest / total:.2f}%）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
