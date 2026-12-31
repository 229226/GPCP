#!/usr/bin/env python3
"""P4.5 S1: twiddle tables for the tiled FFT4096 engine (8^4 radix-8 DIF).

AGU-friendly layout (32-bit words, little-endian), loaded at WL_FFT4096_TW_ADDR
(0x80700000) and consumed by wl_tiled_fft4096.c:

  AGU 以固定 TSTEP=2 读取（不切换 TSTEP）：每级表按"隔字展开"存放，
  表项索引 2*t 存 W^{m*t}，奇数位填 0。
  level 0 (L=4096, M=512): base 0      wr[m=0..7][2t] (8*1024) then wi (8*1024)
  level 1 (L=512,  M=64 ): base 16384  wr[m=0..7][2t] (8*128)  then wi (8*128)
  level 2 (L=64,   M=8  ): base 18432  wr[m=0..7][2t] (8*16)   then wi (8*16)

  C4 W-spair 区（追加，旧区完全不动）：base 32768/40960/41984（L0/L1/L2），
  每表 [m][t] 的 (wr,wi) 相邻成 8B 对：word = base + m*2M + 2t（wr）/+1（wi），
  供 AGU spair（lane=m、beat=t）8B/beat 搬到 bank0/bank1 word m。

  W_L^{m*t} = exp(-2*pi*i*m*t/L) in Q15 (same q15() rounding as fft_plan.py).
  m=0 stored as (32767, 0): with |z|<=16384, (z*32767 + 16384) >> 15 == z.
"""
import math
import struct
import sys
from pathlib import Path


def q15(v: float) -> int:
    q = int(round(v * 32768.0))
    return 32767 if q >= 32768 else (-32768 if q < -32768 else q)


LEVELS = [(4096, 0), (512, 16384), (64, 18432)]
XPAIR_BASES = {4096: 32768, 512: 40960, 64: 41984}


def main() -> int:
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("build/fft/fft4096_tw.bin")
    out.parent.mkdir(parents=True, exist_ok=True)
    words = []
    for L, _base in LEVELS:
        M = L // 8
        wr, wi = [], []
        for m in range(8):
            for t2 in range(2 * M):
                if t2 & 1:
                    wr.append(0); wi.append(0)
                else:
                    t = t2 >> 1
                    ang = -2.0 * math.pi * (m * t) / L
                    wr.append(q15(math.cos(ang)))
                    wi.append(q15(math.sin(ang)))
        words += wr + wi
    # ---- C4 W-spair 区：追加 [m][t] (wr,wi) 成对布局（旧区保持原样）----
    words += [0] * (32768 - len(words))
    for L, _base in LEVELS:
        M = L // 8
        base = XPAIR_BASES[L]
        seg = [0] * (16 * M)
        for m in range(8):
            for t in range(M):
                ang = -2.0 * math.pi * (m * t) / L
                seg[m * 2 * M + 2 * t] = q15(math.cos(ang))
                seg[m * 2 * M + 2 * t + 1] = q15(math.sin(ang))
        need = base + len(seg)
        if len(words) < need:
            words += [0] * (need - len(words))
        words[base:need] = seg
    buf = b"".join(struct.pack("<i", w) for w in words)
    out.write_bytes(buf)
    print(f"[fft4096_tw] {out}: {len(words)} words ({len(buf)} bytes), "
          f"level bases {[b for _, b in LEVELS]}, W-spair bases {XPAIR_BASES}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
