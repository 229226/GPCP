#!/usr/bin/env python3
"""LDPC 内核行常量一致性检查。

`wlbench_cgra/core/wl_ldpc_cgra.c` 里硬编码了 5 个小层内核的 IMEM 起始行，
以及大层合并链的起始行/拍数。这些值必须与 cgracc emit 的
`cgracc/build/wb_cgra_tiled/host_stubs.c`（cgracc_imem_base_row + CHAIN-ROOT
注释）和 `kernels.h`（*_CYCLES_TOTAL）完全一致，否则运行时 run_row 指到
错误的微码，表现为整层/整链路全错（2026-12-25 L1 msgpack 尝试即因此失败）。

用法：
    python3 tools/check_ldpc_kernel_map.py
    python3 tools/check_ldpc_kernel_map.py --json docs/reports/ldpc-kernel-map.json

退出码 0 = 全部一致；1 = 有不一致（打印 expected/actual）。
"""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "cgracc/build/wb_cgra_tiled/manifest.json"
STUBS = ROOT / "cgracc/build/wb_cgra_tiled/host_stubs.c"
KERNELS_H = ROOT / "cgracc/build/wb_cgra_tiled/kernels.h"
LDPC_C = ROOT / "wlbench_cgra/core/wl_ldpc_cgra.c"

SMALL = [
    # (manifest name, macro prefix)
    ("wl_tslice_ldpc6", "WL_TSLICE_LDPC6"),
    ("wl_tslice_ldpc6_i0", "WL_TSLICE_LDPC6_I0"),
    ("wl_tslice_ldpc4_i0", "WL_TSLICE_LDPC4_I0"),
    ("wl_tslice_ldpc3_i0", "WL_TSLICE_LDPC3_I0"),
    ("wl_tslice_ldpc5_i0", "WL_TSLICE_LDPC5_I0"),
]
DEG8_MEMBERS = [
    "wl_tslice_ldpcst4_b",
    "wl_tslice_ldpcst4",
    "wl_tslice_ldpcmerge_ab",
    "wl_tslice_ldpcap4",
    "wl_tslice_ldpcap4_b",
]


def fail(msg: str) -> None:
    print(f"[FAIL] {msg}")


def load_rows() -> list[dict]:
    manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
    stubs = STUBS.read_text(encoding="utf-8", errors="ignore")
    m = re.search(r"cgracc_imem_base_row\[\d+\]\s*=\s*\{([^}]*)\}", stubs)
    if not m:
        raise SystemExit("host_stubs.c 中找不到 cgracc_imem_base_row")
    bases = [int(x) for x in re.findall(r"\d+", m.group(1))]
    if len(bases) != len(manifest):
        raise SystemExit(f"基址数组长度 {len(bases)} != manifest {len(manifest)}")
    rows = []
    for k, base in zip(manifest, bases):
        rows.append({
            "name": k["name"],
            "base": base,
            "rows": sum(int(x) for x in k.get("segments", [])),
        })
    return rows


def parse_kernel_cycles() -> dict[str, int]:
    text = KERNELS_H.read_text(encoding="utf-8", errors="ignore")
    out = {}
    for name, prefix in SMALL:
        m = re.search(r"#define\s+%s_CYCLES_TOTAL\s+(\d+)" % prefix, text)
        if m:
            out[name] = int(m.group(1))
    return out


def parse_chain(stubs_text: str) -> dict:
    m = re.search(
        r"CHAIN-ROOT\s+row=(\d+)\s+cycles=(\d+)\s+span=(\d+)\s+members=([^\s]+)\s+bases=([0-9,]+)",
        stubs_text,
    )
    if not m:
        raise SystemExit("host_stubs.c 中找不到 CHAIN-ROOT 注释")
    members = m.group(4).split(",")
    bases = [int(x) for x in m.group(5).split(",")]
    return {
        "start": int(m.group(1)),
        "cycles": int(m.group(2)),
        "span": int(m.group(3)),
        "members": dict(zip(members, bases)),
    }


