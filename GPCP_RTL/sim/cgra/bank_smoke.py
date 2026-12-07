#!/usr/bin/env python3
"""纯 RTL 双 IMEM bank 冒烟（T49）：同一微码分别装到 bank0 / bank1 运行。

只验证「bank1 的装载与取指通路」：若 bank1 取指有问题，阵列不会产生写入，
spad 结果与 bank0 不同（历史事故里表现为跑到 90M 周期不结束）。

用法：python3 sim/cgra/bank_smoke.py
依赖：sim/cgra/build/Vcgra_axi_lite（make -C sim/cgra）
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "cgra", "tools"))
from cgra import Program, spad_idx  # noqa: E402

BIN = os.path.join(HERE, "build", "Vcgra_axi_lite")
OUT = os.path.join(HERE, "build")

SPAD_SRC_BANK = 0      # 输入字
SPAD_DST_BANK = 7      # 输出字（与源不同 bank，避免 same-bank 竞争）


def spad_addr(bank, word):
    return 0xA000 + (bank * 32 + word) * 4


def build_inputs():
    """2 拍的直通搬运：cycle0 ld bank0[p] → cycle1 st bank7[p]。"""
    prog = Program()
    for p in range(16):
        prog.set(0, p, "ld", dst=0, imm=spad_idx(SPAD_SRC_BANK, p))
        prog.set(1, p, "st", a=0, imm=spad_idx(SPAD_DST_BANK, p))
    os.makedirs(OUT, exist_ok=True)
    prog_path = os.path.join(OUT, "bank_smoke_prog.hex")
    with open(prog_path, "w") as f:
        for w in prog.build(2):
            f.write("0x%010x\n" % w)

    pre = [(spad_addr(SPAD_SRC_BANK, p), 0x100 + p) for p in range(16)]
    pre += [(spad_addr(SPAD_DST_BANK, p), 0xFFFFFFFF) for p in range(16)]
    pre_path = os.path.join(OUT, "bank_smoke_preload.txt")
    with open(pre_path, "w") as f:
        for a, v in pre:
            f.write("%04x %08x\n" % (a, v))
    return prog_path, pre_path


def run(tag, prog_path, pre_path, bank):
    dump = os.path.join(OUT, "bank_smoke_%s_dump.txt" % tag)
    cmd = [BIN, "--prog", prog_path, "--cycles", "2", "--bank", str(bank),
           "--preload", pre_path, "--spad-dump", "0xA000", "832", "--dump", dump]
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       text=True,
                       env={k: v for k, v in os.environ.items() if k != "LD_LIBRARY_PATH"})
    if r.returncode != 0:
        print(r.stdout)
        print(r.stderr)
        sys.exit("台架运行失败（bank=%d），returncode=%d" % (bank, r.returncode))
    spad = {}
    for line in open(dump):
        m = re.match(r"spad ([0-9a-fA-F]{4}) 0x([0-9a-fA-F]{8})", line)
        if m:
            spad[int(m.group(1), 16)] = int(m.group(2), 16)
    return spad


def main():
    prog_path, pre_path = build_inputs()
    s0 = run("b0", prog_path, pre_path, 0)
    s1 = run("b1", prog_path, pre_path, 1)

    bad = 0
    for p in range(16):
        want = 0x100 + p
        got0 = s0.get(spad_addr(SPAD_DST_BANK, p))
        got1 = s1.get(spad_addr(SPAD_DST_BANK, p))
        if got0 != want:
            print("  FAIL bank0 dst[%d] got=%s want=0x%08x" % (p, hex(got0) if got0 is not None else None, want))
            bad += 1
        if got1 != want:
            print("  FAIL bank1 dst[%d] got=%s want=0x%08x" % (p, hex(got1) if got1 is not None else None, want))
            bad += 1
    diff = [a for a in set(s0) | set(s1) if s0.get(a) != s1.get(a)]
    if diff:
        print("  FAIL bank0/bank1 spad 不一致：%d 个字，例如 0x%04x" % (len(diff), diff[0]))
        bad += 1

    if bad:
        print("BANK_SMOKE: FAIL (%d)" % bad)
        return 1
    print("BANK_SMOKE: PASS — bank0 与 bank1 的 832 字 spad dump 逐字一致，dst 全部正确")
    return 0


if __name__ == "__main__":
    sys.exit(main())