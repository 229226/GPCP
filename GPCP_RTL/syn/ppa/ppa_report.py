#!/usr/bin/env python3
"""Collect the per-datapath synthesis/STA results into ppa_dp.json / ppa_dp.md.

The shell driver (run_dp_ppa.sh) writes one directory per (datapath, top):

    <out-root>/<dp>_<top>/synth_stat.txt   yosys `stat -liberty` output
    <out-root>/<dp>_<top>/sta.log          iEDA `report_timing` output
    <out-root>/<dp>_<top>/status.txt       "OK" or "FAIL:<reason>"

Everything is derived from those files: a missing or unparseable quantity is
reported as FAIL:<reason>, never silently dropped or turned into 0.
"""
import argparse
import datetime
import json
import re
from pathlib import Path

DATAPATHS = ("i32", "fp32", "i64")
BASELINE = "i32"
TOPS = {"pe": "cgra_pe", "arr": "cgra_top"}

AREA_RE = re.compile(r"Chip area for module '[^']*'\s*:\s*([0-9.eE+\-]+)")
CELLS_RE = re.compile(r"Number of cells:\s*(\d+)")
MACRO_RE = re.compile(r"^\s+(fakeram45_\w+)\s+(\d+)\s*$", re.MULTILINE)


def read_status(out_dir):
    path = out_dir / "status.txt"
    if not path.is_file():
        return "FAIL:no status.txt (driver did not run)"
    text = path.read_text(errors="ignore").strip()
    if not text:
        return "FAIL:empty status.txt"
    return text


def parse_area(stat_path):
    if not stat_path.is_file():
        return None
    m = AREA_RE.search(stat_path.read_text(errors="ignore"))
    return float(m.group(1)) if m else None


def parse_cells(stat_path):
    if not stat_path.is_file():
        return None
    m = CELLS_RE.search(stat_path.read_text(errors="ignore"))
    return int(m.group(1)) if m else None


def parse_macro_cnt(stat_path):
    if not stat_path.is_file():
        return 0
    total = 0
    for _name, cnt in MACRO_RE.findall(stat_path.read_text(errors="ignore")):
        total += int(cnt)
    return total


def _freqs_from(path):
    """All setup (max) path frequencies from an iEDA report_timing table."""
    freqs = []
    if not path.is_file():
        return freqs
    for line in path.read_text(errors="ignore").splitlines():
        if "|" not in line:
            continue
        cols = [c.strip() for c in line.strip().strip("|").split("|")]
        # Endpoint | Clock Group | Delay Type | Path Delay | Required |
        # CPPR | Slack | Freq(MHz)
        if len(cols) < 8 or cols[2] != "max":
            continue
        try:
            freqs.append(float(cols[7]))
        except ValueError:
            continue
    return freqs


def parse_fmax(out_dir, design):
    # sta.tcl prints report_timing to stdout; iEDA may also write <design>.rpt.
    freqs = _freqs_from(out_dir / "sta.log")
    if not freqs:
        freqs = _freqs_from(out_dir / f"{design}.rpt")
    # The critical (slowest) setup path is the smallest frequency in the table.
    return min(freqs) if freqs else None


def measure(out_root, dp, top_key, design):
    out_dir = out_root / f"{dp}_{top_key}"
    status = read_status(out_dir)
    if status.startswith("FAIL"):
        return {"status": status, "area_um2": None, "fmax_mhz": None,
                "cells": None, "macros": None}
    stat = out_dir / "synth_stat.txt"
    area = parse_area(stat)
    if area is None:
        return {"status": "FAIL:no 'Chip area' in synth_stat.txt",
                "area_um2": None, "fmax_mhz": None, "cells": None,
                "macros": None}
    fmax = parse_fmax(out_dir, design)
    if fmax is None:
        return {"status": "FAIL:no setup Freq in iEDA report_timing",
                "area_um2": area, "fmax_mhz": None,
                "cells": parse_cells(stat), "macros": parse_macro_cnt(stat)}
    return {"status": "OK", "area_um2": area, "fmax_mhz": fmax,
            "cells": parse_cells(stat), "macros": parse_macro_cnt(stat)}


def fmt(value, spec):
    if isinstance(value, (int, float)):
        return format(value, spec)
    return str(value)


