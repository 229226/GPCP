#!/usr/bin/env python3
"""P0.1 覆盖账本校验：docs/coverage_ledger.json

校验内容：
  1. schema / workloads >= 3；
  2. 每个 workload 的 stage 列表非空，字段完整；
  3. 每个 stage 有 current_cycles + cpu_baseline_cycles（数值），或
     quality 为 unmeasured/not_implemented 且给出 unmeasured_reason；
  4. 未标记 exclude_from_net_baseband 的 stage 之和 == workload 总数字（±1%）；
  5. 计算 offload_coverage（CPU 基线口径）与 runtime_share（当前墙钟口径）；
  6. 每个 workload 至少有一个 accelerated stage（LTE Turbo block 允许 only block）。
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LEDGER = ROOT / "docs" / "coverage_ledger.json"

REQUIRED_STAGE_FIELDS = [
    "stage", "operator", "current_cycles", "cpu_baseline_cycles",
    "accelerated", "precision", "plan_phase", "target_cycles", "evidence", "quality",
]
NUMERIC_QUALITIES = {"measured", "split_estimated", "cpu_baseline_suspect"}
UNMEASURED_QUALITIES = {"unmeasured", "not_implemented"}


def fail(msg: str) -> None:
    print(f"[FAIL] {msg}")


def main() -> int:
    if not LEDGER.exists():
        fail(f"缺少 {LEDGER.relative_to(ROOT)}")
        return 1

    data = json.loads(LEDGER.read_text(encoding="utf-8"))
    errors = 0

    if data.get("schema") != "gpcp.coverage-ledger/1":
        fail(f"schema={data.get('schema')}，期望 gpcp.coverage-ledger/1")
        errors += 1

    workloads = data.get("workloads", [])
    if len(workloads) < 3:
        fail(f"workloads={len(workloads)}，至少需要 3 个")
        errors += 1

    print("P0.1 覆盖账本校验")
    print(f"  schema={data.get('schema')}  workloads={len(workloads)}")
    print()
    print(f"{'workload':<20} {'stages':>6} {'net_current':>12} {'net_cpu':>12} "
          f"{'offload':>8} {'runtime':>8} {'status':<28}")
    print("-" * 110)

    for w in workloads:
        wid = w.get("id", "<unnamed>")
        stages = w.get("stages", [])
        if not stages:
            fail(f"{wid}: stages 为空")
            errors += 1
            continue

        numeric_current = []
        numeric_cpu = []
        accel_current = []
        accel_cpu = []
        stage_errors = 0

        for s in stages:
            for field in REQUIRED_STAGE_FIELDS:
                if field not in s:
                    fail(f"{wid}/{s.get('stage', '?')}: 缺字段 {field}")
                    stage_errors += 1
            if stage_errors:
                continue

            cur = s["current_cycles"]
            cpu = s["cpu_baseline_cycles"]
            q = s["quality"]
            excluded = bool(s.get("exclude_from_net_baseband", False))

            if q in UNMEASURED_QUALITIES:
                if not s.get("unmeasured_reason"):
                    fail(f"{wid}/{s['stage']}: quality={q} 但缺 unmeasured_reason")
                    stage_errors += 1
                continue

            if excluded:
                # 一次性/仿真侧 stage 允许 cpu_baseline=null，只要 current 可测。
                if not isinstance(cur, (int, float)):
                    fail(f"{wid}/{s['stage']}: excluded stage 的 current 非数值（quality={q}）")
                    stage_errors += 1
                continue

            if not isinstance(cur, (int, float)) or not isinstance(cpu, (int, float)):
                fail(f"{wid}/{s['stage']}: current/cpu 非数值（quality={q}）")
                stage_errors += 1
                continue

            if not excluded:
                numeric_current.append(float(cur))
                numeric_cpu.append(float(cpu))
                if s["accelerated"]:
                    accel_current.append(float(cur))
                    accel_cpu.append(float(cpu))

        if stage_errors:
            errors += stage_errors
            continue

        total_cur_expected = w.get("total_current_cycles")
        total_cpu_expected = w.get("total_cpu_baseline_cycles")
        net_cur = sum(numeric_current)
        net_cpu = sum(numeric_cpu)

        def close(a: float, b: float) -> bool:
            if not b:
                return True
            return abs(a - b) <= max(1.0, abs(b) * 0.01)

        if isinstance(total_cur_expected, (int, float)) and not close(net_cur, float(total_cur_expected)):
            fail(f"{wid}: current 合计 {net_cur:.0f} != 声明 {total_cur_expected}")
            errors += 1
        if isinstance(total_cpu_expected, (int, float)) and not close(net_cpu, float(total_cpu_expected)):
            fail(f"{wid}: cpu 合计 {net_cpu:.0f} != 声明 {total_cpu_expected}")
            errors += 1

        offload = (sum(accel_cpu) / net_cpu) if net_cpu else None
        runtime = (sum(accel_current) / net_cur) if net_cur else None
        status = w.get("coverage_status", "")

        def fmt(x):
            return "n/a" if x is None else f"{x * 100:5.1f}%"

        print(f"{wid:<20} {len(stages):>6} {net_cur:>12,.0f} {net_cpu:>12,.0f} "
              f"{fmt(offload):>8} {fmt(runtime):>8} {status:<28}")

        if net_cpu and sum(accel_cpu) == 0:
            fail(f"{wid}: 没有任何 accelerated stage")
            errors += 1

    print()
    if errors:
        print(f"P0.1 RESULT: FAIL ({errors} errors)")
        return 1

    print("P0.1 RESULT: PASS")
    print("  说明：offload = Σ已加速 CPU 基线 / ΣCPU 基线；runtime = Σ已加速当前 cycles / Σ当前 cycles。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
