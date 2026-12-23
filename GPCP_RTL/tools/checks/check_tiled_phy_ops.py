#!/usr/bin/env python3
"""判定 tiled PHY 链真实数据算子门禁（wlbench_cgra_tiled_phy_ops_bm）。

结果区布局（32-bit words，见 GPCP_RTL/sw/soc/bench/wlbench_cgra_tiled_phy_ops_bm.c）：
  [0] MAGIC 0x57545048 ("WTPH")  [1] schema=1  [2] nwords=24
  [3] prepare_rc [4] rx_ok [5] n_fft [6] n_sc [7] n_sym
  [8] fft_rel_ppm [9] fft_sym_checked
  [10] fir_rel_ppm [11] fir_sc_checked
  [12] stub_err [13] stub_sat  [23] 0x600D

判据（缺一不可）：
  1. exit_code == 0x600D、timeout == 0、结果区尾字 0x600D；
  2. prepare_rc == 0（PHY prepare 成功）、rx_ok == 1（真实链路 CRC 通过）；
  3. 工作点 n_fft==64、n_sc==12、n_sym>0；
  4. FFT8 两级 64 点 FFT 对真实 OFDM 符号：RMS 相对误差 <= 2e-3（ppm<=2000）；
  5. FIR8 3 抽头 PHY 信道平滑：RMS 相对误差 <= 2e-3（ppm<=2000）；
  6. stub_err == 0、stub_sat == 0。
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x57545048
EXIT_MAGIC = 0x600D
REL_MAX_PPM = 2000


def main() -> int:
    ap = argparse.ArgumentParser(description="tiled PHY 链真实数据算子门禁判定")
    ap.add_argument("dump")
    ap.add_argument("--json", default="")
    args = ap.parse_args()

    st = parse_dump(args.dump)
    w = words32(st)
    if len(w) < 24:
        print("[FAIL] dump 太短：%d 字（需要 24）" % len(w))
        return 2

    ok = True
    if st.get("timeout", 1) != 0:
        print("[FAIL] 仿真超时")
        ok = False
    if st.get("exit_code") != EXIT_MAGIC:
        print("[FAIL] exit_code=0x%X（期望 0x600D）" % st.get("exit_code", 0))
        ok = False
    if w[0] != MAGIC or w[1] != 1 or w[2] != 24:
        print("[FAIL] header 不对：magic=0x%X schema=%d nwords=%d"
              % (w[0], w[1], w[2]))
        ok = False
    if w[23] != EXIT_MAGIC:
        print("[FAIL] 结果区尾字=0x%X（期望 0x600D）" % w[23])
        ok = False

    prepare_rc, rx_ok = w[3], w[4]
    n_fft, n_sc, n_sym = w[5], w[6], w[7]
    fft_ppm, fft_sym = w[8], w[9]
    fir_ppm, fir_sc = w[10], w[11]
    stub_err, stub_sat = w[12], w[13]

    print(f"PHY prepare_rc={prepare_rc} rx_ok={rx_ok} "
          f"n_fft={n_fft} n_sc={n_sc} n_sym={n_sym}")
    if prepare_rc != 0:
        print("[FAIL] wl_bench_prepare 返回 %d" % prepare_rc)
        ok = False
    if rx_ok != 1:
        print("[FAIL] 真实链路 RX CRC 未通过（应 ACK）")
        ok = False
    if n_fft != 64 or n_sc != 12 or n_sym <= 0:
        print("[FAIL] 工作点不对（期望 1 PRB: n_fft=64/n_sc=12/n_sym>0）")
        ok = False

    print(f"FFT8→64pt: {fft_sym} 符号，rel_rms={fft_ppm} ppm（门限 {REL_MAX_PPM}）")
    if fft_sym == 0 or fft_ppm > REL_MAX_PPM:
        print("[FAIL] FFT 相对误差超门限或未检查")
        ok = False
    print(f"FIR8 信道平滑: {fir_sc} 子载波，rel_rms={fir_ppm} ppm（门限 {REL_MAX_PPM}）")
    if fir_sc != n_sc or fir_ppm > REL_MAX_PPM:
        print("[FAIL] FIR 相对误差超门限或未检查")
        ok = False

    print(f"stub_err={stub_err} stub_sat={stub_sat} cycles={st.get('cycles', '?')}")
    if stub_err != 0:
        print("[FAIL] stub_err != 0")
        ok = False
    if stub_sat != 0:
        print("[FAIL] stub_sat != 0")
        ok = False

    if ok:
        print("[PASS] tiled PHY 算子路径：FFT8 两级 64 点 + FIR8 信道平滑均在 2e-3 内")
        return 0
    print("[FAIL] tiled PHY 算子路径门禁未过")
    return 1


if __name__ == "__main__":
    sys.exit(main())
