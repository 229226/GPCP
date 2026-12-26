#!/usr/bin/env python3
"""Generate an LTE Turbo (K=104) test TD for the P4.2 CPU reference bench.

Uses the existing protocol model `GPCP_RTL/proto/models/lte_pdsch.py`:
  transmit bits -> QPP+RSC encode -> rate match -> BPSK LLR + seeded AWGN
  -> de-rate-match -> turbo_decode (expected hard bits).

TD layout (little-endian):
  32B header: magic 0x42555254, K, NPOL, iters, E, 0, 0, 0
  3*NPOL IEEE-754 doubles: d0, p1, p2
  NPOL uint32 expected hard bits (0/1)
"""
from __future__ import annotations

import os
import random
import struct
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
_PROTO_MODELS = Path(__file__).resolve().parents[3] / "GPCP_RTL" / "proto" / "models"
sys.path.insert(0, str(_PROTO_MODELS))
import lte_pdsch as M  # noqa: E402

MAGIC = 0x42555254


def make_td(seed=0x1234, sigma=2.0, amp=8.0, iters=8):
    tb = M.build_tb(seed=0x1234)
    info = tb + M.crc24a(tb)
    d0, p1, p2 = M.turbo_encode(info)
    e = M.rate_match(d0, p1, p2, M.RV)
    rnd = random.Random(seed)
    llr = [(1.0 - 2.0 * b) * amp + rnd.gauss(0.0, sigma) for b in e]
    ed0, ep1, ep2 = M.de_rate_match(llr)
    hard = M.turbo_decode((ed0, ep1, ep2), iters=iters)
    header = [MAGIC, M.K, M.NPOL, iters, M.E_BITS, 0, 0, 0]
    blob = struct.pack("<8I", *header)
    blob += struct.pack("<%dd" % (3 * M.NPOL), *(ed0 + ep1 + ep2))
    blob += struct.pack("<%dI" % M.NPOL, *[int(b) for b in hard])
    return blob, hard, tb, info


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "build/ldpc/lte_turbo.td"
    seed = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x1234
    sigma = float(sys.argv[3]) if len(sys.argv) > 3 else 2.0
    iters = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    blob, hard, tb, info = make_td(seed, sigma, iters=iters)
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    Path(out).write_bytes(blob)
    crc_ok = M.crc24a([int(x) for x in hard[:M.A_TB]]) == \
        [int(x) for x in hard[M.A_TB:M.A_TB + M.CRC_LEN]]
    print(f"wrote {out}: K={M.K} NPOL={M.NPOL} iters={iters} sigma={sigma} "
          f"TB_match={list(hard[:M.A_TB]) == tb} crc_ok={crc_ok}")


if __name__ == "__main__":
    main()
