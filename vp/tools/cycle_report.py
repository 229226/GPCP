#!/usr/bin/env python3
"""解读虚拟原型的周期报告：总量、状态分布、每 run 统计。"""
import collections
import sys

NAMES = {
    0: "cycles", 1: "array_busy", 2: "array_runs", 3: "inst_issued",
    10: "spad_read", 11: "spad_write", 12: "bank_conflict", 13: "word_conflict",
    14: "dma_busy", 15: "dma_beats", 20: "dma_starts",
    54: "state_dma", 55: "state_dma_wait", 56: "state_cpu",
}


def main(path, slots):
    perf = {}
    runs = []
    total = 0
    npes = 16
    npes_declared = 16
    perf_ext = {}
    for line in open(path, encoding="utf-8"):
        p = line.split()
        if not p:
            continue
        if p[0] == "cycles":
            total = int(p[1])
        elif p[0] == "perf":
            perf[int(p[1])] = int(p[2])
        elif p[0] == "perf_npes":
            npes_declared = int(p[1])
        elif p[0] == "perf_ext":
            perf_ext[int(p[1])] = int(p[2])
        elif p[0] == "run":
            # run <index> <start_cycle> <array_cycles> <total_cycles> <bank> <row>
            runs.append(tuple(int(x) for x in p[2:7]))

    # perf_ext 为全量真值；存在时用它覆盖兼容段，阵列规模按 perf_npes。
    # 不存在时保持原有 64 计数器 / 16 PE 语义（4x4 旧输出不变）。
    if perf_ext:
        perf.update(perf_ext)
        npes = npes_declared

    print(f"总周期            {total:,}")
    print(f"每 slot 周期      {total / max(1, slots):,.0f}")
    print(f"阵列运行次数      {perf.get(2, 0):,}  "
          f"平均 {perf.get(1, 0) / max(1, perf.get(2, 0)):.1f} 拍/run")
    busy = perf.get(1, 0)
    state_dma = 22 + 2 * npes
    dma = perf.get(state_dma, 0)
    cpu = perf.get(state_dma + 2, 0)
    denom = max(1, busy + dma + cpu)
    print(f"状态分布          阵列 {busy / denom:5.1%}  "
          f"DMA {dma / denom:5.1%}  CPU {cpu / denom:5.1%}")
    print(f"SPAD 冲突          bank={perf.get(12, 0)} word={perf.get(13, 0)}")

    # 与 GPCP_RTL/tools/checks/cgra_util.py 完全相同的口径
    pe_active = [perf.get(22 + i, 0) for i in range(npes)]
    pe_mac = [perf.get(22 + npes + i, 0) for i in range(npes)]
    issued, nop = perf.get(3, 0), perf.get(4, 0)
    real = issued - nop
    print()
    print("CGRA 利用率（cgra_util.py 口径）")
    if total:
        print(f"  时间利用率  阵列忙/观测窗口 = {busy}/{total} = {100.0*busy/total:.4f}%")
    if busy:
        print(f"  空间利用率  活跃 PE/{npes}      = {sum(pe_active)}/{npes*busy} = "
              f"{sum(pe_active)/(float(npes)*busy)*100:.2f}%")
        print(f"  MAC 利用率  MAC 周期/{npes}×busy= {sum(pe_mac)}/{npes*busy} = "
              f"{sum(pe_mac)/(float(npes)*busy)*100:.2f}%")
        if issued:
            print(f"  指令有效率  非NOP/已发射    = {real}/{issued} = "
                  f"{100.0*real/issued:.2f}%")
            print(f"  每拍平均发射                = {issued/busy:.1f} / {npes} PE")
        print(f"  每 PE 活跃周期              = {pe_active}")
        print(f"  每 PE MAC 周期              = {pe_mac}")
    if runs:
        by_bank = collections.Counter(r[3] for r in runs)
        spans = [r[2] for r in runs]
        print(f"逐 run 记录        {len(runs)} 条  "
              f"最短 {min(spans)} 拍 / 最长 {max(spans)} 拍  "
              f"bank 分布 {dict(by_bank)}")
        print("  前 5 条: start_cycle / array_cycles / total_cycles / bank / row")
        for r in runs[:5]:
            print(f"    {r[0]:>9,} {r[1]:>5} {r[2]:>6} {r[3]:>2} {r[4]:>5}")


if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 1)
