#!/usr/bin/env python3
"""判定 wlbench tiled 非 LDPC 算子块核 smoke（wl_tiled_ops_bm）。

结果区布局（32-bit words，见 GPCP_RTL/sw/soc/bench/wl_tiled_ops_bm.c）：
  [0] MAGIC 0x574C4F50   [1] schema=1   [2] nwords=20
  [3] fft_diff  [4] fft_first_idx [5] fft_exp [6] fft_got
  [7] fft_impulse_diff（两个解析锚点：冲激 + 全 1 实部）
  [8] fir_diff  [9] fir_first_idx [10] fir_exp [11] fir_got
  [12] fft_blocks=16  [13] fir_outputs=128
  [14] stub_err [15] stub_sat  [19] 0x600D

判据（缺一不可）：
  1. exit_code == 0x600D、timeout == 0、结果区尾字 0x600D；
  2. FFT8：16 块 × 16 字与 host 参考逐字一致（fft_diff==0），
     且两个解析锚点全部一致（fft_impulse_diff==0）；
  3. FIR8：16 tile × 8 输出与 host 参考逐字一致（fir_diff==0）；
  4. stub_err == 0、stub_sat == 0（搬运/装载失败或量化饱和不能放过）。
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
    if len(w) < 20:
        print("[FAIL] dump 太短：%d 字（需要 20）" % len(w))
        return 2

    ok = True
    if st.get("timeout", 1) != 0:
        print("[FAIL] 仿真超时")
        ok = False
    if st.get("exit_code") != EXIT_MAGIC:
        print("[FAIL] exit_code=0x%X（期望 0x600D）" % st.get("exit_code", 0))
        ok = False
    if w[0] != MAGIC or w[1] != 1 or w[2] != 20:
        print("[FAIL] header 不对：magic=0x%X schema=%d nwords=%d"
              % (w[0], w[1], w[2]))
        ok = False
    if w[19] != EXIT_MAGIC:
        print("[FAIL] 结果区尾字=0x%X（期望 0x600D）" % w[19])
        ok = False

    fft_diff, fft_first, fft_exp, fft_got = w[3], w[4], w[5], w[6]
    imp_diff = w[7]
    fir_diff, fir_first, fir_exp, fir_got = w[8], w[9], w[10], w[11]
    stub_err, stub_sat = w[14], w[15]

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

    print(f"stub_err={stub_err} stub_sat={stub_sat} cycles={st.get('cycles', '?')}")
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
        print("[PASS] tiled 算子块核：FFT8 256/256 + 锚点、FIR8 128/128 逐字一致")
        return 0
    print("[FAIL] tiled 算子块核门禁未过")
    return 1


if __name__ == "__main__":
    sys.exit(main())
