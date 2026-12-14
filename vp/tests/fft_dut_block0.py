#!/usr/bin/env python3
"""把 DUT 的 full fft trace 归一到「第一个融合尾块（block0）」单 run 视图。

run-fft-diff 用最小的 VP harness（`fft_ref_bm --block0`）只跑 256 点的第一个
融合 radix-16 尾块，其 trace 里唯一的 run 就是 run=0。DUT 的 fft_bm 把该块作为
全局第 58 个 run（前面是 1+8+48 个 full-stage tile，cycles=448）；本脚本取出
trace 中**第一个 cycles=336 的 run**（即 block0），只保留 run_begin/run_end/
spad_wr（丢弃 spad_rd），并把它重编号为 run=0，使两侧在同一 run 坐标系下按
写值对拍（数据值不改，只对齐 run 标签）。

用法: fft_dut_block0.py <dut.trace> <dut_block0.trace>
"""

import sys

BLOCK_CYCLES = 336   # FFT_BLOCK_PROG_CYCLES：融合尾块的 run 周期


def main(argv):
    if len(argv) != 3:
        print("usage: fft_dut_block0.py <dut.trace> <out.trace>", file=sys.stderr)
        return 2
    src, dst = argv[1], argv[2]
    lines = []
    with open(src, encoding="utf-8", errors="replace") as fh:
        for raw in fh:
            text = raw.strip()
            if text.startswith("TRACE"):
                lines.append(text)

    target = None
    for text in lines:
        if ("kind=run_begin" in text) and (f"cycles={BLOCK_CYCLES}" in text):
            target = int(text.split("run=")[1].split()[0])
            break
    if target is None:
        print(f"fft_dut_block0: no run with cycles={BLOCK_CYCLES} in {src}",
              file=sys.stderr)
        return 1

    keep_kinds = ("kind=run_begin", "kind=run_end", "kind=spad_wr")
    out = []
    for text in lines:
        if f" run={target} " not in text:
            continue
        if not any(k in text for k in keep_kinds):
            continue
        out.append(text.replace(f"run={target}", "run=0"))

    with open(dst, "w", encoding="utf-8") as fh:
        fh.write("\n".join(out) + "\n")
    print(f"fft_dut_block0: block0 = dut run {target}, {len(out)} events -> {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))