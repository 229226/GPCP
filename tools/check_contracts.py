#!/usr/bin/env python3
"""P0.3 四份契约校验器。

检查：
  1. docs/contracts/arch.yaml / abi.md / bench.md / compiler.md 均存在且版本 0.1.0；
  2. arch.yaml 的 tile 数、SPAD 字数、IMEM 深度、指令字段与 RTL/target config 一致；
  3. abi.md 覆盖 HAL 入口、参数类型、SPAD 布局、manifest 字段；
  4. bench.md 覆盖 WL v5 结果字、结果区部署、golden、E0-E4 规则；
  5. compiler.md 覆盖 irscan 全部 blocker 分类与产物格式。

用法：
    python3 tools/check_contracts.py
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CONTRACTS = ROOT / "docs" / "contracts"
ARCH = CONTRACTS / "arch.yaml"
ABI = CONTRACTS / "abi.md"
BENCH = CONTRACTS / "bench.md"
COMPILER = CONTRACTS / "compiler.md"
VERSION = "0.3.0"

errors: list[str] = []
warnings: list[str] = []


def fail(msg: str) -> None:
    errors.append(msg)
    print(f"[FAIL] {msg}")


def warn(msg: str) -> None:
    warnings.append(msg)
    print(f"[WARN] {msg}")


def require_file(p: Path, label: str) -> bool:
    if not p.is_file():
        fail(f"缺少 {label}: {p.relative_to(ROOT)}")
        return False
    if p.stat().st_size < 300:
        fail(f"{label} 文件过小（{p.stat().st_size} bytes）")
        return False
    return True


def read_text(p: Path) -> str:
    return p.read_text(encoding="utf-8", errors="replace")


def check_version_md(p: Path, label: str) -> None:
    text = read_text(p)
    if not re.search(r"Contract version:\s*" + re.escape(VERSION), text):
        fail(f"{label} 缺少 'Contract version: {VERSION}'")


def check_arch() -> None:
    if not require_file(ARCH, "arch.yaml"):
        return
    text = read_text(ARCH)
    try:
        a = json.loads(text)
    except json.JSONDecodeError as e:
        fail(f"arch.yaml 不是 JSON/YAML 兼容格式: {e}")
        return
    if a.get("contract_version") != VERSION:
        fail(f"arch.contract_version={a.get('contract_version')!r} != {VERSION}")
    if a.get("target") != "gpcp_4x4_tiled":
        fail(f"arch.target={a.get('target')!r} != gpcp_4x4_tiled")

    # target_tiled.yaml 事实值
    tt = read_text(ROOT / "GPCP_RTL/cgra/target_tiled.yaml")

    def tt_int(key: str) -> int | None:
        m = re.search(r"(?m)^\s*" + re.escape(key) + r"\s*:\s*(\d+)", tt)
        return int(m.group(1)) if m else None

    rows = tt_int("rows")
    cols = tt_int("cols")
    tiles = tt_int("tiles")
    banks = tt_int("banks")
    wpb = tt_int("words_per_bank")
    max_cycles = tt_int("max_cycles")
    pe_regs = tt_int("regs")
    m = re.search(r"(?m)^\s*clock_hz\s*:\s*(\d+)", tt)
    clock_hz = int(m.group(1)) if m else None
    checks = [
        ("array.rows", a.get("array", {}).get("rows"), rows),
        ("array.cols", a.get("array", {}).get("cols"), cols),
        ("array.tiles", a.get("array", {}).get("tiles"), tiles),
        ("array.pe_regs", a.get("array", {}).get("pe_regs"), pe_regs),
        ("spad.tiles", a.get("spad", {}).get("tiles"), tiles),
        ("spad.banks_per_tile", a.get("spad", {}).get("banks_per_tile"), 2),
        ("spad.words_per_bank", a.get("spad", {}).get("words_per_bank"), wpb),
        ("imem.max_run_cycles_target_yaml", a.get("imem", {}).get("max_run_cycles_target_yaml"), max_cycles),
        ("clocks.soc_clk_hz", a.get("clocks", {}).get("soc_clk_hz"), clock_hz),
    ]
    for name, got, want in checks:
        if want is not None and got != want:
            fail(f"arch.{name}={got!r} != target_tiled.yaml {want!r}")
    # 总字数推导
    sp = a.get("spad", {})
    total = sp.get("words_per_tile", 0) * sp.get("tiles", 0)
    if total != 2048:
        fail(f"arch SPAD 推导 total_words={total} != 2048")
    if sp.get("words_per_tile") != sp.get("banks_per_tile", 0) * sp.get("words_per_bank", 0):
        fail("arch.spad.words_per_tile != banks_per_tile * words_per_bank")
    if a.get("array", {}).get("npes") != 16:
        fail("arch.array.npes != 16")
    if a.get("imem", {}).get("per_tile_rows") != 512 or a.get("imem", {}).get("slot_bits") != 64:
        fail("arch.imem per_tile_rows/slot_bits != 512x64")

    # RTL 事实值
    rtl = read_text(ROOT / "GPCP_RTL/rtl/cgra/cgra_top_tiled.sv")
    rtl_checks = {
        "N=4": r"localparam\s+int\s+N\s*=\s*4\s*;",
        "imem 512x64": r"logic\s*\[63:0\]\s+imem\s*\[0:511\]\s*;",
        "jmp bit34": r"assign\s+jmp_q\s*=\s*inst_q\[34\]",
        "jtgt [45:35]": r"assign\s+jtgt_q\s*=\s*inst_q\[45:35\]",
        "op [33:30]+bit46": r"assign\s+op\s*=\s*\{inst_q\[46\],\s*inst_q\[33:30\]\}",
        "src_a [29:25]": r"assign\s+src_a\s*=\s*inst_q\[29:25\]",
        "src_b [24:20]": r"assign\s+src_b\s*=\s*inst_q\[24:20\]",
        "dst [19:16]": r"assign\s+dst\s*=\s*inst_q\[19:16\]",
        "imm [15:0]": r"assign\s+imm\s*=\s*inst_q\[15:0\]",
        "uop 32x16": r"seq_uprog\s*\[0:31\]",
        "microtask 0x0540": r"wr_addr\s*==\s*17'h0540",
    }
    for label, pat in rtl_checks.items():
        if not re.search(pat, rtl):
            fail(f"RTL 未匹配 {label}（pattern {pat}）")

    # cgra_pkg 共享参数（仅作交叉参考）
    pkg = read_text(ROOT / "GPCP_RTL/rtl/cgra/cgra_pkg.sv")
    if not re.search(r"parameter\s+int\s+CGRA_N\s*=\s*4\s*;", pkg):
        fail("cgra_pkg.sv CGRA_N != 4")
    # 这是共享 top 的参数；tiled top 的 512x64 是本文契约值。
    if "CGRA_IMEM_WORDS = 32768" not in pkg:
        warn("cgra_pkg.sv 中未找到共享 IMEM 32768 参数（可能已改；请检查契约交叉参考）")

    # descriptor YAML 字段数/名称
    dy = read_text(ROOT / "GPCP_RTL/rtl/cgra/cgra_desc64.yml")
    dy_fields = re.findall(r"(?m)^\s{2}([a-z_0-9]+):\s*\{word:", dy)
    arch_fields = a.get("descriptor", {}).get("fields", [])
    if len(dy_fields) != len(arch_fields):
        fail(f"descriptor 字段数 {len(dy_fields)} != arch.yaml {len(arch_fields)}")
    else:
        if dy_fields != arch_fields:
            fail(f"descriptor 字段名/顺序不一致: yml={dy_fields} arch={arch_fields}")
    if a.get("descriptor", {}).get("bytes") != 64:
        fail("arch.descriptor.bytes != 64")
    if a.get("descriptor", {}).get("field_count") != len(dy_fields):
        fail("arch.descriptor.field_count 与实际字段数不一致")

    # 已知配置不一致：只警告，不 FAIL（契约按 RTL 真值记录）
    for d in a.get("known_discrepancies", []):
        warn(f"known discrepancy: {d.get('item')} = {d.get('config_value')} vs contract {d.get('contract_value')} ({d.get('impact')})")

    print(f"arch: {a.get('target')}  version={a.get('contract_version')}  tiles={a.get('array',{}).get('tiles')}  SPAD={total}  IMEM={a.get('imem',{}).get('per_tile_rows')}x{a.get('imem',{}).get('slot_bits')}  op_bits={a.get('instruction',{}).get('op_bits')}")


def check_abi() -> None:
    if not require_file(ABI, "abi.md"):
        return
    text = read_text(ABI)
    check_version_md(ABI, "abi.md")
    tokens = [
        "cgracc_target_upload", "cgracc_target_upload_bcast", "cgracc_target_run",
        "cgracc_target_download", "cgracc_target_load_segment",
        "double*", "float*", "i16*", "i32*", "Little-endian", "动态前缀",
        "常量区", "manifest.json", "kernels.h", "api_version",
    ]
    missing = [t for t in tokens if t not in text]
    if missing:
        fail(f"abi.md 缺少关键内容: {missing}")
    print(f"abi: {len(tokens)-len(missing)}/{len(tokens)} 个关键项通过")


def check_bench() -> None:
    if not require_file(BENCH, "bench.md"):
        return
    text = read_text(BENCH)
    check_version_md(BENCH, "bench.md")
    tokens = [
        "WL_RESULT_WORDS", "309", "0x574C4243", "0x600D", "0x81E00000",
        "cgracc_stub_err", "cgracc_stub_sat", "WL v5", "schema version", "golden",
        "smoke_s1_seed1.txt", "E0–E4", "perf_work",
    ]
    missing = [t for t in tokens if t not in text]
    if missing:
        fail(f"bench.md 缺少关键内容: {missing}")
    print(f"bench: {len(tokens)-len(missing)}/{len(tokens)} 个关键项通过")


def check_compiler() -> None:
    if not require_file(COMPILER, "compiler.md"):
        return
    text = read_text(COMPILER)
    check_version_md(COMPILER, "compiler.md")
    blockers = ["control_flow", "call", "alloca", "struct", "int_memory",
                "int_arith", "fcmp", "ptr_arith", "return_value"]
    missing = [b for b in blockers if b not in text]
    if missing:
        fail(f"compiler.md 缺少 blocker 分类: {missing}")
    artifacts = ["kernels.h", "host_stubs.c", "cgracc_target.h", "manifest.json",
                 "partition.json", "partition.mk"]
    missing_art = [x for x in artifacts if x not in text]
    if missing_art:
        fail(f"compiler.md 缺少产物条目: {missing_art}")
    if "compile-c --auto" not in text:
        fail("compiler.md 缺少 compile-c --auto 示例")
    print(f"compiler: blockers {len(blockers)-len(missing)}/{len(blockers)}  artifacts {len(artifacts)-len(missing_art)}/{len(artifacts)}")


def main() -> int:
    print("P0.3 四份契约校验")
    for p, label in [(ARCH, "arch.yaml"), (ABI, "abi.md"), (BENCH, "bench.md"), (COMPILER, "compiler.md")]:
        if p.is_file():
            print(f"  found {label}: {p.relative_to(ROOT)}")
    check_arch()
    check_abi()
    check_bench()
    check_compiler()
    print()
    if warnings:
        print(f"警告 {len(warnings)} 条（不阻塞 P0.3）：")
        for w in warnings:
            print(f"  - {w}")
    if errors:
        print(f"P0.3 RESULT: FAIL ({len(errors)} error(s))")
        return 1
    print("P0.3 RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
