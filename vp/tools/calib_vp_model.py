#!/usr/bin/env python3
"""VP 时序模型校准报告（R3）：VP 周期账本 vs SoC(Verilator) dump。

读取 VP 账本（cycles/array_busy/dma_busy/cpu_offload_insn 等）与 SoC dump 的
结果区 perf 计数器（以及可选的 profile 区 0x81E80000），输出：

  calib_vp.json + calib_vp.md

内容为 VP 与 SoC 的总周期 / CPU 侧 / array_busy / dma_busy / run 次数对照，
以及对 run_fixed_cycles / dma_cycles_per_word / array_cycles_per_slot 的
**建议值**。建议基于差值比例估算，只写报告，不修改 vp/include/gpcp_vp.h。

缺 SoC dump 或 profile 区时对应格标 NA（JSON 中为 null），不报错、不臆造数值。

用法：
  python3 vp/tools/calib_vp_model.py --vp-cycles vp/build/cgra-vp/vp_cycles.txt
  python3 vp/tools/calib_vp_model.py --vp-cycles ... \\
      --soc-dump GPCP_RTL/sim/soc/<obj>/wlbench_dump.txt [--out-dir DIR]
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

# perf.h / gpcp_vp.h 固定索引（与 vp/tools/check_soc_perf.py 一致）
P_CYCLES = 0
P_ARRAY_BUSY = 1
P_ARRAY_RUNS = 2
P_DMA_BUSY = 14
P_STATE_CPU = 56

# wlbench_bm.c: RESULT_MAGIC 写在 32-bit 结果区索引 [232]（"WLBC"）
RESULT_MAGIC = 0x574C4243
# profile 区相对 RESULT_BASE(0x81E00000) 的 32-bit 偏移（0x80000 字节 / 4）
PROFILE_OFFSET_32 = (0x81E80000 - 0x81E00000) // 4

DEFAULT_TIMING = {
    "run_fixed_cycles": 32.0,
    "dma_cycles_per_word": 0.70,
    "array_cycles_per_slot": 1.0,
}

VP_INT_KEYS = (
    "cycles", "array_busy", "dma_busy", "cpu_insn", "cpu_cycles",
    "cpu_offload_insn", "cpu_insn_effective", "bank_conflict", "port_conflict",
)


def na(value) -> str:
    """报告用 NA：缺失值（None）显式标 NA，不写 0。"""
    return "NA" if value is None else str(value)


def fmt_int(value) -> str:
    return "NA" if value is None else f"{value:,}"


def fmt_float(value) -> str:
    return "NA" if value is None else f"{value:.4f}"


# ---------------------------------------------------------------- VP 账本

def load_vp_ledger(path: Path) -> dict:
    d = {k: None for k in VP_INT_KEYS}
    d.update({"perf_npes": None, "calib_status": None, "perf": {}, "perf_ext": {}})
    n_run_lines = 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            p = line.split()
            if not p:
                continue
            k = p[0]
            if k == "run":
                n_run_lines += 1
            elif k in VP_INT_KEYS and len(p) >= 2:
                d[k] = int(p[1])
            elif k == "perf_npes" and len(p) >= 2:
                d["perf_npes"] = int(p[1])
            elif k == "calib_status" and len(p) >= 2:
                d["calib_status"] = p[1]
            elif k == "perf" and len(p) >= 3:
                d["perf"][int(p[1])] = int(p[2])
            elif k == "perf_ext" and len(p) >= 3:
                d["perf_ext"][int(p[1])] = int(p[2])

    data = d["perf_ext"] or d["perf"]
    if d["array_busy"] is None:
        d["array_busy"] = data.get(P_ARRAY_BUSY)
    if d["dma_busy"] is None:
        d["dma_busy"] = data.get(P_DMA_BUSY)
    runs = data.get(P_ARRAY_RUNS)
    d["runs"] = runs if runs is not None else (n_run_lines or None)
    d["array_per_run"] = _ratio(d["array_busy"], d["runs"])
    d["dma_per_run"] = _ratio(d["dma_busy"], d["runs"])
    return d


def _ratio(num, den):
    if num is None or not den:
        return None
    return num / den


# ---------------------------------------------------------------- SoC dump

def _checks_dir() -> Path | None:
    """定位 GPCP_RTL/tools/checks（复用 checklib.parse_dump/words32）。"""
    root = Path(__file__).resolve().parent.parent.parent
    for cand in (root / "GPCP_RTL" / "tools" / "checks",
                 root.parent / "GPCP_RTL" / "tools" / "checks"):
        if (cand / "checklib.py").is_file():
            return cand
    return None


def _parse_dump_fallback(path: Path) -> tuple[list[int], dict]:
    st: dict[int, int] = {}
    words = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        t = line.split()
        if not t:
            continue
        if t[0] == "word" and len(t) >= 3:
            words.append(int(t[2], 16))
        elif t[0] == "cycles" and len(t) >= 2:
            st["cycles"] = int(t[1])
    ws: list[int] = []
    for w in words:
        ws.append(w & 0xFFFFFFFF)
        ws.append((w >> 32) & 0xFFFFFFFF)
    return ws, st


def load_dump_words(path: Path) -> tuple[list[int], dict]:
    """返回 (32-bit 字列表, {cycles,...})；优先用 checklib，失败则内置解析。"""
    checks = _checks_dir()
    if checks is not None:
        sys.path.insert(0, str(checks))
        try:
            import checklib  # type: ignore

            st = checklib.parse_dump(str(path))
            return checklib.words32(st), st
        except Exception:
            pass
    return _parse_dump_fallback(path)


def _u64(ws: list[int], i: int, base32: int = 0) -> int:
    return ws[base32 + 2 * i] | (ws[base32 + 2 * i + 1] << 32)


def _plausible_profile(ws: list[int], base32: int) -> bool:
    if len(ws) < base32 + 32:
        return False
    if base32 == 0 and len(ws) > 232 and ws[232] == RESULT_MAGIC:
        return False
    total = _u64(ws, 12, base32)
    slots = _u64(ws, 14, base32)
    if total <= 0 or not (0 <= slots <= 64):
        return False
    seg_sum = sum(_u64(ws, i, base32) for i in range(11))
    return seg_sum <= total * 8


def _read_profile(ws: list[int], base32: int) -> dict:
    segs = [_u64(ws, i, base32) for i in range(12)]
    return {
        "offset_32": base32,
        "segments": segs,
        "phy_sum": sum(segs[:11]),
        "wl_run_cycles": _u64(ws, 12, base32),
        "mac_other": _u64(ws, 13, base32),
        "slots": _u64(ws, 14, base32),
    }


def load_soc_dump(path: Path) -> dict:
    ws, st = load_dump_words(path)
    out = {
        "result_present": False, "slots": None, "cycles": None,
        "array_busy": None, "dma_busy": None, "cpu_cycles": None,
        "runs": None, "array_per_run": None, "dma_per_run": None,
        "sim_cycles": st.get("cycles"), "profile": None,
    }

    if len(ws) > 232 and ws[232] == RESULT_MAGIC:
        out["result_present"] = True
        out["slots"] = ws[233]
        perf = [ws[236 + i] for i in range(64)]
        out["cycles"] = perf[P_CYCLES]
        out["array_busy"] = perf[P_ARRAY_BUSY]
        out["runs"] = perf[P_ARRAY_RUNS]
        out["dma_busy"] = perf[P_DMA_BUSY]
        out["cpu_cycles"] = perf[P_STATE_CPU]
        out["array_per_run"] = _ratio(out["array_busy"], out["runs"])
        out["dma_per_run"] = _ratio(out["dma_busy"], out["runs"])

    # profile 区：同一结果 dump 末尾（需 --nwords 覆盖 0x81E80000），
    # 或单独 dump 的 profile 文件（--results 0x81E80000，word[0] 即 g_wl_prof[0]）。
    if _plausible_profile(ws, PROFILE_OFFSET_32):
        out["profile"] = _read_profile(ws, PROFILE_OFFSET_32)
    elif _plausible_profile(ws, 0):
        out["profile"] = _read_profile(ws, 0)
        if out["slots"] is None:
            out["slots"] = out["profile"]["slots"]
    return out


# ------------------------------------------------------------ 模型系数

def load_current_timing(header: Path | None) -> tuple[dict, str | None]:
    cur = dict(DEFAULT_TIMING)
    if header is None or not header.is_file():
        return cur, None
    text = header.read_text(encoding="utf-8", errors="replace")
    for key in cur:
        m = re.search(r"double\s+%s\s*=\s*([0-9]+(?:\.[0-9]+)?)" % key, text)
        if m:
            cur[key] = float(m.group(1))
    return cur, str(header)


def suggest_coefficients(cur: dict, vp: dict, soc: dict) -> tuple[dict, list[str]]:
    """基于 SoC/VP 每 run 差值与比例估算建议值；不可得的项为 None。"""
    out = {k: None for k in cur}
    notes: list[str] = []

    if soc["array_per_run"] is None or vp["array_per_run"] in (None, 0):
        notes.append("缺 SoC array_busy / runs 或 VP 对应量，array_cycles_per_slot 无法建议")
    else:
        out["array_cycles_per_slot"] = round(
            cur["array_cycles_per_slot"] * soc["array_per_run"] / vp["array_per_run"], 4)

    if soc["dma_per_run"] is None or vp["dma_per_run"] in (None, 0):
        notes.append("缺 SoC dma_busy / runs 或 VP 对应量，dma_cycles_per_word 无法建议")
    else:
        out["dma_cycles_per_word"] = round(
            cur["dma_cycles_per_word"] * soc["dma_per_run"] / vp["dma_per_run"], 4)

    if soc["array_per_run"] is None or vp["array_per_run"] is None:
        notes.append("缺每 run array 周期，run_fixed_cycles 无法建议")
    else:
        out["run_fixed_cycles"] = round(
            cur["run_fixed_cycles"] + (soc["array_per_run"] - vp["array_per_run"]), 2)
        notes.append(
            "run_fixed_cycles 用每 run array 差值补偿；若同时采用 "
            "array_cycles_per_slot 的按比例建议，则固定项不应再叠加该差值（二者互斥口径）")
    return out, notes


# ---------------------------------------------------------------- 报告

def build_report(vp_path: Path, soc_path: Path | None, cur: dict, header: str | None,
                 vp: dict, soc: dict | None,
                 suggested: dict, notes: list[str]) -> dict:
    soc_block = None
    if soc is not None:
        soc_block = {
            "result_present": soc["result_present"],
            "slots": soc["slots"],
            "cycles": soc["cycles"],
            "array_busy": soc["array_busy"],
            "dma_busy": soc["dma_busy"],
            "cpu_cycles": soc["cpu_cycles"],
            "runs": soc["runs"],
            "array_per_run": soc["array_per_run"],
            "dma_per_run": soc["dma_per_run"],
            "sim_cycles": soc["sim_cycles"],
            "profile": soc["profile"],
        }
    return {
        "tool": "calib_vp_model.py",
        "inputs": {
            "vp_cycles": str(vp_path),
            "soc_dump": str(soc_path) if soc_path is not None else None,
            "timing_header": header,
        },
        "vp": {k: vp.get(k) for k in (
            "cycles", "array_busy", "dma_busy", "cpu_cycles", "cpu_insn",
            "cpu_offload_insn", "cpu_insn_effective", "runs",
            "array_per_run", "dma_per_run", "calib_status", "perf_npes")},
        "soc": soc_block,
        "current_coefficients": cur,
        "current_coefficients_source": (
            "gpcp_vp.h" if header is not None else "builtin default"),
        "suggested_coefficients": suggested,
        "ratios": ratios_of(vp, soc),
        "notes": notes,
    }


def ratios_of(vp: dict, soc: dict | None) -> dict:
    if soc is None:
        return {"cycles": None, "array_busy": None, "dma_busy": None,
                "cpu_cycles": None, "runs": None}
    def _r(a, b):
        return None if a in (None, 0) or b is None else b / a
    return {
        "cycles": _r(soc["cycles"], vp["cycles"]),
        "array_busy": _r(soc["array_busy"], vp["array_busy"]),
        "dma_busy": _r(soc["dma_busy"], vp["dma_busy"]),
        "cpu_cycles": _r(soc["cpu_cycles"], vp["cpu_cycles"]),
        "runs": _r(soc["runs"], vp["runs"]),
    }


def render_markdown(rep: dict) -> str:
    vp, soc, ratios = rep["vp"], rep["soc"], rep["ratios"]

    lines = [
        "# VP 时序模型校准报告（calib_vp_model.py）",
        "",
        f"- VP 账本：`{rep['inputs']['vp_cycles']}`",
        f"- SoC dump：{na('`' + rep['inputs']['soc_dump'] + '`') if rep['inputs']['soc_dump'] else 'NA'}",
        f"- 系数来源：{na(rep['inputs']['timing_header'])}（本报告只建议，不改源码）",
        f"- VP calib_status：{na(vp.get('calib_status'))}",
        "",
        "## 1. 周期账本对照",
        "",
        "| 指标 | VP | SoC | VP/SoC |",
        "|---|---|---|---|",
    ]

    rows = [
        ("总周期", "cycles", vp.get("cycles"), soc and soc["cycles"]),
        ("CPU 侧周期", "cpu_cycles", vp.get("cpu_cycles"), soc and soc["cpu_cycles"]),
        ("array_busy", "array_busy", vp.get("array_busy"), soc and soc["array_busy"]),
        ("dma_busy", "dma_busy", vp.get("dma_busy"), soc and soc["dma_busy"]),
        ("array run 次数", "runs", vp.get("runs"), soc and soc["runs"]),
    ]
    for label, key, v_val, s_val in rows:
        ratio = ratios.get(key)
        ratio_txt = "NA" if ratio is None else f"{ratio:.4f}x"
        lines.append(f"| {label} | {fmt_int(v_val)} | {fmt_int(s_val)} | {ratio_txt} |")

    # 每 run 平均值：消除 VP/SoC 工作量不同的干扰
    per_run = [
        ("array/run", vp.get("array_per_run"), soc and soc["array_per_run"], fmt_float),
        ("dma/run", vp.get("dma_per_run"), soc and soc["dma_per_run"], fmt_float),
    ]
    for label, v_val, s_val, f in per_run:
        if v_val in (None, 0) or s_val is None:
            r_txt = "NA"
        else:
            r_txt = f"{s_val / v_val:.4f}x"
        lines.append(f"| {label} | {f(v_val)} | {f(s_val)} | {r_txt} |")

    lines += [
        f"| cpu_offload_insn（仅 VP） | {fmt_int(vp.get('cpu_offload_insn'))} | NA | NA |",
        "",
        "## 2. SoC profile 区（0x81E80000）",
        "",
    ]
    prof = soc and soc["profile"]
    if prof:
        lines += [
            f"- 定位：32-bit 偏移 {prof['offset_32']}（dump 内 compact-word 偏移）",
            f"- wl_run 总周期 [12]：{fmt_int(prof['wl_run_cycles'])}",
            f"- MAC/其他 [13]：{fmt_int(prof['mac_other'])}",
            f"- slots [14]：{prof['slots']}",
            f"- g_wl_prof[0..10] 分段和：{fmt_int(prof['phy_sum'])}",
            "",
            "| 段 | 周期 |",
            "|---|---|",
        ]
        for i, seg in enumerate(prof["segments"][:12]):
            lines.append(f"| g_wl_prof[{i}] | {fmt_int(seg)} |")
        lines.append("")
    else:
        lines += [
            "- NA（dump 未包含 profile 区；需 `--results 0x81E80000 --nwords 20` 单独 dump，"
            "或用 `--results 0x81E00000 --nwords 65549` 一次覆盖到 profile）",
            "",
        ]

    lines += [
        "## 3. 建议系数（仅建议，不修改 gpcp_vp.h）",
        "",
        "| 系数 | 当前 | 建议 |",
        "|---|---|---|",
    ]
    for key in ("run_fixed_cycles", "dma_cycles_per_word", "array_cycles_per_slot"):
        cur_v = rep["current_coefficients"].get(key)
        sug_v = rep["suggested_coefficients"].get(key)
        cur_txt = "NA" if cur_v is None else f"{cur_v:.4f}"
        sug_txt = "NA" if sug_v is None else f"{sug_v:.4f}"
        lines.append(f"| {key} | {cur_txt} | {sug_txt} |")

    lines += ["", "## 4. 估算口径与限制", ""]
    if rep["notes"]:
        lines += [f"- {n}" for n in rep["notes"]]
    else:
        lines.append("- 全部系数可估：按 SoC/VP 每 run 比例（array、dma）与每 run 差值（run_fixed）推算。")
    lines += [
        "- SoC 侧取结果区 perf 计数器：cycles=[0], array_busy=[1], runs=[2], "
        "dma_busy=[14], cpu=[56]（见 GPCP_RTL/sw/soc/bench/wlbench_bm.c）。",
        "- 缺少的量一律标 NA；脚本不臆造数值，也不改写 `vp/include/gpcp_vp.h`。",
        "",
    ]
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="VP 时序模型校准报告（只读 VP 账本 + SoC dump，输出建议）。")
    parser.add_argument("--vp-cycles", required=True, type=Path,
                        help="VP 周期账本（vp_cycles.txt）")
    parser.add_argument("--soc-dump", type=Path, default=None,
                        help="SoC Verilator dump（结果区，或 0x81E80000 的 profile dump）")
    parser.add_argument("--out-dir", type=Path, default=None,
                        help="输出目录（默认与 --vp-cycles 同目录）")
    parser.add_argument("--timing-header", type=Path, default=None,
                        help="读取当前系数的头文件（默认 vp/include/gpcp_vp.h）")
    args = parser.parse_args(argv)

    vp_path = args.vp_cycles
    if not vp_path.is_file():
        print(f"calib_vp_model: 找不到 VP 账本 {vp_path}", file=sys.stderr)
        return 2
    soc_path = args.soc_dump
    if soc_path is not None and not soc_path.is_file():
        print(f"calib_vp_model: 找不到 SoC dump {soc_path}", file=sys.stderr)
        return 2

    root = Path(__file__).resolve().parent.parent.parent
    header = args.timing_header or (root / "vp" / "include" / "gpcp_vp.h")
    out_dir = args.out_dir or vp_path.parent
    out_dir.mkdir(parents=True, exist_ok=True)

    vp = load_vp_ledger(vp_path)
    soc = load_soc_dump(soc_path) if soc_path is not None else None
    cur, header_used = load_current_timing(header)
    suggested, notes = suggest_coefficients(cur, vp, soc if soc is not None else _empty_soc())
    if soc is None:
        notes.append("未提供 --soc-dump：只给 VP 侧数据，SoC 列与建议值均为 NA")

    rep = build_report(vp_path, soc_path, cur, header_used, vp, soc, suggested, notes)

    json_path = out_dir / "calib_vp.json"
    md_path = out_dir / "calib_vp.md"
    json_path.write_text(json.dumps(rep, indent=2, ensure_ascii=False) + "\n",
                         encoding="utf-8")
    md_path.write_text(render_markdown(rep), encoding="utf-8")
    print(f"[calib_vp_model] VP cycles={fmt_int(vp.get('cycles'))} "
          f"runs={fmt_int(vp.get('runs'))}")
    print(f"[calib_vp_model] SoC cycles={fmt_int(soc and soc['cycles'])} "
          f"runs={fmt_int(soc and soc['runs'])}")
    print(f"[calib_vp_model] 输出 {json_path} / {md_path}")
    return 0


def _empty_soc() -> dict:
    return {
        "result_present": False, "slots": None, "cycles": None, "array_busy": None,
        "dma_busy": None, "cpu_cycles": None, "runs": None, "array_per_run": None,
        "dma_per_run": None, "sim_cycles": None, "profile": None,
    }


if __name__ == "__main__":
    raise SystemExit(main())