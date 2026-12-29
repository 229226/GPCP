#!/usr/bin/env python3
"""从 wlbench_cgra 整链 dump 里读 65 个 CGRA 性能计数器并算利用率。

结果区布局（见 GPCP_RTL/sw/soc/bench/wlbench_cgra_bm.c）：
  0..308    v5 结果字（WL_RESULT_WORDS=309）
  309..312  尾部协议（marker / slots / seed / 0x600D）
  313..377  65 个 CGRA 性能计数器（perf.h 索引 0..64；64=agu_busy）
  383       第 66 个计数器（perf.h 索引 65；总线事务占用拍数）
  378..379  minstret 低/高
  380       cgracc_stub_err
  381       cgracc_stub_sat
  382       wl_rt_cgra_off
dump 按 64-bit 字存，32-bit 字 i 落在 dump 字 i//2 的低/高半区。
"""
import os
import sys

path = sys.argv[1] if len(sys.argv) > 1 else \
    "GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_tiled_dump.txt"

words = {}
meta = {}
for line in open(path, encoding="utf-8"):
    t = line.split()
    if len(t) < 2:
        continue
    if t[0] == "word" and len(t) >= 3:
        words[int(t[1])] = int(t[2], 16)
    elif t[0] in ("cycles", "exit_code", "timeout"):
        v = t[1].strip()
        if t[0] == "exit_code":
            meta[t[0]] = int(v, 16) if v.startswith("0x") else int(v, 16)
        else:
            meta[t[0]] = int(v)


def w32(i):
    d = words[i // 2]
    return (d & 0xFFFFFFFF) if i % 2 == 0 else ((d >> 32) & 0xFFFFFFFF)


PERF_OFF = 313
C = [w32(PERF_OFF + c) for c in range(65)] + [w32(383)]
NAMES = {
    0: "perf_cycles", 1: "array_busy", 2: "array_runs", 3: "inst_issued",
    4: "inst_nop", 5: "inst_mac", 6: "inst_mul", 7: "inst_ld", 8: "inst_st",
    9: "inst_alu", 10: "spad_read", 11: "spad_write",
    12: "spad_bank_conflict", 13: "spad_word_conflict",
    14: "dma_busy", 15: "dma_beats", 16: "dma_ar_wait", 17: "dma_aw_wait",
    18: "dma_b_wait", 19: "dma_data_wait", 20: "dma_starts",
    21: "shuf_cycles", 54: "state_dma", 55: "state_dma_wait", 56: "state_cpu",
    57: "imem_writes", 58: "mmio_spad_wr", 59: "mmio_spad_rd",
    60: "dma_words", 61: "dma_bursts", 62: "agu_ar", 63: "pe_divergence",
    64: "agu_busy", 65: "bus_busy",
}

print(f"仿真总周期 : {meta.get('cycles', 0):,}")
print(f"退出码     : 0x{meta.get('exit_code', 0):04x}")
print()
for idx in sorted(NAMES):
    print(f"  [{idx:2d}] {NAMES[idx]:<20} {C[idx]:,}")

pe_active = C[22:38]
pe_mac = C[38:54]
print()
print("每 PE 活跃周期 :", pe_active)
print("每 PE MAC 周期 :", pe_mac)

cyc = C[0]
busy = C[1]
runs = C[2]
issued = C[3]
nop = C[4]
real = issued - nop

print()
print("=" * 62)
if cyc > 0:
    print(f"时间利用率（阵列忙 / 观测窗口）: {busy}/{cyc} = {100.0*busy/cyc:.7f}%")
print(f"观测窗口占仿真总周期            : {100.0*cyc/meta.get('cycles',1):.2f}%")
if busy > 0:
    print(f"空间利用率（活跃 PE / 16 PE）   : {sum(pe_active)/(16.0*busy)*100:.2f}%")
    if issued > 0:
        print(f"指令有效率（非 NOP / 已发射）   : {real}/{issued} = {100.0*real/issued:.2f}%")
        print(f"每拍平均发射                    : {issued/busy:.1f} / 16 PE")
    print(f"MAC 利用率（MAC 周期 / 16×busy）: {sum(pe_mac)/(16.0*busy)*100:.2f}%")
if runs:
    print(f"平均每次阵列运行                : {busy/runs:.1f} 拍")
print()
print("---- 端到端口径（以 perf_cycles 为分母，才是“阵列占总时间多少”）----")
if cyc > 0:
    print(f"  阵列忙 / perf_cycles          : {100.0*busy/cyc:.3f}%")
    print(f"  DMA 忙 / perf_cycles          : {100.0*C[14]/cyc:.3f}%")
    print(f"  CPU   / perf_cycles           : {100.0*C[56]/cyc:.3f}%")
    print(f"  每 PE ALU / perf_cycles       : {100.0*C[9]/(16.0*cyc):.3f}%")
    print(f"  互斥账本合计                  : "
          f"{100.0*(busy+C[14]+C[56])/cyc:.2f}%")
print("=" * 62)

# 进度面板第 3 段统一口径（cgra_util_report.py；含 AGU/DMA/带宽/整链归一化）
try:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from cgra_util_report import compute, format_report
    _total = meta.get("cycles", 0) or None
    _u = compute(C, chain_cycles=_total)
    print("\n---- 进度面板口径（整链归一化分母=仿真总周期）----")
    for _ln in format_report(_u, chain_cycles=_total, indent=""):
        print(_ln)
except Exception as _e:  # 面板附加信息，失败不影响原利用率输出
    print(f"[cgra_util_report skipped] {_e}")
