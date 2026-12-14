#!/usr/bin/env python3
"""分层对账：整数核逐字一致 / 浮点核按相对误差阈值比较。

结果文件格式（--golden / --mixed）：
    # wlbench result v4: index value
    <index> <value>
每行一个 32-bit 结果字，index 从 0 递增；`#` 开头为注释。

用法：
    mixed_check.py --golden base.txt --mixed vp_result.txt --kind int
    mixed_check.py --golden base.txt --mixed vp_result.txt --kind float --tol-rel 1e-3
    mixed_check.py --golden base.txt --mixed vp_result.txt --kind float \
        --spec ../wlbench_cgra/testbench/contract.gen.py [--skip-cats perf_work]
--spec：加载结果契约模块，按字段类别剔除 --skip-cats 指定的字（默认 perf_work）；
        不给时保持旧行为（全部字参与对账）。
退出码：0 = PASS，1 = FAIL，2 = 用法/文件错误（含 --spec 不可加载）。
"""
from __future__ import annotations

import argparse
import importlib.util
import math
import struct
import sys
from typing import Any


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


def load_spec(path: str) -> Any:
    spec = importlib.util.spec_from_file_location("mixed_check_spec", path)
    if spec is None or spec.loader is None:
        raise ImportError(f"无法构造模块规格：{path}")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def index_cats(mod: Any) -> dict[int, str]:
    """从契约模块的字段定义构造 index -> cat 映射（兼容 contract.gen.py 与 result_spec.py）。"""
    cats: dict[int, str] = {}

    header_fields = getattr(mod, "HEADER_FIELDS", None)
    if header_fields is not None:
        for f in header_fields:
            cats[int(f["index"])] = str(f["cat"])
    else:
        for idx, item in getattr(mod, "HEADER", {}).items():
            cats[int(idx)] = str(item[1])

    fields = getattr(mod, "FIELDS", None)
    if fields is not None:
        for f in fields:
            cats[int(f["index"])] = str(f["cat"])
    else:
        for idx, _name, cat in getattr(mod, "SCALARS", []):
            cats[int(idx)] = str(cat)

    ue_off = int(getattr(mod, "UE_OFF", getattr(mod, "UE_BASE", -1)))
    ue_stride = int(getattr(mod, "UE_STRIDE", 0))
    max_ue = int(getattr(mod, "MAX_UE", 0))
    for ue_field in getattr(mod, "UE_FIELDS", []):
        off, _name, cat = int(ue_field[0]), ue_field[1], str(ue_field[2])
        for ue in range(max_ue):
            cats[ue_off + ue * ue_stride + off] = cat
    return cats


def main() -> int:
    ap = argparse.ArgumentParser(description="分层对账（int 逐字 / float 容差）")
    ap.add_argument("--golden", required=True, help="纯 C 参考结果文件")
    ap.add_argument("--mixed", required=True, help="混合构建结果文件")
    ap.add_argument("--kind", choices=("int", "float"), required=True)
    ap.add_argument("--tol-rel", type=float, default=1e-3, help="float 相对误差阈值")
    ap.add_argument("--spec", help="结果契约模块路径（给了才按类别跳过）")
    ap.add_argument("--skip-cats", default="perf_work", help="逗号分隔的跳过类别（默认 perf_work）")
    args = ap.parse_args()

    skip_cats = [c.strip() for c in args.skip_cats.split(",") if c.strip()]
    skip_indexes: list[int] = []
    if args.spec:
        try:
            mod = load_spec(args.spec)
            cats = index_cats(mod)
        except Exception as e:
            print(f"[ERROR] 无法加载契约 spec「{args.spec}」：{e}", file=sys.stderr)
            return 2

    try:
        golden = load_result(args.golden)
        mixed = load_result(args.mixed)
    except OSError as e:
        print(f"[ERROR] 读取结果文件失败：{e}", file=sys.stderr)
        return 2
    if not golden or not mixed:
        print("[ERROR] 结果文件为空（缺少 index/value 行）", file=sys.stderr)
        return 2

    present = set(golden) | set(mixed)
    indexes = sorted(present)
    if args.spec:
        skip_set = {i for i, cat in cats.items() if cat in skip_cats and i in present}
        skip_indexes = sorted(skip_set)
        if skip_set:
            indexes = [i for i in indexes if i not in skip_set]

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

    rc = 0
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
        rc = 1

    if args.spec:
        label = ",".join(skip_cats)
        detail = ",".join(str(i) for i in skip_indexes) if skip_indexes else "无"
        print(f"[skip] 已排除 {len(skip_indexes)} 个 {label} 字：{detail}")
    return rc


if __name__ == "__main__":
    raise SystemExit(main())