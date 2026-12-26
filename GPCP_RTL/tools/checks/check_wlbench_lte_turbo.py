#!/usr/bin/env python3
"""Check run-wlbench-lte-turbo: SoC LTE Turbo CPU decoder vs proto model."""
import struct
import sys
from pathlib import Path

MODELS = Path(__file__).resolve().parents[2] / "proto" / "models"
sys.path.insert(0, str(MODELS))
import lte_pdsch as M  # noqa: E402

MARKER = 0x5255544C
EXIT_MAGIC = 0x600D
TD_MAGIC = 0x42555254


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
        print("usage: check_wlbench_lte_turbo.py <dump> <td>", file=sys.stderr)
        return 2
    w = parse_dump(sys.argv[1])
    data = Path(sys.argv[2]).read_bytes()
    hdr = struct.unpack("<8I", data[:32])
    if hdr[0] != TD_MAGIC:
        print("[FAIL] TD magic")
        return 1
    k, npol, iters, e = hdr[1], hdr[2], hdr[3], hdr[4]
    d = struct.unpack("<%dd" % (3 * npol), data[32:32 + 24 * npol])
    expected = list(struct.unpack("<%dI" % npol,
                                  data[32 + 24 * npol:32 + 24 * npol + npol * 4]))
    # independent re-derivation from the stored LLR triple via proto model
    py_hard = M.turbo_decode((list(d[:npol]), list(d[npol:2 * npol]),
                              list(d[2 * npol:])), iters=iters)
    exp_hash = fnv_bits(py_hard)
    errs = []
    if w[0] != MARKER:
        errs.append("marker 0x%08x" % w[0])
    if w[1] != 0:
        errs.append("mismatches=%d" % w[1])
    if w[2] != npol:
        errs.append("NPOL %d != %d" % (w[2], npol))
    if w[3] != iters:
        errs.append("iters %d != %d" % (w[3], iters))
    if w[4] != exp_hash or w[5] != exp_hash:
        errs.append("FNV hard=0x%08x td=0x%08x python=0x%08x"
                    % (w[4], w[5], exp_hash))
    if expected != py_hard:
        errs.append("TD expected bits != proto model")
    if w[7] != EXIT_MAGIC:
        errs.append("epilogue 0x%x" % w[7])
    if errs:
        print("[FAIL] LTE Turbo: " + "; ".join(errs))
        return 1
    tb_ok = list(py_hard[:80])  # TB check done in generator; here hard bits only
    print("[ OK ] LTE Turbo K=%d NPOL=%d iters=%d: %d hard bits bit-exact "
          "(cycles=%d, TB_prefix_ones=%d)"
          % (k, npol, iters, npol, w[6], sum(tb_ok)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
