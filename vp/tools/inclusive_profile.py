#!/usr/bin/env python3
"""inclusive_profile.py —— 算子 inclusive 占用（含其调用的内联/定点库，按真实调用次数分摊）。

为什么这样做
------------
* 用户口径：某算子占用应包含它调用的子函数（如 wl_math 的 sin/cos/exp、wl_fixed 的 q16）。
* 但 gcov 会把同一 static inline 函数的多处内联实例执行计数**合并成一行**，无法按实例地址拆。
* 因此用**按调用次数的分摊**：库函数 F 的总 self 时间 T_F（gcov 行聚合，= 所有实例之和），
  按“各调用点(在算子文件中)的真实执行次数 n_k”比例摊给各调用算子：
      operator_k += T_F * n_k / Σn_k
  这样每个 T_F 恰好分完，**inclusive 无重复、sum==total**；且“调用一次算一次”。
* 内联数学/定点不再单列，而是并入其调用者；信道仿真/harness 整体剔除（真实算法口径）。

用法（vp/ 下、WSL；需标定 --keep-workdir 的 gcov）
  python3 tools/inclusive_profile.py --wb ../wlbench_cgra \
    --elf build/calib-work/default/obj/wlbench_rv64_cov \
    --gcov-root build/calib-work/default/gcov_out --slots 16
"""
import argparse
import glob
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gcda2insn as G  # noqa: E402

LIB = {'core/wl_math.h', 'core/wl_fixed.c'}   # 被多算子共用的内联数学/定点库

CAT = {
    'core/wl_ldpc_cgra.c': 'LDPC Decode',
    'core/wl_ldpc_cgra_compact42.c': 'LDPC Decode',
    'core/wl_ldpc_cgra_compact42_host.c': 'LDPC Decode',
    'core/wl_ldpc.c': 'LDPC Encode',
    'core/wl_crc.c': 'CRC',
    'core/wl_fft_blk.c': 'FFT/IFFT',
    'core/wl_scalar_blk.c': '均衡(MMSE)+解调(LLR)',
    'core/wl_map_blk.c': 'QAM Map',
}
SIM_HARNESS = {
    'core/wl_phy.c', 'core/wl_channel.c', 'core/wl_config.c', 'core/wl_bench.c',
    'core/wl_result.c', 'core/wl_rng.c', 'core/wl_mac.c',
    'am/common/am_sink.c', 'am/host/am_host.c',
    'programs/wl_fmt.c', 'programs/wl_emit.c', 'programs/wl_report.c',
    'programs/wl_cli.c', 'programs/wl_run.c',
}


def cat(f):
    return CAT.get(f, '其它')


def func_ranges(wb, lf):
    path = os.path.join(wb, lf)
    lines = open(path, encoding='utf-8', errors='ignore').read().split('\n')
    starts = []
    for i, l in enumerate(lines):
        if lf.endswith('.h'):
            m = re.match(r'\s*static\s+inline\s+.*?\b([A-Za-z_]\w*)\s*\(', l)
        else:
            m = re.match(r'^(?:[A-Za-z_]\w*[ \t]+)+([A-Za-z_]\w*)\s*\(', l)
        if m:
            starts.append((i + 1, m.group(1)))
    out = []
    for j, (ln0, name) in enumerate(starts):
        end = starts[j + 1][0] - 1 if j + 1 < len(starts) else len(lines)
        out.append((name, ln0, end))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wb', required=True)
    ap.add_argument('--elf', required=True)
    ap.add_argument('--gcov-root', required=True)
    ap.add_argument('--slots', type=int, default=16)
    ap.add_argument('--exclude-op', default='core/wl_ldpc_cgra.c',
                    help='“加速后”需从 CPU 移除的已下沉算子文件')
    args = ap.parse_args()

    wb = os.path.abspath(args.wb)
    static, _ = G.parse_objdump(os.path.abspath(args.elf), wb)
    d = os.path.join(os.path.abspath(args.gcov_root), 'slots%d' % args.slots)
    total, execs = G.dynamic_insn_for_slot(d, wb, static)

    selfown = {}
    for k, c in execs.items():
        v = c * static.get(k, 0)
        if v:
            selfown[k[0]] = selfown.get(k[0], 0) + v

    # 库函数 -> T_F(self) 与调用点次数 n_k
    op_files = [os.path.relpath(p, wb).replace('\\', '/')
                for p in glob.glob(os.path.join(wb, 'core', '*.c'))
                + glob.glob(os.path.join(wb, 'programs', '*.c'))]
    alloc = {}
    unalloc = 0
    for lf in LIB:
        for name, s, e in func_ranges(wb, lf):
            if not name.startswith('wl'):
                continue
            tf = sum(execs.get((lf, ln), 0) * static.get((lf, ln), 0)
                     for ln in range(s, e + 1))
            if tf <= 0:
                continue
            rx = re.compile(r'\b' + re.escape(name) + r'\s*\(')
            pts = []
            for rel in op_files:
                if rel in LIB:
                    continue
                txt = open(os.path.join(wb, rel), encoding='utf-8', errors='ignore').read().split('\n')
                for i, l in enumerate(txt):
                    if rx.search(l):
                        n = execs.get((rel, i + 1), 0)
                        if n > 0:
                            pts.append((rel, n))
            denom = sum(n for _, n in pts)
            if denom == 0:
                unalloc += tf
                continue
            for rel, n in pts:
                alloc[rel] = alloc.get(rel, 0) + tf * n / denom

    def table(title, exclude):
        agg = {}
        for f, v in selfown.items():
            if f in LIB or f in SIM_HARNESS or f == exclude:
                continue
            agg[cat(f)] = agg.get(cat(f), 0) + v
        for f, v in alloc.items():
            if f in SIM_HARNESS or f == exclude:
                continue
            agg[cat(f)] = agg.get(cat(f), 0) + v
        if unalloc:
            agg['未归因(宏封装内联库，多为wl_fixed经LDPC层宏)'] = unalloc
        s = sum(agg.values())
        print('\n## %s（inclusive，合计=%d）\n' % (title, s))
        print('| 无线热点算子 | inclusive 周期 | 占比 |')
        print('|---|---:|---:|')
        for c, v in sorted(agg.items(), key=lambda x: -x[1]):
            print('| %s | %d | %.2f%% |' % (c, v, 100.0 * v / s))
        return s

    print('# 算子 inclusive 占用（含其调用的内联数学/定点，按真实调用次数分摊；'
          '剔除信道仿真/编排/harness）')
    print('# total=%d，库函数未归因余量=%d（若较大说明有调用点未被源码正则覆盖）' % (total, int(unalloc)))
    table('加速前·真实算法 inclusive', None)
    table('加速后·真实算法 inclusive（LDPC Decode 移入阵列）', args.exclude_op)


if __name__ == '__main__':
    main()