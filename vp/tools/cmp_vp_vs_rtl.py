#!/usr/bin/env python3
"""VP 与 Verilator 纯 CGRA 台架逐字对拍（小规模、精确数值）。

同一份微码、同一份 spad 初值，分别喂给：
  - GPCP_RTL/sim/cgra/build/Vcgra_axi_lite （真 RTL，经 WSL）
  - vp/build/libgpcp_vp.so            （虚拟原型，经 ctypes）

输出全部发生变化的 spad 字的精确数值、逐字差异与周期口径。

用法（任意目录）：
  python3 vp/tools/cmp_vp_vs_rtl.py
  python3 vp/tools/cmp_vp_vs_rtl.py --op sub_wl_phy_link_1
"""
from __future__ import annotations

import argparse
import ctypes
import importlib.util
import os
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "cgracc"))

from cgracc.frontend.execute import execute
from cgracc.frontend.llvm import (iter_functions, lower_function,
                                  parse_globals, parse_types)
from cgracc.frontend.outline import outline_ir

_spec = importlib.util.spec_from_file_location(
    "blk_sim", ROOT / "cgracc/tools/blk_sim.py")
_blk = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_blk)
load_kernel = _blk.load_kernel

SPAD_MMIO = 0xA000
NSPAD = 2048
PES = 16


def wsl_path(p: str) -> str:
    p = os.path.abspath(p)
    if os.name != "nt":
        return p
    drv, rest = p[0].lower(), p[2:].replace("\\", "/")
    return "/mnt/%s%s" % (drv, rest)


def build_stim(ir: pathlib.Path, header: pathlib.Path, op: str):
    """复用 blk_sim 的激励构造，得到 (初值, Python 参考, 微码, 拍数)。"""
    text = ir.read_text(encoding="utf-8")
    t0 = parse_types(text)
    g0 = parse_globals(text, t0)
    text2, _subs, _o, _r = outline_ir(
        text,
        ranges={"%832": (-1, 1), "%833": (-1, 1), "%834": (4, 4)},
        types=t0, globals_=g0, max_unroll=64,
        regions=[("wl_phy_link", "835", "848")])
    t = parse_types(text2)
    g = parse_globals(text2, t)
    _sig, body, name = next(x for x in iter_functions(text2) if x[2] == op)
    lang = lower_function(
        _sig, body, name, types=t, globals=g,
        ranges={"%834": (4, 4), "%832": (-1, 1), "%833": (-1, 1),
                "%1": (4, 4), "%2": (4, 4), "%3": (0.01, 1.0)},
        max_unroll=64)

    q = lambda addr: 1 << lang.scales.get(addr, 15)
    spad = {addr: int(round(v * q(addr))) for addr, v in lang.consts.items()}
    for pn, base in lang.inputs.items():
        for w in range(lang.input_words.get(pn, 0)):
            a = base + w
            spad[a] = int(round((0.25 + 0.125 * (w % 6)) * q(a)))
    for nm, addr in lang.scalars.items():
        lo, hi = {"%832": (-1.0, 1.0), "%833": (-1.0, 1.0),
                  "%834": (1.0, 4.0)}.get(nm, (1.0, 4.0))
        spad[addr] = (int(round((lo + hi) / 2)) if abs(hi) <= 33267
                      else int((lo + hi) / 2))
    if "%834" in lang.scalars:
        spad[lang.scalars["%834"]] = 4

    ref = dict(spad)
    execute(lang.nodes, ref)
    prog, _offs, cycs = load_kernel(str(header), op)
    return spad, ref, prog, sum(cycs)


