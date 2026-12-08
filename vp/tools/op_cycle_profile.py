#!/usr/bin/env python3
"""op_cycle_profile.py —— 各算子（按源文件聚合）CPU 周期占比 + 下沉前后对比。

口径
----
* 周期 = 执行指令数（VP 默认 IPC=1 指令模型），来自标定 gcov × objdump 静态指令。
* 按**源文件**聚合：每个 (file,line) 唯一属于一个文件，故 sum 精确等于标定 total，
  不会像函数级那样因共享/内联行而重复放大。
* “下沉前” = 默认 host 路径（全部在 CPU 执行）。
* “下沉后” = 下沉前 − `--offload` 指定的文件集合（这些算子被 CGRA 接管，其 CPU
  周期从时间轴移除）。可选 `--vp-cycles` 追加阵列侧 array_busy/cycles 汇总。

用法（vp/ 下、WSL 内；calib-work 需 --keep-workdir 保留）
--------------------------------------------------------
python3 tools/op_cycle_profile.py \
  --wb ../wlbench_cgra \
  --elf build/calib-work/default/obj/wlbench_rv64_cov \
  --gcov-root build/calib-work/default/gcov_out --slots 16 \
  --offload core/wl_ldpc_cgra.c \
  [--vp-cycles build/cgra-vp/vp_cycles.txt]

结果用于“瓶颈/下沉收益”判定。每次架构或标定口径变化后重跑一次并记录。
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gcda2insn as G  # noqa: E402

CAT = {
    'core/wl_ldpc_cgra.c': 'LDPC 译码(host 42 层)',
    'core/wl_ldpc.c': 'LDPC 其它(encode/dispatch)',
    'core/wl_ldpc_cgra_compact42.c': 'LDPC compact',
    'core/wl_ldpc_cgra_compact42_host.c': 'LDPC compact host',
    'core/wl_crc.c': 'CRC24A/B',
    'core/wl_fft_blk.c': 'FFT',
    'core/wl_scalar_blk.c': 'MMSE/demap 块核',
    'core/wl_map_blk.c': 'QAM map 块核',
    'core/wl_phy.c': 'PHY(conv/ch_build/slice/glue)',
    'core/wl_channel.c': 'channel',
    'core/wl_mac.c': 'MAC',
    'core/wl_result.c': 'result',
    'core/wl_config.c': 'config',
    'core/wl_bench.c': 'bench',
    'core/wl_math.h': '内联数学(ph_mul/FFT 等)',
    'core/wl_fixed.c': '定点(fixed)',
    'core/wl_rng.c': 'RNG',
}


def category(f):
    return CAT.get(f, f)


def load_profile(wb, elf, gcov_root, slots):
    static, _ = G.parse_objdump(elf, wb)
    d = os.path.join(gcov_root, 'slots%d' % slots)
    if not os.path.isdir(d):
        raise SystemExit('op_cycle_profile: 缺 gcov 目录 %s' % d)
    total, execs = G.dynamic_insn_for_slot(d, wb, static)
    per = {}
    for k, c in execs.items():
        v = c * static.get(k, 0)
        if v:
            per[k[0]] = per.get(k[0], 0) + v
    return per


def print_table(title, per, offload):
    s = sum(per.values())
    print('\n## %s（合计=%d）\n' % (title, s))
    print('| 算子/文件 | 周期 | 占比 |')
    print('|---|---:|---:|')
    for f, v in sorted(per.items(), key=lambda x: -x[1]):
        tag = ' ←已下沉' if f in offload else ''
        print('| %s%s | %d | %.2f%% |' % (category(f), tag, v, 100.0 * v / s))
    return s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wb', required=True, help='wlbench 根（含 manifest 源）')
    ap.add_argument('--elf', required=True, help='标定 RV64 ELF（objdump 用）')
    ap.add_argument('--gcov-root', required=True, help='含 slots<N>/ 的 gcov 根')
    ap.add_argument('--slots', type=int, default=16)
    ap.add_argument('--offload', action='append', default=[],
                    help='已下沉算子的源文件相对路径，可重复')
    ap.add_argument('--vp-cycles', default='', help='可选：VP vp_cycles.txt')
    args = ap.parse_args()

    wb = os.path.abspath(args.wb)
    elf = os.path.abspath(args.elf)
    per = load_profile(wb, elf, os.path.abspath(args.gcov_root), args.slots)
    offload = set(args.offload)

    print('# 各算子 CPU 周期占比（slots=%d，IPC=1）' % args.slots)
    s_before = print_table('下沉前（全 CPU）', per, offload)

    if offload:
        remain = {f: v for f, v in per.items() if f not in offload}
        s_after = print_table('下沉后（扣除已下沉算子）', remain, set())
        print('\n下沉算子合计 %d（%.2f%%）；下沉后 CPU 周期 %d（%.2f%% of before）'
              % (s_before - s_after, 100.0 * (s_before - s_after) / s_before,
                 s_after, 100.0 * s_after / s_before))

    if args.vp_cycles and os.path.isfile(args.vp_cycles):
        cyc = arr = None
        for line in open(args.vp_cycles, encoding='utf-8'):
            p = line.split()
            if len(p) >= 2 and p[0] == 'cycles':
                cyc = float(p[1])
            if len(p) >= 3 and p[0] == 'perf' and p[1] == '1':
                arr = float(p[2])
        if cyc and arr is not None:
            print('\n阵列侧：array_busy=%d / cycles=%d = %.2f%%（overlap 见 vp_cycles）'
                  % (arr, cyc, 100.0 * arr / cyc))


if __name__ == '__main__':
    main()