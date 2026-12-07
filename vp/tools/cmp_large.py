#!/usr/bin/env python3
"""大规模程序（多 slot）SoC vs VP 精确对比。

一次性对账三件事：
  1. 232 个结果字逐字一致（同 slots/seed）
  2. perf 账本按 array_runs 归一化后的精度
  3. slots/seed 标记一致性

用法：
  python3 vp/tools/cmp_large.py <soc_dump.txt> <vp_result.txt> <vp_cycles.txt> <slots>
"""
from __future__ import annotations

import re
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from check_soc_perf import load_soc_words, b32, load_vp_perf


def load_vp_result(path):
    out = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        p = line.split()
        if len(p) == 2 and p[0].isdigit():
            out[int(p[0])] = int(p[1])
    return out


def main():
    if len(sys.argv) < 5:
        print(__doc__)
        return 2
    soc_dump, vp_result_path, vp_cycles_path, slots = (
        sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]))

    words = load_soc_words(soc_dump)
    vp_res = load_vp_result(vp_result_path)
    vp = load_vp_perf(vp_cycles_path)
    soc = {i: b32(words, 236 + i) for i in range(64)}

    print("=" * 62)
    print("大规模程序对比：%d slots, seed 1" % slots)
    print("=" * 62)
    print("SoC dump: cycles=%d, marker=%08x, slots=%d, seed=%d" %
          (soc[0], b32(words, 232), b32(words, 233), b32(words, 234)))
    print("VP      : cycles=%d, array_runs=%d" % (vp[0], vp[2]))

    # --- 1. 结果字 ---
    diff = []
    for i in range(232):
        sv = b32(words, i)
        vv = vp_res.get(i)
        if sv != vv:
            diff.append((i, sv, vv))
    print("\n[1] 结果字逐字对账: %s (%d/232)" %
          ("PASS" if not diff else "FAIL", 232 - len(diff)))
    for i, a, b in diff[:8]:
        print("    word[%d] soc=0x%08x vp=0x%08x" % (i, a, b or 0))

    # --- 2. perf 归一化 ---
    sr, vr = soc[2], vp[2]
    print("\n[2] perf 账本（按 array_runs 归一化）")
    print("%-12s %14s %14s %10s" % ("metric", "SoC/run", "VP/run", "VP/SoC"))
    for idx, name in [(0, "cycles"), (1, "array_busy"), (14, "state_dma"),
                      (20, "dma_starts"), (56, "state_cpu")]:
        s = soc[idx] / sr if sr else 0
        v = vp[idx] / vr if vr else 0
        print("%-12s %14.1f %14.1f %9.3fx" % (name, s, v, v / s if s else 0))

    print("\n[3] CPU 占比")
    print("    SoC %.3f%%   VP %.3f%%   差 %.3f 个百分点" %
          (100 * soc[56] / soc[0], 100 * vp[56] / vp[0],
           100 * (vp[56] / vp[0] - soc[56] / soc[0])))

    print("\n[4] 绝对周期（SoC 按 run 数缩放到 VP 工作量）")
    scaled = soc[0] * vr / sr
    print("    SoC(scaled)=%d  VP=%d  比值=%.4fx" % (scaled, vp[0], vp[0] / scaled))

    print("\n[5] 状态账本")
    for name, d in [("SoC", soc), ("VP", vp)]:
        s = d[1] + d[54] + d[56]
        print("    %s: array+%dma+%dcpu = %d vs cycles %d %s" %
              (name, d[54], d[56], s, d[0], "OK" if s == d[0] else "MISMATCH"))
    return 0 if not diff else 1


if __name__ == "__main__":
    raise SystemExit(main())
