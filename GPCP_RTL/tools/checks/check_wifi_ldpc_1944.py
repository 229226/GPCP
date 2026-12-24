#!/usr/bin/env python3
"""Check WiFi LDPC N1944_R12 (Z=81) tiled differential bench dump.

Layout (32-bit result words, packed as 64-bit dump words low/high):
  [0]  n (=1944)      [1] stub_err
  [4+4k+0] post_diffs [4+4k+1] cw_diffs [4+4k+2] it_hw [4+4k+3] it_ref
  [16] 0x600D
"""
import sys


def parse_dump(path):
    words = []
    exit_code = None
    timeout = None
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            parts = line.split()
            if not parts:
                continue
            if parts[0] == "word":
                words.append(int(parts[2], 16))
            elif parts[0] == "exit_code":
                exit_code = int(parts[1], 16)
            elif parts[0] == "timeout":
                timeout = int(parts[1])
    res = []
    for w in words:
        res.append(w & 0xFFFFFFFF)
        res.append((w >> 32) & 0xFFFFFFFF)
    return res, exit_code, timeout


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: check_wifi_ldpc_1944.py <dump>", file=sys.stderr)
        return 2
    res, exit_code, timeout = parse_dump(sys.argv[1])
    fail = 0
    if timeout != 0:
        print(f"FAIL: timeout={timeout}")
        fail += 1
    if exit_code != 0x600D:
        print(f"FAIL: exit_code={exit_code}")
        fail += 1
    if len(res) < 17:
        print(f"FAIL: dump 字数不足 ({len(res)})")
        return 1
    magic = res[16]
    print("WiFi LDPC N1944_R12 (Z=81) 第三描述表实例差分门：")
    print(f"  n={res[0]} stub_err={res[1]} magic=0x{magic:x}")
    if magic != 0x600D:
        print(f"FAIL: magic=0x{magic:x} (expect 0x600d)")
        fail += 1
    if res[0] != 1944:
        print(f"FAIL: n={res[0]} (expect 1944)")
        fail += 1
    if res[1] != 0:
        print(f"FAIL: stub_err={res[1]}")
        fail += 1
    for k in range(3):
        pd, cd, it_hw, it_ref = res[4 + 4 * k:8 + 4 * k]
        print(f"  解码 case{k} (max_iter={k + 1}): post_diffs={pd} "
              f"cw_diffs={cd} it_hw={it_hw} it_gold={it_ref}")
        if pd or cd or it_hw != it_ref:
            fail += 1
    print("[PASS]" if fail == 0 else "[FAIL]")
    return 0 if fail == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
