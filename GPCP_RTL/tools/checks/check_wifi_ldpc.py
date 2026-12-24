#!/usr/bin/env python3
"""Check WiFi LDPC (N648_R12, Z=27) tiled differential bench dump.

Dump layout (64-bit words, low 32 = res[2i], high 32 = res[2i+1]):
  [0]  layers_total (= 12)
  [1]  layers_failed     整层差分失败层数（须为 0）
  [2]  first_bad_layer   (0xFFFFFFFF = 无)
  [3]  first_bad_kind    0=post, 1=msg
  [4]  first_bad_index
  [5]  first_hw / [6] first_gold
  [7]  stub_err
  [8+4k+0] pd, [8+4k+1] cd, [8+4k+2] it_hw, [8+4k+3] it_ref   (k=0..2)
  [20] 0x600D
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
        print("usage: check_wifi_ldpc.py <dump>", file=sys.stderr)
        return 2
    res, exit_code, timeout = parse_dump(sys.argv[1])

    def s32(v):
        return v - (1 << 32) if v >= (1 << 31) else v

    fail = 0
    if timeout != 0:
        print(f"FAIL: timeout={timeout}")
        fail += 1
    if exit_code != 0x600D:
        print(f"FAIL: exit_code={exit_code}")
        fail += 1
    if len(res) < 21:
        print(f"FAIL: dump 字数不足 ({len(res)})")
        return 1

    magic = res[20]
    if magic != 0x600D:
        print(f"FAIL: magic=0x{magic:x} (expect 0x600d)")
        fail += 1

    n_layers = res[0]
    n_failed = res[1]
    stub_err = res[7]
    print(f"WiFi LDPC (N648_R12, Z=27) tiled 差分门：")
    print(f"  整层差分: {n_layers} 层, 失败 {n_failed} 层, stub_err={stub_err}")
    if n_failed:
        print(f"  首个失败: layer={res[2]} kind={'post' if res[3] == 0 else 'msg'} "
              f"idx={res[4]} hw={s32(res[5])} gold={s32(res[6])}")
    ok = True
    if n_layers != 12 or n_failed != 0 or stub_err != 0:
        ok = False
    for k in range(3):
        pd, cd, it_hw, it_ref = res[8 + 4 * k:8 + 4 * k + 4]
        print(f"  解码 case{k} (max_iter={k + 1}): post_diffs={pd} cw_diffs={cd} "
              f"it_hw={it_hw} it_gold={it_ref}")
        if pd or cd or it_hw != it_ref:
            ok = False
    if not ok:
        fail += 1
    print("[PASS]" if fail == 0 else "[FAIL]")
    return 0 if fail == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
