#!/usr/bin/env python3
"""R2.0 FFT64 全流水软件原型检查器。

结果 10 字：
  [0] MAGIC 0x46503230  [1] schema=1
  [2] diff  [3] first_bad  [4] batches  [5] symbols
  [6] cycles_total  [7] cycles_per_batch  [8] stub_err  [9] 0x600D  [10..13] debug got/exp re/im
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x46503230
WORDS = 16
MAX_CYCLES_PER_BATCH = 60000   # R2.0 host 串链：含 16 tile 上传/下载；R2.1 硬件序列后收紧


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_fft_pipeline.py <dump>")
        return 2
    st = parse_dump(sys.argv[1])
    w = words32(st)[:WORDS]
    checks = [
        ("MAGIC", w[0] == MAGIC),
        ("schema", w[1] == 1),
        ("bit-exact diff=0", w[2] == 0),
        ("stub_err=0", w[8] == 0),
        (f"cycles/batch {w[7]} <= {MAX_CYCLES_PER_BATCH}", 1 <= w[7] <= MAX_CYCLES_PER_BATCH),
        ("EPI", w[9] == 0x600D),
    ]
    bad = [n for n, ok in checks if not ok]
    print("FFT64 R2.0 pipeline (stage1->copy->shuffle->cmul->stage2):")
    for n, ok in checks:
        print(f"  {'PASS' if ok else 'FAIL'}  {n}")
    print(f"  batches={w[4]} symbols={w[5]} cycles_total={w[6]} first_bad={w[3]}")
    if bad:
        print(f"RESULT: FAIL ({', '.join(bad)})")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
