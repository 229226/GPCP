#!/usr/bin/env python3
"""切点/调度自由度穷举工具（C-CUTPOINT@1，含 @2 并行澄清）。

对指定 kernel 在 cgracc 切段自由度空间（gap × capmul × n_regions × scheduler）
上做笛卡尔积枚举，复算每组合的总拍数，报告全局最小总拍数 `min_cycles` 以及
当前生产选择（基线 `split_into_runs`）是否已达该最小值。

并行化（@2）：组合级用 fork 进程池并行；每核先用一个 `sched=list` 组合快速
探测，若抛 RuntimeError 则该核 list 档整体跳过（num_total 仍计全 120，被跳过
者计入未成功）。单组合失败/超时跳过而非崩溃。输出 JSON 字段与退出码语义不变。

只读 cgracc，不修改 RTL/源树。
"""
from __future__ import annotations

import argparse
import json
import multiprocessing
import os
import sys
import tempfile
import time
import uuid

# C-KERNELMAP@1：kernel→源/函数映射与运行约定（与 perf_oracle.py 逐字一致）
KERNEL_SRC = {
    "wl_fft8_blk":       "wlbench_cgra/core/wl_fft_blk.c",
    "crc24_parity":      "wlbench_cgra/core/wl_crc.c",
    "crc24_step":        "wlbench_cgra/core/wl_crc.c",
    "crc24_tail":        "wlbench_cgra/core/wl_crc.c",
    "crc24b_step":       "wlbench_cgra/core/wl_crc.c",
    "crc24b_tail":       "wlbench_cgra/core/wl_crc.c",
    "wl_mmse_sc_blk":    "wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qpsk_blk": "wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qam16_blk":"wlbench_cgra/core/wl_scalar_blk.c",
    "wl_demap_qam64_blk":"wlbench_cgra/core/wl_scalar_blk.c",
}
INCLUDES = ["wlbench_cgra/include", "wlbench_cgra/core", "vp/build/t53-hwloop/compact"]
MODEL_YAML = "GPCP_RTL/compiler/targets/gpcp_4x4/model.yaml"

# 枚举空间（每核笛卡尔积 5×4×3×2=120）
GAPS = [None, 4, 5, 6, 8]
CAPMULS = [1.0, 1.3, 1.6, 2.0]
N_REGIONS = [2, 4, 6]
SCHEDULERS = ["list", "route"]

# fork 子进程继承的当前核上下文（避免 nodes/model 走 pickle）
_G: dict = {}


def _combo_job(combo):
    """子进程执行单个组合，返回总拍数；失败由异常向上传递。"""
    gap, capmul, n_r, sched = combo
    from cgracc.frontend.segments import _split_into_runs_gap

    parts = _split_into_runs_gap(
        _G["nodes"], _G["model"],
        route=(sched == "route"), scheduler="list",
        name=_G["func"], n_regions=n_r, trip_count=_G["trip"],
        max_gap=gap, capmul=capmul)
    return sum(p.cycles for p in parts)


def _run_combos_parallel(combos, jobs, per_timeout):
    """并行跑组合，返回 {combo: cycles}。失败/超时的组合不出现在结果里。"""
    results: dict = {}
    pending = list(combos)
    while pending:
        ctx = multiprocessing.get_context("fork")
        pool = ctx.Pool(processes=jobs)
        try:
            ars = [(c, pool.apply_async(_combo_job, (c,))) for c in pending]
            remainder: list = []
            for idx, (combo, ar) in enumerate(ars):
                try:
                    cycles = ar.get(timeout=per_timeout)
                except multiprocessing.TimeoutError:
                    # 该组合超时：放弃它；本轮尚未取结果的任务重建池重跑，
                    # 避免卡住的 worker 拖累后续组合（每轮至少淘汰一个超时组合）。
                    remainder = [c for c, _ in ars[idx + 1:]]
                    break
                except Exception:
                    continue
                else:
                    results[combo] = cycles
            pending = remainder
        finally:
            pool.terminate()
            pool.join()
    return results


