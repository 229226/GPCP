#!/usr/bin/env python3
"""Check the CPU+DMA+CGRA parallel gate (sw/soc/bench/parallel_bm.c).

结果区（32-bit words）：
    [0..255]   8 block x (H[0..15].re, H[0..15].im)
    [256] marker 0xCAFEBABE   [257] total_cycles   [258] array_busy
    [259] dma_busy            [260] cpu_work_busy  [261] cpu_overlap_array
    [262] cpu_overlap_dma     [263] blocks         [264] on-chip errors
    [265] CPU LCG result      [266] cpu_compute    [267] epilogue 0x600D

数值期望独立重建；并行证据要求 CPU 计算期间两个引擎都在推进：
cpu_overlap_array>0 且 cpu_overlap_dma>0，并且总时长小于串行和
（cpu_work_busy + array_busy + dma_busy）。
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump  # noqa: E402

NBLK = 8
PE = 16
CPU_ITERS = 4
CPU_SEED = 0x12345678
META = 256


def sx16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


def fill_slot(s):
    """Must match fill_slot() in sw/soc/bench/parallel_bm.c."""
    words = []
    for i in range(64):
        v = ((s * 31 + i * 17 + 11) % 20001) - 10000
        k = i & 3
        words.append((23170 if v >= 0 else -23170) if k >= 2 else v)
    return words


def golden(s):
    w = fill_slot(s)
    res = []
    for p in range(PE):
        yr, yi, xr, xi = (sx16(w[p * 4 + k]) for k in range(4))
        hre = (yr * xr + yi * xi) >> 15
        him = (yi * xr - yr * xi) >> 15
        res += [hre & 0xFFFFFFFF, him & 0xFFFFFFFF]
    return res


def cpu_expected():
    """Same LCG as cpu_work(): NBLK blocks x CPU_ITERS iterations."""
    acc = CPU_SEED & 0xFFFFFFFF
    for _ in range(NBLK * CPU_ITERS):
        acc = (acc * 1664525 + 1013904223) & 0xFFFFFFFF
    return acc


def main():
    if len(sys.argv) != 2:
        print("usage: check_parallel.py <dump>")
        return 2
    st = parse_dump(sys.argv[1])
    if st.get("timeout", 1):
        print("[FAIL] simulation timed out")
        return 1

    vals = []
    for w in st.get("words", []):
        vals.append(w & 0xFFFFFFFF)
        vals.append((w >> 32) & 0xFFFFFFFF)

    def word(i):
        return vals[i] if i < len(vals) else None

    errs = []
    for s in range(NBLK):
        exp = golden(s)
        for i in range(2 * PE):
            got = word(s * 32 + i)
            if got != exp[i]:
                what = "re" if i % 2 == 0 else "im"
                errs.append(f"block{s} H[{i // 2}].{what}: "
                            f"got {('0x%08x' % got) if got is not None else 'missing'} "
                            f"expected 0x{exp[i]:08x}")

    if word(META) != 0xCAFEBABE:
        errs.append(f"marker: got {word(META)!r} expected 0xcafebabe")
    if word(META + 11) != 0x600D:
        errs.append(f"epilogue: got {word(META + 11)!r} expected 0x600d")
    if word(META + 7) != NBLK:
        errs.append(f"blocks: got {word(META + 7)!r} expected {NBLK}")
    if word(META + 8) != 0:
        errs.append(f"errors/timeouts: {word(META + 8)!r}")
    if word(META + 9) != cpu_expected():
        errs.append(f"cpu result: got {word(META + 9)!r} expected 0x{cpu_expected():08x}")

    total, abusy, dbusy = word(META + 1), word(META + 2), word(META + 3)
    cpu_busy, ov_arr, ov_dma = word(META + 4), word(META + 5), word(META + 6)
    cpu_comp = word(META + 10)
    if None in (total, abusy, dbusy, cpu_busy, ov_arr, ov_dma, cpu_comp):
        errs.append("parallel counters missing")
    else:
        if cpu_comp == 0 or cpu_busy == 0:
            errs.append(f"cpu never busy: compute={cpu_comp} busy={cpu_busy}")
        if abusy == 0 or dbusy == 0:
            errs.append(f"one engine never busy: array={abusy} dma={dbusy}")
        if ov_arr == 0:
            errs.append("no CPU/array overlap: array never advanced during CPU work")
        if ov_dma == 0:
            errs.append("no CPU/DMA overlap: dma never advanced during CPU work")
        if ov_arr < NBLK * 8:
            errs.append(f"weak CPU/array overlap: {ov_arr} < {NBLK * 8}")
        if not (total < cpu_busy + abusy + dbusy):
            errs.append(f"no overlap: total={total} >= cpu+array+dma="
                        f"{cpu_busy + abusy + dbusy}")
        print(f"[info] parallel: {NBLK} blocks, total={total}, array_busy={abusy}, "
              f"dma_busy={dbusy}, cpu_work={cpu_busy} (compute={cpu_comp}), "
              f"cpu_overlap_array={ov_arr}, cpu_overlap_dma={ov_dma}")

    if st.get("exit_code") != 0x600D:
        errs.append(f"exit_code: 0x{st.get('exit_code', 0):x} expected 0x600d")

    if errs:
        print(f"[FAIL] {len(errs)} mismatch(es)")
        for e in errs[:16]:
            print("      ", e)
        return 1
    print("[ OK ] parallel pipeline: 8 blocks H bit-exact; "
          "CPU+DMA+CGRA three-way overlap proven by perf counters")
    return 0


if __name__ == "__main__":
    sys.exit(main())