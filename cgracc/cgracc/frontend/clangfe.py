"""调 clang/WSL 生成优化 IR（从 llvm.py 机械搬出）。

Windows 上没有 clang 时经 WSL 调用；`gen_ll` 固定 -O2 + 强制展开 + 禁
向量化，保证编译器只吃直线 SSA IR。
"""
from __future__ import annotations

import os
import subprocess


def _to_wsl(path: str) -> str:
    p = os.path.abspath(path)
    if os.name != "nt":
        return p
    drive, rest = os.path.splitdrive(p)
    return "/mnt/" + drive[0].lower() + rest.replace("\\", "/")


def _inc_flags(inc_dir: str, includes) -> list[str]:
    seen, flags = set(), []
    for d in [inc_dir, *(includes or ())]:
        path = _to_wsl(d) if os.name == "nt" else os.path.abspath(d)
        if path not in seen:
            seen.add(path)
            flags += ["-I", path]
    return flags


def gen_ll(src: str, out_ll: str, inc_dir: str = ".",
           includes=()) -> None:
    """调 clang 生成优化后的 IR；Windows 上没有 clang 时走 WSL。

    `includes` 是额外的头文件搜索目录（可重复），用于源码把头文件放在
    独立 include/ 目录的工程（如 wlbench）。
    """
    # -O2 + 强制展开：固定次数的循环在前端摊平，编译器只吃直线 IR。
    # threshold 放宽到能覆盖常见内核长度（256 点内积）。
    # -unroll-runtime=false：运行时次数的循环不要 clang 提前做部分展开（那会把
    # 循环拆成多块）；这类循环由编译器按测试向量上界自己展开。
    # 注意不能用 -unroll-count：它会把运行时循环强制部分展开。
    # unroll-threshold 越大，IR 越大（实测 wl_fft_cgra：100000 -> 13.8MB，
    # 8000 -> 1.1MB，下游按函数建 DFG 的成本随之爆炸）。可用
    # CGRA_UNROLL_THRESHOLD 调小以压低编译时间，代价是超大循环不再全展开。
    _no_unroll = os.environ.get("CGRA_NO_UNROLL") == "1"
    _thr = "0" if _no_unroll else os.environ.get("CGRA_UNROLL_THRESHOLD", "100000")
    opt = ["-O2", "-mllvm", "-unroll-runtime=false",
           "-mllvm", "-unroll-threshold=%s" % _thr,
           "-fno-vectorize", "-fno-slp-vectorize"]
    # CGRA_NO_UNROLL=1：完全不展开，把循环原样留给 cgracc 的硬件循环路径
    # （--hw-loop）。这是"循环体一次迭代当映射单位"的前端前提。
    if _no_unroll:
        opt += ["-fno-unroll-loops"]
    if os.name == "nt":
        cmd = ["wsl", "-e", "clang", "-S", "-emit-llvm"] + opt + _inc_flags(inc_dir, includes) + [
               "-o", _to_wsl(out_ll), _to_wsl(src)]
    else:
        cmd = ["clang", "-S", "-emit-llvm"] + opt + _inc_flags(inc_dir, includes) + [
               "-o", out_ll, src]
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        raise RuntimeError("clang 失败：\n" + (r.stderr or r.stdout)[:2000])


def _ir_text(src: str, out_ll: str, includes=()) -> str:
    """取优化后的 LLVM IR：`out_ll` 指向已存在的文件时直接读，跳过 clang。

    `--ll` 的语义是「直接使用已有的 .ll」（调试/无 clang 环境），只有在文件
    不存在时才回退到 clang 生成。没有任何输入时给出明确错误。
    """
    if out_ll and os.path.isfile(out_ll):
        with open(out_ll, encoding="utf-8") as f:
            return f.read()
    if not src:
        raise RuntimeError("没有 C 源码，也没有已存在的 .ll：无法生成 IR")
    if not out_ll:
        import tempfile
        out_ll = os.path.join(tempfile.gettempdir(), "cgracc_%d.ll" % os.getpid())
    gen_ll(src, out_ll, os.path.dirname(os.path.abspath(src)), includes)
    with open(out_ll, encoding="utf-8") as f:
        return f.read()
