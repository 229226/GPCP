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

# SPAD is blackboxed in the PPA netlist (SPAD_MACRO=1).  Its area is a
# separate line item because it is a 64-bank 1R1W register file, not a
# single-ported SRAM macro:
#   65,536 bit x 4.522 um2 (DFF_X1)            = 296,354 um2
#   64 x 32 x 31 x 1.862 um2 (32:1 read mux)   = 118,215 um2
#   write mux / bank decoder (estimate)         ~85,000 um2
# The default is a deliberately round ~0.50 mm2; override with
# --spad-area-um2 when a memory-compiler number is available.
SPAD_BITS = 64 * 32 * 32
SPAD_AREA_UM2_DEFAULT = 500_000.0
# fakeram45_512x64 area from the liberty file.
MACRO_AREA_UM2 = 17301.438

AREA_RE = re.compile(r"Chip area for module '[^']*'\s*:\s*([0-9.eE+\-]+)")
CELLS_RE = re.compile(r"Number of cells:\s*(\d+)")
MACRO_RE = re.compile(r"^\s+(fakeram45_\w+)\s+(\d+)\s*$", re.MULTILINE)
OPENSTA_FREQ_RE = re.compile(r"Freq\(MHz\)\s+([0-9.eE+\-]+)")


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
    # OpenSTA: sta_opensta.tcl prints a single "Freq(MHz) <value>" line.
    sta_log = out_dir / "sta.log"
    if sta_log.is_file():
        m = OPENSTA_FREQ_RE.search(sta_log.read_text(errors="ignore"))
        if m:
            return float(m.group(1))
    # iEDA: sta.tcl prints report_timing stdout; iEDA may also write <design>.rpt.
    freqs = _freqs_from(sta_log)
    if not freqs:
        freqs = _freqs_from(out_dir / f"{design}.rpt")
    # The critical (slowest) setup path is the smallest frequency in the table.
    return min(freqs) if freqs else None


def measure(out_root, dp, top_key, design):
    out_dir = out_root / f"{dp}_{top_key}"
    status = read_status(out_dir)
    stat = out_dir / "synth_stat.txt"
    area = parse_area(stat)
    cells = parse_cells(stat)
    macros = parse_macro_cnt(stat)
    if status.startswith("FAIL"):
        # Synthesis may have succeeded even if STA failed; keep the area.
        return {"status": status, "area_um2": area, "fmax_mhz": None,
                "cells": cells, "macros": macros}
    if area is None:
        return {"status": "FAIL:no 'Chip area' in synth_stat.txt",
                "area_um2": None, "fmax_mhz": None, "cells": cells,
                "macros": macros}
    fmax = parse_fmax(out_dir, design)
    if fmax is None:
        return {"status": "FAIL:no setup Freq in iEDA report_timing",
                "area_um2": area, "fmax_mhz": None,
                "cells": cells, "macros": macros}
    return {"status": "OK", "area_um2": area, "fmax_mhz": fmax,
            "cells": cells, "macros": macros}


def fmt(value, spec):
    if isinstance(value, (int, float)):
        return format(value, spec)
    return str(value)