def parse_macros() -> dict[str, int]:
    text = LDPC_C.read_text(encoding="utf-8", errors="ignore")
    names = [
        "WL_TSLICE_LDPC6_ROW", "WL_TSLICE_LDPC6_CYCLES",
        "WL_TSLICE_LDPC6_I0_ROW", "WL_TSLICE_LDPC6_I0_CYCLES",
        "WL_TSLICE_LDPC4_I0_ROW", "WL_TSLICE_LDPC4_I0_CYCLES",
        "WL_TSLICE_LDPC3_I0_ROW", "WL_TSLICE_LDPC3_I0_CYCLES",
        "WL_TSLICE_LDPC5_I0_ROW", "WL_TSLICE_LDPC5_I0_CYCLES",
        "WL_TSLICE_LDPCBIG_ROW", "WL_TSLICE_LDPCBIG_CYCLES",
        "WL_TSLICE_LDPCBIG8_CYCLES",
    ]
    out = {}
    for n in names:
        m = re.search(r"#define\s+%s\s+(\d+)u?" % re.escape(n), text)
        if m:
            out[n] = int(m.group(1))
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--json", help="把检查结果写到 JSON")
    args = ap.parse_args()

    rows = load_rows()
    by_name = {r["name"]: r for r in rows}
    cycles = parse_kernel_cycles()
    stubs_text = STUBS.read_text(encoding="utf-8", errors="ignore")
    chain = parse_chain(stubs_text)
    macros = parse_macros()

    errors = 0
    checks = []

    def check(label: str, actual, expected) -> None:
        nonlocal errors
        ok = actual == expected
        checks.append({"item": label, "actual": actual, "expected": expected, "ok": ok})
        if not ok:
            errors += 1
            fail(f"{label}: actual={actual} expected={expected}")

    for name, prefix in SMALL:
        r = by_name.get(name)
        if not r:
            fail(f"manifest 中缺少 {name}")
            errors += 1
            continue
        check(f"{prefix}_ROW", macros.get(f"{prefix}_ROW"), r["base"])
        check(f"{prefix}_CYCLES", macros.get(f"{prefix}_CYCLES"), cycles.get(name))

    # 大层链
    check("WL_TSLICE_LDPCBIG_ROW", macros.get("WL_TSLICE_LDPCBIG_ROW"), chain["start"])
    check("WL_TSLICE_LDPCBIG_CYCLES", macros.get("WL_TSLICE_LDPCBIG_CYCLES"), chain["cycles"])
    deg8 = sum(by_name[n]["rows"] for n in DEG8_MEMBERS) + len(DEG8_MEMBERS)
    check("WL_TSLICE_LDPCBIG8_CYCLES", macros.get("WL_TSLICE_LDPCBIG8_CYCLES"), deg8)

    # patch 行 = merge_ab 基址 + rows-1
    ma = by_name["wl_tslice_ldpcmerge_ab"]
    m = re.search(
        r"target_patch_imem_row_bcast\(CGRA_TARGET_BASE,\s*(\d+)u?,\s*deg == 8",
        stubs_text,
    )
    patch_row = int(m.group(1)) if m else None
    check("wl_tslice_ldpcbig_patch row", patch_row, ma["base"] + ma["rows"] - 1)

    print("\nLDPC kernel map:")
    for r in rows:
        if r["name"].startswith("wl_tslice_ldpc"):
            print(f"  {r['name']:32s} base={r['base']:3d} rows={r['rows']:3d}")
    print(f"  big chain start={chain['start']} cycles={chain['cycles']} span={chain['span']}")

    doc = {
        "schema": "gpcp.ldpc-kernel-map/1",
        "checks": checks,
        "errors": errors,
        "chain": chain,
        "kernels": rows,
    }
    if args.json:
        p = Path(args.json)
        if not p.is_absolute():
            p = ROOT / p
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    if errors:
        print(f"\nLDPC KERNEL MAP RESULT: FAIL ({errors} mismatch)")
        return 1
    print(f"\nLDPC KERNEL MAP RESULT: PASS ({len(checks)} checks)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
