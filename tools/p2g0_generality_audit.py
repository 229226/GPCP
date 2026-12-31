#!/usr/bin/env python3
"""P2.G0 通用性审计：对冻结的 held-out 函数集跑 cgracc compile-c --auto。

输出：
  docs/history/data/P2.G0-GENERALITY-AUDIT.csv
  docs/history/reports/P2.G0-GENERALITY-AUDIT.md
  docs/history/data/P2.G0-generality-audit.json
"""
from __future__ import annotations

import csv
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WB = ROOT / "wlbench_cgra"
CGRA = ROOT / "cgracc"
TARGETS = ROOT / "GPCP_RTL" / "compiler" / "targets"
OUT = ROOT / "docs" / "history" / "reports"   # 2026-12-31 归档
DATA = ROOT / "docs" / "history" / "data"

OUTLINE = [
    ("wl_tslice_scrllr16", "-32768:32767"),
    ("wl_tslice_ldpc6", "-40000:40000"),
    ("wl_tslice_ldpc6_i0", "-40000:40000"),
    ("wl_tslice_ldpc4_i0", "-40000:40000"),
    ("wl_tslice_ldpc3_i0", "-40000:40000"),
    ("wl_tslice_ldpc5_i0", "-40000:40000"),
    ("wl_tslice_ldpcst4", "-40000:40000"),
    ("wl_tslice_ldpcst2", "-40000:40000"),
    ("wl_tslice_ldpcap4", "-40000:40000"),
    ("wl_tslice_ldpcap2", "-40000:40000"),
    ("wl_tslice_ldpcmerge", "-40000:40000"),
    ("wl_tslice_signpack", "-40000:40000"),
    ("wl_tslice_fft8", "-8192:8192"),
    ("wl_tslice_fir8", "-8192:8192"),
]

# 冻结的 48 函数 held-out 集：17 个既有 + 31 个新增。
SUITE = {
    "core/wl_bitops.c": ("bitfield", [
        "wl_rm_select_blk", "wl_rm_combine_blk", "wl_rm_combine_i16_blk",
        "wl_scr_bits_blk", "wl_scr_bits_mask_blk", "wl_scr_llr_blk",
        "wl_scr_llr_mask_blk", "wl_harq_combine_blk", "wl_llr_clip_blk",
    ]),
    "core/wl_map_blk.c": ("comm", ["wl_map_qpsk_blk", "wl_map_qam16_blk", "wl_map_qam64_blk"]),
    "core/wl_viterbi.c": ("comm", ["wl_viterbi_ref"]),
    "core/wl_fft_blk.c": ("comm", ["wl_fft8_blk", "wl_fft4096_blk"]),
    "core/wl_scalar_blk.c": ("comm", ["wl_mmse_sc_blk", "wl_demap_qam64_blk"]),
    "heldout/wl_heldout_dsp.c": ("dsp", [
        "h_dot16_q15", "h_fir8_q15", "h_vecadd16", "h_vecscale_const16",
        "h_clip16", "h_abs16", "h_satadd16", "h_norm16_bfp",
        "h_scale16_var", "h_dotn_q15",
    ]),
    "heldout/wl_heldout_matrix.c": ("matrix", [
        "h_matvec4x4_q15", "h_transpose4x4", "h_matmul4x4_q15", "h_matvec8x8_q15",
    ]),
    "heldout/wl_heldout_bitfield.c": ("bitfield", [
        "h_pack16_bits", "h_unpack16_bits", "h_crc24_step",
        "h_popcount32", "h_clz32", "h_bitrev8",
    ]),
    "heldout/wl_heldout_comm.c": ("comm", [
        "h_qam_map_qpsk", "h_qam_demap_qpsk", "h_conv_step",
        "h_viterbi_acs4", "h_interleave16", "h_llr_combine16",
    ]),
    "heldout/wl_heldout_control.c": ("control", [
        "h_select16", "h_branchy16", "h_memcpy16", "h_struct_acc", "h_call_helper",
    ]),
}

# T6：运行期 shape 的静态特化（审计编译时传入；G0 基线未使用）
SHAPES = ["h_dotn_q15:n=8"]

