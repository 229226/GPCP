#!/usr/bin/env python3
"""从 Verilator SoC dump 提取 perf 计数器，与 VP 周期账本精确对账。

SoC bench 把 64 个 perf 计数器写在结果区 32-bit 字 [236 .. 299]：
  [232] marker "WLBC"  [233] slots  [234] seed  [235] exit 0x600D
  [236 + i] = PERF[i]   （见 GPCP_RTL/sw/soc/bench/wlbench_bm.c）
tb_soc 以 64-bit 字 dump，32-bit 字 i 落在 word[i//2] 的低/高半。

用法：
  python3 vp/tools/check_soc_perf.py <soc_dump.txt> [vp_cycles.txt]
"""
from __future__ import annotations

import re
import sys


def load_soc_words(path: str) -> dict[int, int]:
    """返回 64-bit word index -> 值。"""
    out = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"^word (\d+) 0x([0-9a-fA-F]+)", line.strip())
        if m:
            out[int(m.group(1))] = int(m.group(2), 16)
    return out


def b32(words: dict[int, int], i: int) -> int:
    v = words.get(i // 2, 0)
    return (v & 0xFFFFFFFF) if i % 2 == 0 else (v >> 32)


def load_vp_perf(path: str) -> dict[int, int]:
    out = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        p = line.split()
        if len(p) == 3 and p[0] == "perf" and p[1].isdigit():
            out[int(p[1])] = int(p[2])
    return out


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    words = load_soc_words(sys.argv[1])
    print(f"SoC dump: {len(words)} 个 64-bit word, max index {max(words) if words else -1}")
    print("marker 32[232] = 0x%08x" % b32(words, 232))
    print("slots=%d seed=%d exit=0x%x" %
          (b32(words, 233), b32(words, 234), b32(words, 235)))

    soc = {}
    for i in range(64):
        soc[i] = b32(words, 236 + i)
    print("\n%-4s %-12s %-12s %-10s" % ("idx", "SoC perf", "VP perf", "比值(VP/SoC)"))
    vp = load_vp_perf(sys.argv[2]) if len(sys.argv) > 2 else {}
    keys = [0, 1, 2, 14, 20, 54, 55, 56]
    for i in keys:
        r = ("%.4f" % (vp[i] / soc[i])) if (i in vp and soc[i]) else "-"
        print("%-4d %-12d %-12s %-10s" %
              (i, soc[i], vp.get(i, "-"), r))

    print("\n=== SoC 状态账本 ===")
    total, arr, dma, cpu = soc[0], soc[1], soc[54], soc[56]
    print("cycles=%d array=%d dma=%d cpu=%d sum=%d %s" %
          (total, arr, dma, cpu, arr + dma + cpu,
           "OK" if arr + dma + cpu == total else "MISMATCH"))
    print("CPU 占比 = %.2f%%" % (100.0 * cpu / total))

    if vp:
        print("\n=== VP 状态账本 ===")
        vt, va, vd, vc = vp[0], vp[1], vp[54], vp[56]
        print("cycles=%d array=%d dma=%d cpu=%d sum=%d %s" %
              (vt, va, vd, vc, va + vd + vc,
               "OK" if va + vd + vc == vt else "MISMATCH"))
        print("CPU 占比 = %.2f%%" % (100.0 * vc / vt))
        print("array_runs SoC=%d VP=%d" % (soc[2], vp[2]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
