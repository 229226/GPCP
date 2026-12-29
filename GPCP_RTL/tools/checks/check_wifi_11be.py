#!/usr/bin/env python3
"""Check WiFi 11be (802.11be EHT SU 20MHz, MCS0) chain + tiled LDPC decode dump.

Result layout (32-bit words at 0x80070000, dump packs 64-bit words low/high):
  [0]  sig_ok       [1] data_ok_cpu   [2] data_ok_hw
  [3]  data_diffs   [4] cw_diffs
  [5]  it_ref       [6] it_hw
  [7]  syn_ref      [8] syn_hw
  [9]  t_chain      [10] t_vit   [11] t_cpu_ldpc   [12] t_hw_ldpc   [13] t_pre
  [14] stub_err     [15] 0x600D
  [16] h_nz         [17] llr_max     [18] sig_cpu_diff (tiled vs CPU 42 bits)
  [19..25] AGU 阶段快照（agu_busy 累计，P4.29）：entry / dmrs / fft256 /
            estimate / equalise / demap / viterbi 之后各一次（窗口 A）
  [26]    AGU LDPC（窗口 B，perf_clear 后 tiled LDPC 的 agu_busy）
  [64..129] 66 个 CGRA 性能计数器（perf.h 索引 0..65，64=agu_busy；窗口 A 链+Viterbi
            + 窗口 B tiled LDPC）
"""
import sys

from cgra_util_report import compute, format_report

PERF_OFF = 64          # 结果字 [64..129] = perf.h 66 个计数器（[128] idx64 agu_busy、[129] idx65 bus_busy）
PERF_N = 66
PERF_WORDS = 130       # 需要 --nwords 65（65 个 64-bit 字 = 130 个 32-bit 字）

AGU_SNAP_OFF = 19      # [19..25] 窗口 A 累计 agu_busy 快照；[26] 窗口 B LDPC agu_busy
AGU_SNAP_NAMES = ["entry", "dmrs", "fft256", "estimate", "equalise", "demap", "viterbi"]


def print_agu_profile(res, t_vit, t_hw_ldpc):
    """P4.29 WiFi AGU 阶段级剖分：相邻快照相减 → 各阶段 agu_busy 拍数。"""
    if len(res) < AGU_SNAP_OFF + 8:
        return
    snaps = res[AGU_SNAP_OFF:AGU_SNAP_OFF + 8]
    if not any(snaps):
        print("  AGU 阶段剖分: 未采集（旧 dump 无 res[19..26]）")
        return
    total = res[PERF_OFF + 64] if len(res) > PERF_OFF + 64 else 0
    a_total = snaps[6] - snaps[0]
    ldpc = snaps[7]
    stages = [(nm, snaps[i] - snaps[i - 1])
              for i, nm in enumerate(AGU_SNAP_NAMES[1:], start=1)]
    stages.append(("ldpc", ldpc))
    print(f"  AGU 阶段剖分（agu_busy 拍；总 AGU {total} 拍 = 窗口A {a_total} + 窗口B LDPC {ldpc}）:")
    for nm, d in stages:
        extra = ""
        if nm == "viterbi" and t_vit:
            extra = f"（占该阶段 {d / t_vit * 100:.1f}%）"
        elif nm == "ldpc" and t_hw_ldpc:
            extra = f"（占该阶段 {d / t_hw_ldpc * 100:.1f}%）"
        pct = d / total * 100 if total else 0.0
        print(f"    {nm:9s} {d:7d} 拍  {pct:5.1f}%{extra}")
    if abs((a_total + ldpc) - total) > 4:
        print(f"  WARN: AGU 剖分合计 {a_total + ldpc} != perf[64] {total}（>4 拍）")


