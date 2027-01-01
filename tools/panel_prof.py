#!/usr/bin/env python3
"""面板 §0/§2/§3 自动采集与表格渲染（供 tools/panel_collect.py 调用）。

所有数据从 `C-PANEL-SRC@1` 清单指向的已归档 dump / 账本自动计算：
  - CPU 基线：NR samebin CPU dump；LTE/WiFi 同源码 CPU-only dump
  - 双口径剔除段：NR prof win / cpumode dump 的 9 项实测和；LTE stage prof
    `lte_received + lte_channel`；WiFi 0
  - 内部 DMA 忙拍：NR prof dump 32-bit RESULT_BASE[620]
  - §2 算子级 Top3 与窗口硬件利用率：NR prof dump 分段/窗口计数器，LTE stage/win prof，
    WiFi 4 档 WIN_PROF（0=FFT256+前端 / 1=Viterbi / 2=tiled LDPC / 3=est+eq+demap）
  - §3 编译器能力：held-out JSON、emit manifest.json、覆盖矩阵、技术债、编译器账本
所有数值均由归档 dump 计算，无手工常量。
"""
from __future__ import annotations

import json
import re
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CHAIN_ORDER = ("nr", "lte", "wifi")


def parse_u64(path: str | Path) -> dict[int, int]:
    p = Path(path)
    if not p.is_absolute():
        p = ROOT / p
    out: dict[int, int] = {}
    for line in p.read_text(encoding="utf-8").splitlines():
        t = line.split()
        if len(t) >= 3 and t[0] == "word":
            out[int(t[1])] = int(t[2], 16)
    return out


def parse_cycles(path: str | Path) -> int:
    p = Path(path)
    if not p.is_absolute():
        p = ROOT / p
    for line in p.read_text(encoding="utf-8").splitlines():
        t = line.split()
        if len(t) >= 2 and t[0] == "cycles":
            return int(t[1])
    raise ValueError(f"no cycles line in {p}")


