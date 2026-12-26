#!/usr/bin/env python3
"""Check run-wlbench-ldpc-bg1-tiled: hybrid tiled BG1/Zc=80 vs nr_ldpc.py."""
import os
import struct
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
_TOOLS = _HERE.parent
sys.path.insert(0, str(_TOOLS))
sys.path.insert(0, str(_TOOLS / "models"))
import nr_ldpc as N  # noqa: E402

MARKER = 0x3142474C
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
        print("usage: check_wlbench_ldpc_bg1_tiled.py <dump> <td>", file=sys.stderr)
        return 2
    w = parse_dump(sys.argv[1])
    data = Path(sys.argv[2]).read_bytes()
    td = struct.unpack("<%dI" % (len(data) // 4), data)
    if td[0] != TD_MAGIC or td[1] != 1:
        print("[FAIL] TD not BG1")
        return 1
    zc, nllr, ninfo, iters = td[2], td[6], td[7], td[5]
    llr = [x - (1 << 32) if x & 0x80000000 else x
           for x in td[8:8 + nllr]]
    info = list(td[8 + nllr:8 + nllr + ninfo])
    bits, syn = N.layered_decode(llr, zc, iters=iters, scale=0.75, bg=1)
    exp_hash = fnv_bits(bits)
    errs = []
    if w[0] != MARKER:
        errs.append("marker 0x%08x" % w[0])
    if w[1] != 0:
        errs.append("info mismatches=%d" % w[1])
    if w[2] != zc:
        errs.append("zc %d != %d" % (w[2], zc))
    exp_syn = 1 if syn == 0 else 0
    if w[4] != exp_syn:
        errs.append("syndrome=%d != expected %d" % (w[4], exp_syn))
    if w[5] != exp_hash:
        errs.append("decoded FNV 0x%08x != python 0x%08x" % (w[5], exp_hash))
    if w[6] != fnv_bits(info):
        errs.append("TD info FNV 0x%08x != want 0x%08x" % (w[6], fnv_bits(info)))
    if w[8] != EXIT_MAGIC:
        errs.append("epilogue 0x%x" % w[8])
    if errs:
        print("[FAIL] BG1 tiled zc=%d: %s" % (zc, "; ".join(errs)))
        return 1
    print("[ OK ] BG1 tiled hybrid zc=%d: %d bits bit-exact, iters=%d, cycles=%d"
          % (zc, len(bits), w[3], w[7]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
