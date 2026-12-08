#!/usr/bin/env python3
"""op_cycle_profile.py —— 各算子 CPU 周期占比 + 执行体占墙钟（多维占用）。

口径（重要：区分两套分母，避免把“CPU 负载”误当“SoC 总占用”）
-----------------------------------------------------------------
* CPU 负载%  = cpu_cycles_i / Σcpu_cycles（分母=CPU 指令合计）。回答“CPU 上谁忙”；
  下沉到加速器的算子在此为 0（它不在 CPU 执行），但这**不代表它在 SoC 中不占时钟**。
* 占墙钟%   = cpu_cycles_i / wall（分母=SoC 端到端墙钟 wall）。回答“该算子（CPU 段）
  真正占了端到端多少墙钟”。
* SoC 总时钟周期 = wall（并行仿真三执行体合成），**不是 Σcpu**；并行执行体（CPU/阵列/
  DMA）占比之和可 >100%（表示重叠），不可强归一到 100%。
* 已下沉算子的阵列/DMA 占用见 `--vp-cycles` 汇总行；其端到端墙钟贡献用
  `wall_attribution.py`（ablation：启用 vs 未启用 wall 差）给出。

* 周期 = 执行指令数（IPC=1），来自标定 gcov × objdump 静态指令；按**源文件**聚合，
  sum 精确等于标定 total（无函数级共享行重复放大）。
* “下沉前” = 默认 host 全 CPU；“下沉后” = 下沉前 − `--offload` 文件集合。

用法（vp/ 下、WSL；calib-work 需 --keep-workdir）
  python3 tools/op_cycle_profile.py --wb ../wlbench_cgra \
    --elf build/calib-work/default/obj/wlbench_rv64_cov \
    --gcov-root build/calib-work/default/gcov_out --slots 16 \
    --offload core/wl_ldpc_cgra.c [--vp-cycles build/cgra-vp/vp_cycles.txt]
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gcda2insn as G  # noqa: E402

# 按无线通信 PHY 热点算子统一分类；非热点（信道仿真/编排/EVM/定点库/内联数学/
# harness）一律归“其它”。
CAT = {
    'core/wl_ldpc_cgra.c': 'LDPC Decode',
    'core/wl_ldpc_cgra_compact42.c': 'LDPC Decode',
    'core/wl_ldpc_cgra_compact42_host.c': 'LDPC Decode',
    'core/wl_ldpc.c': 'LDPC Encode',
    'core/wl_crc.c': 'CRC',
    'core/wl_fft_blk.c': 'FFT/IFFT',
    'core/wl_scalar_blk.c': '均衡(MMSE)+解调(LLR)',
    'core/wl_map_blk.c': 'QAM Map',
    'core/wl_math.h': '内联数学/定点(真实)',
    'core/wl_fixed.c': '内联数学/定点(真实)',
}

# 真实运行过程不会产生的运算（信道仿真/编排/EVM/噪声/harness）：统计“真实算法口径”
# 时整体剔除，避免这类仿真开销稀释真实算子的占用。
SIM_HARNESS = {
    'core/wl_phy.c', 'core/wl_channel.c', 'core/wl_config.c', 'core/wl_bench.c',
    'core/wl_result.c', 'core/wl_rng.c', 'core/wl_mac.c',
    'am/common/am_sink.c', 'am/host/am_host.c',
    'programs/wl_fmt.c', 'programs/wl_emit.c', 'programs/wl_report.c',
    'programs/wl_cli.c', 'programs/wl_run.c',
}

HOTSPOT = ['LDPC Decode', 'LDPC Encode', 'CRC', 'FFT/IFFT',
           '均衡(MMSE)+解调(LLR)', 'QAM Map', '内联数学/定点(真实)']


def category(f):
    return CAT.get(f, '其它')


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


def print_table(title, per, wall, exclude_sim=False):
    if exclude_sim:
        per = {f: v for f, v in per.items() if f not in SIM_HARNESS}
    s = sum(per.values())
    agg = {}
    for f, v in per.items():
        agg[category(f)] = agg.get(category(f), 0) + v
    order = [c for c in HOTSPOT if c in agg] + [c for c in agg if c not in HOTSPOT]
    head = '| 无线热点算子 | 周期 | CPU负载% |'
    sep = '|---|---:|---:|'
    if wall:
        head += ' 占墙钟% |'
        sep += '---:|'
    print('\n## %s（CPU 合计=%d）\n' % (title, s))
    print(head)
    print(sep)
    for c in order:
        line = '| %s | %d | %.2f%% |' % (c, agg[c], 100.0 * agg[c] / s)
        if wall:
            line += ' %.2f%% |' % (100.0 * agg[c] / wall)
        print(line)
    return s


def read_vp_cycles(path):
    d = {}
    for line in open(path, encoding='utf-8'):
        p = line.split()
        if not p:
            continue
        if p[0] in ('wall', 'cycles', 'array_busy', 'dma_busy', 'overlap_saved') and len(p) >= 2:
            if p[0] not in d:
                d[p[0]] = float(p[1])
        if p[0] == 'perf' and len(p) >= 3 and 'perf1' not in d:
            d['perf1'] = float(p[2])
    wall = d.get('wall', d.get('cycles'))
    d['array_busy'] = d.get('array_busy', d.get('perf1', 0.0))
    d['dma_busy'] = d.get('dma_busy', 0.0)
    d['overlap_saved'] = d.get('overlap_saved', 0.0)
    d['wall'] = wall
    return d


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wb', required=True, help='wlbench 根（含 manifest 源）')
    ap.add_argument('--elf', required=True, help='标定 RV64 ELF（objdump 用）')
    ap.add_argument('--gcov-root', required=True, help='含 slots<N>/ 的 gcov 根')
    ap.add_argument('--slots', type=int, default=16)
    ap.add_argument('--offload', action='append', default=[],
                    help='已下沉算子的源文件相对路径，可重复')
    ap.add_argument('--vp-cycles', default='', help='可选：VP vp_cycles.txt（取 wall/array/dma）')
    args = ap.parse_args()

    wb = os.path.abspath(args.wb)
    elf = os.path.abspath(args.elf)
    per = load_profile(wb, elf, os.path.abspath(args.gcov_root), args.slots)
    offload = set(args.offload)

    vp = {}
    if args.vp_cycles and os.path.isfile(args.vp_cycles):
        vp = read_vp_cycles(args.vp_cycles)
    wall = vp.get('wall')

    print('# 占用画像（slots=%d，IPC=1）——分“CPU 负载%%”与“占墙钟%%”两维' % args.slots)
    print('# 注：SoC 总时钟 = wall（并行墙钟），不是 ΣCPU；并行执行体占比之和可 >100%。')
    s_before = print_table('全 CPU（未下沉）', per, wall)

    cpu_eff = s_before
    if offload:
        remain = {f: v for f, v in per.items() if f not in offload}
        cpu_eff = print_table('下沉后（扣除已下沉算子）', remain, wall)
        print('\n下沉算子 CPU 合计 %d（%.2f%% of CPU）；下沉后 CPU 周期 %d'
              % (s_before - cpu_eff, 100.0 * (s_before - cpu_eff) / s_before, cpu_eff))

    if wall:
        print('\n## 执行体占墙钟（并行；分母=wall=%d，占比可>100%%）\n' % int(wall))
        print('| 执行体 | 忙周期 | 占墙钟% |')
        print('|---|---:|---:|')
        print('| CPU（有效指令） | %d | %.2f%% |' % (cpu_eff, 100.0 * cpu_eff / wall))
        print('| 阵列 array_busy | %d | %.2f%% |'
              % (vp['array_busy'], 100.0 * vp['array_busy'] / wall))
        print('| DMA dma_busy | %d | %.2f%% |'
              % (vp['dma_busy'], 100.0 * vp['dma_busy'] / wall))
        print('\n说明：下沉算子“CPU 负载=0”≠“SoC 占用=0”；其账在阵列执行体（与 CPU 重叠、'
              '可被掩盖）。端到端墙钟贡献用 wall_attribution.py（ablation）给出。')

    sim = sum(v for f, v in per.items() if f in SIM_HARNESS)
    print('\n# 真实算法口径（剔除信道仿真/编排/EVM/噪声/harness = %d，%.2f%% of 全CPU）'
          % (int(sim), 100.0 * sim / s_before))
    print_table('全CPU·真实算法', per, wall, exclude_sim=True)
    if offload:
        remain2 = {f: v for f, v in per.items() if f not in offload}
        print_table('加速后·真实算法', remain2, wall, exclude_sim=True)


if __name__ == '__main__':
    main()