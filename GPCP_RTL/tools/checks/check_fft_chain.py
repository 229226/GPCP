#!/usr/bin/env python3
"""R2.2 FFT64 全流水硬件串链检查器（含 BFP）。

结果 14 字：
  [0] MAGIC 0x46434831  [1] schema=1
  [2] diff  [3] first_bad  [4] batches  [5] symbols
  [6] cycles_total  [7] cycles_per_batch  [8] stub_err  [9] 0x600D
  [10] chain_core_total  [11] chain_core_per_batch  [12] last_seq_status  [13] stage1 回读
  [14] BFP 移位量回读 diff  [15] BFP 首个不一致 (s*8+k0)
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x46434831
WORDS = 16
MAX_CHAIN_CORE_PER_BATCH = 2000   # 数据面 995 + 序列器开销；远低于 host 串链 53.7k
MAX_CYCLES_PER_BATCH = 60000      # 含主机上传/下载；R2.1 核心指标是 chain_core


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_fft_chain.py <dump>")
        return 2
    st = parse_dump(sys.argv[1])
    w = words32(st)[:WORDS]
    checks = [
        ("MAGIC", w[0] == MAGIC),
        ("schema", w[1] == 1),
        ("bit-exact diff=0", w[2] == 0),
        ("stub_err=0", w[8] == 0),
        ("EPI", w[9] == 0x600D),
        ("seq done", (w[12] & 0x2) == 0x2 and (w[12] & 0x1) == 0),
        ("segmented self-checks", w[13] == 0),
        ("BFP shift readback matches golden", w[14] == 0),
        (f"chain core {w[11]} <= {MAX_CHAIN_CORE_PER_BATCH}", 1 <= w[11] <= MAX_CHAIN_CORE_PER_BATCH),
        (f"cycles/batch {w[7]} <= {MAX_CYCLES_PER_BATCH}", 1 <= w[7] <= MAX_CYCLES_PER_BATCH),
    ]
    bad = [n for n, ok in checks if not ok]
    print("FFT64 R2.2 hardware chain (one 0x0540 descriptor per batch, incl. BFP):")
    for n, ok in checks:
        print(f"  {'PASS' if ok else 'FAIL'}  {n}")
    print(f"  batches={w[4]} symbols={w[5]} cycles_total={w[6]} "
          f"core_total={w[10]} first_bad={w[3]}")
    if bad:
        print(f"RESULT: FAIL ({', '.join(bad)})")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
