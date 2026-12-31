#!/usr/bin/env python3
"""P1.0c 严格同二进制 A/B 报告（无 profile 构建）。

输入：同一 ELF、同一负载、仅运行期开关字不同的两份 `wlbench_cgra_bm` dump。
判据：
  - 两边的 309 个 v5 结果字必须逐字相同（本工具会自检）；
  - 只比较总 cycles（dump 首行 `cycles N`），不做 stage 拆分（非 profile 构建）。
输出：Markdown + JSON。

严格性：same ELF、同一 `.bin`、同一 `--load` 基址，仅第二个 4-byte 开关字不同。
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def parse_dump(path: Path) -> dict:
    text = path.read_text(encoding="utf-8", errors="ignore")
    m = re.search(r"^\s*cycles\s+(\d+)", text, re.M)
    cycles = int(m.group(1)) if m else None
    m = re.search(r"^\s*exit_code\s+([0-9a-fA-Fx]+)", text, re.M)
    exit_code = int(m.group(1), 16) if m else None
    vals = []
    for line in text.splitlines():
        mm = re.match(r"word\s+\d+\s+0x([0-9a-fA-F]+)", line.strip())
        if mm:
            vals.append(int(mm.group(1), 16))
    words32 = []
    for v in vals:
        words32.append(v & 0xFFFFFFFF)
        words32.append((v >> 32) & 0xFFFFFFFF)
    return {"path": str(path), "cycles": cycles, "exit_code": exit_code,
            "words32": words32}


def fingerprint(words: list[int], n: int = 309) -> str:
    h = hashlib.sha256()
    for w in words[:n]:
        h.update(int(w).to_bytes(4, "little"))
    return h.hexdigest()[:16]


def main() -> int:
    ap = argparse.ArgumentParser(description="P1.0c strict same-binary A/B")
    ap.add_argument("--a", required=True, help="CGRA 模式 dump")
    ap.add_argument("--b", required=True, help="CPU 模式 dump（同一 ELF）")
    ap.add_argument("--label-a", default="same ELF: CGRA")
    ap.add_argument("--label-b", default="same ELF: CPU")
    ap.add_argument("--out", default="docs/history/reports/P1.0c-samebin-ab.md")
    ap.add_argument("--json", default="docs/history/data/P1.0c-samebin-ab.json")
    args = ap.parse_args()

    def resolve(p: str) -> Path:
        q = Path(p)
        return q if q.is_absolute() else (ROOT / q)

    A = parse_dump(resolve(args.a))
    B = parse_dump(resolve(args.b))
    for name, d in (("A", A), ("B", B)):
        if d["cycles"] is None:
            print(f"[FAIL] {name}: 无法解析 cycles")
            return 2

    fa, fb = fingerprint(A["words32"]), fingerprint(B["words32"])
    same_results = fa == fb and len(A["words32"]) >= 309 and len(B["words32"]) >= 309
    ratio = B["cycles"] / A["cycles"] if A["cycles"] else None   # CPU/CGRA
    delta = B["cycles"] - A["cycles"]

    lines = []
    lines.append("# P1.0c 严格同二进制 A/B（FFT8 + LDPC 运行期开关）\n")
    lines.append("> **same ELF、同一 `.bin`、同一负载**；仅 `--load` 的 4-byte 开关字不同"
                 "（bit0=FFT8 走 CPU、bit1=LDPC 走 CPU）。")
    lines.append("")
    lines.append("| 项 | CGRA 模式 | CPU 模式 |")
    lines.append("|---|---:|---:|")
    lines.append(f"| 总 cycles | {A['cycles']:,} | {B['cycles']:,} |")
    lines.append(f"| 309 结果字指纹 | `{fa}` | `{fb}` |")
    lines.append(f"| 结果逐字一致 | {'✅' if same_results else '❌'} | "
                 f"{'✅' if same_results else '❌'} |")
    lines.append("")
    lines.append(f"- **CGRA 相对 CPU 的同二进制加速比：{ratio:.3f}×**"
                 f"（CPU 多花 {delta:+,} 拍）")
    lines.append("- `strict_same_binary = true`：两份运行共用同一 ELF；开关字不是代码差异。")
    if not same_results:
        lines.append("- ⚠️ 两边结果字不一致，本表不能作为性能结论。")
    lines.append("")
    lines.append("## 复现\n")
    lines.append("```bash\nmake -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab\n```")
    out = Path(args.out)
    if not out.is_absolute():
        out = ROOT / out
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("\n".join(lines) + "\n", encoding="utf-8")

    doc = {
        "schema": "gpcp.p1.samebin-ab/1",
        "strict_same_binary": True,
        "comparison_mode": "strict",
        "a": {"label": args.label_a, "cycles": A["cycles"], "result_fingerprint": fa},
        "b": {"label": args.label_b, "cycles": B["cycles"], "result_fingerprint": fb},
        "same_results": same_results,
        "ratio_b_over_a": round(ratio, 3) if ratio else None,
        "speedup_cgra_over_cpu": round(ratio, 3) if ratio else None,
        "delta_cycles": delta,
    }
    jout = Path(args.json)
    if not jout.is_absolute():
        jout = ROOT / jout
    jout.parent.mkdir(parents=True, exist_ok=True)
    jout.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8")
    print(f"A={A['cycles']:,}  B={B['cycles']:,}  ratio={ratio:.3f}×  "
          f"strict_same_binary=true  same_results={same_results}")
    print(f"wrote {out} / {args.json}")
    return 0 if same_results else 1


if __name__ == "__main__":
    raise SystemExit(main())