def run_rtl(sim: pathlib.Path, prog, spad, cycles, tmp: pathlib.Path):
    tmp.mkdir(parents=True, exist_ok=True)
    prog_p, pre_p = tmp / "prog.hex", tmp / "pre.txt"
    prog_p.write_text("".join("0x%08x\n" % w for w in prog), encoding="utf-8")
    pre_p.write_text("".join("%x %x\n" % (SPAD_MMIO + a * 4, v & 0xFFFFFFFF)
                             for a, v in sorted(spad.items())), encoding="utf-8")
    cmd = [str(sim), "--prog", str(prog_p), "--cycles", str(cycles),
           "--preload", str(pre_p), "--spad-dump", hex(SPAD_MMIO), str(NSPAD)]
    if os.name == "nt":
        cmd = ["wsl", "-e"] + [
            wsl_path(c) if os.path.exists(c) or c.startswith("/mnt") else c
            for c in cmd]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=600,
                       encoding="utf-8", errors="replace")
    if r.returncode != 0:
        raise SystemExit("RTL 运行失败: %s\n%s" % (r.stdout[-800:], r.stderr[-800:]))
    out = {}
    for ln in r.stdout.splitlines():
        m = re.match(r"spad ([0-9a-fA-F]+) 0x([0-9a-fA-F]+)", ln.strip())
        if m:
            out[(int(m.group(1), 16) - SPAD_MMIO) // 4] = int(m.group(2), 16)
    return out, cmd


def run_vp(lib_path: pathlib.Path, prog, spad, cycles):
    lib = ctypes.CDLL(str(lib_path))
    lib.vp_probe_reset.restype = None
    lib.vp_probe_spad_set.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
    lib.vp_probe_spad_set.restype = None
    lib.vp_probe_spad_get.argtypes = [ctypes.c_uint32]
    lib.vp_probe_spad_get.restype = ctypes.c_uint32
    lib.vp_probe_imem_set.argtypes = [ctypes.c_uint32, ctypes.c_uint32,
                                     ctypes.c_uint32]
    lib.vp_probe_imem_set.restype = None
    lib.vp_probe_run.argtypes = [ctypes.c_uint32, ctypes.c_uint32,
                                ctypes.c_uint32, ctypes.c_uint32]
    lib.vp_probe_run.restype = ctypes.c_int
    lib.vp_probe_cycles.restype = ctypes.c_uint64
    lib.vp_probe_errors.restype = ctypes.c_uint32

    lib.vp_probe_reset()
    for a, v in spad.items():
        lib.vp_probe_spad_set(a, v & 0xFFFFFFFF)
    for i, w in enumerate(prog):
        lib.vp_probe_imem_set(0, i, w)
    c0 = lib.vp_probe_cycles()
    rc = lib.vp_probe_run(0, cycles, 0, 0)
    c1 = lib.vp_probe_cycles()
    errs = lib.vp_probe_errors()
    out = {a: lib.vp_probe_spad_get(a) for a in range(NSPAD)}
    return out, rc, c1 - c0, errs


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--op", default="sub_wl_phy_link_1")
    ap.add_argument("--ir", default=str(ROOT / "cgracc/build/probe/phy_new.ll"))
    ap.add_argument("--header", default=str(ROOT / "cgracc/build/blk/kernels.h"))
    ap.add_argument("--sim", default=str(ROOT /
                    "GPCP_RTL/sim/cgra/build/Vcgra_axi_lite"))
    ap.add_argument("--lib", default=str(ROOT / "vp/build/libgpcp_vp.so"))
    ap.add_argument("--show", type=int, default=24, help="最多打印多少个变化字")
    args = ap.parse_args()

    spad, ref, prog, cycles = build_stim(pathlib.Path(args.ir),
                                         pathlib.Path(args.header), args.op)
    tmp = ROOT / "vp/build/cmp" / args.op
    rtl, cmd = run_rtl(pathlib.Path(args.sim), prog, spad, cycles, tmp)
    vp, rc, vp_cycles, errs = run_vp(pathlib.Path(args.lib), prog, spad, cycles)

    changed = [a for a in range(NSPAD) if rtl.get(a, 0) != spad.get(a, 0)]
    bad = [a for a in range(NSPAD) if rtl.get(a, 0) != vp.get(a, 0)]

    lines = []
    add = lines.append
    add("算子            : %s" % args.op)
    add("微码规模        : %d 字 / %d 拍（16 PE × %d）" % (len(prog), cycles, cycles))
    add("输入 spad 字    : %d" % len(spad))
    add("RTL 命令        : %s" % " ".join(os.path.basename(c) for c in cmd[1:]))
    add("")
    add("=== 数值对账（精确值，十六进制 32-bit）===")
    add("%-6s %-12s %-12s %-12s %s" %
        ("addr", "init", "Verilator", "VP", "判定"))
    show = changed[:args.show]
    for a in show:
        iv = spad.get(a, 0)
        rv = rtl.get(a, 0)
        pv = vp.get(a, 0)
        ok = "OK" if rv == pv else "MISMATCH"
        add("%-6d 0x%08x   0x%08x   0x%08x   %s" %
            (a, iv, rv, pv, ok))
    if len(changed) > len(show):
        add("... 其余 %d 个变化字见完整 dump（差异字数见下）" %
            (len(changed) - len(show)))
    add("")
    add("变化字总数      : %d" % len(changed))
    add("RTL vs VP 差异  : %d / %d 字" % (len(bad), NSPAD))
    if bad:
        add("差异地址(前12)  : %s" % [a for a in bad[:12]])
    add("VP run rc/errors: %d / %d" % (rc, errs))
    add("")
    add("=== 周期口径 ===")
    add("Verilator 阵列  : %d 拍（纯 IMEM 执行，无启动开销）" % cycles)
    add("VP 本次 run     : %d 拍（含 32 拍启动 + %d 拍执行）" % (vp_cycles, cycles))
    add("工作目录        : %s" % tmp)
    add("")
    verdict = ("PASS：RTL 与 VP 逐字一致" if not bad and errs == 0
               else "FAIL：存在数值差异")
    add("VERDICT         : %s" % verdict)
    text = "\n".join(lines)
    print(text)
    report = tmp / "cmp_report.txt"
    report.write_text(text + "\n", encoding="utf-8")
    print("\n报告已写入: %s" % report)
    return 0 if not bad and errs == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
