#!/usr/bin/env python3
"""held-out 通信算子编译性扫描（gpcp_4x4_tiled）.

按 README §2.1 “可编程 = held-out kernel 编译成功率 + blockers”：
对若干源文件跑 cgracc `compile-c --auto`（与正常 emit 相同的 tiled 参数），
读取 partition.json，逐函数记录 kind / blockers / 签名，输出
build/cgra-gen/catalog_probe.{json,md}。

用法（WSL，与正常 emit 相同的 Python 环境）：
    python3 wlbench_cgra/tools/probe_catalog.py
可选：
    --only bitops,map   只扫文件名/函数名包含关键字的子集（逗号分隔）
    --budget 20         单文件切段搜索预算（秒；基线核可用 600）
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WB = ROOT / "wlbench_cgra"
CGRA = ROOT / "cgracc"
TARGETS = ROOT / "GPCP_RTL" / "compiler" / "targets"
OUT = WB / "build" / "cgra-gen" / "catalog"

FILES = [
    "core/wl_bitops.c",
    "core/wl_map_blk.c",
    "core/wl_viterbi.c",
    "core/wl_fft_blk.c",
    "core/wl_scalar_blk.c",
]

# 与 GPCP_RTL/sw/soc/Makefile 的 WLKB_EMIT_ARGS 保持一致（tiled 专用）。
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
    ("wl_tslice_viterbi_acs", "-1000000000:1000000000"),
]

# 只报告这些函数（None = 报告 partition 中的全部）
WANT = {
    "core/wl_bitops.c": [
        "wl_rm_select_blk", "wl_rm_combine_blk", "wl_rm_combine_i16_blk",
        "wl_scr_bits_blk", "wl_scr_bits_mask_blk", "wl_scr_llr_blk",
        "wl_scr_llr_mask_blk", "wl_harq_combine_blk", "wl_llr_clip_blk",
    ],
    "core/wl_map_blk.c": ["wl_map_qpsk_blk", "wl_map_qam16_blk", "wl_map_qam64_blk"],
    "core/wl_viterbi.c": ["wl_viterbi_ref"],
    "core/wl_fft_blk.c": ["wl_fft8_blk", "wl_fft4096_blk"],
    "core/wl_scalar_blk.c": ["wl_mmse_sc_blk", "wl_demap_qam64_blk"],
}


def probe_file(rel, budget, timeout):
    stem = Path(rel).stem
    d = OUT / stem
    d.mkdir(parents=True, exist_ok=True)
    part, emit, log = d / "partition.json", d / "emit", d / "cgracc.log"
    if part.exists():
        part.unlink()
    cmd = [
        sys.executable, "-m", "cgracc", "compile-c", "--auto",
        "--arch", "gpcp_4x4_tiled", "--target-path", str(TARGETS),
        "-I", str(WB / "include"), "-I", str(WB / "core"),
        "--src", str(WB / rel),
        "--spad-addressing", "replicate", "--route",
        "--max-prog-words", "16384",
        "--partition", str(part), "--emit-build", str(emit),
    ]
    for fn, rng in OUTLINE:
        cmd += ["--outline-bound", f"{fn}:%0={rng}"]
    env = dict(os.environ)
    env["PYTHONPATH"] = str(CGRA) + ((":" + env["PYTHONPATH"]) if env.get("PYTHONPATH") else "")
    env.update({
        "CGRA_CUT_BUDGET_S": str(budget),
        "CGRACC_EMIT_ASYNC": "0",
        "CGRA_ROUTE_LINK_ONLY": "1",
        "CGRA_LINK_ROUTE_CAP": "16",
        "CGRA_CUT_FINE": "1",
        "CGRACC_TILED_BIG_CHAIN": "1" if rel.endswith("wl_tiled_kern.c") else "0",
    })
    try:
        with open(log, "w", encoding="utf-8", errors="replace") as fh:
            rc = subprocess.run(cmd, cwd=str(CGRA), env=env, stdout=fh,
                                stderr=subprocess.STDOUT, timeout=timeout).returncode
    except subprocess.TimeoutExpired:
        return {"file": rel, "rc": None, "error": f"timeout>{timeout}s", "functions": []}
    records = []
    text = log.read_text(encoding="utf-8", errors="replace") if log.is_file() else ""
    emit_ok = rc == 0 and (emit / "host_stubs.c").is_file()
    manifest = {}
    if (emit / "manifest.json").is_file():
        try:
            for e in json.loads((emit / "manifest.json").read_text(encoding="utf-8")):
                manifest[e.get("name")] = e
        except (OSError, ValueError):
            manifest = {}
    if part.is_file():
        try:
            data = json.loads(part.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            data = None
        for f in (data or {}).get("functions", []):
            if WANT.get(rel) and f.get("name") not in WANT[rel]:
                continue
            blockers = list(f.get("blockers") or [])
            if not blockers and f.get("reason"):
                blockers = [f["reason"]]
            if not emit_ok and f.get("kind") == "kernel":
                lines = [ln.strip() for ln in text.splitlines()
                         if re.search(r"RuntimeError|调度.*失败|诊断|error:", ln)]
                blockers = ["emit 未完整产出（rc=%s）：%s" %
                            (rc, lines[-1][:160] if lines else "无诊断")]
            records.append({
                "name": f.get("name"),
                "kind": f.get("kind", "unknown"),
                "compilable": bool(emit_ok and f.get("kind") == "kernel"),
                "blockers": blockers,
                "segments": (manifest.get(f.get("name")) or {}).get("segments", []),
                "input_words": (manifest.get(f.get("name")) or {}).get("input_words", {}),
            })
    if not records:
        lines = [ln.strip() for ln in text.splitlines()
                 if re.search(r"RuntimeError|调度.*失败|诊断|error:", ln)]
        records = [{"name": "(file-level)", "kind": "fail", "compilable": False,
                    "blockers": [lines[-1][:240]] if lines else [f"rc={rc}" ],
                    "segments": [], "input_words": {}}]
    return {"file": rel, "rc": rc, "emit_ok": emit_ok, "error": "", "functions": records}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="", help="逗号分隔的文件/函数关键字")
    ap.add_argument("--budget", type=int, default=20, help="单文件切段预算秒")
    ap.add_argument("--timeout", type=int, default=300)
    args = ap.parse_args()
    keys = [k for k in args.only.split(",") if k]
    files = [f for f in FILES if not keys or any(k in f for k in keys)]
    OUT.mkdir(parents=True, exist_ok=True)
    results = []
    for i, rel in enumerate(files, 1):
        print(f"[{i}/{len(files)}] {rel} ...", flush=True)
        r = probe_file(rel, args.budget, args.timeout)
        print(f"    rc={r['rc']} functions={len(r['functions'])}", flush=True)
        results.append(r)
    payload = {"generated_by": "wlbench_cgra/tools/probe_catalog.py",
               "arch": "gpcp_4x4_tiled", "budget_s": args.budget, "files": results}
    (WB / "build/cgra-gen").mkdir(parents=True, exist_ok=True)
    (WB / "build/cgra-gen/catalog_probe.json").write_text(
        json.dumps(payload, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    md = ["# held-out 通信算子编译扫描（gpcp_4x4_tiled）", "",
          f"切段预算 {args.budget}s；由 `wlbench_cgra/tools/probe_catalog.py` 生成。",
          "", "| 文件 | 函数 | 结果 | blocker |", "|---|---|---|---|"]
    for r in results:
        for f in r["functions"]:
            res = "可下沉" if f["compilable"] else ("前端阻塞" if f["kind"] == "fail" else "不下沉")
            detail = "; ".join(f["blockers"])[:200]
            if f["compilable"]:
                detail = ("segments=%s input_words=%s" %
                          (f.get("segments"), f.get("input_words"))) + \
                         (("；" + detail) if detail else "")
            md.append(f"| {r['file']} | `{f['name']}` | {res} | {detail} |")
    (WB / "build/cgra-gen/catalog_probe.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    print("写入 build/cgra-gen/catalog_probe.json")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
