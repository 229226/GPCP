#!/usr/bin/env python3
"""WiFi LDPC 两个 CGRA 微码（wifi_vn / wifi_cn8_wb）自检判定器。

结果区（32-bit）：
  0 magic 'WLKT'  1 vn_diff  2 cn_diff  3 errors
  4 vn_cycles     5 cn_cycles 6 0x600D
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x574C4B54  # 'WLKT'


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    a = ap.parse_args()
    st = parse_dump(a.dump)
    w = words32(st)
    if len(w) < 7:
        print(f"[FAIL] dump 只有 {len(w)} 个 32-bit 字，至少 7")
        return 1
    magic, vn_diff, cn_diff, errs, vn_cyc, cn_cyc, epi = w[:7]
    ok = True
    for name, got, want in (
        ("exit_code", st.get("exit_code"), 0x600D),
        ("timeout", st.get("timeout"), 0),
        ("magic", hex(magic), hex(MAGIC)),
        ("vn_diff", vn_diff, 0),
        ("cn_diff", cn_diff, 0),
        ("errors", errs, 0),
        ("end word", epi, 0x600D),
    ):
        good = got == want
        print(f"[{'OK' if good else 'FAIL'}] {name}: got={got} want={want}")
        ok = ok and good
    print(f"wifi_vn cycles={vn_cyc}  wifi_cn8_wb cycles={cn_cyc}")
    print("[PASS] WiFi LDPC CGRA 微码自检" if ok else "[FAIL] WiFi LDPC CGRA 微码自检")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
