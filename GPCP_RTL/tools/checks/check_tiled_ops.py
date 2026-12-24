#!/usr/bin/env python3
"""判定 wlbench tiled 非 LDPC 算子块核 smoke（wl_tiled_ops_bm）。

结果区布局（32-bit words，见 GPCP_RTL/sw/soc/bench/wl_tiled_ops_bm.c）：
  [0] MAGIC 0x574C4F50   [1] schema=3   [2] nwords=36
  [3] fft_diff  [4] fft_first_idx [5] fft_exp [6] fft_got
  [7] fft_impulse_diff（两个解析锚点：冲激 + 全 1 实部）
  [8] fir_diff  [9] fir_first_idx [10] fir_exp [11] fir_got
  [12] fft_blocks=16  [13] fir_outputs=128
  [14] stub_err [15] stub_sat
  [16] vit_pm_diff  [17] vit_dec_diff  [18] vit_steps=24
  [19] vit_first_step [20] vit_first_state [21] vit_exp [22] vit_got
  [23] vit_pm_checks=1536
  [24] map_diff [25] map_first_idx [26] map_exp [27] map_got
  [28] map_cases=48 [29] map_checks=96
  [30] cmul_diff [31] cmul_first_idx [32] cmul_exp [33] cmul_got
  [34] cmul_checks=32 [35] 0x600D

判据（缺一不可）：
  1. exit_code == 0x600D、timeout == 0、结果区尾字 0x600D；
  2. FFT8：16 块 × 16 字与 host 参考逐字一致（fft_diff==0），两个解析锚点 0 diff；
  3. FIR8：16 tile × 8 输出与 host 参考逐字一致（fir_diff==0）；
  4. Viterbi ACS：24 步 × 64 状态新路径度量与 64 位判决逐字一致
     （vit_pm_diff==0 且 vit_dec_diff==0）；
  5. QAM 映射：QPSK/16QAM/64QAM 各 16 RE，I/Q 共 96 个电平逐字一致（map_diff==0）；
  6. 复乘核：16 tile × 1 复点，R/I 共 32 个结果逐字一致（cmul_diff==0）；
  7. stub_err == 0、stub_sat == 0。
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MAGIC = 0x574C4F50
EXIT_MAGIC = 0x600D
NONE_U32 = 0xFFFFFFFF


def s32(v: int) -> int:
    return v - (1 << 32) if v & 0x80000000 else v


def main() -> int:
    ap = argparse.ArgumentParser(description="tiled 非 LDPC 算子块核 smoke 判定")
    ap.add_argument("dump")
    ap.add_argument("--json", default="")
    args = ap.parse_args()

    st = parse_dump(args.dump)
    w = words32(st)
    if len(w) < 36:
        print("[FAIL] dump 太短：%d 字（需要 36）" % len(w))
        return 2

    ok = True
    if st.get("timeout", 1) != 0:
        print("[FAIL] 仿真超时")
        ok = False
    if st.get("exit_code") != EXIT_MAGIC:
        print("[FAIL] exit_code=0x%X（期望 0x600D）" % st.get("exit_code", 0))
        ok = False
    if w[0] != MAGIC or w[1] != 3 or w[2] != 36:
        print("[FAIL] header 不对：magic=0x%X schema=%d nwords=%d"
              % (w[0], w[1], w[2]))
        ok = False
    if w[35] != EXIT_MAGIC:
        print("[FAIL] 结果区尾字=0x%X（期望 0x600D）" % w[35])
        ok = False

    fft_diff, fft_first, fft_exp, fft_got = w[3], w[4], w[5], w[6]
    imp_diff = w[7]
    fir_diff, fir_first, fir_exp, fir_got = w[8], w[9], w[10], w[11]
    stub_err, stub_sat = w[14], w[15]
    vpm_diff, vdec_diff, vsteps = w[16], w[17], w[18]
    vfirst_step, vfirst_state, vexp, vgot = w[19], w[20], w[21], w[22]

    print(f"FFT8: 16 tile × 16 字 = 256 字，diff={fft_diff}，解析锚点 diff={imp_diff}")
    if fft_diff != 0:
        ok = False
        if fft_first != NONE_U32:
            print(f"  FFT 首个差异 idx={fft_first} hw={s32(fft_got)} ref={s32(fft_exp)}")
    if imp_diff != 0:
        ok = False
        print("  [FAIL] FFT 解析锚点（冲激 → 全 512 / 全 1 → bin0=4096）不一致")

    print(f"FIR8: 16 tile × 8 输出 = 128 字，diff={fir_diff}")
    if fir_diff != 0:
        ok = False
        if fir_first != NONE_U32:
            print(f"  FIR 首个差异 idx={fir_first} hw={s32(fir_got)} ref={s32(fir_exp)}")

    print(f"Viterbi ACS: {vsteps} 步 × 64 状态 = {w[23]} 状态，"
          f"pm_diff={vpm_diff} dec_diff={vdec_diff}")
    if vsteps != 24 or w[23] != 1536:
        ok = False
        print("[FAIL] Viterbi 检查计数不对")
    if vpm_diff != 0 or vdec_diff != 0:
        ok = False
        if vfirst_step != NONE_U32:
            print(f"  Viterbi 首个差异 step={vfirst_step} state={vfirst_state} "
                  f"hw={s32(vgot)} ref={s32(vexp)}")

    print(f"stub_err={stub_err} stub_sat={stub_sat} cycles={st.get('cycles', '?')}")
    map_diff, map_first, map_exp, map_got = w[24], w[25], w[26], w[27]
    print(f"QAM 映射: 3 模式 × 16 RE × I/Q = {w[29]} 个电平，diff={map_diff}")
    if w[28] != 48 or w[29] != 96:
        ok = False
        print("[FAIL] QAM 检查计数不对")
    if map_diff != 0:
        ok = False
        if map_first != NONE_U32:
            print(f"  QAM 首个差异 idx={map_first} hw={s32(map_got)} ref={s32(map_exp)}")
    cmul_diff, cmul_first = w[30], w[31]
    print(f"复乘核: 16 tile × 1 复点 = {w[34]} 个字，diff={cmul_diff}")
    if w[34] != 32:
        ok = False
        print("[FAIL] 复乘检查计数不对")
    if cmul_diff != 0:
        ok = False
        if cmul_first != NONE_U32:
            print(f"  CMUL 首个差异 idx={cmul_first} hw={s32(w[33])} ref={s32(w[32])}")
    if stub_err != 0:
        print("[FAIL] stub_err != 0")
        ok = False
    if stub_sat != 0:
        print("[FAIL] stub_sat != 0")
        ok = False
    if w[12] != 16 or w[13] != 128:
        print("[FAIL] 检查计数不对：fft_blocks=%d fir_outputs=%d" % (w[12], w[13]))
        ok = False

    if ok:
        print("[PASS] tiled 算子块核：FFT8 256/256 + 锚点、FIR8 128/128、"
              "Viterbi ACS 24 步 × 64 状态、QAM 映射 96 电平、复乘 32 字逐字一致")
        return 0
    print("[FAIL] tiled 算子块核门禁未过")
    return 1


if __name__ == "__main__":
    sys.exit(main())
