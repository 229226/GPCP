#!/usr/bin/env python3
"""wall_attribution.py —— 算子对 SoC 端到端墙钟的“真实占用”（ablation/掩盖分析）。

背景
----
单一“CPU 负载占比”会把已下沉到加速器的算子记成 0，容易误读为“不占时钟”。
真实 SoC 总时钟 = `wall`（CPU/阵列/DMA 并行合成）。要判断某算子“当前占用多少”，
应看它在“启用 vs 未启用（或下沉 vs 不下沉）”两次运行的 wall 差，即其**端到端墙钟贡献**。

输入：同一作业、同一 preset/seed/slots 下两份 vp_cycles.txt：
  - `--baseline-vp-cycles`：算子未加速（如 LDPC 留 CPU，compact=0）
  - `--optimized-vp-cycles`：算子已加速（如 LDPC 下沉阵列，compact=1）
由二者给出该算子的多维占用：
  * CPU 负载%    = 0（加速时该算子在 CPU 不执行，仅 CPU 视角）
  * 执行体占墙钟% = 加速器(阵列+DMA) busy / wall_opt（真实占用，与 CPU 重叠）
  * 下沉省墙钟   = wall_base − wall_opt（端到端缩短量），占 baseline %
  * 加速比       = wall_base / wall_opt

用法（vp/ 下、WSL）
  python3 tools/wall_attribution.py --op LDPC \
    --baseline-vp-cycles /tmp/host_vp_cycles.txt \
    --optimized-vp-cycles /tmp/compact_vp_cycles.txt
"""
import argparse


def read(f):
    d = {}
    for line in open(f, encoding='utf-8'):
        p = line.split()
        if not p:
            continue
        if p[0] in ('wall', 'cycles', 'array_busy', 'dma_busy', 'overlap_saved') and len(p) >= 2:
            if p[0] not in d:
                d[p[0]] = float(p[1])
        if p[0] == 'perf' and len(p) >= 3 and 'perf1' not in d:
            d['perf1'] = float(p[2])
    wall = d.get('wall', d.get('cycles'))
    return (wall, d.get('array_busy', d.get('perf1', 0.0)),
            d.get('dma_busy', 0.0), d.get('overlap_saved', 0.0))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--op', default='operator', help='被测算子名（仅显示用）')
    ap.add_argument('--baseline-vp-cycles', required=True, help='算子未加速(留CPU)的 vp_cycles')
    ap.add_argument('--optimized-vp-cycles', required=True, help='算子已加速(下沉) 的 vp_cycles')
    args = ap.parse_args()

    wb, ab, db, ob = read(args.baseline_vp_cycles)
    wo, ao, do_, oo = read(args.optimized_vp_cycles)
    if not wb or not wo:
        raise SystemExit('wall_attribution: 缺少 wall/cycles 行')
    saved = wb - wo
    accel = (ao + do_) / wo if wo else 0.0
    print('# 算子“%s”对 SoC 端到端墙钟的占用（ablation/掩盖分析）\n' % args.op)
    print('| 指标 | 值 |')
    print('|---|---:|')
    print('| baseline wall（未加速） | %d |' % int(wb))
    print('| optimized wall（已加速） | %d |' % int(wo))
    print('| 加速器忙（阵列+DMA，optimized） | %d |' % int(ao + do_))
    print('| CPU 负载%（accelerated，该算子在 CPU） | 0.00% |')
    print('| 执行体占墙钟%%（加速器忙/wall_opt） | %.2f%% |' % (100.0 * accel))
    print('| 下沉省墙钟（wall_base − wall_opt） | %d（%.2f%% of baseline） |'
          % (int(saved), 100.0 * saved / wb))
    print('| 加速比（wall_base / wall_opt） | %.3fx |' % (wb / wo))
    print('\n说明：SoC 总时钟=wall；加速器忙与 CPU 重叠，故“执行体占墙钟%”可与其并行项之和 >100%。'
          '该算子 CPU 负载=0 不代表不占时钟——其真实代价=加速器忙（被 CPU 掩盖则端到端≈省 wall_base−wall_opt）。')


if __name__ == '__main__':
    main()