#!/usr/bin/env python3
"""Viterbi 下沉的 A/B 报告：数值必须逐字一致，周期差即该内核的净开销。"""
import sys


def load_result(path):
    out = {}
    with open(path) as f:
        for line in f:
            p = line.split()
            if p and p[0].isdigit():
                out[int(p[0])] = int(p[1])
    return out


def load_perf(path):
    perf, runs = {}, 0
    with open(path) as f:
        for line in f:
            p = line.split()
            if not p:
                continue
            if p[0] == "perf" and len(p) >= 3:
                perf[int(p[1])] = int(p[2])
            elif p[0] == "run":
                runs += 1
    if perf.get(2):
        runs = perf[2]          # P_ARRAY_RUNS 才是准确值（run 行可能被截断）
    return perf, runs


def main():
    if len(sys.argv) != 5:
        print(__doc__)
        return 2
    base_r, base_c, vit_r, vit_c = sys.argv[1:5]

    a, b = load_result(base_r), load_result(vit_r)
    diff = [i for i in a if a[i] != b.get(i)]
    pa, ra = load_perf(base_c)
    pb, rb = load_perf(vit_c)

    dc = pb.get(0, 0) - pa.get(0, 0)
    steps = rb - ra
    dbusy = pb.get(1, 0) - pa.get(1, 0)

    print("结果字           : %d 个，差异 %d 处  %s"
          % (len(a), len(diff), "一致" if not diff else "**FAIL**"))
    print("总周期           : %d -> %d  (+%d, +%.1f%%)"
          % (pa.get(0, 0), pb.get(0, 0), dc,
             100.0 * dc / pa.get(0, 0) if pa.get(0, 0) else 0.0))
    print("阵列运行次数     : %d -> %d  (+%d 步)" % (ra, rb, steps))
    if steps > 0:
        print("每步开销         : %.1f 拍（其中阵列 %.1f 拍）"
              % (dc / steps, dbusy / steps))
    print("spad bank 冲突   : %d -> %d"
          % (pa.get(12, 0), pb.get(12, 0)))
    return 1 if diff else 0


if __name__ == "__main__":
    sys.exit(main())
