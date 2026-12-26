#!/usr/bin/env python3
"""Check run-wlbench-ldpc-bg1: SoC BG1 CPU reference decoder vs nr_ldpc.py TD.

Usage: check_wlbench_ldpc_bg1.py <dump> <td>
"""
import struct
import sys
from pathlib import Path

MARKER = 0x3147424C
EXIT_MAGIC = 0x600D
TD_MAGIC = 0x5A433634


def fnv_bits(bits):
    h = 2166136261
    for b in bits:
        h ^= (b & 1)
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def parse_dump(path):
    words = []
    for line in Path(path).read_text().splitlines():
        p = line.split()
        if len(p) >= 3 and p[0] == "word" and p[2].startswith("0x"):
            v = int(p[2], 16)
            words += [v & 0xFFFFFFFF, (v >> 32) & 0xFFFFFFFF]
    return words


def main():
    if len(sys.argv) != 3:
        print("usage: check_wlbench_ldpc_bg1.py <dump> <td>", file=sys.stderr)
        return 2
    w = parse_dump(sys.argv[1])
    td = struct.unpack("<%dI" % (Path(sys.argv[2]).stat().st_size // 4),
                       Path(sys.argv[2]).read_bytes())
    if td[0] != TD_MAGIC:
        print("[FAIL] TD magic")
        return 1
    zc, nllr, ninfo = td[2], td[6], td[7]
    info = list(td[8 + nllr:8 + nllr + ninfo])
    errs = []
    if w[0] != MARKER:
        errs.append("marker 0x%08x" % w[0])
    if w[1] != 0:
        errs.append("decoded info mismatches = %d" % w[1])
    if w[2] != zc:
        errs.append("zc %d != %d" % (w[2], zc))
    if w[4] != 1:
        errs.append("syndrome = %d" % w[4])
    if w[5] != fnv_bits(info) or w[6] != fnv_bits(info):
        errs.append("FNV mismatch dec=0x%08x td=0x%08x want=0x%08x"
                    % (w[5], w[6], fnv_bits(info)))
    if w[7] != EXIT_MAGIC:
        errs.append("epilogue 0x%x" % w[7])
    if errs:
        print("[FAIL] BG1 zc=%d: %s" % (zc, "; ".join(errs)))
        return 1
    print("[ OK ] BG1 zc=%d: %d info bits bit-exact, syndrome=0, iters=%d"
          % (zc, ninfo, w[3]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
