#!/usr/bin/env python3
"""分层对账：整数核逐字一致 / 浮点核按相对误差阈值比较。

结果文件格式（--golden / --mixed）：
    # wlbench result v4: index value
    <index> <value>
每行一个 32-bit 结果字，index 从 0 递增；`#` 开头为注释。

用法：
    mixed_check.py --golden base.txt --mixed vp_result.txt --kind int
    mixed_check.py --golden base.txt --mixed vp_result.txt --kind float --tol-rel 1e-3
退出码：0 = PASS，1 = FAIL，2 = 用法/文件错误。
"""
from __future__ import annotations

import argparse
import math
import struct
import sys


def load_result(path: str) -> dict[int, int]:
    out: dict[int, int] = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        p = line.split()
        if len(p) >= 2 and p[0].lstrip("+-").isdigit():
            out[int(p[0])] = int(p[1]) & 0xFFFFFFFF
    return out


def as_f32(v: int) -> float:
    return struct.unpack("<f", struct.pack("<I", v & 0xFFFFFFFF))[0]


def rel_int(a: int, b: int) -> float:
    return abs(a - b) / float(max(abs(a), abs(b), 1))


def rel_float(a: int, b: int) -> float:
    """把结果字按 IEEE754 单精度解释后求相对误差；不可解释时退回整数相对误差。"""
    fa, fb = as_f32(a), as_f32(b)
    if math.isfinite(fa) and math.isfinite(fb) and max(abs(fa), abs(fb)) > 0.0:
        return abs(fa - fb) / max(abs(fa), abs(fb))
    return rel_int(a, b)


def main() -> int:
    ap = argparse.ArgumentParser(description="分层对账（int 逐字 / float 容差）")
    ap.add_argument("--golden", required=True, help="纯 C 参考结果文件")
    ap.add_argument("--mixed", required=True, help="混合构建结果文件")
    ap.add_argument("--kind", choices=("int", "float"), required=True)
    ap.add_argument("--tol-rel", type=float, default=1e-3, help="float 相对误差阈值")
    args = ap.parse_args()

    try:
        golden = load_result(args.golden)
        mixed = load_result(args.mixed)
    except OSError as e:
        print(f"[ERROR] 读取结果文件失败：{e}", file=sys.stderr)
        return 2
    if not golden or not mixed:
        print("[ERROR] 结果文件为空（缺少 index/value 行）", file=sys.stderr)
        return 2

    indexes = sorted(set(golden) | set(mixed))
    diffs: list[tuple[int, int | None, int | None, float]] = []
    for idx in indexes:
        a = golden.get(idx)
        b = mixed.get(idx)
        if a is None or b is None:
            diffs.append((idx, a, b, math.inf))
            continue
        if a == b:
            continue
        if args.kind == "int":
            if a != b:
                diffs.append((idx, a, b, rel_int(a, b)))
        else:
            r = rel_float(a, b)
            if r > args.tol_rel:
                diffs.append((idx, a, b, r))

    total = len(indexes)
    matched = total - len(diffs)
    tag = "PASS" if not diffs else "FAIL"
    mode = "int 逐字" if args.kind == "int" else f"float 容差(tol_rel={args.tol_rel:g})"
    print(f"[{tag}] {mode} 对账：{matched}/{total} 字一致")

    if diffs:
        print(f"首差异（最多显示 8 条，共 {len(diffs)} 条）：")
        for idx, a, b, r in diffs[:8]:
            ga = "缺失" if a is None else f"0x{a:08x}"
            mb = "缺失" if b is None else f"0x{b:08x}"
            if math.isinf(r):
                print(f"  word[{idx}] golden={ga} mixed={mb} （索引缺失）")
            elif args.kind == "int":
                print(f"  word[{idx}] golden={ga}({a}) mixed={mb}({b})")
            else:
                print(f"  word[{idx}] golden={ga} mixed={mb} rel={r:.3e}")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())