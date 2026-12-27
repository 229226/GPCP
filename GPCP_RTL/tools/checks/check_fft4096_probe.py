#!/usr/bin/env python3
"""Check run-wlbench-fft4096-probe: tiled FFT4096 vs CPU fft4096_cpu."""
import math
import sys
from pathlib import Path

MAGIC = 0x46343936
EPI = 0x46343945
MAXD_GATE = 4          # 两个定点近似（tiled vs fft4096_cpu）最大差 ≤4 LSB


def parse_dump(path):
    words = []
    for line in Path(path).read_text().splitlines():
        p = line.split()
        if len(p) >= 3 and p[0] == "word" and p[2].startswith("0x"):
            v = int(p[2], 16)
            words += [v & 0xFFFFFFFF, (v >> 32) & 0xFFFFFFFF]
    return words


def main():
    if len(sys.argv) != 2:
        print("usage: check_fft4096_probe.py <dump>", file=sys.stderr)
        return 2
    w = parse_dump(sys.argv[1])
    if len(w) < 7:
        print("[FAIL] fft4096 probe: dump too short (%d words)" % len(w))
        return 1
    magic, epi, t_tiled, t_cpu, rel2, maxd, stub_err = w[0:7]
    errs = []
    if magic != MAGIC:
        errs.append("magic=0x%x" % magic)
    if epi != EPI:
        errs.append("epi=0x%x" % epi)
    if stub_err != 0:
        errs.append("stub_err=%d" % stub_err)
    rel_ppm = math.sqrt(rel2) if rel2 > 0 else 0.0
    if maxd > MAXD_GATE:
        errs.append("max_abs_diff=%d > %d LSB" % (maxd, MAXD_GATE))
    prof = w[7:15] if len(w) >= 15 else []
    if errs:
        print("[FAIL] fft4096 probe: %s" % "; ".join(errs))
        return 1
    print("[ OK ] FFT4096 tiled vs fft4096_cpu: rel_rms=%.1f ppm max_abs=%d "
          "t_tiled=%d t_cpu=%d stub_err=0"
          % (rel_ppm, maxd, t_tiled, t_cpu))
    if prof:
        print("       prof: total=%d data_gather=%d w_gather=%d fft8=%d cmul=%d "
              "scatter=%d setup=%d batches=%d"
              % tuple(prof))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