def parse_dump(path):
    words = []
    exit_code = None
    timeout = None
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            parts = line.split()
            if not parts:
                continue
            if parts[0] == "word":
                words.append(int(parts[2], 16))
            elif parts[0] == "exit_code":
                exit_code = int(parts[1], 16)
            elif parts[0] == "timeout":
                timeout = int(parts[1])
    res = []
    for w in words:
        res.append(w & 0xFFFFFFFF)
        res.append((w >> 32) & 0xFFFFFFFF)
    return res, exit_code, timeout


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: check_wifi_11be.py <dump>", file=sys.stderr)
        return 2
    res, exit_code, timeout = parse_dump(sys.argv[1])
    fail = 0
    if timeout != 0:
        print(f"FAIL: timeout={timeout}")
        fail += 1
    if exit_code != 0x600D:
        print(f"FAIL: exit_code={exit_code}")
        fail += 1
    if len(res) < 16:
        print(f"FAIL: dump 字数不足 ({len(res)})")
        return 1
    (sig_ok, data_ok_cpu, data_ok_hw, data_diffs, cw_diffs,
     it_ref, it_hw, syn_ref, syn_hw, t_chain, t_vit, t_cpu_ldpc, t_hw_ldpc,
     t_pre, stub_err, magic) = res[:16]

    print("WiFi 11be EHT SU 20MHz (MCS0) 整链 + tiled LDPC 解码：")
    print(f"  SIG Viterbi: sig_ok={sig_ok}")
    print(f"  CPU 参考 LDPC: data_ok={data_ok_cpu} iters={it_ref} syn={syn_ref}")
    print(f"  tiled 解码: syndrome_ok={data_ok_hw} iters={it_hw} "
          f"data_diffs={data_diffs} cw_diffs={cw_diffs}")
    print(f"  magic=0x{magic:x} stub_err={stub_err}")
    print("  拍数（rdcycle）：")
    print(f"    dmrs..demap（FFT/估计/均衡/解调）: {t_chain}")
    print(f"    Viterbi（K=7 BCC）               : {t_vit}")
    print(f"    CPU 标量 LDPC（10 迭代早停）      : {t_cpu_ldpc}")
    print(f"    tiled LDPC（N648 描述表实例）     : {t_hw_ldpc}")
    print(f"    tiled 一次性预热 preheat          : {t_pre}")
    t_ref = t_chain + t_vit + t_cpu_ldpc
    t_hw = t_chain + t_vit + t_hw_ldpc
    print(f"    整链（CPU LDPC）                  : {t_ref}")
    print(f"    整链（tiled LDPC，不含预热）       : {t_hw}")
    if t_hw_ldpc:
        print(f"    LDPC 解码加速比 CPU/tiled         : "
              f"{t_cpu_ldpc / t_hw_ldpc:.2f}x")
    if t_hw:
        print(f"    整链加速比 CPU/tiled               : {t_ref / t_hw:.2f}x")

    def need(cond, msg):
        nonlocal fail
        if not cond:
            print(f"FAIL: {msg}")
            fail += 1

    need(magic == 0x600D, f"magic=0x{magic:x} (expect 0x600d)")
    need(stub_err == 0, f"stub_err={stub_err}")
    need(sig_ok == 1, f"SIG sig_ok={sig_ok}")
    need(data_ok_cpu == 1, f"CPU data_ok={data_ok_cpu}")
    need(data_ok_hw == 1, f"tiled syndrome_ok={data_ok_hw}")
    need(syn_ref == 0, f"CPU syn={syn_ref}")
    need(syn_hw == 1, f"tiled wl_wifi_syndrome_ok={syn_hw}")
    need(data_diffs == 0, f"data_diffs={data_diffs} (324 bits)")
    need(cw_diffs == 0, f"cw_diffs={cw_diffs} (648 bits)")
    need(it_hw >= 1, f"tiled iters={it_hw}")
    if len(res) >= 18:
        h_nz, llr_max = res[16], res[17]
        print(f"  链路健全性: h_nz={h_nz}/234 llr_max={llr_max}")
        need(h_nz == 234, f"h_nz={h_nz} (expect 234; wifi_y scaling degenerate?)")
        need(llr_max >= 100, f"llr_max={llr_max} (expect ~2000)")
        if len(res) >= 19:
            sig_diff = res[18]
            print(f"  Viterbi 逐位对拍: sig_cpu_diff={sig_diff}/42")
            need(sig_diff == 0, f"sig_cpu_diff={sig_diff} (tiled Viterbi != CPU ref)")
        else:
            print("FAIL: dump 缺少 sig_cpu_diff 字 [18]")
            fail += 1
    else:
        print(f"FAIL: dump 缺少 P4.6 健全性字 (len={len(res)})")
        fail += 1
    util_lines = []
    if len(res) < PERF_WORDS:
        print(f"FAIL: dump 缺 perf 计数器 [{PERF_OFF}..{PERF_WORDS - 1}] "
              f"(len={len(res)}, 需要 --nwords 65)")
        fail += 1
    else:
        perf = res[PERF_OFF:PERF_OFF + PERF_N]
        if perf[0] == 0:
            print("FAIL: perf_cycles=0 (perf 计数器未采集)")
            fail += 1
        else:
            u = compute(perf, chain_cycles=t_hw)
            util_lines = format_report(u, chain_cycles=t_hw)
            if abs(u["ledger"] - 1.0) > 0.02:
                print(f"FAIL: perf 账本不一致: 阵列+DMA+CPU={u['ledger']:.4f} (expect ~1.0)")
                fail += 1
    for line in util_lines:
        print(line)
    print_agu_profile(res, t_vit, t_hw_ldpc)
    print("[PASS]" if fail == 0 else "[FAIL]")
    return 0 if fail == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
