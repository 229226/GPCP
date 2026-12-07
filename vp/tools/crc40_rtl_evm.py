#!/usr/bin/env python3
"""40-bit 端到端对账：把 cgracc 生成的 crc24_step 40-bit 微码装进
Verilator 台架（GPCP_RTL/sim/cgra/build/Vcgra_axi_lite），跑完读回 spad[2]，
与 CPU 参考（crc24_step 的 A/B 矩阵位串行实现）逐位对账。

用法（WSL）：
    python3 vp/tools/crc40_rtl_evm.py

退出码 0 = 全部用例位一致（crc 为整数，等价 EVM=0.000%）。
"""
import os
import re
import subprocess
import sys

ROOT = "/mnt/d/Data/GPCP"
WB = os.path.join(ROOT, "cgracc/build/tc_crc40")          # 40-bit 生成头
SIM = os.path.join(ROOT, "GPCP_RTL/sim/cgra/build/Vcgra_axi_lite")
OUT = os.path.join(ROOT, "vp/build/crc40")
KERNEL = "crc24_step"
CYCLES = 98                                                # = segments[0]

# wlbench/core/wl_crc.c 的 crc24_A / crc24_B（黄金参考矩阵）
A = [
    0x0048ff44, 0x00d901cc, 0x00b20398, 0x002cf875,
    0x00110fae, 0x006ae018, 0x009d3f75, 0x007281ae,
    0x00e5035d, 0x00ca06bb, 0x00dcf233, 0x00f11b23,
    0x00e23646, 0x00c46c8c, 0x00c0265c, 0x00804cb9,
    0x00009972, 0x0049cda1, 0x00db6407, 0x00b6c80e,
    0x006d901c, 0x00db2039, 0x00b64073, 0x00247fa2,
]
B = [
    0xfc22ff12, 0x8233809b, 0x4119c04d, 0xdcae1f34,
    0x9275f088, 0xb5180756, 0xa6aefcb9, 0xaf75814e,
    0x57bac0a7, 0x2bdd6053, 0xe9cc4f3b, 0x88c4d88f,
    0x44626c47, 0x22313623, 0xed3a6403, 0x769d3201,
    0x3b4e9900, 0xe185b392, 0x8ce026db, 0x4670136d,
    0x233809b6, 0x119c04db, 0x08ce026d, 0xf845fe24,
]


def parity(x):
    x ^= x >> 16
    x ^= x >> 8
    x ^= x >> 4
    x ^= x >> 2
    x ^= x >> 1
    return x & 1


def cpu_ref(crc, word):
    nxt = 0
    for j in range(24):
        pa = parity(A[j] & crc)
        pb = parity(B[j] & word)
        nxt |= (pa ^ pb) << j
    return nxt & 0xFFFFFFFF


def extract_array(path, name, lo_hex=False):
    text = open(path, encoding="utf-8").read()
    m = re.search(r"%s\[\d+\][^=]*=\s*\{(.*?)\};" % re.escape(name), text, re.S)
    if not m:
        raise SystemExit("找不到数组 %s（%s）" % (name, path))
    return [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]+)u?", m.group(1))]


def run_case(crc, word, consts, prog):
    spad = [0] * 82
    spad[0] = crc
    spad[1] = word
    for i, v in enumerate(consts):
        spad[2 + i] = v

    os.makedirs(OUT, exist_ok=True)
    pprog = os.path.join(OUT, "crc_prog.hex")
    pdma = os.path.join(OUT, "crc_dma_mem.txt")
    popsh = os.path.join(OUT, "crc_dma_ops.txt")
    pdump = os.path.join(OUT, "crc_rtl_dump.txt")
    # IMEM 槽 = 64-bit：每行 0x%016x（高 24 位为 0）
    with open(pprog, "w") as f:
        f.write("\n".join("0x%016x" % (w & 0xFFFFFFFFFFFFFFFF) for w in prog) + "\n")
    with open(pdma, "w") as f:
        f.write("\n".join("0x%08x" % (w & 0xFFFFFFFF) for w in spad) + "\n")
    # src RAM 字节 0, dst spad word 0, len 82, page 0, dir 0（RAM→spad）, stride 1, row 0
    with open(popsh, "w") as f:
        f.write("0 0 82 0 0 1 0\n")

    cmd = [SIM, "--prog", pprog, "--cycles", str(CYCLES),
           "--dma-mem", pdma, "--dma-ops", popsh,
           "--spad-dump", "0xA000", "128", "--dump", pdump]
    env = dict(os.environ)
    env.pop("LD_LIBRARY_PATH", None)
    r = subprocess.run(cmd, capture_output=True, text=True, env=env)
    if r.returncode != 0:
        print("台架运行失败:", r.stderr[-800:])
        sys.exit(1)

    SPAD_BASE = 0xA000
    got = {}
    for ln in open(pdump):
        m = re.match(r"spad (\w+) 0x(\w+)", ln)
        if m:
            got[(int(m.group(1), 16) - SPAD_BASE) // 4] = int(m.group(2), 16)
    return got.get(2, 0)


def main():
    prog = extract_array(os.path.join(WB, "kernels.h"), KERNEL + "_prog")
    consts = extract_array(os.path.join(WB, "host_stubs.c"), "cgracc_const_" + KERNEL)

    bad = 0
    n = 10
    for it in range(n):
        crc = (it * 2654435761 + 0x12345) & 0xFFFFFF
        word = (it * 340573321 + 987654321) & 0xFFFFFFFF
        if it == 0:
            crc, word = 0x0c4216, 0xa289127d
        g = run_case(crc, word, consts, prog)
        r = cpu_ref(crc, word)
        ok = (g & 0xFFFFFFFF) == (r & 0xFFFFFFFF)
        if not ok:
            bad += 1
        print("it=%d crc=%06x word=%08x RTL=%08x ref=%08x %s" %
              (it, crc, word, g & 0xFFFFFFFF, r, "OK" if ok else "MISMATCH"))
    print("crc24_step 40-bit RTL 对账: %d/%d 位一致" % (n - bad, n))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())