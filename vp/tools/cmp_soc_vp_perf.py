#!/usr/bin/env python3
"""公平对比 SoC 与 VP 的 perf 账本（按 array_runs 归一化到每次 run）。

SoC bench 的 perf 计数器在一次进程里可能跨多个 slot 累积，而 dump 的
slots 字段是编译期常量，不一定反映 perf 的真实覆盖次数。以 array_runs
为基准归一化最可靠：SoC/VP 的 array_busy/run 已验证精确相等（168.8）。

用法：
  python3 vp/tools/cmp_soc_vp_perf.py <soc_dump.txt> <vp_cycles.txt>
"""
from __future__ import annotations

import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from check_soc_perf import load_soc_words, b32, load_vp_perf


def main():
    words = load_soc_words(sys.argv[1])
    vp = load_vp_perf(sys.argv[2])
    soc = {i: b32(words, 236 + i) for i in range(64)}

    soc_runs, vp_runs = soc[2], vp[2]
    norm = soc_runs / vp_runs
    print("SoC runs=%d, VP runs=%d, 归一化系数=%.2f" % (soc_runs, vp_runs, norm))
    print("（SoC perf 覆盖 %g 倍于 VP 的工作量，下列 SoC 值已除以该系数）\n" % norm)

    print("%-12s %14s %14s %10s" % ("metric", "SoC/run", "VP/run", "VP/SoC"))
    metrics = [(0, "cycles"), (1, "array_busy"), (14, "state_dma"),
               (20, "dma_starts"), (54, "state_dma"), (56, "state_cpu")]
    for idx, name in metrics:
        s = soc[idx] / soc_runs          # SoC 每个 run 的开销
        v = vp[idx] / vp_runs            # VP 每个 run 的开销
        print("%-12s %14.1f %14.1f %9.3fx" % (name, s, v, v / s if s else 0))

    print("\n=== CPU 占比（原始，不依赖归一化）===")
    s_cpu = soc[56] / soc[0]
    v_cpu = vp[56] / vp[0]
    print("SoC %.2f%%   VP %.2f%%   差 %.2f 个百分点" %
          (100 * s_cpu, 100 * v_cpu, 100 * (v_cpu - s_cpu)))

    print("\n=== 绝对周期（SoC 按 run 数缩放回 1 slot == VP 工作量）===")
    scale = vp_runs / soc_runs
    print("SoC 1slot 估算 cycles = %d * %.3f = %.0f" %
          (soc[0], scale, soc[0] * scale))
    print("VP             cycles = %d" % vp[0])
    print("比值 VP/SoC = %.3fx" % (vp[0] / (soc[0] * scale)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
