#!/usr/bin/env python3
"""大程序对比：SoC 大规模 perf（10,332 runs）vs VP 2-slot（10,140 runs）。

SoC 当前 dump 的 perf 计数器覆盖 10,332 次 run（约 2 slot 工作量），而
结果字是 1-slot 的（bench 计数与 perf 不同步）。因此只比 perf 账本、
不比结果字——两者 run 数只差 2%，可直接按 run 归一化对比。

用法：
  python3 vp/tools/cmp_large_perf.py <soc_dump> <vp_cycles_2slot>
"""
from __future__ import annotations

import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from check_soc_perf import load_soc_words, b32, load_vp_perf


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    words = load_soc_words(sys.argv[1])
    vp = load_vp_perf(sys.argv[2])
    soc = {i: b32(words, 236 + i) for i in range(64)}

    sr, vr = soc[2], vp[2]
    print("SoC perf: %d runs (约 2 slot 工作量)" % sr)
    print("VP 2slot: %d runs" % vr)
    print("工作量比 VP/SoC = %.4f (差 %.2f%%)\n" %
          (vr / sr, 100 * (1 - vr / sr)))

    print("%-12s %14s %14s %10s" % ("metric", "SoC/run", "VP/run", "VP/SoC"))
    for idx, name in [(0, "cycles"), (1, "array_busy"), (14, "state_dma"),
                      (20, "dma_starts"), (56, "state_cpu")]:
        s, v = soc[idx] / sr, vp[idx] / vr
        print("%-12s %14.1f %14.1f %9.3fx" % (name, s, v, v / s if s else 0))

    print("\nCPU 占比: SoC %.2f%%  VP %.2f%%  差 %.2f 个百分点" %
          (100 * soc[56] / soc[0], 100 * vp[56] / vp[0],
           100 * (vp[56] / vp[0] - soc[56] / soc[0])))
    print("总周期缩放比 VP/SoC = %.3fx" %
          ((vp[0] / vr) / (soc[0] / sr)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