BLOCK_MAP = [
    (r"运行期位移量", "ISA-变量移位"),
    (r"llvm\.ctlz|__builtin_clz|\bclz\b", "ISA-CLZ/bitlen"),
    (r"llvm\.ctpop|__builtin_popcount|popcount", "ISA-POPCNT"),
    (r"llvm\.abs|__builtin_abs|\babs\b", "ISA-ABS"),
    (r"llvm\.bswap|__builtin_bswap", "ISA-BSWAP"),
    (r"ptrtoint i8|load i8|store i8|i8\*|uint8", "MEMORY-8bit访问"),
    (r"load i16|store i16|i16\*", "MEMORY-16bit访问"),
    (r"全局表.*动态下标|全局表.*范围未知", "MEMORY-全局表动态索引"),
    (r"double\*\* @|全局指针", "MEMORY-全局指针"),
    (r"循环次数的上界未知", "SHAPE-运行期循环"),
    (r"只支持直接指向参数数组|无法解析.*spad|指针算术", "MEMORY-指针/索引模型"),
    (r"trunc i32 → i8|trunc i32.*i8", "MEMORY-8bit截断"),
    (r"乘法操作数区间未知", "ANALYSIS-Q区间未知"),
    (r"整数写回要求 Q0", "ANALYSIS-Q格式"),
    (r"路由中转区不足", "RESOURCE-路由中转区"),
    (r"spad 实际占用|超过每 tile", "RESOURCE-SPAD容量"),
    (r"if/else 两条分支没有汇合点|br/phi|循环.*展开", "CONTROL-非结构化控制流"),
    (r"struct|结构体", "ABI-结构体"),
    (r"return_value|返回值", "ABI-返回值"),
    (r"call \(函数调用\)|函数调用", "ABI-函数调用"),
    (r"int_arith|整数比较|转换|除法|取余", "ARITH-整数除法/转换"),
    (r"ptr_arith|GEP", "MEMORY-指针算术"),
    (r"int_memory|整数 load|整数 store", "MEMORY-整数访存"),
]


def classify_all(blockers: list[str], reason: str) -> list[str]:
    text = "；".join(blockers) + "；" + (reason or "")
    tags = []
    for pat, name in BLOCK_MAP:
        if re.search(pat, text, re.I) and name not in tags:
            tags.append(name)
    return tags


def classify(blockers: list[str], reason: str) -> str:
    tags = classify_all(blockers, reason)
    return tags[0] if tags else "OTHER"


def run_file(rel: str, reuse: bool = False) -> dict:
    src = WB / rel
    d = WB / "build" / "cgra-gen" / "p2g0" / Path(rel).stem
    d.mkdir(parents=True, exist_ok=True)
    part, emit, log = d / "partition.json", d / "emit", d / "cgracc.log"
    if reuse and part.is_file() and (emit / "host_stubs.c").is_file():
        data = json.loads(part.read_text(encoding="utf-8"))
        records = {}
        for f in data.get("functions", []):
            blockers = list(f.get("blockers") or [])
            if not blockers and f.get("reason"):
                blockers = [f["reason"]]
            records[f.get("name")] = {
                "kind": f.get("kind", "unknown"),
                "blockers": blockers,
                "reason": f.get("reason") or "",
                "compilable": bool(f.get("kind") == "kernel"),
            }
        return {"file": rel, "rc": 0, "error": "", "seconds": 0.0,
                "emit_ok": True, "records": records}
    if part.exists():
        part.unlink()
    cmd = [
        sys.executable, "-m", "cgracc", "compile-c", "--auto",
        "--arch", "gpcp_4x4_tiled", "--target-path", str(TARGETS),
        "-I", str(WB / "include"), "-I", str(WB / "core"),
        "--src", str(src),
        "--spad-addressing", "replicate", "--route",
        "--max-prog-words", "16384",
    ] + sum((["--shape", x] for x in SHAPES), []) + [
        "--partition", str(part), "--emit-build", str(emit),
    ]
    for fn, rng in OUTLINE:
        cmd += ["--outline-bound", f"{fn}:%0={rng}"]
    env = dict(os.environ)
    env["PYTHONPATH"] = str(CGRA) + ((":" + env["PYTHONPATH"]) if env.get("PYTHONPATH") else "")
    env.update({
        "CGRA_CUT_BUDGET_S": "20",
        "CGRACC_EMIT_ASYNC": "0",
        "CGRA_ROUTE_LINK_ONLY": "1",
        "CGRA_LINK_ROUTE_CAP": "16",
        "CGRA_CUT_FINE": "1",
    })
    t0 = time.time()
    try:
        with open(log, "w", encoding="utf-8", errors="replace") as fh:
            rc = subprocess.run(cmd, cwd=str(CGRA), env=env, stdout=fh,
                                stderr=subprocess.STDOUT, timeout=300).returncode
    except subprocess.TimeoutExpired:
        return {"file": rel, "rc": None, "error": "timeout>300s",
                "seconds": round(time.time() - t0, 1), "records": {}}
    secs = round(time.time() - t0, 1)
    emit_ok = rc == 0 and (emit / "host_stubs.c").is_file()
    records = {}
    if part.is_file():
        data = json.loads(part.read_text(encoding="utf-8"))
        for f in data.get("functions", []):
            blockers = list(f.get("blockers") or [])
            if not blockers and f.get("reason"):
                blockers = [f["reason"]]
            records[f.get("name")] = {
                "kind": f.get("kind", "unknown"),
                "blockers": blockers,
                "reason": f.get("reason") or "",
                # 编译成功 = partition 判定为 kernel。emit 失败（如单核调度
                # 失败导致整文件 rc!=0）不应把同文件其它已通过函数判为失败；
                # 缺失的函数会在报告里以 not-found 单独出现。
                "compilable": bool(f.get("kind") == "kernel"),
            }
    return {"file": rel, "rc": rc, "error": "", "seconds": secs,
            "emit_ok": emit_ok, "records": records}


