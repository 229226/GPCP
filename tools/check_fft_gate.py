#!/usr/bin/env python3
"""FFT 性能门槛检查（P2）。

从 `parse_chain_prof.py` 的输出日志里解析：
  - [2] TX IFFT+CP+信道卷积
  - [9] RX FFT
  - 64 点定点 FFT 子阶段 f[0..4]

用法：
    python3 tools/check_fft_gate.py docs/reports/logs/P2.0-final-profile.log
    python3 tools/check_fft_gate.py <log> --baseline 351163 --target 250000

退出码：
    0 = 不比基线退化（且若给 --target，已达到）
    1 = 退化，或给了 --target 但未达到（默认 --strict-target 时）
"""

from __future__ import annotations

import argparse
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def parse(log_path: Path) -> dict:
    text = log_path.read_text(encoding="utf-8", errors="ignore")
    out = {"tx": None, "rx": None, "f": {}}
    # 形如 "    [ 2] 每符号 TX IFFT+CP+信道卷积             212797  run ..."
    for m in re.finditer(r"^\s*\[\s*(\d+)\]\s+.*?\s(\d+)\s+run\s", text, re.M):
        idx, val = int(m.group(1)), int(m.group(2))
        if idx == 2:
            out["tx"] = val
        elif idx == 9:
            out["rx"] = val
    # 形如 "    f[0] maxabs+输入转置              59074  run ..."
    for m in re.finditer(r"^\s*f\[(\d+)\]\s+.*?\s(\d+)\s+run\s", text, re.M):
        out["f"][int(m.group(1))] = int(m.group(2))
    if out["tx"] is None or out["rx"] is None:
        raise SystemExit(f"{log_path}: 无法解析 [2]/[9]，请确认是 parse_chain_prof 的输出")
    out["fft_total"] = out["tx"] + out["rx"]
    out["host_sub"] = sum(out["f"].get(i, 0) for i in (0, 2, 4))
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("log", help="parse_chain_prof 输出日志")
    ap.add_argument("--baseline", type=int, default=351163,
                    help="P1.0a 基线 [2]+[9]（默认 351163）")
    ap.add_argument("--target", type=int, default=None,
                    help="P2 目标（R1 基线 250000 / R2 冲刺 160000；v2 计划）")
    ap.add_argument("--strict-target", action="store_true",
                    help="给了 --target 时未达到即非零退出")
    ap.add_argument("--json", default=None)
    args = ap.parse_args()

    p = Path(args.log)
    if not p.is_absolute():
        p = ROOT / p
    d = parse(p)
    delta = d["fft_total"] - args.baseline
    pct = (delta / args.baseline * 100.0) if args.baseline else 0.0

    print(f"FFT 段 [2]+[9]: {d['fft_total']:,} 拍")
    print(f"  [2] TX IFFT: {d['tx']:,}")
    print(f"  [9] RX FFT : {d['rx']:,}")
    if d["f"]:
        print("  子阶段: " + "  ".join(f"f[{i}]={d['f'].get(i, 0):,}" for i in range(5)))
        print(f"  host 胶水 f[0]+f[2]+f[4] = {d['host_sub']:,}")
    print(f"相对基线 {args.baseline:,}: {delta:+,} 拍 ({pct:+.2f}%)")

    ok = True
    if delta > 0:
        print("[FAIL] 比基线退化")
        ok = False
    else:
        print("[PASS] 不比基线退化")

    if args.target is not None:
        if d["fft_total"] <= args.target:
            print(f"[PASS] 已达到目标 ≤{args.target:,}")
        else:
            print(f"[INFO] 未达到目标 ≤{args.target:,}（还差 {d['fft_total'] - args.target:,} 拍）")
            if args.strict_target:
                ok = False

    if args.json:
        import json
        out = Path(args.json)
        if not out.is_absolute():
            out = ROOT / out
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps({
            "log": str(p.relative_to(ROOT)),
            "fft_total": d["fft_total"],
            "tx": d["tx"], "rx": d["rx"],
            "substages": d["f"],
            "host_sub": d["host_sub"],
            "baseline": args.baseline,
            "delta": delta,
            "target": args.target,
            "target_met": (d["fft_total"] <= args.target) if args.target else None,
        }, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    print("\nP2 FFT GATE: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
