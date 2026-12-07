#!/usr/bin/env python3
"""wlbench 评分器：给定后端频率与逐时隙周期数，判定协议实时性并打分。

判定口径：
  budget_cycles = clock_hz * slot_ms / 1000
  on_time       = cycles[i] <= budget_cycles
  on_time_rate  = on_time / slots
  required_hz   = max(cycles) * 1000 / slot_ms      # 100% 按时所需最低频率
  score         = 100 * on_time_rate（正确性失败时直接 0）

输入：
  --cycles FILE   每行一个时隙的周期数；只有一个值时按 --slots 均摊
  --clock-hz F    可以是逗号分隔的多个频率
  --correct 1|0   可选；缺省表示只做时间判定
"""
import argparse
import json
import math
import re
import sys
import os

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, os.pardir, "testbench"))
import result_spec as S  # noqa: E402

C = S.C


def parse_words(path):
    """读 wlbench 结果字（index value），用于派生 bits / RE 等归一化分母。"""
    vals = {}
    if not path:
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


def parse_heavy(words):
    """按自描述布局解析重负载结果字（下标来自 contract.gen）。"""
    def c64(lo_name, hi_name):
        lo = words.get(C.HEAVY_LAYOUT[lo_name], 0)
        hi = words.get(C.HEAVY_LAYOUT[hi_name], 0)
        return lo | (hi << 32)

    HL = C.HEAVY_LAYOUT
    get = lambda name: words.get(HL[name], 0)
    h = {
        "magic": get("magic"), "version": get("version"),
        "length": get("length"), "field_count": get("field_count"),
        "fft_n": get("fft_n"), "fft_ops": get("fft_ops"),
        "fft_checksum": get("fft_checksum"),
        "ldpc_blocks": get("ldpc_blocks"), "ldpc_iters": c64("ldpc_iters_lo", "ldpc_iters_hi"),
        "ldpc_edges": c64("ldpc_edges_lo", "ldpc_edges_hi"),
        "ldpc_bits": c64("ldpc_bits_lo", "ldpc_bits_hi"),
        "ldpc_checksum": get("ldpc_checksum"),
        "ldpc_errors": get("ldpc_errors"), "ldpc_uncorrected": get("ldpc_uncorrected"),
        "mimo_nrx": get("mimo_nrx"), "mimo_ntx": get("mimo_ntx"),
        "mimo_trials": get("mimo_trials"), "mimo_ops": get("mimo_ops"),
        "mimo_checksum": get("mimo_checksum"),
        "mimo_errors": get("mimo_errors"), "mimo_syms": get("mimo_syms"),
        "schedule": get("schedule"),
        "ldpc_cycles": 0, "fft_cycles": 0, "mimo_cycles": 0,
    }
    h["total_cycles"] = 0
    h["ldpc_ber"] = (h["ldpc_errors"] / float(h["ldpc_bits"])
                     if h["ldpc_bits"] else None)
    h["mimo_ser"] = (h["mimo_errors"] / float(2 * h["mimo_syms"])
                     if h["mimo_syms"] else None)
    h["cycles_per_edge"] = None
    h["cycles_per_fft_op"] = None
    h["cycles_per_mimo_op"] = None
    return h


def report_heavy(h, clock_hz):
    """打印算子统计；周期由运行方测量，评分器不读取结果字里的周期占位。"""
    print("heavy: fft %d 点 %d ops · ldpc %d 块 %d edges · mimo %d trials %d ops" %
          (h["fft_n"], h["fft_ops"], h["ldpc_blocks"], h["ldpc_edges"],
           h["mimo_trials"], h["mimo_ops"]))
    print("       checksum fft=%08x ldpc=%08x mimo=%08x · ldpc BER %s · MIMO SER %s"
          % (h["fft_checksum"] or 0, h["ldpc_checksum"] or 0,
             h["mimo_checksum"] or 0,
             "-" if h["ldpc_ber"] is None else "%.4f" % h["ldpc_ber"],
             "-" if h["mimo_ser"] is None else "%.4f" % h["mimo_ser"]))
    if clock_hz:
        print("       @%.1f MHz: ops/s fft %.2f M · ldpc %.2f M · mimo %.2f M" %
              (clock_hz / 1e6, h["fft_ops"] * clock_hz / 1e6,
               h["ldpc_edges"] * clock_hz / 1e6, h["mimo_ops"] * clock_hz / 1e6))


def derive_workload(words):
    """从自描述结果字派生归一化分母：有效比特数与 PHY RE 数。"""
    L = C.LAYOUT

    def rd64(lo_name):
        lo, hi = L[lo_name], L[lo_name[:-3] + "_hi"]
        if lo not in words or hi not in words:
            return 0
        return words[lo] | (words[hi] << 32)

    bits = rd64("nr_dl_bits_lo") + rd64("nr_ul_bits_lo")
    links = words.get(L["phy_links"], 0)
    prb_milli = words.get(L["phy_prb_milli"], 0)
    re = links * (prb_milli / 1000.0) * 12.0 * 14.0
    return {"bits": bits, "re": re, "links": links,
            "phy_fft_ops": words.get(L["phy_fft_ops"], 0),
            "phy_ldpc_ops": words.get(L["phy_ldpc_ops"], 0),
            "phy_ldpc_iters": words.get(L["phy_ldpc_iters"], 0)}