def _enum_combos(lang, model, func, jobs, per_timeout):
    """枚举组合，返回 (best_cycles, best_cfg, num_ok, num_total)。"""
    from cgracc.frontend.segments import _split_into_runs_gap

    trip_count = getattr(lang, "trip_count", 1)

    # 快速探测：一个 sched=list 组合；抛异常则整核 list 档跳过
    list_ok = True
    try:
        _split_into_runs_gap(
            lang.nodes, model, route=False, scheduler="list",
            name=func, n_regions=4, trip_count=trip_count,
            max_gap=None, capmul=1.3)
    except Exception:
        list_ok = False

    combos = []
    for gap in GAPS:
        for capmul in CAPMULS:
            for n_r in N_REGIONS:
                for sched in SCHEDULERS:
                    if not list_ok and sched == "list":
                        continue
                    combos.append((gap, capmul, n_r, sched))

    num_total = len(GAPS) * len(CAPMULS) * len(N_REGIONS) * len(SCHEDULERS)

    _G["nodes"] = lang.nodes
    _G["model"] = model
    _G["func"] = func
    _G["trip"] = trip_count

    cycles_map = _run_combos_parallel(combos, jobs, per_timeout)

    best_cycles = None
    best_cfg = None
    for combo, cycles in cycles_map.items():
        if best_cycles is None or cycles < best_cycles:
            best_cycles = cycles
            gap, capmul, n_r, sched = combo
            best_cfg = {"gap": gap, "capmul": capmul,
                        "n_regions": n_r, "sched": sched}

    return best_cycles, best_cfg, len(cycles_map), num_total


def _compile_kernel(src_path, func, includes):
    """编译单个 kernel 返回 Lang；out_ll 用不存在的唯一临时路径避免命中缓存。"""
    from cgracc.frontend.llvm import compile_c

    out_ll = os.path.join(
        tempfile.gettempdir(), "cgracc_enum_%d_%s.ll" % (os.getpid(), uuid.uuid4().hex))
    return compile_c(src_path, func, out_ll, includes=includes)


def _run_kernel(kernel, model, workdir, jobs, per_timeout):
    """处理单个 kernel，返回 (结果 dict, 是否失败)。"""
    from cgracc.frontend.segments import split_into_runs

    src_path = os.path.join(workdir, KERNEL_SRC[kernel])
    includes = [os.path.join(workdir, d) for d in INCLUDES]

    t0 = time.monotonic()
    try:
        lang = _compile_kernel(src_path, kernel, includes)
        # 基线：生产多档取优结果
        parts = split_into_runs(
            lang.nodes, model, route=True, scheduler="list",
            name=kernel, n_regions=4, trip_count=getattr(lang, "trip_count", 1))
        current_cycles = sum(p.cycles for p in parts)
    except Exception as e:  # 基线编译/切段失败：记录并继续
        return {"kernel": kernel, "error": str(e)}, True

    min_cycles, argmin, num_ok, num_total = _enum_combos(
        lang, model, kernel, jobs, per_timeout)
    is_current_min = min_cycles is not None and current_cycles <= min_cycles

    result = {
        "kernel": kernel,
        "current_cycles": current_cycles,
        "min_cycles": min_cycles,
        "argmin": argmin if argmin is not None else {},
        "is_current_min": is_current_min,
        "num_ok": num_ok,
        "num_total": num_total,
    }
    print("[%s] current=%s min=%s ok=%d/%d 用时 %.1fs"
          % (kernel, current_cycles, min_cycles, num_ok, num_total,
             time.monotonic() - t0), file=sys.stderr)
    return result, False


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="切点/调度自由度穷举（C-CUTPOINT@1）")
    parser.add_argument("--kernels", required=True,
                        help="逗号分隔的 kernel 名列表")
    parser.add_argument("--out", default=None, help="输出 JSON 数组文件路径")
    parser.add_argument("--jobs", type=int, default=min(os.cpu_count() or 1, 16),
                        help="并行进程数（默认 min(CPU,16)）")
    parser.add_argument("--per-combo-timeout", type=float, default=300.0,
                        help="单组合超时秒数（默认 300）")
    args = parser.parse_args(argv)

    workdir = os.getcwd()
    # 允许未设置 PYTHONPATH 时也能导入 cgracc
    cgracc_dir = os.path.join(workdir, "cgracc")
    if cgracc_dir not in sys.path:
        sys.path.insert(0, cgracc_dir)

    from cgracc.ir.model import load_model

    model_path = os.path.join(workdir, MODEL_YAML)
    try:
        model = load_model(model_path)
    except Exception as e:
        print("加载模型失败：%s" % e, file=sys.stderr)
        return 1

    results = []
    exit_code = 0
    for kernel in [k.strip() for k in args.kernels.split(",") if k.strip()]:
        if kernel not in KERNEL_SRC:
            print("未知 kernel：%s，跳过" % kernel, file=sys.stderr)
            continue
        result, failed = _run_kernel(
            kernel, model, workdir, args.jobs, args.per_combo_timeout)
        results.append(result)
        if failed:
            exit_code = 1
            print("kernel %s 基线失败：%s" % (kernel, result.get("error")),
                  file=sys.stderr)

    text = json.dumps(results, ensure_ascii=False, indent=2)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(text)
    print(text)
    return exit_code


if __name__ == "__main__":
    sys.exit(main())