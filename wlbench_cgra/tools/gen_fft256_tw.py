#!/usr/bin/env python3
"""P4.6 / C3: twiddle tables for the tiled FFT256 engine (4 x 8 x 8 mixed-radix DIF).

Layout (32-bit words, little-endian) loaded at WL_FFT256_TW_ADDR (0x80800000):
  stage 1 legacy (radix-4, L=256, M=64): 16 rows x 128 words, base 0（回退路径）。
  stage 2 (radix-8, L=64, M=8): 256 words, base 2048; classic stride-2 layout
    wr[8 rows][16 words] ++ wi[8 rows][16 words]  (row m entry 2*t holds W64^{m*t}).
  stage 1 C3 word-major: 512 words, base 2560。
    block j = 0..7（A 组 j<4 / B 组 j>=4，组内点 m=j%4），每 block 32 个复数
    （2 batch × 16 tile）。word j*64 + 2*(16*batch + tile)（cos）/+1（sin），
    值 = W256^{m*t_total}，t_total = 2*(16*batch + tile) + (j//4)。
    → AGU spair gather（lane=j、beat=tile）8 lanes × 16 beats 搬完整批。
Total 3072 words (12288 B).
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
    words = [0] * 3072
    # ---- stage 1 legacy: 16 rows x 128（C2 回退路径）----
    for lane in range(8):
        b = lane // 4
        m = lane % 4
        for u in range(32):
            t = 2 * u + b
            ang = -2.0 * math.pi * (m * t) / 256.0
            row = lane * 128 + 4 * u
            words[row] = q15(math.cos(ang))
            words[(8 + lane) * 128 + 4 * u] = q15(math.sin(ang))
    # ---- stage 1 C3 word-major: block j, 32 complex (batch 0..1, tile 0..15) ----
    for j in range(8):
        b = j // 4      # A/B 组（fft4x2 的两个 4 点组）
        m = j % 4       # 组内点
        for batch in range(2):
            for t in range(16):
                u = t + 16 * batch
                ang = -2.0 * math.pi * (m * (2 * u + b)) / 256.0
                pos = 2560 + j * 64 + 2 * (16 * batch + t)
                words[pos] = q15(math.cos(ang))
                words[pos + 1] = q15(math.sin(ang))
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
          f"stage1 legacy base 0 (2048), stage2 base {base} (256), "
          f"stage1 word-major base 2560 (512)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
