"""blk_sim.py —— 算子级 RTL 并行仿真（block-level）。

把 cgracc 编译出的每个算子当作独立 DUT，喂构造好的输入，用
sim/cgra 的 Vcgra_axi_lite（纯 CGRA 阵列 RTL，无 CPU）单独跑，
互不依赖 → 可并行。

与 full SoC 仿真的差别：
  真 RTL：PE 数据通路、spad 双端口冲突、IMEM、sequencer 时序
  不含  ：CVA6 CPU、AXI/DMA 装载路径、CPU↔CGRA 交互

用法：
  python tools/blk_sim.py --op sub_wl_phy_link_1
"""
from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))

from cgracc.frontend.execute import execute
from cgracc.frontend.llvm import (extract_function, iter_functions,
                                  lower_function, parse_globals, parse_types)
from cgracc.frontend.outline import outline_ir

SPAD_MMIO = 0xA000          # spad 扁平字索引 → MMIO 字节地址：A000 + word*4
PE_WORDS = 16               # 每拍 16 个 PE


def load_kernel(path: str, name: str) -> tuple[list[int], list[int], list[int]]:
    """从 kernels.h 取出 (prog, seg_offset, seg_cycles)。单段内核也统一返回列表。"""
    text = open(path, encoding="utf-8").read()
    m = re.search(r"%s_prog\[\d+\][^=]*=\s*\{(.*?)\};" % re.escape(name),
                  text, re.S)
    if not m:
        raise SystemExit("kernels.h 里找不到 %s_prog" % name)
    prog = [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]+)u?", m.group(1))]

    def arr(kind: str) -> list[int]:
        mm = re.search(r"%s_%s\[\d+\]\s*=\s*\{([^}]*)\}" % (re.escape(name), kind),
                       text, re.S)
        if not mm:
            return []
        return [int(x, 10) for x in re.findall(r"\d+", mm.group(1))]

    offs, cycs = arr("seg_offset"), arr("seg_cycles")
    if not offs:
        offs, cycs = [0], [len(prog) // PE_WORDS]
    return prog, offs, cycs


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--ir", default="build/probe/phy_new.ll")
    ap.add_argument("--header", default="build/blk/kernels.h")
    ap.add_argument("--op", default="sub_wl_phy_link_1")
    ap.add_argument("--sim", default=os.path.join(
        os.path.dirname(__file__), "../../GPCP_RTL/sim/cgra/build/Vcgra_axi_lite"))
    ap.add_argument("--keep", action="store_true", help="保留中间文件")
    ap.add_argument("--debug", action="store_true", help="打印每段 spad 快照")
    args = ap.parse_args()

    text = open(args.ir, encoding="utf-8").read()
    t0 = parse_types(text)
    g0 = parse_globals(text, t0)
    ranges = {"%834": (4, 4), "%832": (-1, 1), "%833": (-1, 1),
              "%2": (4, 4), "%1": (48, 48), "%3": (0.01, 1.0)}
    text2, subs, _o, _r = outline_ir(
        text, ranges={k: v for k, v in ranges.items() if k in ("%832", "%833", "%834")},
        types=t0, globals_=g0, max_unroll=64, regions=[("wl_phy_link", "835", "848")])
    t = parse_types(text2)
    g = parse_globals(text2, t)
    sig, body, name = next(x for x in iter_functions(text2) if x[2] == args.op)
    lang = lower_function(sig, body, name, types=t, globals=g,
                          ranges={"%834": (4, 4), "%832": (-1, 1),
                                  "%833": (-1, 1), "%1": (4, 4), "%2": (4, 4),
                                  "%3": (0.01, 1.0)}, max_unroll=64)

    # ---- 构造完整初始 spad 镜像（常量 + 标量 + 输入）----
    q = lambda addr: 1 << lang.scales.get(addr, 15)
    first_in = min(lang.inputs.values()) if lang.inputs else 0
    ia = first_in
    spad = {addr: int(round(v * q(addr))) for addr, v in lang.consts.items()}
    # 通用可辨识输入：每个输入参数区按字数填不同幅值，保证独立可辨
    for pn, base in lang.inputs.items():
        for w in range(lang.input_words.get(pn, 0)):
            a = base + w
            spad[a] = int(round((0.25 + 0.125 * (w % 6)) * q(a)))
    # 标量：按 ranges 的中间值填（%832/%833 是 -1:1、%834 是 1:4）
    for nm, addr in lang.scalars.items():
        lo, hi = {"%832": (-1.0, 1.0), "%833": (-1.0, 1.0),
                  "%834": (1.0, 4.0)}.get(nm, (1.0, 4.0))
        spad[addr] = int(round(((lo + hi) / 2) * q(addr))) if abs(hi) <= 33267 else int((lo + hi) / 2)
    if "%834" in lang.scalars:
        spad[lang.scalars["%834"]] = 4

    # ---- 参考结果（Python 模型）----
    ref = dict(spad)
    execute(lang.nodes, ref)

    # ---- 写激励 ----
    prog, seg_off, seg_cyc = load_kernel(args.header, args.op)
    cycles = len(prog) // PE_WORDS
    tmp = os.path.join("build", "blk_run", args.op)
    os.makedirs(tmp, exist_ok=True)
    prog_p = os.path.join(tmp, "prog.hex")
    pre_p = os.path.join(tmp, "pre.txt")
    dump_p = os.path.join(tmp, "spad.txt")
    with open(prog_p, "w", encoding="utf-8") as f:
        for w in prog:
            f.write("0x%08x\n" % w)
    with open(pre_p, "w", encoding="utf-8") as f:
        for addr, val in sorted(spad.items()):
            f.write("%x %x\n" % (SPAD_MMIO + addr * 4, val & 0xFFFFFFFF))
    nwords = 2048                              # spad 全量（输出可能超出输入区）

    # ---- 跑真 RTL ----
    def wsl_path(p: str) -> str:
        p = os.path.abspath(p)
        if os.name != "nt":
            return p
        # D:\a\b → /mnt/d/a/b
        drv, rest = p[0].lower(), p[2:].replace("\\", "/")
        return "/mnt/%s%s" % (drv, rest)

    sim = os.path.abspath(args.sim)
    cur_spad = dict(spad)                      # 段间 spad 状态（跨段传递）
    # 多段内核：微码本身就是连续排列的（seg_offset 是各段起点），段间
    # 只有 spad 通信、PE 状态保持。因此一次装完整 prog 跑 Σcycles 拍，
    # 等价于桩里连续调用 cgracc_target_run（重生进程会清零 PE，不等价）。
    with open(prog_p, "w", encoding="utf-8") as f:
        for w in prog:
            f.write("0x%08x\n" % w)
    with open(pre_p, "w", encoding="utf-8") as f:
        for addr, val in sorted(spad.items()):
            f.write("%x %x\n" % (SPAD_MMIO + addr * 4, val & 0xFFFFFFFF))

    total_cycles = sum(seg_cyc)
    print("  %d 段，共 %d 拍，%d 字微码" % (len(seg_cyc), total_cycles, len(prog)))
    if args.debug:
        print("init spad[0..3] =", ["0x%x" % spad.get(x, -1) for x in range(4)])
    cmd = [sim, "--prog", prog_p, "--cycles", str(total_cycles),
           "--preload", pre_p, "--spad-dump", "0x%x" % SPAD_MMIO, str(nwords)]
    if os.name == "nt":
        cmd = ["wsl", "-e"] + [wsl_path(c) if os.path.exists(c) or c.startswith("/mnt") else c
                               for c in cmd]
    print("  run:", " ".join(os.path.basename(c) for c in cmd))
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=600,
                       encoding="utf-8", errors="replace")
    if r.returncode != 0:
        print(r.stdout[-600:], r.stderr[-600:])
        return 1
    for ln in r.stdout.splitlines():
        m = re.match(r"spad ([0-9a-fA-F]+) 0x([0-9a-fA-F]+)", ln.strip())
        if m:
            cur_spad[(int(m.group(1), 16) - SPAD_MMIO) // 4] = int(m.group(2), 16)

    got = {SPAD_MMIO + a * 4: v for a, v in cur_spad.items()}

    # ---- 对账 ----
    ok = True
    print("\n%-5s %-12s %-12s %s" % ("word", "rtl", "ref", ""))
    watch = set(ref) | set(ia + w for w in range(8))
    for addr in sorted(watch):
        if addr >= nwords:
            continue
        if addr not in ref:
            continue
        gv = got.get(SPAD_MMIO + addr * 4)
        rv = ref[addr] & 0xFFFFFFFF
        good = gv == rv
        ok &= good
        if not good or addr < ia + 8:
            print("%-5d 0x%08x   0x%08x   %s" % (addr, gv if gv is not None else 0,
                                                 rv, "OK" if good else "MISMATCH"))
    print("\nVERDICT:", "PASS（RTL 与 Python 模型逐位一致）" if ok else "FAIL")
    print("\nworkdir:", os.path.abspath(tmp))
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
