#!/usr/bin/env python3
"""从 wlbench_ldpc_perf dump 解析 LDPC（tiled CGRA）性能计数器并算利用率。

结果区布局（见 GPCP_RTL/sw/soc/bench/wlbench_ldpc_perf.c）：
  [0]        rdcycle 墙钟周期
  [1]        迭代数
  [2]        cgracc_stub_err
  [3..66]    64 个 CGRA 性能计数器（perf.h 索引）
  [67..79]   HAL: up_words, dn_words, up_calls, dn_calls, imem_words,
             imem_calls, run_calls, sync_calls, cyc_up, cyc_dn, cyc_imem,
             cyc_run, cyc_sync
  [80]       分核统计个数 N
  [81..81+3N) 每核 (calls, const_loads, imem_loads)，顺序 = manifest
  [81+3N]    0x600D 结尾字

口径提醒（2026-12-17 实测暴露）：
  - 旧 cgra_util_chain.py 的“空间利用率 = Σpe_active / (16 × array_busy)”
    对切片核结构性接近 100%，因为它只看阵列忙的拍子、不看总周期。
  - 这里同时给出两种分母：相对 array_busy（阵列内部效率）与相对
    perf_cycles（端到端占比）。判断收益要看后者。
"""
import sys

path = sys.argv[1] if len(sys.argv) > 1 else \
    "GPCP_RTL/sim/soc/build_tiled/wlbench_ldpc_perf_dump.txt"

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
        meta[t[0]] = int(v, 16) if v.startswith("0x") else int(v, 16)


def w32(i):
    d = words[i // 2]
    return (d & 0xFFFFFFFF) if i % 2 == 0 else ((d >> 32) & 0xFFFFFFFF)


PERF = [w32(3 + i) for i in range(64)]
NAMES = {
    0: "perf_cycles", 1: "array_busy", 2: "array_runs", 3: "inst_issued",
    4: "inst_nop", 5: "inst_mac", 6: "inst_mul", 7: "inst_ld", 8: "inst_st",
    9: "inst_alu", 10: "spad_read", 11: "spad_write",
    12: "spad_bank_conflict", 13: "spad_word_conflict",
    14: "dma_busy", 15: "dma_beats", 16: "dma_ar_wait", 17: "dma_aw_wait",
    18: "dma_b_wait", 19: "dma_data_wait", 20: "dma_starts", 21: "ring_done",
    54: "state_dma", 55: "state_dma_wait", 56: "state_cpu",
    57: "imem_writes", 58: "mmio_spad_wr", 59: "mmio_spad_rd",
    60: "dma_words", 61: "dma_bursts", 62: "agu_ar", 63: "pe_divergence",
}

wall = w32(0)
iters = w32(1)
stub_err = w32(2)
hal = [w32(67 + i) for i in range(13)]
nstat = w32(80)
stats = []
for k in range(nstat):
    stats.append((w32(81 + 3 * k), w32(82 + 3 * k), w32(83 + 3 * k)))

print(f"仿真总周期 : {meta.get('cycles', 0):,}")
print(f"墙钟周期   : {wall:,}（rdcycle）  迭代数: {iters}  stub_err: {stub_err}")
print(f"退出码     : 0x{meta.get('exit_code', 0):04x}")
print()
print("== 硬件性能计数器 ==")
for idx in sorted(NAMES):
    print(f"  [{idx:2d}] {NAMES[idx]:<20} {PERF[idx]:,}")

pe_active = PERF[22:38]
pe_mac = PERF[38:54]
cyc = PERF[0]
busy = PERF[1]
issued = PERF[3]
nop = PERF[4]
alu = PERF[9]
ld = PERF[7]
st = PERF[8]

print()
print("== HAL 搬运/耗时统计 ==")
names = ["up_words", "dn_words", "up_calls", "dn_calls", "imem_words",
         "imem_calls", "run_calls", "sync_calls", "cyc_up", "cyc_dn",
         "cyc_imem", "cyc_run", "cyc_sync"]
for n, v in zip(names, hal):
    print(f"  {n:<12} {v:,}")
up_w, dn_w = hal[0], hal[1]
imem_w = hal[4]
print(f"  数据搬运: {up_w + dn_w:,} 字（{up_w*4/1024:.1f} + {dn_w*4/1024:.1f} KB）")
print(f"  微码装载: {imem_w:,} 个 64-bit 槽（{imem_w*8/1024:.1f} KB）")

print()
print("== 分核统计（calls / const_loads / imem_loads）==")
for i, (c, cl, il) in enumerate(stats):
    print(f"  [{i:2d}] calls={c:<6} const={cl:<6} imem={il:<6}")
print(f"  合计 calls={sum(s[0] for s in stats):,} "
      f"const={sum(s[1] for s in stats):,} "
      f"imem={sum(s[2] for s in stats):,}")

print()
print("=" * 62)
print(f"总周期账本（互斥）: 阵列 {100*busy/cyc:.3f}%  DMA {100*PERF[14]/cyc:.3f}%  "
      f"CPU {100*PERF[56]/cyc:.3f}%")
if cyc:
    print(f"每 PE ALU / 总周期 : {100*alu/(16*cyc):.3f}%（峰值 16 条/拍）")
if busy:
    print(f"每 PE 活跃 / array_busy : {100*sum(pe_active)/(16*busy):.2f}%（旧口径“空间利用率”）")
    print(f"每 PE ALU / array_busy  : {100*alu/(16*busy):.2f}%")
    print(f"指令有效率（非 NOP）    : {100*(issued-nop)/issued:.2f}%")
    print(f"MAC 周期 / array_busy   : {100*sum(pe_mac)/(16*busy):.2f}%")
    print(f"平均每次 run            : {busy/PERF[2]:.1f} 拍（{PERF[2]} 次）")
    print(f"LD {100*ld/issued:.1f}%  ST {100*st/issued:.1f}%  ALU {100*alu/issued:.1f}%")
if PERF[14]:
    print(f"DMA 有效带宽            : {(up_w+dn_w)/PERF[14]:.2f} 字/拍（搬运字/DMA忙，峰值 2 字/拍）")
    print(f"DMA beats               : {PERF[15]:,}（每 beat 2 字 → {(PERF[15]*2):,} 字；"
          f"另有 MMIO 小传输 {PERF[58]:,} 字；合计 {PERF[15]*2 + PERF[58]:,} = 搬运字 {up_w+dn_w:,}）")
if PERF[61]:
    print(f"DMA 平均每次事务字数    : {PERF[60]/PERF[61]:.1f} 字（{PERF[61]} 次 AXI burst）")
print("=" * 62)
