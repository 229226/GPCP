#!/usr/bin/env python3
"""从归档门禁 dump + 输入清单生成进度面板 §1 表格（JSON + markdown 自动块）。

用法（仓库根执行）：
    python3 tools/panel_collect.py --json docs/reports/data/C15-panel.json \\
        --md docs/reports/data/C15-panel-tables.md
    python3 tools/panel_collect.py --update docs/PROGRESS-PANEL.md
    python3 tools/panel_collect.py --check  docs/PROGRESS-PANEL.md

输入清单默认 `docs/reports/data/C15-panel-inputs.json`（schema C-PANEL-IN@1）：
    chains.<id> = {label, sub, dump, format: nr|lte|wifi,
                   cpu_sim, cpu_actual, deduct_sim, deduct_cpu,
                   cpu_sim_note, cpu_actual_note, dma_internal_busy, provenance}

口径：
    实测拍数：NR = dump meta `cycles`；LTE = 结果字[2]；WiFi = t_hw = w[9]+w[10]+w[12]
    利用率  ：cgra_util_report.compute(perf, chain_cycles=该口径拍数)（整链归一化）
    实际运行：净拍数 = 门禁拍数 − prof 实测剔除段（deduct_sim）；分子不变（剔除段无事务）
    加速比  ：含仿真 = cpu_sim / cycles；实际运行 = cpu_actual / net_cycles
    内部 DMA：分子来自清单（0x5100_1020 只读累计，prof 实测），分母 = 该口径净拍数

面板自动块用三对标记圈定（每对之间由 --update 重写，--check 逐字比对）：
    <!-- PANEL-AUTO:TABLE-A:BEGIN --> ... <!-- PANEL-AUTO:TABLE-A:END -->
    <!-- PANEL-AUTO:TABLE-B:BEGIN --> ... <!-- PANEL-AUTO:TABLE-B:END -->
    <!-- PANEL-AUTO:TABLE-B2:BEGIN --> ... <!-- PANEL-AUTO:TABLE-B2:END -->
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "GPCP_RTL" / "tools" / "checks"))
from cgra_util_report import compute  # noqa: E402
import panel_prof  # noqa: E402

DEFAULT_SOURCES = ROOT / "docs" / "reports" / "data" / "C15-panel-sources.json"
DEFAULT_MANIFEST = ROOT / "docs" / "reports" / "data" / "C15-panel-inputs.json"
CHAIN_ORDER = ("nr", "lte", "wifi")


def parse_dump(path: Path):
    meta: dict[str, int | str] = {}
    words: dict[int, int] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        t = line.split()
        if len(t) >= 3 and t[0] == "word":
            words[int(t[1])] = int(t[2], 16)
        elif len(t) >= 2 and t[0] in ("cycles", "timeout"):
            meta[t[0]] = int(t[1])
        elif len(t) >= 2 and t[0] == "exit_code":
            meta[t[0]] = int(t[1], 16)
    if not words:
        return meta, []
    w32: list[int] = []
    for i in range(max(words) + 1):
        v = words.get(i, 0)
        w32.append(v & 0xFFFFFFFF)
        w32.append((v >> 32) & 0xFFFFFFFF)
    return meta, w32


def load_chain(cid: str, c: dict) -> dict:
    fmt = c["format"]
    meta, w = parse_dump(ROOT / c["dump"])
    checks: list[str] = []
    ok = True

    def need(cond: bool, msg: str) -> None:
        nonlocal ok
        if not cond:
            ok = False
            checks.append(f"FAIL: {msg}")

    need(meta.get("exit_code") == 0x600D, f"exit_code={meta.get('exit_code')}")
    need(meta.get("timeout") == 0, f"timeout={meta.get('timeout')}")
    cycles = 0
    perf: list[int] = []
    if fmt == "nr":
        need(len(w) > 383, f"dump words={len(w)} < 384 (需 --nwords 192)")
        if len(w) > 383:
            need(w[309] == 0x574C4243, f"marker=0x{w[309]:x}")
            need(w[312] == 0x600D, f"magic=0x{w[312]:x}")
            cycles = int(meta.get("cycles", 0))
            perf = w[313:378] + [w[383]]
    elif fmt == "lte":
        need(len(w) >= 130, f"dump words={len(w)} < 130 (需 --nwords 65)")
        if len(w) >= 130:
            need(w[0] == 1, f"crc_ok={w[0]}")
            need(w[1] == 1, f"tb_ok={w[1]}")
            need(w[3] == 0, f"stub_err={w[3]}")
            need(w[4] == 0x600D, f"magic=0x{w[4]:x}")
            cycles = w[2]
            perf = w[64:130]
    elif fmt == "wifi":
        need(len(w) >= 130, f"dump words={len(w)} < 130 (需 --nwords 65)")
        if len(w) >= 130:
            (sig_ok, data_ok_cpu, data_ok_hw, data_diffs, cw_diffs,
             it_ref, it_hw, syn_ref, syn_hw, t_chain, t_vit, t_cpu_ldpc,
             t_hw_ldpc, t_pre, stub_err, magic) = w[:16]
            need(magic == 0x600D, f"magic=0x{magic:x}")
            need(stub_err == 0, f"stub_err={stub_err}")
            need(sig_ok == 1, f"sig_ok={sig_ok}")
            need(data_ok_cpu == 1, f"data_ok_cpu={data_ok_cpu}")
            need(data_ok_hw == 1, f"data_ok_hw={data_ok_hw}")
            need(syn_ref == 0, f"syn_ref={syn_ref}")
            need(syn_hw == 1, f"syn_hw={syn_hw}")
            need(data_diffs == 0, f"data_diffs={data_diffs}")
            need(cw_diffs == 0, f"cw_diffs={cw_diffs}")
            need(it_hw >= 1, f"it_hw={it_hw}")
            need(len(w) > 16 and w[16] == 234, f"h_nz={w[16] if len(w) > 16 else '?'}")
            need(len(w) > 18 and w[18] == 0, f"sig_cpu_diff={w[18] if len(w) > 18 else '?'}")
            cycles = t_chain + t_vit + t_hw_ldpc
            perf = w[64:130]
    else:
        ok = False
        checks.append(f"FAIL: unknown format {fmt}")

    if len(perf) < 66:
        ok = False
        checks.append("FAIL: perf counters < 66")
        perf = (perf + [0] * 66)[:66]
    deduct = int(c.get("deduct_sim", 0))
    net = cycles - deduct
    if net <= 0:
        ok = False
        checks.append(f"FAIL: net_cycles={net}")
    return {
        "id": cid,
        "label": c["label"],
        "sub": c.get("sub", ""),
        "format": fmt,
        "dump": c["dump"],
        "valid": ok,
        "checks": checks or ["OK"],
        "cycles": cycles,
        "deduct_sim": deduct,
        "net_cycles": net,
        "cpu_sim": int(c["cpu_sim"]),
        "cpu_actual": int(c["cpu_actual"]),
        "deduct_cpu": int(c.get("deduct_cpu", 0)),
        "cpu_sim_note": c.get("cpu_sim_note", ""),
        "cpu_actual_note": c.get("cpu_actual_note", ""),
        "counters": {
            "array_busy": perf[1],
            "inst_issued": perf[3],
            "inst_nop": perf[4],
            "dma_beats": perf[15],
            "agu_busy": perf[64],
            "bus_busy": perf[65],
            "perf_cycles": perf[0],
        },
        "util": {
            "sim": _util(perf, cycles),
            "actual": _util(perf, net),
        },
        "dma_internal_busy": c.get("dma_internal_busy"),
        "dma_internal_pct": {
            "sim": (100.0 * c["dma_internal_busy"] / cycles) if (c.get("dma_internal_busy") is not None and cycles) else None,
            "actual": (100.0 * c["dma_internal_busy"] / net) if (c.get("dma_internal_busy") is not None and net) else None,
        },
        "provenance": c.get("provenance", ""),
    }


def _util(perf: list[int], denom: int) -> dict:
    u = compute(perf, chain_cycles=denom)
    return {
        "cgra_pct": 100.0 * u["u_time_chain"],
        "cgra_run_pct": 100.0 * u["u_slot"],
        "agu_pct": 100.0 * u["agu_busy_chain"],
        "bw_pct": 100.0 * u["bw_pct_chain"],
        "bus_pct": 100.0 * u["bus_busy_chain"],
    }


def fmt_pct(x: float | None) -> str:
    return "未采集" if x is None else f"{x:.2f}%"


def chain_name(c: dict) -> str:
    return f"{c['label']}（{c['sub']}）" if c.get("sub") else c["label"]


def render_table_a(chains: dict) -> str:
    lines = [
        "| 整链 | 口径 | 实测拍数 | CPU 基线 | 加速比 | 本轮 Δ |",
        "|---|---|---:|---:|---:|---:|",
    ]
    for cid in CHAIN_ORDER:
        c = chains[cid]
        name = chain_name(c)
        cpu_sim = f"**{c['cpu_sim']:,}**"
        if c["cpu_sim_note"]:
            cpu_sim += f"（{c['cpu_sim_note']}）"
        sp_sim = c["cpu_sim"] / c["cycles"] if c["cycles"] else 0.0
        lines.append(
            f"| {name} | 含仿真（DDR-M） | **{c['cycles']:,}** | {cpu_sim} | "
            f"**{sp_sim:.2f}×** | — |")
        d = c["deduct_sim"]
        net_cell = f"**{c['net_cycles']:,}**"
        if d:
            net_cell += f"（剔除 {d:,}）"
        else:
            net_cell += "（剔除 0）"
        cpu_act = f"**{c['cpu_actual']:,}**"
        if c["cpu_actual_note"]:
            cpu_act += f"（{c['cpu_actual_note']}）"
        sp_act = c["cpu_actual"] / c["net_cycles"] if c["net_cycles"] else 0.0
        # 实际运行口径加速比 = cpu_actual / net_cycles
        lines.append(
            f"| {c['label']} | 实际运行（DDR-M） | {net_cell} | {cpu_act} | "
            f"**{sp_act:.2f}×** | — |")
    return "\n".join(lines)


def render_table_b(chains: dict) -> str:
    lines = [
        "| 整链 | 口径 | CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 | 总线事务占用率 |",
        "|---|---|---:|---:|---:|---:|---:|",
    ]
    for cid in CHAIN_ORDER:
        c = chains[cid]
        for key, label in (("sim", "含仿真（DDR-M）"), ("actual", "实际运行（DDR-M）")):
            u = c["util"][key]
            lines.append(
                f"| {c['label']} | {label} | {fmt_pct(u['cgra_pct'])} | "
                f"{fmt_pct(u['cgra_run_pct'])} | {fmt_pct(u['agu_pct'])} | "
                f"{fmt_pct(u['bw_pct'])} | {fmt_pct(u['bus_pct'])} |")
    return "\n".join(lines)


def render_table_b2(chains: dict) -> str:
    lines = [
        "| 整链 | 口径 | 内部 DMA 占用率 | 分子（忙拍，0x5100_1020） | 分母（拍数） |",
        "|---|---|---:|---:|---:|",
    ]
    for cid in CHAIN_ORDER:
        c = chains[cid]
        busy = c["dma_internal_busy"]
        if c["deduct_sim"] == 0:
            if busy is None:
                lines.append(
                    f"| {c['label']} | 含仿真/实际运行（DDR-M） | 未采集 | 未采集 | {c['cycles']:,} |")
            else:
                pct = fmt_pct(c["dma_internal_pct"]["sim"])
                busy_txt = f"{busy:,}" if busy else "0（未使用 scratch DMA）"
                lines.append(
                    f"| {c['label']} | 含仿真/实际运行（DDR-M） | {pct} | {busy_txt} | {c['cycles']:,} |")
            continue
        for key, label, den in (("sim", "含仿真（DDR-M）", c["cycles"]),
                                ("actual", "实际运行（DDR-M）", c["net_cycles"])):
            if busy is None:
                lines.append(f"| {c['label']} | {label} | 未采集 | 未采集 | {den:,} |")
            else:
                lines.append(
                    f"| {c['label']} | {label} | {fmt_pct(c['dma_internal_pct'][key])} | "
                    f"{busy:,} | {den:,} |")
    return "\n".join(lines)


BLOCKS = (
    ("TABLE-A", lambda c, x: render_table_a(c)),
    ("TABLE-B", lambda c, x: render_table_b(c)),
    ("TABLE-B2", lambda c, x: render_table_b2(c)),
    ("SEC0-STATE", lambda c, x: panel_prof.render_sec0_state(c, x["sources"], x["prof"])),
    ("SEC2-TOP-SIM", lambda c, x: panel_prof.render_top_sim(c, x["sources"], x["prof"])),
    ("SEC2-TOP-ACTUAL", lambda c, x: panel_prof.render_top_actual(c, x["sources"], x["prof"])),
    ("SEC2-WIN-UTIL", lambda c, x: panel_prof.render_win_util(c, x["sources"], x["prof"])),
    ("SEC3-COMPILER", lambda c, x: panel_prof.render_compiler_line(c, x["sources"], x["prof"])),
)


def begin_marker(bid: str) -> str:
    return f"<!-- PANEL-AUTO:{bid}:BEGIN -->"


def end_marker(bid: str) -> str:
    return f"<!-- PANEL-AUTO:{bid}:END -->"


def block_text(bid: str, renderer, chains: dict, ctx: dict) -> str:
    return f"{begin_marker(bid)}\n{renderer(chains, ctx)}\n{end_marker(bid)}"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--sources", default=str(DEFAULT_SOURCES),
                    help="C-PANEL-SRC@1 原始证据源清单（自动解析 CPU 基线/剔除段/prof/账本）")
    ap.add_argument("--manifest", default=str(DEFAULT_MANIFEST),
                    help="保留兼容：直接读已解析 C-PANEL-IN@1 清单（默认仍从 --sources 自动解析）")
    ap.add_argument("--resolve", default="", help="把自动解析出的 C-PANEL-IN@1 清单写到该文件")
    ap.add_argument("--json", default="", help="写结构化 JSON 到该文件")
    ap.add_argument("--md", default="", help="写表格片段到该文件")
    ap.add_argument("--update", default="", help="重写面板文件中的 PANEL-AUTO 块")
    ap.add_argument("--check", default="", help="校验面板文件的 PANEL-AUTO 块与重算结果一致")
    args = ap.parse_args()

    # 默认从原始证据源自动解析输入清单，消除手工常量
    if Path(args.sources).is_file():
        sources = panel_prof.load_sources(args.sources)
        manifest = panel_prof.resolve_sources(args.sources)
        ctx = {"sources": sources, "prof": panel_prof.collect_ctx(sources)}
    else:
        sources = {}
        manifest = json.loads(Path(args.manifest).read_text(encoding="utf-8"))
        ctx = {"sources": {}, "prof": {}}
    if manifest.get("schema") != "C-PANEL-IN@1":
        print(f"panel_collect: unsupported manifest schema {manifest.get('schema')}", file=sys.stderr)
        return 1
    if args.resolve:
        Path(args.resolve).write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n")
        print(f"panel_collect: resolved inputs -> {args.resolve}", file=sys.stderr)

    chains = {}
    bad = False
    for cid in CHAIN_ORDER:
        c = manifest["chains"][cid]
        chains[cid] = load_chain(cid, c)
        if not chains[cid]["valid"]:
            bad = True
            print(f"[FAIL] {cid}: " + "; ".join(chains[cid]["checks"]), file=sys.stderr)
    if bad:
        print("panel_collect: dump 校验失败，拒绝生成面板数据", file=sys.stderr)
        return 2

    if args.json:
        payload = {
            "schema": "C-PANEL@1",
            "round": manifest.get("round", ""),
            "sources": args.sources,
            "manifest": args.resolve or args.manifest,
            "note": manifest.get("note", ""),
            "compiler_metrics": ctx["prof"].get("compiler", {}),
            "chains": chains,
        }
        Path(args.json).write_text(json.dumps(payload, ensure_ascii=False, indent=2) + "\n")
        print(f"panel_collect: json -> {args.json}", file=sys.stderr)

    if args.md:
        parts = []
        for bid, renderer in BLOCKS:
            parts.append(block_text(bid, renderer, chains, ctx))
        Path(args.md).write_text("\n\n".join(parts) + "\n")
        print(f"panel_collect: md -> {args.md}", file=sys.stderr)

    if args.update:
        p = Path(args.update)
        text = p.read_text(encoding="utf-8")
        for bid, renderer in BLOCKS:
            new_block = block_text(bid, renderer, chains, ctx)
            b, e = begin_marker(bid), end_marker(bid)
            i = text.find(b)
            j = text.find(e)
            if i < 0 or j < 0 or j < i:
                print(f"panel_collect: markers {bid} not found in {args.update}", file=sys.stderr)
                return 1
            text = text[:i] + new_block + text[j + len(e):]
        p.write_text(text, encoding="utf-8")
        print(f"panel_collect: updated {args.update}", file=sys.stderr)

    if args.check:
        p = Path(args.check)
        text = p.read_text(encoding="utf-8")
        errors = 0
        for bid, renderer in BLOCKS:
            new_block = block_text(bid, renderer, chains, ctx)
            b, e = begin_marker(bid), end_marker(bid)
            i = text.find(b)
            j = text.find(e)
            if i < 0 or j < 0 or j < i:
                print(f"[FAIL] {args.check}: PANEL-AUTO block {bid} missing", file=sys.stderr)
                errors += 1
                continue
            cur = text[i:j + len(e)]
            if cur != new_block:
                errors += 1
                print(f"[FAIL] {args.check}: PANEL-AUTO block {bid} is stale "
                      f"(重新运行 --update 生成)", file=sys.stderr)
                cur_lines = cur.splitlines()
                new_lines = new_block.splitlines()
                for k in range(max(len(cur_lines), len(new_lines))):
                    a = cur_lines[k] if k < len(cur_lines) else "<EOF>"
                    c2 = new_lines[k] if k < len(new_lines) else "<EOF>"
                    if a != c2:
                        print(f"  line {k+1}:\n    panel: {a}\n    auto : {c2}", file=sys.stderr)
                        break
        if errors:
            return 1
        print(f"panel_collect: {args.check} PANEL-AUTO blocks OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
