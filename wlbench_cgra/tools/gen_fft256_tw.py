#!/usr/bin/env python3
"""P4.6: twiddle tables for the tiled FFT256 engine (4 x 8 x 8 mixed-radix DIF).

Layout (32-bit words, little-endian) loaded at WL_FFT256_TW_ADDR (0x80800000):
  stage 1 (radix-4, L=256, M=64): 16 rows x 128 words, base 0.
    Each tile handles two 4-point blocks (A: t=2u, B: t=2u+1, u=0..31 over 2
    batches with G_SRC shifted 64 words).  cmul16x8 lane complex index i
    (0..7) maps to (block b=i//4, output m=i%4).  Row i (wr) / 8+i (wi) stores
    at word offset 4*u_total the Q15 of W256^{m * (2*u_total + b)}.
  stage 2 (radix-8, L=64, M=8): 256 words, base 2048; classic stride-2 layout
    wr[8 rows][16 words] ++ wi[8 rows][16 words]  (row m entry 2*t holds W64^{m*t}).
Total 2304 words (9216 B).
"""
import math
import struct
import sys
from pathlib import Path


def q15(v: float) -> int:
    q = int(round(v * 32768.0))
    return 32767 if q >= 32768 else (-32768 if q < -32768 else q)


def main() -> int:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("build/fft/fft256_tw.bin")
    out.parent.mkdir(parents=True, exist_ok=True)
    words = [0] * 2304
    # ---- stage 1: 16 rows x 128 ----
    for lane in range(8):
        b = lane // 4
        m = lane % 4
        for u in range(32):
            t = 2 * u + b
            ang = -2.0 * math.pi * (m * t) / 256.0
            row = lane * 128 + 4 * u
            words[row] = q15(math.cos(ang))
            words[(8 + lane) * 128 + 4 * u] = q15(math.sin(ang))
    # ---- stage 2: base 2048, wr 128 words then wi 128 words ----
    base = 2048
    M = 8
    for m in range(8):
        for t in range(M):
            ang = -2.0 * math.pi * (m * t) / 64.0
            words[base + m * 2 * M + 2 * t] = q15(math.cos(ang))
            words[base + 128 + m * 2 * M + 2 * t] = q15(math.sin(ang))
    buf = b"".join(struct.pack("<i", w) for w in words)
    out.write_bytes(buf)
    print(f"[fft256_tw] {out}: {len(words)} words ({len(buf)} bytes), "
          f"stage1 base 0 (2048), stage2 base {base} (256)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