def w32(u: dict[int, int], idx: int) -> int:
    d = u.get(idx // 2, 0)
    return (d >> (32 * (idx % 2))) & 0xFFFFFFFF


def nr_deduct(u: dict[int, int]) -> int:
    """NR 剔除段 = init + pack + [1] + [3] + mac0 + mac1 + rx5[6] + rx6[7] + ph_conv_channel。
    pr[] 位于 64-bit dump word 192 起；ph_conv_channel = RESULT_BASE[572]（32-bit）。
    """
    pr = lambda k: u.get(192 + k, 0)
    prof = [pr(3 + i) for i in range(12)]
    mac = [pr(35 + i) for i in range(9)]
    rx5 = [pr(44 + i) for i in range(8)]
    rx6 = [pr(52 + i) for i in range(8)]
    conv = w32(u, 572)
    return (pr(0) + pr(2) + prof[1] + prof[3] + mac[0] + mac[1]
            + rx5[6] + rx6[7] + conv)


def resolve_sources(sources_path: str | Path) -> dict:
    """从 C-PANEL-SRC@1 清单生成 C-PANEL-IN@1 清单（无手工常量）。"""
    p = Path(sources_path)
    if not p.is_absolute():
        p = ROOT / p
    src = json.loads(p.read_text(encoding="utf-8"))
    assert src.get("schema") == "C-PANEL-SRC@1", src.get("schema")
    out = {
        "schema": "C-PANEL-IN@1",
        "round": src.get("round", ""),
        "note": "由 tools/panel_prof.py 从 C-PANEL-SRC@1 原始 dump 自动解析（无手工常量）",
        "sources": str(sources_path),
        "chains": {},
    }
    for cid in CHAIN_ORDER:
        s = src["chains"][cid]
        c = {"label": s["label"], "sub": s.get("sub", ""),
             "dump": s["gate"], "format": s["format"]}
        if cid == "nr":
            cpu_sim = parse_cycles(s["cpu_samebin"])
            d_sim = nr_deduct(parse_u64(s["prof_win"]))
            d_cpu = nr_deduct(parse_u64(s["prof_cpumode"]))
            busy = w32(parse_u64(s["prof_dma"]), 620)
            c.update(cpu_sim=cpu_sim, cpu_actual=cpu_sim - d_cpu,
                     deduct_sim=d_sim, deduct_cpu=d_cpu, dma_internal_busy=busy,
                     cpu_sim_note="samebin",
                     cpu_actual_note=f"CPU 模式剔除 {d_cpu:,}",
                     provenance=(f"CPU 基线 {s['cpu_samebin']}；剔除段 {s['prof_win']} / "
                                 f"{s['prof_cpumode']}（9 项 prof 实测和）；"
                                 f"内部 DMA 忙拍 {s['prof_dma']} RESULT_BASE[620]"))
        elif cid == "lte":
            cpu = parse_cycles(s["cpu_only"])
            st = parse_u64(s["stage_prof"])
            d_sim = w32(st, 17) + w32(st, 24)  # lte_received + lte_channel
            c.update(cpu_sim=cpu, cpu_actual=cpu,
                     deduct_sim=d_sim, deduct_cpu=0, dma_internal_busy=0,
                     cpu_sim_note="同源码 CPU-only，DDR-M", cpu_actual_note="",
                     provenance=(f"CPU 基线 {s['cpu_only']}；剔除段 {s['stage_prof']} "
                                 f"lte_received+w[17] + lte_channel=w[24] = {d_sim}"))
        else:
            cpu = parse_cycles(s["cpu_only"])
            wins = "; ".join(f"WIN_PROF={k}:{v}" for k, v in sorted(s["win_prof"].items()))
            c.update(cpu_sim=cpu, cpu_actual=cpu,
                     deduct_sim=0, deduct_cpu=0, dma_internal_busy=0,
                     cpu_sim_note="同源码 CPU-only，DDR-M", cpu_actual_note="",
                     provenance=f"CPU 基线 {s['cpu_only']}；剔除 0；未接内部 DMA；{wins}")
        out["chains"][cid] = c
    return out


def load_sources(sources_path: str | Path) -> dict:
    p = Path(sources_path)
    if not p.is_absolute():
        p = ROOT / p
    return json.loads(p.read_text(encoding="utf-8"))


def _pct(n: float, d: float) -> str:
    return f"{100.0 * n / d:.2f}%" if d else "未采集"


def _cell(name: str, cyc: int, den: int, tag: str = "", note: str = "") -> str:
    extra = " ".join(x for x in (tag, note) if x)
    return f"`{name}` {cyc:,} / {_pct(cyc, den)}" + (f"（{extra}）" if extra else "")


def render_sec0_state(chains: dict, src: dict, ctx: dict) -> str:
    ranked = sorted(CHAIN_ORDER, key=lambda cid: chains[cid]["util"]["actual"]["cgra_pct"])
    parts = [f"{chains[cid]['label']} {chains[cid]['util']['actual']['cgra_pct']:.2f}%" for cid in ranked]
    lte = chains["lte"]
    return ("- 按规则选链：**" + " < ".join(parts) +
            "**（实际运行 CGRA 利用率，`tools/panel_collect.py` 从门禁 dump 自动计算；"
            f"LTE 阵列忙 {lte['counters']['array_busy']:,}/净拍 {lte['net_cycles']:,}；"
            "窗口 prof 快照见 §2 自动块）。")


def _nr_top(chains: dict, u: dict, actual: bool) -> list[str]:
    pr = lambda k: u.get(192 + k, 0)
    prof = [pr(3 + i) for i in range(12)]
    rx6 = [pr(52 + i) for i in range(8)]
    bb = lambda i: w32(u, i)
    den = chains["nr"]["net_cycles"] if actual else chains["nr"]["cycles"]
    if actual:
        return [
            _cell("TX FFT64", bb(576), den, "✓"),
            _cell("RX FFT64", prof[9], den, "✓"),
            _cell("LDPC 译码", bb(582), den, "✓"),
            "第 4 " + _cell("RM 合并", rx6[2], den, "✓"),
        ]
    return [
        _cell("[2] TX IFFT+CP+信道卷积", prof[2], den,
              "", f"含 ph_conv_channel {bb(572):,} ✗仿真"),
        _cell("[6] 解扰+RM+LDPC+CRC", prof[6], den,
              "", f"拆：LDPC 译码 {bb(582):,} / RM 合并 {rx6[2]:,} / 解扰 {rx6[0]:,} / CRC24B {rx6[4]:,}"),
        _cell("[3] RX 噪声+写 grid", prof[3], den, "✗仿真"),
    ]


def _lte_top(chains: dict, u: dict, actual: bool) -> list[str]:
    den = chains["lte"]["net_cycles"] if actual else chains["lte"]["cycles"]
    return [
        _cell("Turbo 译码", w32(u, 29), den, "✓"),
        _cell("ofdm_modulate（FFT4096×2）", w32(u, 23), den, "✓"),
        _cell("ofdm_demodulate（FFT4096×2）", w32(u, 25), den, "✓"),
        "第 4 " + _cell("map_to_grid", w32(u, 22), den, "✓"),
    ]


WIFI_WIN_NAME = {0: "FFT256+前端", 1: "Viterbi",
                 2: "tiled LDPC", 3: "est+eq+demap"}


def _wifi_top(chains: dict, src: dict, ctx: dict, actual: bool) -> list[str]:
    """按 C16 重采的 4 档 WIN_PROF 窗口拍数降序取 Top3。"""
    den = chains["wifi"]["net_cycles"] if actual else chains["wifi"]["cycles"]
    wins = ctx["wifi_wins"]
    ranked = sorted(wins.items(), key=lambda kv: w32(kv[1], 64), reverse=True)
    return [_cell(WIFI_WIN_NAME[k], w32(w, 64), den,
                  "✓" if k != 3 else "✗CPU", "C16 重采")
            for k, w in ranked[:3]]


def _render_top(chains: dict, src: dict, ctx: dict, actual: bool) -> str:
    nr = _nr_top(chains, ctx["nr_prof_win"], actual)
    lte = _lte_top(chains, ctx["lte_stage"], actual)
    wifi = _wifi_top(chains, src, ctx, actual)
    den = {"NR": chains["nr"]["net_cycles"] if actual else chains["nr"]["cycles"],
           "LTE": chains["lte"]["net_cycles"] if actual else chains["lte"]["cycles"],
           "WiFi": chains["wifi"]["net_cycles"] if actual else chains["wifi"]["cycles"]}
    lines = ["| 链 | #1 | #2 | #3 |", "|---|---|---|---|"]
    for cid, label in (("nr", "NR"), ("lte", "LTE"), ("wifi", "WiFi")):
        cells = {"nr": nr, "lte": lte, "wifi": wifi}[cid]
        lines.append(f"| {label}（{den[label]:,}） | " + " | ".join(cells[:3]) + " |")
        if len(cells) > 3:
            lines.append(f"| {label} 第4 | {cells[3].replace('第 4 ', '', 1)} | | |")
    return "\n".join(lines)


def render_top_sim(chains: dict, src: dict, ctx: dict) -> str:
    return _render_top(chains, src, ctx, False)


def render_top_actual(chains: dict, src: dict, ctx: dict) -> str:
    return _render_top(chains, src, ctx, True)


def _win_row(label: str, cyc: int, arr: int, iss: int, nop: int,
             beats: int, agu: int, bus: int) -> str:
    run = f"{100.0 * (iss - nop) / iss:.1f}%" if iss else "未采集"
    return (f"| {label} | {cyc:,} | {_pct(arr, cyc)} | {run} | "
            f"{_pct(agu, cyc)} | {_pct(beats, cyc)} | {_pct(bus, cyc)} |")


def render_win_util(chains: dict, src: dict, ctx: dict) -> str:
    lines = [
        "| 最大可优化点 | 窗口拍数 | CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 | 总线事务占用率 |",
        "|---|---:|---:|---:|---:|---:|---:|",
    ]
    # NR：C10 后重采窗口，基址 576/564/582，bus_busy 第 7 项在 605/604/606
    u = ctx["nr_prof_actual"]
    for name, base, bidx in (("NR 实际-TX FFT64（C10 后重采）", 576, 605),
                             ("NR 实际-RX FFT64（C10 后重采）", 564, 604),
                             ("NR 实际-LDPC 译码（C10 后重采）", 582, 606)):
        lines.append(_win_row(name, w32(u, base), w32(u, base + 1), w32(u, base + 2),
                              w32(u, base + 3), w32(u, base + 4), w32(u, base + 5),
                              w32(u, bidx)))
    # LTE：C7 WIN_PROF 窗口（65-counter @ [64..129]）
    for name, key in (("LTE 实际-ofdm_modulate（FFT4096×2）", "ofdm_mod"),
                      ("LTE 实际-ofdm_demodulate（FFT4096×2）", "ofdm_demod")):
        path = src["chains"]["lte"]["win_prof"].get(key)
        if not path:
            continue
        w = ctx["lte_wins"][key]
        wc = lambda i: w32(w, i)
        lines.append(_win_row(name, wc(64), wc(65), wc(67), wc(68), wc(79), wc(128), wc(129)))
    lines.append("| LTE 实际-Turbo 译码（decode 窗口，C13a 后未重采） | 未采集 | 未采集 | 未采集 | 未采集 | 未采集 | 未采集 |")
    for k in (0, 1, 2, 3):
        path = src["chains"]["wifi"]["win_prof"].get(str(k))
        if not path:
            lines.append(f"| WiFi 实际-{WIFI_WIN_NAME[k]}（C16 重采） | 未采集 | 未采集 | 未采集 | 未采集 | 未采集 | 未采集 |")
            continue
        w = ctx["wifi_wins"][k]
        wc = lambda i: w32(w, i)
        lines.append(_win_row(f"WiFi 实际-{WIFI_WIN_NAME[k]}（C16 重采）",
                              wc(64), wc(65), wc(67), wc(68), wc(79), wc(128), wc(129)))
    return "\n".join(lines)


def render_compiler_line(chains: dict, src: dict, ctx: dict) -> str:
    m = ctx["compiler"]
    return (
        f"held-out {m['heldout_passed']}/{m['heldout_size']} = {m['heldout_rate']}；"
            f"tiled emit 核 **{m['emit_cores']}**；覆盖矩阵 {m['cov_ok']}✅/{m['cov_total']}；"
            f"技术债 open {m['td_open']}/closed {m['td_closed']}；"
            f"编译器账本 done {m['cb_done']}/其它 {m['cb_other']}（自动统计；核归属 🔧/✋/🏗/🧪）。")


def collect_ctx(sources: dict) -> dict:
    c = sources["chains"]
    s = sources["compiler"]
    lte_sp = parse_u64(c["lte"]["stage_prof"])
    lte_wins = {k: parse_u64(v) for k, v in c["lte"]["win_prof"].items()}
    wifi_wins = {int(k): parse_u64(v) for k, v in c["wifi"]["win_prof"].items()}
    if set(wifi_wins) != {0, 1, 2, 3}:
        raise ValueError("WiFi WIN_PROF 必须齐全 0..3（运行 tools/wifi_win_collect.py 重采）")
    held = json.loads((ROOT / s["heldout"]).read_text(encoding="utf-8"))
    emit = json.loads((ROOT / s["emit_manifest"]).read_text(encoding="utf-8"))
    cov = (ROOT / s["coverage_matrix"]).read_text(encoding="utf-8")
    td = json.loads((ROOT / s["techdebt"]).read_text(encoding="utf-8"))
    backlog = (ROOT / s["backlog"]).read_text(encoding="utf-8")
    cb_rows = [ln for ln in backlog.splitlines() if re.match(r"^\|\s*CB-\d+", ln)]
    statuses = Counter(x.get("status") for x in td["entries"])
    return {
        "nr_prof_win": parse_u64(c["nr"]["prof_win"]),
        "nr_prof_actual": parse_u64(c["nr"]["prof_actual"]),
        "lte_stage": lte_sp,
        "lte_wins": lte_wins,
        "wifi_wins": wifi_wins,
        "compiler": {
            "heldout_passed": held["passed"],
            "heldout_size": held["suite_size"],
            "heldout_rate": f"{held['compile_rate'] * 100:.1f}%",
            "emit_cores": len(emit),
            "cov_ok": cov.count('"status": "✅"'),
            "cov_total": len(re.findall(r'"status": "', cov)),
            "td_open": statuses.get("open", 0),
            "td_closed": statuses.get("closed", 0),
            "cb_done": sum(1 for ln in cb_rows if "**done" in ln),
            "cb_other": sum(1 for ln in cb_rows if "**done" not in ln),
        },
    }
