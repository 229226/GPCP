#!/usr/bin/env python3
"""加资源实验（A）：对指定 kernel 扫描 compute.registers，测量实测拍数 T 与相对基线 ΔT。

设计契约见 design.md §2.4 C-RESSWEEP@1。

要点：
- `registers` 是 cgracc 调度真实使用的约束（regalloc 槽位、route 的 max_gap、
  mesh 活跃值上限都取 model.compute.registers），因此它是唯一有效的加资源旋钮。
- `interconnect.out_ports` 当前调度未使用，不能作为旋钮。
- 加 PE 用 gpcp_8x8（units=64），仅有接口验证模型、无 RTL；只作并行度头寸估计。

运行（WSL，cwd 必须为工作区根）：
    PYTHONPATH=cgracc python3 tools/resource_sweep.py \
        --kernels crc24_step,wl_demap_qam64_blk,wl_demap_qam16_blk \
        --out /tmp/ressweep.json
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

# ---- C-KERNELMAP@1：与其它工具逐字一致的 kernel→源映射 ----
KERNEL_SRC = {
    "wl_fft8_blk":        "wlbench_cgra/core/wl_fft_blk.c",
    "crc24_parity":       "wlbench_cgra/core/wl_crc.c",
    "crc24_step":         "wlbench_cgra/core/wl_crc.c",
    "crc24_tail":         "wlbench_cgra/core/wl_crc.c",
    "crc24b_step":        "wlbench_cgra/core/wl_crc.c",
    "crc24b_tail":        "wlbench_cgra/core/wl_crc.c",
    "wl_mmse_sc_blk":     "wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qpsk_blk":  "wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qam16_blk": "wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qam64_blk": "wlbench_cgra/core/wl_scalar_blk.c",
}
INCLUDES = ["wlbench_cgra/include", "wlbench_cgra/core",
            "vp/build/t53-hwloop/compact"]
MODEL_YAML = "GPCP_RTL/compiler/targets/gpcp_4x4/model.yaml"
MODEL_YAML_8X8 = "GPCP_RTL/compiler/targets/gpcp_8x8/model.yaml"

# 生产基线（R=8）应复现的拍数；用于偏差标注
EXPECTED_BASELINE = {
    "crc24_step": 126,
    "wl_demap_qam64_blk": 272,
    "wl_demap_qam16_blk": 142,
}

DEFAULT_REGISTERS = [8, 12, 16, 32]
COMPILE_TIMEOUT_S = 900


def _workspace() -> str:
    return os.getcwd()


def _abs(path: str) -> str:
    return path if os.path.isabs(path) else os.path.join(_workspace(), path)


def _macro(name: str) -> str:
    return "".join(c if c.isalnum() else "_" for c in name).upper()


def _set_registers(model_path: str, registers: int) -> None:
    """把 model.yaml 中 compute.registers 改为指定值（逐行替换首个匹配）。"""
    with open(model_path, "r", encoding="utf-8") as f:
        text = f.read()
    new, n = re.subn(r"(?m)^(\s*registers:\s*)\d+(\s*(?:#.*)?)$",
                     r"\g<1>%d\g<2>" % registers, text, count=1)
    if n != 1:
        raise RuntimeError("model.yaml 中未找到 compute.registers 字段")
    with open(model_path, "w", encoding="utf-8") as f:
        f.write(new)


def _prepare_target(registers: int, dest: str) -> str:
    """复制 gpcp_4x4 target 目录并改写 registers，返回该临时 target 目录。"""
    src_dir = os.path.dirname(_abs(MODEL_YAML))
    shutil.copytree(src_dir, dest)
    _set_registers(os.path.join(dest, "model.yaml"), registers)
    return dest


def _excludes_for(kernel: str, src: str) -> list[str]:
    """同一源文件里的其它 kernel 强制留主机，缩短 --auto 编译时间；
    目标 kernel 的调度与其它 kernel 是否编译无关，结果不变。"""
    return [k for k, s in KERNEL_SRC.items() if s == src and k != kernel]


def _compile_path_T(kernel: str, src: str, target_dir: str, out_dir: str) -> int:
    """生产路径：python -m cgracc compile-c --auto，从 kernels.h 读 *_CYCLES_TOTAL。"""
    cgracc_dir = os.path.join(_workspace(), "cgracc")
    env = dict(os.environ)
    env["PYTHONPATH"] = cgracc_dir + (os.pathsep + env["PYTHONPATH"]
                                      if env.get("PYTHONPATH") else "")
    cmd = [sys.executable, "-m", "cgracc", "compile-c", "--auto",
           "--arch", target_dir, "--target-path", target_dir]
    for inc in INCLUDES:
        cmd += ["-I", _abs(inc)]
    cmd += ["--src", _abs(src), "--emit-host", out_dir]
    excl = _excludes_for(kernel, src)
    if excl:
        cmd += ["--exclude", ",".join(excl)]
    proc = subprocess.run(cmd, cwd=cgracc_dir, env=env, capture_output=True,
                          text=True, encoding="utf-8", errors="replace",
                          timeout=COMPILE_TIMEOUT_S)
    header = os.path.join(out_dir, "kernels.h")
    if proc.returncode == 0 and os.path.isfile(header):
        with open(header, "r", encoding="utf-8") as f:
            m = re.search(r"\b%s_CYCLES_TOTAL\s+(\d+)" % _macro(kernel), f.read())
        if m:
            return int(m.group(1))
    detail = (proc.stderr or proc.stdout or "").strip().splitlines()
    tail = detail[-1] if detail else "无输出"
    raise RuntimeError("compile-c --auto 未产出 %s 的 CYCLES_TOTAL（rc=%d：%s）"
                       % (kernel, proc.returncode, tail))


def _sched_T(kernel: str, src: str, model_path: str) -> int:
    """回退路径：用修改后的 model 跑生产切段 split_into_runs 复算 T。"""
    from cgracc.frontend.llvm import compile_c
    from cgracc.frontend.segments import split_into_runs
    from cgracc.ir.model import load_model

    model = load_model(model_path)
    lang = compile_c(_abs(src), kernel, "", includes=[_abs(i) for i in INCLUDES])
    trip_count = int(getattr(lang, "trip_count", 1) or 1)
    parts = split_into_runs(lang.nodes, model, route=True, scheduler="list",
                            name=kernel, trip_count=trip_count)
    return sum(p.cycles for p in parts)


def _measure_register(kernel: str, src: str, registers: int,
                      tmp_root: str) -> dict:
    """测量单个 registers 档的 T；优先生产编译路径，失败回退 sched。"""
    target_dir = os.path.join(tmp_root, "t_%s_r%d" % (kernel, registers))
    out_dir = os.path.join(tmp_root, "o_%s_r%d" % (kernel, registers))
    os.makedirs(out_dir, exist_ok=True)
    rec = {"registers": registers, "T": None, "path": "sched",
           "error": None, "delta_vs_baseline": None}
    try:
        _prepare_target(registers, target_dir)
        rec["T"] = _compile_path_T(kernel, src, target_dir, out_dir)
        rec["path"] = "compile"
        return rec
    except Exception as exc:  # noqa: BLE001 - 任何编译/emit 失败都回退
        compile_err = str(exc)
    # 回退：registers>8 无法编码进 3-bit dst 字段时正是走这里
    try:
        rec["T"] = _sched_T(kernel, src, os.path.join(target_dir, "model.yaml"))
        rec["path"] = "sched"
        rec["error"] = None
        return rec
    except Exception as exc:  # noqa: BLE001
        rec["T"] = None
        rec["path"] = "sched"
        rec["error"] = "compile: %s | sched: %s" % (compile_err, exc)
        return rec


def _prepare_8x8_model(tmp_root: str) -> str:
    """构造可调度的 gpcp_8x8 等价模型（units=64、max_run=128、spad 128x64）。

    gpcp_8x8/model.yaml 只描述算力/存储接口，未给 interconnect 与 spad
    layout，而 sched 路径的 coarse_map/route_slots/legality 都需要它们。
    这里以 4x4 模型为底，套用 gpcp_8x8 声明的那几项差异（阵列 16→64、
    单 run 8192/64=128 拍、spad 128 bank x 64 字、mesh 8x8），得到同族等价
    模型；仅用于并行度头寸估计（无 RTL）。
    """
    dest = os.path.join(tmp_root, "target_8x8")
    os.makedirs(dest, exist_ok=True)
    model_path = os.path.join(dest, "model.yaml")
    with open(_abs(MODEL_YAML), "r", encoding="utf-8") as f:
        text = f.read()
    text = text.replace("name: gpcp-4x4", "name: gpcp-8x8")
    subs = [
        (r"(?m)^(\s*max_run_cycles:\s*)\d+", 128),
        (r"(?m)^(\s*units:\s*)\d+", 64),
        (r"(?m)^(\s*banks:\s*)64\b", 128),          # spad banks（首个 64）
        (r"(?m)^(\s*words_per_bank:\s*)32\b", 64),  # spad 字/bank
        (r"(?m)^(\s*words_per_bank:\s*)512\b", 128),  # imem 字/bank
        (r"(?m)^(\s*rows:\s*)4\b", 8),              # mesh 行
        (r"(?m)^(\s*cols:\s*)4\b", 8),              # mesh 列
    ]
    for pat, val in subs:
        text = re.sub(pat, r"\g<1>%d" % val, text, count=1)
    with open(model_path, "w", encoding="utf-8") as f:
        f.write(text)
    return model_path


def _measure_8x8(kernel: str, src: str, tmp_root: str) -> dict:
    """gpcp_8x8（units=64，无 RTL）sched 路径 T，作为并行度头寸估计。"""
    from cgracc.ir.model import load_model

    model_path = _prepare_8x8_model(tmp_root)
    model = load_model(model_path)
    note = ("gpcp_8x8：units=%d，max_run_cycles=%d，仅接口验证模型（无 RTL）；"
            "sched 路径测得 T，仅作并行度头寸估计"
            % (model.compute.units, model.time.max_run_cycles))
    rec = {"T": None, "note": note}
    try:
        rec["T"] = _sched_T(kernel, src, model_path)
    except Exception as exc:  # noqa: BLE001
        rec["note"] = note + "；失败：%s" % exc
    return rec


def sweep_kernel(kernel: str, registers_values: list[int], want_8x8: bool,
                 tmp_root: str) -> dict:
    src = KERNEL_SRC[kernel]
    results = [_measure_register(kernel, src, r, tmp_root)
               for r in registers_values]

    # baseline 固定取 R=8（生产配置）
    baseline = next((x["T"] for x in results if x["registers"] == 8), None)
    if baseline is None and 8 not in registers_values:
        try:
            baseline = _measure_register(kernel, src, 8,
                                         os.path.join(tmp_root, "base"))["T"]
        except Exception:  # noqa: BLE001
            baseline = None
    for x in results:
        x["delta_vs_baseline"] = (None if x["T"] is None or baseline is None
                                  else x["T"] - baseline)

    note = ""
    exp = EXPECTED_BASELINE.get(kernel)
    if exp is not None and baseline is not None and baseline != exp:
        note = "baseline(R=8)=%d 与生产预期 %d 不符" % (baseline, exp)

    return {
        "kernel": kernel,
        "src": src,
        "baseline_T": baseline,
        "results": results,
        "units8x8": (_measure_8x8(kernel, src, tmp_root) if want_8x8 else None),
        "note": note,
    }


def _print_table(rows: list[dict]) -> None:
    for row in rows:
        print("kernel=%s  src=%s  baseline_T=%s%s"
              % (row["kernel"], row["src"], row["baseline_T"],
                 ("  [" + row["note"] + "]") if row.get("note") else ""))
        print("  %-10s %-8s %-8s %s" % ("registers", "T", "path", "Δvs_baseline"))
        for x in row["results"]:
            print("  %-10s %-8s %-8s %s"
                  % (x["registers"],
                     "-" if x["T"] is None else x["T"],
                     x["path"],
                     "-" if x["delta_vs_baseline"] is None
                     else ("%+d" % x["delta_vs_baseline"])))
            if x["error"]:
                print("    error: %s" % x["error"])
        u = row.get("units8x8")
        if u is not None:
            print("  units8x8: T=%s  %s"
                  % ("-" if u["T"] is None else u["T"], u["note"]))
        print()


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(
        description="加资源实验（A）：registers 扫描 + 可选 8x8 并行度估计")
    ap.add_argument("--kernels", required=True,
                    help="逗号分隔的 kernel 名（映射见 C-KERNELMAP@1）")
    ap.add_argument("--registers", default=",".join(map(str, DEFAULT_REGISTERS)),
                    help="逗号分隔的 registers 档，默认 8,12,16,32")
    ap.add_argument("--units-8x8", action="store_true",
                    help="额外用 gpcp_8x8（units=64，无 RTL）估计并行度头寸")
    ap.add_argument("--out", default="", help="JSON 输出文件路径")
    args = ap.parse_args(argv)

    try:
        registers_values = sorted({int(x) for x in args.registers.split(",")
                                   if x.strip()})
    except ValueError:
        print("resource_sweep: --registers 需为逗号分隔整数", file=sys.stderr)
        return 2

    kernels = [k.strip() for k in args.kernels.split(",") if k.strip()]
    rows: list[dict] = []
    tmp_root = tempfile.mkdtemp(prefix="ressweep_")
    try:
        for kernel in kernels:
            if kernel not in KERNEL_SRC:
                print("resource_sweep: 未知 kernel '%s'，跳过" % kernel,
                      file=sys.stderr)
                continue
            rows.append(sweep_kernel(kernel, registers_values,
                                     args.units_8x8, tmp_root))
    finally:
        shutil.rmtree(tmp_root, ignore_errors=True)

    _print_table(rows)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump(rows, f, indent=1, ensure_ascii=False)
        print("resource_sweep: JSON -> %s" % args.out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())