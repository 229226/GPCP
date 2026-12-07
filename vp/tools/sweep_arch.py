#!/usr/bin/env python3
"""架构参数扫描（C-SWEEP@1）。

对每个 (arch, preset, slots, seed) 组合：
  1. 读取 vp/configs/<arch>.mk 的 -D 宏（C-CFG@1）；
  2. 在独立的 build/sweep/<arch>/ 下构建纯 C 参考可执行与混合可执行
     （后者经 tools/gen_mixed.sh，C-HAL@1）；
  3. 分别运行 golden（gpcp-vp）与 mixed（gpcp-vp-cgra），落 result/cycles；
  4. 调 mixed_check.py 对账（C-CHECK@1），调 report_cgra_util.py 生成人读报告；
  5. 由账本自行计算汇总指标，写入 build/sweep/summary.json。

单个 arch 构建或对账失败只把该行记 check="FAIL"，不中断其他 arch。
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

VP_DIR = Path(__file__).resolve().parent.parent
ROOT_DIR = VP_DIR.parent

DEF_RE = re.compile(r"-D[A-Za-z_][A-Za-z0-9_]*(?:=[^\s#]+)?")
LEDGER_NPES_FALLBACK = 16

# 账本固定索引（与 vp/include/gpcp_vp.h PerfIdx 一致）
P_ARRAY_BUSY = 1
P_ARRAY_RUNS = 2
P_INST_ISSUED = 3
P_INST_NOP = 4
P_SPAD_BANK_CONFLICT = 12


def split_items(raw: str) -> list[str]:
    """按逗号拆分命令行列表参数，忽略空项。"""
    return [item.strip() for item in raw.split(",") if item.strip()]


def read_config_defs(arch: str) -> str:
    """提取 <arch>.mk 中的 -D 宏定义串（与 gen_mixed.sh 的提取规则一致）。"""
    cfg = VP_DIR / "configs" / f"{arch}.mk"
    if not cfg.is_file():
        raise FileNotFoundError(f"配置不存在: {cfg}")
    text = cfg.read_text(encoding="utf-8", errors="replace")
    defs: list[str] = []
    for match in DEF_RE.findall(text):
        if match not in defs:
            defs.append(match)
    if not defs:
        raise ValueError(f"配置未包含任何 -D 宏: {cfg}")
    return " ".join(defs)


def run_cmd(cmd: list[str], *, env=None, log_path: Path | None = None) -> int:
    """执行子进程，输出落到日志文件（失败时保留现场供排查）。"""
    if log_path is not None:
        log_path.parent.mkdir(parents=True, exist_ok=True)
        with log_path.open("w", encoding="utf-8", errors="replace") as log:
            return subprocess.run(
                cmd, env=env, stdout=log, stderr=subprocess.STDOUT, check=False
            ).returncode
    return subprocess.run(cmd, env=env, check=False).returncode


def build_arch(arch: str, build_rel: str, kernel_json: Path, log_dir: Path) -> tuple[bool, str]:
    """构建纯 C 参考（golden）与混合可执行；任一失败则整 arch 失败。"""
    config_mk = VP_DIR / "configs" / f"{arch}.mk"
    defs = read_config_defs(arch)
    env = os.environ.copy()

    plain = [
        "make", "-C", str(VP_DIR), f"ROOT={ROOT_DIR}", f"BUILD={build_rel}",
        f"EXTRA_DEFS={defs}",
    ]
    if run_cmd(plain, env=env, log_path=log_dir / f"{arch}.golden-build.log") != 0:
        return False, "golden 构建失败（make）"

    if kernel_json.is_file():
        env["KERNEL_JSON"] = str(kernel_json)
    env.update(
        BUILD=build_rel,
        ARCH=arch,
        CONFIG_MK=str(config_mk),
        PYTHON=sys.executable,
    )
    mixed = ["bash", str(VP_DIR / "tools" / "gen_mixed.sh")]
    if run_cmd(mixed, env=env, log_path=log_dir / f"{arch}.mixed-build.log") != 0:
        return False, "混合构建失败（gen_mixed.sh）"
    return True, ""


def kernel_kind(kernel_json: Path) -> str:
    """按 C-SELECT 清单决定对账方式：任一浮点核即按 float 容差比较。"""
    if not kernel_json.is_file():
        return "int"
    try:
        data = json.loads(kernel_json.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        print(f"WARN: 无法解析 {kernel_json}: {exc}；按 int 对账", file=sys.stderr)
        return "int"
    kinds = {k.get("kind") for k in data.get("kernels", []) if isinstance(k, dict)}
    return "float" if "float" in kinds else "int"


def parse_ledger(path: Path) -> tuple[int, int, dict[int, int], list[tuple]]:
    """解析账本，返回 (cycles, npes, 计数器, run 记录)。"""
    cycles = 0
    npes = LEDGER_NPES_FALLBACK
    perf: dict[int, int] = {}
    perf_ext: dict[int, int] = {}
    runs: list[tuple] = []
    with path.open(encoding="utf-8", errors="replace") as ledger:
        for line in ledger:
            parts = line.split()
            if not parts:
                continue
            key = parts[0]
            try:
                if key == "cycles":
                    cycles = int(parts[1])
                elif key == "perf_npes":
                    npes = int(parts[1])
                elif key == "perf":
                    perf[int(parts[1])] = int(parts[2])
                elif key == "perf_ext":
                    perf_ext[int(parts[1])] = int(parts[2])
                elif key == "run":
                    runs.append(tuple(parts[1:]))
            except (IndexError, ValueError):
                continue
    # C-LEDGER：perf_ext 为真值；缺失时回退 64 段（16 PE 语义）。
    if perf_ext:
        return cycles, npes, perf_ext, runs
    return cycles, LEDGER_NPES_FALLBACK, perf, runs


def ratio(num: int, den: int) -> float | None:
    return num / den if den else None


def compute_metrics(ledger_path: Path) -> dict:
    """按 C-CFG 派生索引与 C-CHECK 公式计算利用率指标。"""
    cycles, npes, counters, runs = parse_ledger(ledger_path)

    def counter(idx: int) -> int:
        return counters.get(idx, 0)

    array_busy = counter(P_ARRAY_BUSY)
    array_runs = counter(P_ARRAY_RUNS) or len(runs)
    issued = counter(P_INST_ISSUED)
    nop = counter(P_INST_NOP)
    pe_active = sum(counter(22 + u) for u in range(npes))
    pe_mac = sum(counter(22 + npes + u) for u in range(npes))

    return {
        "u_time": ratio(array_busy, cycles),
        "u_slot": ratio(issued - nop, issued),
        "u_pe_run": ratio(pe_active, npes * array_busy),
        "u_pe_all": ratio(pe_active, npes * cycles),
        "mac_util": ratio(pe_mac, npes * array_busy),
        "bank_conflict": ratio(counter(P_SPAD_BANK_CONFLICT), array_busy),
        "cycles": cycles,
        "array_runs": array_runs,
    }


def run_workload(exe: Path, preset: str, slots: int, seed: int,
                 result: Path, cycles: Path | None, log: Path) -> int:
    cmd = [
        str(exe), "--preset", preset, "--slots", str(slots), "--seed", str(seed),
        "--result", str(result),
    ]
    if cycles is not None:
        cmd += ["--cycles", str(cycles)]
    return run_cmd(cmd, log_path=log)


def process_row(arch: str, build_rel: str, preset: str, slots: int, seed: int,
                tol_rel: float, kind: str, results_dir: Path) -> dict:
    """跑一组负载并产出汇总行；任何失败都落在 check 字段。"""
    row = {
        "arch": arch, "preset": preset, "slots": slots, "seed": seed,
        "u_time": None, "u_slot": None, "u_pe_run": None, "u_pe_all": None,
        "mac_util": None, "bank_conflict": None, "cycles": None,
        "array_runs": None, "check": "FAIL",
    }
    exe_dir = VP_DIR / build_rel
    mixed_exe = exe_dir / "gpcp-vp-cgra"
    golden_exe = exe_dir / "gpcp-vp"
    tag = f"{preset}_s{slots}_seed{seed}"
    row_dir = results_dir / tag
    row_dir.mkdir(parents=True, exist_ok=True)

    golden_txt = row_dir / "golden.txt"
    mixed_txt = row_dir / "mixed.txt"
    cycles_txt = row_dir / "cycles.txt"
    for stale in (golden_txt, mixed_txt, cycles_txt):
        stale.unlink(missing_ok=True)

    if run_workload(golden_exe, preset, slots, seed, golden_txt, None,
                    row_dir / "golden-run.log") != 0:
        print(f"FAIL {arch} {tag}: golden 运行失败", file=sys.stderr)
        return row
    if run_workload(mixed_exe, preset, slots, seed, mixed_txt, cycles_txt,
                    row_dir / "mixed-run.log") != 0:
        print(f"FAIL {arch} {tag}: 混合运行失败", file=sys.stderr)
        return row

    check_cmd = [
        sys.executable, str(VP_DIR / "tools" / "mixed_check.py"),
        "--golden", str(golden_txt), "--mixed", str(mixed_txt),
        "--kind", kind, "--tol-rel", str(tol_rel),
    ]
    passed = run_cmd(check_cmd, log_path=row_dir / "check.log") == 0

    # 人读利用率报告：失败不改变对账结果，只告警。
    util_log = row_dir / "util.log"
    util_cmd = [sys.executable, str(VP_DIR / "tools" / "report_cgra_util.py"),
                "--cycles", str(cycles_txt)]
    if run_cmd(util_cmd, log_path=util_log) != 0:
        print(f"WARN {arch} {tag}: report_cgra_util.py 失败（见 {util_log}）",
              file=sys.stderr)

    if not passed:
        print(f"FAIL {arch} {tag}: 对账未通过（见 {row_dir / 'check.log'}）",
              file=sys.stderr)
        return row

    row.update(compute_metrics(cycles_txt))
    row["check"] = "PASS"
    return row


def fmt(value) -> str:
    return "-" if value is None else f"{value:.6f}" if isinstance(value, float) else str(value)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="GPCP 架构参数扫描：按 arch 构建混合 VP 并汇总利用率/周期/冲突")
    parser.add_argument("--arches", default="gpcp_4x4,gpcp_8x8",
                        help="架构列表（逗号分隔，对应 vp/configs/<arch>.mk）")
    parser.add_argument("--presets", default="nr-full", help="负载 preset 列表")
    parser.add_argument("--slots", default="5", help="slots 列表")
    parser.add_argument("--seeds", default="1", help="seed 列表")
    parser.add_argument("--tol-rel", type=float, default=1e-3,
                        help="浮点对账相对误差阈值（传给 mixed_check.py）")
    args = parser.parse_args()

    arches = split_items(args.arches)
    presets = split_items(args.presets)
    try:
        slots_list = [int(s) for s in split_items(args.slots)]
        seeds = [int(s) for s in split_items(args.seeds)]
    except ValueError as exc:
        print(f"sweep_arch: slots/seeds 必须是整数列表: {exc}", file=sys.stderr)
        return 2
    if not arches or not presets or not slots_list or not seeds:
        print("sweep_arch: arches/presets/slots/seeds 不能为空", file=sys.stderr)
        return 2

    sweep_dir = VP_DIR / "build" / "sweep"
    log_dir = sweep_dir / "logs"
    results_root = sweep_dir / "results"
    summary_path = sweep_dir / "summary.json"
    kernel_json = VP_DIR / "build" / "cgra-gen" / "selected_kernels.json"
    kind = kernel_kind(kernel_json)

    rows: list[dict] = []
    for arch in arches:
        build_rel = f"build/sweep/{arch}"
        ok, reason = build_arch(arch, build_rel, kernel_json, log_dir)
        built = ok
        if not built:
            print(f"FAIL {arch}: {reason}", file=sys.stderr)
        for preset in presets:
            for slots in slots_list:
                for seed in seeds:
                    if not built:
                        rows.append({
                            "arch": arch, "preset": preset, "slots": slots,
                            "seed": seed, "u_time": None, "u_slot": None,
                            "u_pe_run": None, "u_pe_all": None, "mac_util": None,
                            "bank_conflict": None, "cycles": None,
                            "array_runs": None, "check": "FAIL",
                        })
                        continue
                    rows.append(process_row(
                        arch, build_rel, preset, slots, seed, args.tol_rel,
                        kind, results_root / arch))

    summary_path.parent.mkdir(parents=True, exist_ok=True)
    summary_path.write_text(json.dumps(rows, indent=2, ensure_ascii=False) + "\n",
                            encoding="utf-8")

    header = ["arch", "preset", "slots", "seed", "u_time", "u_slot", "u_pe_run",
              "u_pe_all", "mac_util", "bank_conflict", "cycles", "array_runs", "check"]
    print(" ".join(f"{h:>14}" for h in header))
    for row in rows:
        print(" ".join(f"{fmt(row[h]):>14}" for h in header))
    print(f"\nsummary: {summary_path}")
    return 0 if all(row["check"] == "PASS" for row in rows) else 1


if __name__ == "__main__":
    sys.exit(main())