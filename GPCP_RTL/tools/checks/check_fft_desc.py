#!/usr/bin/env python3
"""FFT 描述符 0x0700 骨架测试检查器（P2.R1b）。

解析 `--dump` 的 12 个结果字：
  [0] MAGIC 0x46464431, [1] schema=1
  [2..6] src/dst/nsym/out/uop 读写 ok
  [7] end_done, [8] cycle_cnt, [9] end_error
  [10] op1_error | (err_code<<16), [11] 0x600D
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x46464431
WORDS = 12


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_fft_desc.py <dump>")
        return 2
    st = parse_dump(sys.argv[1])
    w = words32(st)[:WORDS]
    checks = [
        ("MAGIC", w[0] == MAGIC),
        ("schema", w[1] == 1),
        ("src_ok", w[2] == 1),
        ("dst_ok", w[3] == 1),
        ("nsym_ok", w[4] == 1),
        ("out_ok", w[5] == 1),
        ("uop_ok", w[6] == 1),
        ("end_done", w[7] == 1),
        ("end_error=0", w[9] == 0),
        ("op1_error", (w[10] & 1) == 1),
        ("op1_err_code=3", ((w[10] >> 16) & 0xFFFF) == 3),
        ("EPI", w[11] == 0x600D),
    ]
    bad = [n for n, ok in checks if not ok]
    print("FFT descriptor 0x0700 skeleton:")
    for n, ok in checks:
        print(f"  {'PASS' if ok else 'FAIL'}  {n}")
    print(f"  cycle_cnt = {w[8]}")
    if bad:
        print(f"RESULT: FAIL ({', '.join(bad)})")
        return 1
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
