#!/usr/bin/env python3
"""Check run-wlbench-lte-pdsch-cgra: LTE PDSCH full chain + tiled CGRA Turbo."""
import sys
from pathlib import Path

from cgra_util_report import compute, format_report

EXIT_MAGIC = 0x600D
PERF_OFF = 64          # 结果字 [64..129] = perf.h 66 个计数器（[128] idx64 agu_busy、[129] idx65 bus_busy）
PERF_N = 66
PERF_WORDS = 130       # 需要 --nwords 65（65 个 64-bit 字 = 130 个 32-bit 字）


def parse_dump(path):
    words = []
    for line in Path(path).read_text().splitlines():
        p = line.split()
        if len(p) >= 3 and p[0] == "word" and p[2].startswith("0x"):
            v = int(p[2], 16)
            words += [v & 0xFFFFFFFF, (v >> 32) & 0xFFFFFFFF]
    return words


def main():
    if len(sys.argv) != 2:
        print("usage: check_wlbench_lte_pdsch_cgra.py <dump>", file=sys.stderr)
        return 2
    w = parse_dump(sys.argv[1])
    if len(w) < 5:
        print("[FAIL] LTE PDSCH cgra: dump too short (%d words)" % len(w))
        return 1
    crc_ok, tb_ok, cycles, stub_err, epilogue = w[0], w[1], w[2], w[3], w[4]
    errs = []
    if crc_ok != 1:
        errs.append("crc_ok=%d" % crc_ok)
    if tb_ok != 1:
        errs.append("tb_ok=%d" % tb_ok)
    if stub_err != 0:
        errs.append("stub_err=%d" % stub_err)
    if epilogue != EXIT_MAGIC:
        errs.append("epilogue=0x%x" % epilogue)
    util_lines = []
    if len(w) >= 12:
        # 诊断字：rx_info[0..103] @w[5..8]，tb_bits[0..79] @w[9..11]
        if (w[5] ^ w[9]) or (w[6] ^ w[10]) or ((w[7] ^ w[11]) & 0xFFFF):
            errs.append("rx_info TB bits != tb_bits")
    if len(w) < PERF_WORDS:
        errs.append("dump 缺 perf 计数器 [%d..%d] (len=%d，需 --nwords 65)"
                    % (PERF_OFF, PERF_WORDS - 1, len(w)))
    else:
        perf = w[PERF_OFF:PERF_OFF + PERF_N]
        if perf[0] == 0:
            errs.append("perf_cycles=0 (perf 计数器未采集)")
        else:
            u = compute(perf, chain_cycles=cycles)
            util_lines = format_report(u, chain_cycles=cycles)
            if abs(u["ledger"] - 1.0) > 0.02:
                errs.append("perf 账本不一致: 阵列+DMA+CPU=%.4f (expect ~1.0)"
                            % u["ledger"])
    if errs:
        print("[FAIL] LTE PDSCH cgra: %s" % "; ".join(errs))
        return 1
    print("[ OK ] LTE PDSCH full chain + tiled CGRA Turbo: crc_ok=1 tb_ok=1 "
          "stub_err=0 cycles=%d" % cycles)
    for line in util_lines:
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