def parse_cycles(path):
    vals = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            for tok in re.findall(r"-?\d+", line.replace(",", " ")):
                vals.append(int(tok))
    return vals


def parse_freqs(hz_arg, mhz_arg):
    out = []
    if hz_arg:
        for tok in hz_arg.replace(" ", ",").split(","):
            if tok:
                out.append(int(float(tok)))
    if mhz_arg:
        for tok in mhz_arg.replace(" ", ",").split(","):
            if tok:
                out.append(int(float(tok) * 1e6))
    return out


def read_correct(path, direct):
    if direct is not None:
        return bool(direct)
    if path:
        with open(path, encoding="utf-8") as f:
            data = json.load(f)
        return bool(data.get("correct"))
    return None


def pct_index(n, frac):
    if n <= 0:
        return 0
    idx = int(frac * (n - 1))
    if idx < 0:
        idx = 0
    if idx > n - 1:
        idx = n - 1
    return idx


def _derive_continuous(total_cycles, workload, pj_per_cycle):
    """连续性能指标：不依赖"是否按时"，因此低端/高端 DUT 都能区分。"""
    bits = workload.get("bits", 0) if workload else 0
    re = workload.get("re", 0.0) if workload else 0.0
    out = {
        "cycles_per_bit": None,
        "cycles_per_re": None,
        "energy_per_bit_pj": None,
    }
    if bits > 0:
        out["cycles_per_bit"] = total_cycles / float(bits)
        if pj_per_cycle is not None:
            out["energy_per_bit_pj"] = total_cycles * pj_per_cycle / float(bits)
    if re > 0.0:
        out["cycles_per_re"] = total_cycles / re
    return out


def evaluate(cycles, slots, clocks, slot_ms, correct, target,
             workload=None, pj_per_cycle=None):
    rows = []
    for clock in clocks:
        budget = int(clock * slot_ms / 1000.0 + 0.5)
        if budget < 1:
            budget = 1
        on_time = sum(1 for c in cycles if c <= budget)
        rate = on_time / slots
        mx = max(cycles)
        total = sum(cycles)
        mean = total / slots
        ordered = sorted(cycles)
        p95 = ordered[pct_index(slots, 0.95)]
        p99 = ordered[pct_index(slots, 0.99)]
        need_idx = min(slots - 1, max(0, int(math.ceil(target * slots)) - 1))
        req_target = ordered[need_idx]
        overrun = sum(max(0, c - budget) for c in cycles)
        headroom = (budget / mx) if mx > 0 else 0.0
        cont = _derive_continuous(total, workload, pj_per_cycle)

        # 正确性未知时不给分数：避免"不验证正确性就报满分"。
        if correct is False:
            score = 0.0
        elif correct is None:
            score = None
        else:
            score = round(100.0 * rate, 4)

        if correct is False:
            verdict = "FAIL"
        elif correct is None:
            verdict = "UNVERIFIED"
        elif rate >= target:
            verdict = "PASS"
        else:
            verdict = "LATE"

        rows.append({
            "clock_hz": clock,
            "clock_mhz": clock / 1e6,
            "budget_cycles": budget,
            "on_time_slots": on_time,
            "on_time_rate": rate,
            "total_cycles": total,
            "mean_cycles": mean,
            "p95_cycles": p95,
            "p99_cycles": p99,
            "worst_cycles": mx,
            "headroom": headroom,
            "worst_over_budget": (mx / budget) if budget > 0 else 0.0,
            "overrun_cycles": overrun,
            "wall_ms_total": total / clock * 1000.0,
            "required_clock_hz": int(math.ceil(mx * 1000.0 / slot_ms)),
            "required_clock_p95_hz": int(math.ceil(p95 * 1000.0 / slot_ms)),
            "required_clock_p99_hz": int(math.ceil(p99 * 1000.0 / slot_ms)),
            "required_clock_target_hz": int(math.ceil(req_target * 1000.0 / slot_ms)),
            "score": score,
            "verdict": verdict,
            **cont,
        })
    return rows