def ratio(value, base):
    if isinstance(value, (int, float)) and isinstance(base, (int, float)) and base:
        return value / base
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out-root", required=True,
                    help="directory holding <dp>_<top> result dirs")
    ap.add_argument("--json", required=True, help="output ppa_dp.json")
    ap.add_argument("--md", required=True, help="output ppa_dp.md")
    ap.add_argument("--clk-mhz", type=float, default=None)
    ap.add_argument("--abc-d", default=None)
    ap.add_argument("--lib", default=None)
    ap.add_argument("--rtl-root", default=None,
                    help="project RTL root, used for the rtl_dir column")
    args = ap.parse_args()

    out_root = Path(args.out_root)
    rows = []
    for dp in DATAPATHS:
        pe = measure(out_root, dp, "pe", TOPS["pe"])
        arr = measure(out_root, dp, "arr", TOPS["arr"])
        rows.append({"dp": dp, "pe": pe, "arr": arr})

    by_dp = {row["dp"]: row for row in rows}
    base = by_dp.get(BASELINE, {"pe": {}, "arr": {}})

    out_rows = []
    for row in rows:
        dp, pe, arr = row["dp"], row["pe"], row["arr"]
        x_pe_area = ratio(pe["area_um2"], base["pe"].get("area_um2"))
        x_pe_fmax = ratio(pe["fmax_mhz"], base["pe"].get("fmax_mhz"))
        x_arr_area = ratio(arr["area_um2"], base["arr"].get("area_um2"))
        x_arr_fmax = ratio(arr["fmax_mhz"], base["arr"].get("fmax_mhz"))
        if dp == BASELINE:
            # The baseline is 1.0x by definition on whichever side is OK.
            x_pe_area = 1.0 if pe["status"] == "OK" else None
            x_pe_fmax = 1.0 if pe["status"] == "OK" else None
            x_arr_area = 1.0 if arr["status"] == "OK" else None
            x_arr_fmax = 1.0 if arr["status"] == "OK" else None
        rtl_dir = f"rtl/cgra" if dp == "i32" else (
            "rtl/cgra_f32" if dp == "fp32" else "rtl/cgra_i64")
        out_rows.append({
            "dp": dp,
            "rtl_dir": rtl_dir,
            "pe_status": pe["status"],
            "pe_area_um2": pe["area_um2"] if pe["status"] == "OK" else pe["status"],
            "pe_fmax_mhz": pe["fmax_mhz"] if pe["status"] == "OK" else pe["status"],
            "pe_cells": pe["cells"],
            "arr_status": arr["status"],
            "arr_area_um2": arr["area_um2"] if arr["status"] == "OK" else arr["status"],
            "arr_fmax_mhz": arr["fmax_mhz"] if arr["status"] == "OK" else arr["status"],
            "arr_macro_cnt": arr["macros"] if arr["status"] == "OK" else "n/a",
            "x_area_pe": x_pe_area,
            "x_fmax_pe": x_pe_fmax,
            "x_area_arr": x_arr_area,
            "x_fmax_arr": x_arr_fmax,
        })

    doc = {
        "meta": {
            "generated": datetime.datetime.now().isoformat(timespec="seconds"),
            "pdk": "nangate45",
            "lib": args.lib,
            "abc_d": args.abc_d,
            "clk_mhz": args.clk_mhz,
            "baseline": BASELINE,
            "note": "pre-layout (no placement/CTS/RC); Chip area excludes "
                    "fakeram45 macros; fmax = critical setup path Freq(MHz)",
        },
        "rows": out_rows,
    }

    json_path = Path(args.json)
    json_path.parent.mkdir(parents=True, exist_ok=True)
    json_path.write_text(json.dumps(doc, ensure_ascii=False, indent=1) + "\n")

    md = [
        "# 三数据通路 PPA 对比（int32 / float32 / int64）",
        "",
        f"- PDK: nangate45（`{args.lib or 'NangateOpenCellLibrary_typical.lib'}`）",
        f"- 综合: yosys + slang + ABC，`ABC_D={args.abc_d}`，flatten 流程",
        f"- STA: iEDA pre-layout（无布局/CTS/RC），时钟约束 `{args.clk_mhz} MHz`",
        f"- 基线: int32；生成时间: {doc['meta']['generated']}",
        "- 面积取 `synth_stat.txt` 的 `Chip area`（不含 fakeram45 宏）；"
        "fmax 取 `report_timing` 最差 setup 路径的 `Freq(MHz)`",
        "",
        "| DP | PE 面积 um² | PE fmax MHz | PE cells | ARRAY 面积 um² "
        "| ARRAY fmax MHz | ARRAY 宏数 | x面积(PE) | xfmax(PE) | x面积(ARR) | xfmax(ARR) |",
        "|---|---|---|---|---|---|---|---|---|---|---|",
    ]
    for r in out_rows:
        md.append(
            f"| {r['dp']} | {fmt(r['pe_area_um2'], ',.1f')} "
            f"| {fmt(r['pe_fmax_mhz'], '.1f')} "
            f"| {fmt(r['pe_cells'], ',d') if isinstance(r['pe_cells'], int) else 'n/a'} "
            f"| {fmt(r['arr_area_um2'], ',.1f')} "
            f"| {fmt(r['arr_fmax_mhz'], '.1f')} "
            f"| {r['arr_macro_cnt']} "
            f"| {fmt(r['x_area_pe'], '.2f') + 'x' if r['x_area_pe'] else 'n/a'} "
            f"| {fmt(r['x_fmax_pe'], '.2f') + 'x' if r['x_fmax_pe'] else 'n/a'} "
            f"| {fmt(r['x_area_arr'], '.2f') + 'x' if r['x_area_arr'] else 'n/a'} "
            f"| {fmt(r['x_fmax_arr'], '.2f') + 'x' if r['x_fmax_arr'] else 'n/a'} |"
        )
    md += [
        "",
        "失败项以 `FAIL:<原因>` 标注，不省略、不填 0。"
        "倍率仅在两个数据通路对应项均成功时给出。",
    ]
    md_path = Path(args.md)
    md_path.parent.mkdir(parents=True, exist_ok=True)
    md_path.write_text("\n".join(md) + "\n")

    failed = [r["dp"] for r in out_rows
              if r["pe_status"].startswith("FAIL") and r["arr_status"].startswith("FAIL")]
    print(f"wrote {json_path} and {md_path}")
    if failed:
        print(f"datapaths with no usable result: {', '.join(failed)}")


if __name__ == "__main__":
    main()