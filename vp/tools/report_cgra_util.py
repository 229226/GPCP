#!/usr/bin/env python3
"""按当前 VP 阵列配置计算 CGRA 利用率（VP 口径，读 C-LEDGER 周期账本）。

数据来源优先级：
  1. `perf_ext <idx> <val>` + `perf_npes <n>`（全量计数，按 C-CFG 派生索引）；
  2. 回退 `perf <idx> <val>`（仅 64 计数器段，按 16 PE 语义）。
派生索引（见 vp_config.h）：
  每 PE 活跃 = 22 + u；每 PE MAC = 22 + VP_NPES + u；
  state_dma = 22 + 2*VP_NPES（其后依次 dma_wait、cpu）。

用法：report_cgra_util.py --cycles vp_cycles.txt
账本无阵列活动（cycles=0）时显式标注“利用率不可计算”，不输出 NaN。
"""
from __future__ import annotations

import argparse
import sys

# 与 vp/include/gpcp_vp.h P_* / perf.h 一致（固定索引）
P_CYCLES = 0
P_ARRAY_BUSY = 1
P_ARRAY_RUNS = 2
P_INST_ISSUED = 3
P_INST_NOP = 4
P_INST_MAC = 5
P_SPAD_BANK_CONFLICT = 12
P_SPAD_WORD_CONFLICT = 13
P_PE_ACTIVE0 = 22


def load_ledger(path: str) -> tuple[int, int, dict[int, int], dict[int, int], int, list[tuple[str, int, int, int]]]:
    """返回 (cycles, npes, perf, perf_ext, npes_declared, kernel_busy)。

    kernel_busy 为 `kernel_busy <name> <array> <dma> <runs>` 行的
    (name, array_busy, dma_busy, runs) 列表，未启用 CGRA_KERNEL_PROFILE 时为空。
    """
    cycles = 0
    npes_declared = 16
    perf: dict[int, int] = {}
    perf_ext: dict[int, int] = {}
    kernel_busy: list[tuple[str, int, int, int]] = []
    for line in open(path, encoding="utf-8", errors="replace"):
        p = line.split()
        if not p:
            continue
        if p[0] == "cycles" and len(p) >= 2:
            cycles = int(p[1])
        elif p[0] == "perf" and len(p) >= 3:
            perf[int(p[1])] = int(p[2])
        elif p[0] == "perf_npes" and len(p) >= 2:
            npes_declared = int(p[1])
        elif p[0] == "perf_ext" and len(p) >= 3:
            perf_ext[int(p[1])] = int(p[2])
        elif p[0] == "kernel_busy" and len(p) >= 5:
            kernel_busy.append((p[1], int(p[2]), int(p[3]), int(p[4])))
    return cycles, npes_declared, perf, perf_ext, npes_declared, kernel_busy


def report_kernel_busy(kernel_busy: list[tuple[str, int, int, int]]) -> None:
    """在既有利用率输出之后追加“按算子”CGRA/DMA 占用表。"""
    if not kernel_busy:
        print()
        print("[info] 无 kernel_busy 分解（未启用 CGRA_KERNEL_PROFILE）")
        return

    total_array = sum(kb[1] for kb in kernel_busy)
    total_dma = sum(kb[2] for kb in kernel_busy)

    def share(x: int, total: int) -> str:
        return "不可计算" if total <= 0 else f"{100.0 * x / total:.2f}%"

    print()
    print("按算子占用")
    print("name | array_busy | %arr | dma_busy | %dma | runs")
    for name, array_busy, dma_busy, runs in sorted(kernel_busy, key=lambda kb: kb[1], reverse=True):
        print(f"{name} | {array_busy} | {share(array_busy, total_array)} | "
              f"{dma_busy} | {share(dma_busy, total_dma)} | {runs}")


def pct(x: float | None) -> str:
    return "不可计算" if x is None else f"{100.0 * x:.4f}%"


def main() -> int:
    ap = argparse.ArgumentParser(description="VP 口径 CGRA 利用率报告")
    ap.add_argument("--cycles", required=True, help="VP 周期账本文件（C-LEDGER）")
    args = ap.parse_args()

    try:
        cycles, npes_declared, perf, perf_ext, _, kernel_busy = load_ledger(args.cycles)
    except (OSError, ValueError) as e:
        print(f"[ERROR] 读取账本失败：{e}", file=sys.stderr)
        return 2

    if perf_ext:
        data = dict(perf)
        data.update(perf_ext)         # perf_ext 为全量真值，覆盖兼容段
        npes = npes_declared
        source = f"perf_ext / perf_npes={npes}"
    elif perf:
        data = perf
        npes = 16                      # 旧的 64 计数器段，16 PE 语义
        source = "perf（64 计数器段，16 PE 兜底）"
    else:
        print("[ERROR] 账本既无 perf_ext 也无 perf 段", file=sys.stderr)
        return 2

    busy = data.get(P_ARRAY_BUSY, 0)
    runs = data.get(P_ARRAY_RUNS, 0)
    issued = data.get(P_INST_ISSUED, 0)
    nop = data.get(P_INST_NOP, 0)
    bank = data.get(P_SPAD_BANK_CONFLICT, 0)
    word = data.get(P_SPAD_WORD_CONFLICT, 0)
    pe_mac_base = P_PE_ACTIVE0 + npes
    pe_active = sum(data.get(P_PE_ACTIVE0 + u, 0) for u in range(npes))
    pe_mac = sum(data.get(pe_mac_base + u, 0) for u in range(npes))

    # 各指标分母为 0 时置 None，显式标注不可计算
    u_time = (busy / cycles) if cycles > 0 else None
    u_slot = ((issued - nop) / issued) if issued > 0 else None
    u_pe_run = (pe_active / (npes * busy)) if busy > 0 else None
    u_pe_all = (pe_active / (npes * cycles)) if cycles > 0 else None
    mac_util = (pe_mac / (npes * busy)) if busy > 0 else None
    bank_per_run = (bank / busy) if busy > 0 else None

    print("CGRA 利用率报告（VP 口径）")
    print(f"数据来源          {source}")
    print(f"总周期            {cycles:,}")
    print(f"阵列忙周期        {busy:,}")
    print(f"阵列运行次数      {runs:,}")
    print(f"指令 发射/非NOP   {issued:,} / {issued - nop:,}")
    print(f"PE 数             {npes}")
    print()

    if cycles == 0:
        print("无阵列工作：cycles=0，利用率不可计算。")
        report_kernel_busy(kernel_busy)
        return 0

    print("指标")
    print(f"  时间利用率      array_busy/cycles       = {busy}/{cycles} = {pct(u_time)}")
    print(f"  有效槽率        (issued-nop)/issued     = {issued - nop}/{issued} = {pct(u_slot)}")
    print(f"  PE 活跃率       Σpe_active/(NPES*busy)  = {pe_active}/{npes * busy} = {pct(u_pe_run)}")
    print(f"  总算力利用率    Σpe_active/(NPES*cycles)= {pe_active}/{npes * cycles} = {pct(u_pe_all)}")
    print(f"  MAC 利用率      Σpe_mac/(NPES*busy)     = {pe_mac}/{npes * busy} = {pct(mac_util)}")
    if busy > 0:
        print(f"  bank 冲突/运行  bank_conflict/array_busy= {bank}/{busy} = {bank_per_run:.3f}")
        print(f"  SPAD 冲突       bank={bank:,} word={word:,}")
    else:
        print("  bank 冲突/运行  不可计算（array_busy=0）")
    report_kernel_busy(kernel_busy)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())