def main(argv=None):
    ap = argparse.ArgumentParser(prog="wlbench-score")
    ap.add_argument("--cycles", help="逐时隙周期数文件")
    ap.add_argument("--slots", type=int, help="时隙数；只有一个周期值时必填")
    ap.add_argument("--clock-hz", help="后端频率（Hz），逗号分隔可给多个")
    ap.add_argument("--clock-mhz", help="后端频率（MHz），逗号分隔可给多个")
    ap.add_argument("--slot-ms", type=float, default=1.0, help="每时隙预算（ms）")
    ap.add_argument("--target", type=float, default=1.0, help="目标按时率，默认 1.0")
    ap.add_argument("--correct", type=int, choices=[0, 1], help="正确性判定结果")
    ap.add_argument("--correct-json", help="testbench 输出的 JSON（取 correct 字段）")
    ap.add_argument("--result", help="wlbench 结果字（index value），用于派生 bits/RE")
    ap.add_argument("--bits", type=int, help="有效比特数（覆盖 --result 派生值）")
    ap.add_argument("--re", type=float, help="资源粒子数（覆盖 --result 派生值）")
    ap.add_argument("--energy-pj-per-cycle", type=float, default=None,
                    help="每周期能耗（pJ），给出后输出 energy/bit")
    ap.add_argument("--heavy", help="重负载自描述结果字（index value）")
    ap.add_argument("--json", help="把完整评分写到 JSON")
    a = ap.parse_args(argv)

    if a.slot_ms <= 0.0:
        raise SystemExit("--slot-ms 必须为正")
    if not (0.0 <= a.target <= 1.0):
        raise SystemExit("--target 必须在 [0,1]")
    if not a.cycles and not a.heavy:
        raise SystemExit("必须给 --cycles 或 --heavy")

    heavy = parse_heavy(parse_words(a.heavy)) if a.heavy else None
    if heavy:
        cls = parse_freqs(a.clock_hz, a.clock_mhz)
        report_heavy(heavy, cls[0] if cls else None)

    if not a.cycles:
        if a.json and heavy:
            with open(a.json, "w", encoding="utf-8") as f:
                json.dump({"schema": "wlbench-score/2",
                           "slots": a.slots,
                           "slot_ms": a.slot_ms,
                           "heavy": heavy}, f, indent=2,
                          ensure_ascii=False)
                f.write("\n")
        return 0

    clocks = parse_freqs(a.clock_hz, a.clock_mhz)
    if not clocks:
        raise SystemExit("给 --cycles 时必须给 --clock-hz 或 --clock-mhz")

    raw = parse_cycles(a.cycles)
    if not raw:
        raise SystemExit("周期文件为空")
    if any(c < 0 for c in raw):
        raise SystemExit("周期数不能为负")

    if a.slots:
        slots = a.slots
    else:
        if len(raw) == 1:
            raise SystemExit("只有一个周期值时必须给 --slots")
        slots = len(raw)
    if slots <= 0:
        raise SystemExit("--slots 必须为正")

    if len(raw) == 1:
        total = raw[0]
        cycles = [total // slots + (1 if i < total % slots else 0)
                  for i in range(slots)]
    else:
        if len(raw) < slots:
            raise SystemExit("周期数不足：%d < slots %d" % (len(raw), slots))
        cycles = raw[:slots]

    workload = derive_workload(parse_words(a.result))
    if a.bits is not None:
        workload["bits"] = a.bits
    if a.re is not None:
        workload["re"] = a.re

    correct = read_correct(a.correct_json, a.correct)
    rows = evaluate(cycles, slots, clocks, a.slot_ms, correct, a.target,
                    workload, a.energy_pj_per_cycle)

    print("wlbench score · %d slots · %.3f ms/slot · correct=%s · target=%.2f"
          % (slots, a.slot_ms, "unknown" if correct is None else str(correct),
             a.target))
    print("%10s %12s %8s %9s %10s %10s %10s %10s %10s %7s %8s %s" %
          ("clock_MHz", "budget_cyc", "on_time", "rate", "worst", "mean",
           "p95", "p99", "need_MHz", "headroom", "score", "verdict"))
    for r in rows:
        head = "-" if r["headroom"] == 0 else "%.2fx" % r["headroom"]
        score = "n/a" if r["score"] is None else "%.2f" % r["score"]
        print("%10.2f %12d %8d %8.2f%% %10d %10.1f %10d %10d %10.2f %7s %8s %s" %
              (r["clock_mhz"], r["budget_cycles"], r["on_time_slots"],
               r["on_time_rate"] * 100.0, r["worst_cycles"], r["mean_cycles"],
               r["p95_cycles"], r["p99_cycles"],
               r["required_clock_hz"] / 1e6, head, score, r["verdict"]))

    best = rows[0]
    print("required clock (100%% on-time): %.2f MHz   p95: %.2f MHz   p99: %.2f MHz" %
          (best["required_clock_hz"] / 1e6, best["required_clock_p95_hz"] / 1e6,
           best["required_clock_p99_hz"] / 1e6))
    if workload.get("bits"):
        print("continuous: cycles/bit = %.3f   cycles/RE = %.3f%s" %
              (best["cycles_per_bit"], best["cycles_per_re"],
               "" if best["energy_per_bit_pj"] is None else
               "   energy/bit = %.3f pJ" % best["energy_per_bit_pj"]))
    if correct is None:
        print("warning: 未提供正确性结论，score 记为 n/a（不再默认满分）")

    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump({
                "schema": "wlbench-score/2",
                "slots": slots,
                "slot_ms": a.slot_ms,
                "correct": correct,
                "target_on_time": a.target,
                "workload": workload,
                "heavy": heavy,
                "clocks": rows,
            }, f, indent=2, ensure_ascii=False)
            f.write("\n")
    return 0 if any(r["verdict"] == "PASS" for r in rows) else 1


if __name__ == "__main__":
    sys.exit(main())