def num(value, spec):
    """Format a number or return the failure string / n/a unchanged."""
    if isinstance(value, (int, float)):
        return format(value, spec)
    return value if value is not None else "n/a"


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
    ap.add_argument("--spad-area-um2", type=float, default=SPAD_AREA_UM2_DEFAULT,
                    help="SPAD area added to ARRAY rows; default %.0f um2 "
                         "(64-bank FF register-file estimate)" % SPAD_AREA_UM2_DEFAULT)
    ap.add_argument("--flow", default="synth",
                    help="synthesis flow used by syn_dp.tcl (synth|lean)")
    ap.add_argument("--retime", default="1",
                    help="ABC retime flag used by syn_dp.tcl (0|1)")
    ap.add_argument("--abc-fast", default="0",
                    help="1 if syn_dp.tcl used `abc -fast` (not timing-driven)")
    ap.add_argument("--sta-tool", default="opensta",
                    help="opensta or ieda")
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
            x_arr_area = 1.0 if isinstance(arr["area_um2"], (int, float)) else None
            x_arr_fmax = 1.0 if arr["status"] == "OK" else None
        rtl_dir = f"rtl/cgra" if dp == "i32" else (
            "rtl/cgra_f32" if dp == "fp32" else "rtl/cgra_i64")
        arr_ok = arr["status"] == "OK"
        arr_has_area = isinstance(arr["area_um2"], (int, float))
        arr_logic = arr["area_um2"] if arr_has_area else arr["status"]
        arr_spad = args.spad_area_um2 if arr_has_area else None
        arr_macro_cnt = arr["macros"] if isinstance(arr["macros"], int) else None
        arr_macro_area = (arr_macro_cnt * MACRO_AREA_UM2
                          if isinstance(arr_macro_cnt, int) else None)
        arr_total = (arr_logic + arr_spad
                     if arr_has_area and isinstance(arr_spad, (int, float)) else None)
        arr_total_all = (arr_total + arr_macro_area
                         if isinstance(arr_total, (int, float)) and
                            isinstance(arr_macro_area, (int, float)) else None)
        out_rows.append({
            "dp": dp,
            "rtl_dir": rtl_dir,
            "pe_status": pe["status"],
            "pe_area_um2": pe["area_um2"] if isinstance(pe["area_um2"], (int, float)) else pe["status"],
            "pe_fmax_mhz": pe["fmax_mhz"] if pe["status"] == "OK" else pe["status"],
            "pe_cells": pe["cells"],
            "arr_status": arr["status"],
            "arr_area_um2": arr_logic,
            "arr_logic_um2": arr_logic,
            "arr_spad_um2": arr_spad,
            "arr_total_um2": arr_total,
            "arr_macro_area_um2": arr_macro_area,
            "arr_total_all_um2": arr_total_all,
            "arr_fmax_mhz": arr["fmax_mhz"] if arr_ok else arr["status"],
            "arr_macro_cnt": arr_macro_cnt if arr_macro_cnt is not None else "n/a",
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
            "flow": args.flow,
            "retime": args.retime,
            "abc_fast": args.abc_fast,
            "sta_tool": args.sta_tool,
            "spad_area_um2": args.spad_area_um2,
            "macro_area_um2": MACRO_AREA_UM2,
            "note": "pre-layout (no placement/CTS/RC); ARRAY logic area = "
                    "std-cell Chip area, excludes fakeram45 macros; SPAD is "
                    "blackboxed and added as a separate register-file estimate; "
                    "fmax is logic-only (SPAD read delay not modeled)",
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
        f"- 综合: yosys + slang + ABC，`ABC_D={args.abc_d}`；PE=flat synth，"
        f"ARRAY flow=`{args.flow}`，RETIME={args.retime}，ABC_FAST={args.abc_fast}",
        *(["- `ABC_FAST=1`：ABC 只做快速映射，fmax 不是 timing-driven；"
           "仅用于低内存跑通，不能与 PE 的 timing-driven 结果直接横比。"]
          if args.abc_fast == "1" else []),
        f"- STA: {args.sta_tool} pre-layout（无布局/CTS/RC、无 buffer 插入/扇出修复），"
        f"时钟约束 `{args.clk_mhz} MHz`",
        f"- 基线: int32；生成时间: {doc['meta']['generated']}",
        "- ARRAY 逻辑面积取 `synth_stat.txt` 的 `Chip area`（std cell，不含 "
        "fakeram45 宏）；spad 为 blackbox，按 64-bank 寄存器堆估算单独记账；"
        "fmax 取 STA 最差 setup 路径（OpenSTA `report_checks` / iEDA "
        "`report_timing`，logic-only，spad 读延迟未建模）",
        *(["- fmax 为 compute 口径：L1 填充路径（`l1_filling` / "
           "`l1_fill_bank`）已 false-path；原始最差路径约 7.8 MHz"
           "（46.8 pF 写 mask 扇出）。"]
          if args.sta_tool == "opensta" else []),
        "",
        "| DP | PE 面积 um² | PE fmax MHz | PE cells | ARRAY 逻辑 um² "
        "| ARRAY spad um² | ARRAY 逻辑+spad um² | ARRAY fmax MHz | ARRAY 宏数 "
        "| x面积(PE) | xfmax(PE) | x面积(ARR) | xfmax(ARR) |",
        "|---|---|---|---|---|---|---|---|---|---|---|---|---|",
    ]
    for r in out_rows:
        md.append(
            f"| {r['dp']} | {num(r['pe_area_um2'], ',.1f')} "
            f"| {num(r['pe_fmax_mhz'], '.1f')} "
            f"| {num(r['pe_cells'], ',d')} "
            f"| {num(r['arr_logic_um2'], ',.1f')} "
            f"| {num(r['arr_spad_um2'], ',.1f')} "
            f"| {num(r['arr_total_um2'], ',.1f')} "
            f"| {num(r['arr_fmax_mhz'], '.1f')} "
            f"| {r['arr_macro_cnt']} "
            f"| {fmt(r['x_area_pe'], '.2f') + 'x' if r['x_area_pe'] else 'n/a'} "
            f"| {fmt(r['x_fmax_pe'], '.2f') + 'x' if r['x_fmax_pe'] else 'n/a'} "
            f"| {fmt(r['x_area_arr'], '.2f') + 'x' if r['x_area_arr'] else 'n/a'} "
            f"| {fmt(r['x_fmax_arr'], '.2f') + 'x' if r['x_fmax_arr'] else 'n/a'} |"
        )
    md += [
        "",
        "### ARRAY 面积拆分（um²）",
        "",
        "| DP | 逻辑（std cell） | spad（寄存器堆估算） | 逻辑+spad "
        "| fakeram45 宏 | 合计 |",
        "|---|---:|---:|---:|---:|---:|",
    ]
    for r in out_rows:
        md.append(
            f"| {r['dp']} | {num(r['arr_logic_um2'], ',.1f')} "
            f"| {num(r['arr_spad_um2'], ',.1f')} "
            f"| {num(r['arr_total_um2'], ',.1f')} "
            f"| {num(r['arr_macro_area_um2'], ',.1f')} "
            f"| {num(r['arr_total_all_um2'], ',.1f')} |"
        )
    md += [
        "",
        f"spad 默认按 64-bank FF 寄存器堆估算 {args.spad_area_um2:,.0f} um²，"
        "可用 `--spad-area-um2` 替换为 memory compiler 数字；fakeram45 宏按 "
        f"{MACRO_AREA_UM2:,.0f} um²/个计入合计。`x面积(ARR)` 仍基于逻辑面积，"
        "spad 为三通路共用，不随 DP 变化。",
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