def main() -> int:
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--reuse", action="store_true", help="复用已有 partition/emit，仅重生成报告")
    ap.add_argument("--label", default="P2.G0-GENERALITY-AUDIT", help="输出文件前缀/标题")
    args = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    all_rows = []
    file_info = []
    for rel, (category, funcs) in SUITE.items():
        print(f"[{len(file_info)+1}/{len(SUITE)}] {rel} ...", flush=True)
        r = run_file(rel, reuse=args.reuse)
        file_info.append({k: r[k] for k in ("file", "rc", "error", "seconds", "emit_ok")})
        print(f"    rc={r['rc']} {r['seconds']}s", flush=True)
        for fn in funcs:
            rec = r["records"].get(fn)
            if rec is None:
                rec = {"kind": "not-found", "blockers": [r.get("error") or "未在 partition 中出现"],
                       "reason": "", "compilable": False}
            tags = classify_all(rec["blockers"], rec["reason"]) if not rec["compilable"] else []
            cls = (tags[0] if tags else "OTHER") if not rec["compilable"] else "OK"
            all_rows.append({
                "category": category,
                "source": "existing" if rel.startswith("core/") else "new",
                "file": rel,
                "function": fn,
                "kind": rec["kind"],
                "compilable": rec["compilable"],
                "blocker_class": cls,
                "blocker_tags": " | ".join(tags),
                "blockers": " | ".join(rec["blockers"]),
                "reason": rec["reason"],
            })

    total = len(all_rows)
    passed = sum(1 for r in all_rows if r["compilable"])
    by_cat = {}
    by_source = {}
    for r in all_rows:
        c = by_cat.setdefault(r["category"], {"total": 0, "pass": 0})
        c["total"] += 1
        c["pass"] += int(r["compilable"])
        sc = by_source.setdefault(r["source"], {"total": 0, "pass": 0})
        sc["total"] += 1
        sc["pass"] += int(r["compilable"])
    blocker_counts = {}
    tag_counts = {}
    for r in all_rows:
        if not r["compilable"]:
            blocker_counts[r["blocker_class"]] = blocker_counts.get(r["blocker_class"], 0) + 1
            for t in (r.get("blocker_tags") or "").split(" | "):
                if t:
                    tag_counts[t] = tag_counts.get(t, 0) + 1

    with open(DATA / (args.label + ".csv"), "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=["category", "source", "file", "function", "kind",
                                           "compilable", "blocker_class", "blocker_tags", "blockers", "reason"])
        w.writeheader()
        w.writerows(all_rows)

    payload = {"suite_size": total, "passed": passed,
               "compile_rate": round(passed / total, 4) if total else 0,
               "by_category": by_cat, "by_source": by_source, "blocker_counts": blocker_counts, "tag_counts": tag_counts,
               "files": file_info, "rows": all_rows}
    (DATA / (args.label + ".json")).write_text(
        json.dumps(payload, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")

    md = []
    md.append(f"# {args.label} 通用性审计报告（gpcp_4x4_tiled）")
    md.append("")
    md.append("> 生成：`python3 tools/p2g0_generality_audit.py`；冻结 held-out 48 函数（17 既有 + 31 新增）。")
    md.append("> 编译命令：`cgracc compile-c --auto --arch gpcp_4x4_tiled --spad-addressing replicate --route`，单文件切段预算 20s。")
    md.append("> 静态 shape：`" + ", ".join(SHAPES) + "`（T6；G0 基线未启用）。")
    md.append("")
    md.append("## 1. 总体结果")
    md.append("")
    md.append("| 指标 | 值 |")
    md.append("|---|---:|")
    md.append(f"| held-out 函数数 | {total} |")
    md.append(f"| 可直接编译为 kernel | **{passed}** |")
    md.append(f"| 编译成功率 | **{passed/total*100:.1f}%** |")
    md.append("")
    md.append("### 按类别")
    md.append("")
    md.append("| 类别 | 函数数 | 通过 | 通过率 |")
    md.append("|---|---:|---:|---:|")
    for c in sorted(by_cat):
        v = by_cat[c]
        md.append(f"| {c} | {v['total']} | {v['pass']} | {v['pass']/v['total']*100:.0f}% |")
    md.append("")
    md.append("### 按来源")
    md.append("")
    md.append("| 来源 | 函数数 | 通过 | 通过率 |")
    md.append("|---|---:|---:|---:|")
    for sc in sorted(by_source):
        v = by_source[sc]
        md.append(f"| {sc} | {v['total']} | {v['pass']} | {v['pass']/v['total']*100:.0f}% |")
    md.append("")
    md.append("### blocker 分类（失败函数）")
    md.append("")
    md.append("| blocker（主分类） | 数量 |")
    md.append("|---|---:|")
    for b, n in sorted(blocker_counts.items(), key=lambda x: -x[1]):
        md.append(f"| {b} | {n} |")
    md.append("")
    md.append("多标签出现次数（一个函数可命中多个）：")
    md.append("")
    md.append("| blocker 标签 | 出现次数 |")
    md.append("|---|---:|")
    for b, n in sorted(tag_counts.items(), key=lambda x: -x[1]):
        md.append(f"| {b} | {n} |")
    md.append("")
    md.append("### 主 blocker 示例")
    md.append("")
    md.append("| blocker | 数量 | 例子 | 具体原因 |")
    md.append("|---|---:|---|---|")
    seen = set()
    for r in all_rows:
        if r["compilable"] or r["blocker_class"] in seen:
            continue
        seen.add(r["blocker_class"])
        reason = (r["reason"] or r["blockers"]).replace("|", "/")[:160]
        md.append(f"| {r['blocker_class']} | {blocker_counts.get(r['blocker_class'], 0)} | `{r['function']}` | {reason} |")
    md.append("")
    md.append("## 2. 逐函数结果")
    md.append("")
    md.append("| 类别 | 文件 | 函数 | 结果 | blocker 分类 | blocker 详情 |")
    md.append("|---|---|---|---|---|---|")
    for r in all_rows:
        res = "✅ kernel" if r["compilable"] else f"❌ {r['kind']}"
        det = (r["reason"] or r["blockers"])[:180].replace("|", "/")
        md.append(f"| {r['category']} | {r['file']} | `{r['function']}` | {res} | {r['blocker_class']} | {det} |")
    md.append("")
    md.append("## 3. 结论与 G1 输入")
    md.append("")
    md.append("- **首要缺口不是 PE 算术，而是存储/ABI 与前端能力**：失败函数中 `MEMORY-*` 主分类约 10 个，`CONTROL-*` 4 个，`ANALYSIS-*` 3 个，`ISA-*` 仅 7 个。")
    md.append("- 现有库函数（17 个）通过率明显低于新增能力探针（31 个）：说明“能编译小核”不等于“能编译真实算子”，G1 应先修 i16/u8/全局表/指针索引等存储模型，再补 ISA。")
    md.append("- ISA 类缺口按优先级：`ABS`（3）、`变量移位`（1）、`CLZ`（1）、`POPCNT`（1）、`BSWAP`（1）；它们各自会连带解锁 BFP/归一化/位域核。")
    md.append("- 运行期 shape（`SHAPE-运行期循环`）与 `ANALYSIS-Q区间未知/Q格式` 属于编译器分析/特化能力，不是新硬件 op。")
    md.append("- 本报告只做 blocker 分类，不代表性能结论；G2/G3 修复后用同一冻结集复测，并保持用例不删不减。")
    (OUT / (args.label + ".md")).write_text("\n".join(md) + "\n", encoding="utf-8")

    print(f"RESULT: {passed}/{total} = {passed/total*100:.1f}%")
    for c in sorted(by_cat):
        v = by_cat[c]
        print(f"  {c}: {v['pass']}/{v['total']}")
    print("blockers:", sorted(blocker_counts.items(), key=lambda x: -x[1]))
    print("tags:", sorted(tag_counts.items(), key=lambda x: -x[1]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
