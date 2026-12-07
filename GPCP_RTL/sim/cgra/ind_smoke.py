#!/usr/bin/env python3
"""spad 间接寻址冒烟（T1 / C-ISA-IND@1）。

用 pack_inst（tools/cgra.py 的 enc/Program）手工置 imm[13]=1：
  - LD：地址取 src_a 的低 11 位；
  - ST：地址取 src_b 的低 11 位（写数据仍是 src_a）。
程序先把地址 mov 进寄存器（“寄存器存地址”），再间接 LD/ST，
断言其 spad 结果与直址写法（imm=spad_idx(...)）逐值一致；
并额外断言 imm[13]=1 时 imm[14] loop-idx 被忽略（IND 优先）。

用法：python3 sim/cgra/ind_smoke.py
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
from cgra import Program, LOOP_IDX_FLAG, spad_addr, spad_idx  # noqa: E402

BIN = os.path.join(HERE, "build", "Vcgra_axi_lite")
OUT = os.path.join(HERE, "build")

REG_LOOP_CTRL = 0x007C
IND_IMM_FLAG = 0x2000          # imm[13]：间接寻址
SRC_BANK, DST_BANK = 3, 9
IDX_N = 16                     # 16 个 PE 各搬运一个字
PROBE_WORDS = 832              # 覆盖 bank 0..25 的全部字（含 SRC/DST）
SENTINEL = 0xFFFFFFFF


def loop_ctrl(start, end, count):
    return ((count & 0x3FFF) << 18) | ((end & 0x1FF) << 9) | (start & 0x1FF)


def write_prog(prog, cycles, name):
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, name)
    with open(path, "w") as f:
        for w in prog.build(cycles):
            f.write("0x%010x\n" % w)
    return path


def write_preload(items, name):
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, name)
    with open(path, "w") as f:
        for a, v in items:
            f.write("%04x %08x\n" % (a, v))
    return path


def run(prog_path, pre_path, cycles, tag):
    dump = os.path.join(OUT, "ind_smoke_%s_dump.txt" % tag)
    cmd = [BIN, "--prog", prog_path, "--cycles", str(cycles),
           "--preload", pre_path, "--spad-dump", "0xA000", str(PROBE_WORDS),
           "--dump", dump]
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                       env={k: v for k, v in os.environ.items() if k != "LD_LIBRARY_PATH"})
    if r.returncode != 0:
        print(r.stdout)
        print(r.stderr)
        sys.exit("台架运行失败（%s），returncode=%d" % (tag, r.returncode))
    spad = {}
    for line in open(dump):
        m = re.match(r"spad ([0-9a-fA-F]{4}) 0x([0-9a-fA-F]{8})", line)
        if m:
            spad[int(m.group(1), 16)] = int(m.group(2), 16)
    return spad


def build_direct():
    """直址基线：LD/ST 的地址来自 imm[10:0]。"""
    prog = Program()
    for p in range(IDX_N):
        prog.set(0, p, "ld", dst=2, imm=spad_idx(SRC_BANK, p))
        prog.set(1, p, "st", a=2, imm=spad_idx(DST_BANK, p))
    return write_prog(prog, 2, "ind_direct_prog.hex")


def build_indirect(flag):
    """寄存器存地址 → 间接 LD/ST：地址来自各指令的源操作数。"""
    prog = Program()
    for p in range(IDX_N):
        prog.set(0, p, "mov", a="imm", dst=1, imm=spad_idx(SRC_BANK, p))  # r1 = 源地址
        prog.set(1, p, "ld", a=1, dst=2, imm=flag)                        # r2 <- [r1]
        prog.set(2, p, "mov", a="imm", dst=4, imm=spad_idx(DST_BANK, p))  # r4 = 目标地址
        prog.set(3, p, "st", a=2, b=4, imm=flag)                          # [r4] <- r2
    return prog


def make_preloads():
    plain = [(REG_LOOP_CTRL, loop_ctrl(0, 0, 0))]
    for w in range(32):
        plain.append((spad_addr(SRC_BANK, w),
                      (0x100 + w) if w < IDX_N else SENTINEL))
        plain.append((spad_addr(DST_BANK, w), SENTINEL))
    pre_plain = write_preload(plain, "ind_pre_plain.txt")

    looped = [(REG_LOOP_CTRL, loop_ctrl(0, 3, 2))] + plain[1:]
    pre_loop = write_preload(looped, "ind_pre_loop.txt")
    return pre_plain, pre_loop


def check_spad(tag, spad):
    bad = 0
    for p in range(IDX_N):
        want = 0x100 + p
        got = spad.get(spad_addr(DST_BANK, p))
        if got != want:
            if bad < 12:
                print("  FAIL %s: dst word%d got=%s want=0x%08x"
                      % (tag, p, hex(got) if got is not None else None, want))
            bad += 1
        if spad.get(spad_addr(SRC_BANK, p)) != want:
            if bad < 12:
                print("  FAIL %s: src word%d 被改写" % (tag, p))
            bad += 1
    for w in range(IDX_N, 32):
        if spad.get(spad_addr(DST_BANK, w)) != SENTINEL:
            if bad < 12:
                print("  FAIL %s: dst word%d 越界被写" % (tag, w))
            bad += 1
    return bad


def check_equal(tag, a, b):
    diff = [k for k in set(a) | set(b) if a.get(k) != b.get(k)]
    if diff:
        k = diff[0]
        print("  FAIL %s：%d 个 spad 字不一致，例如 0x%04x（0x%08x vs 0x%08x）"
              % (tag, len(diff), k, a.get(k, 0), b.get(k, 0)))
        return 1
    return 0


def main():
    if not os.path.exists(BIN):
        sys.exit("先构建台架：make -C sim/cgra")

    pre_plain, pre_loop = make_preloads()
    spad_direct = run(build_direct(), pre_plain, 2, "direct")
    spad_ind = run(write_prog(build_indirect(IND_IMM_FLAG), 4, "ind_prog.hex"),
                   pre_plain, 4, "indirect")

    bad = check_spad("direct", spad_direct)
    bad += check_spad("indirect", spad_ind)
    bad += check_equal("间接 vs 直址", spad_ind, spad_direct)

    # imm[13]=1 与 imm[14] 同时置位：地址应完全来自操作数，loop-idx 被忽略。
    spad_loop = run(write_prog(build_indirect(IND_IMM_FLAG | LOOP_IDX_FLAG), 5,
                               "ind_loop_prog.hex"),
                    pre_loop, 5, "ind_loop")
    bad += check_equal("IND 优先于 loop-idx", spad_loop, spad_ind)

    if bad:
        print("IND_SMOKE: FAIL (%d)" % bad)
        return 1
    print("IND_SMOKE: PASS — imm[13]=1 的间接 LD/ST 与直址逐值一致，"
          "且 IND 优先于 imm[14] loop-idx")
    return 0


if __name__ == "__main__":
    sys.exit(main())