#!/usr/bin/env python3
"""判定 wlbench_ldpc_layers（LDPC 分层差分门）的 dump。

结果区布局（32-bit words，见 GPCP_RTL/sw/soc/bench/wlbench_ldpc_layers.c）：
  [0] layers_total  [1] layers_failed  [2] first_bad_layer (0xFFFFFFFF=无)
  [3] first_bad_kind (0=post, 1=msg)  [4] first_bad_index
  [5] hw_val  [6] gold_val  [7] stub_err
  [8+7k .. 8+7k+6] 解码 case k（k=0: 1 iter, k=1: 2 iter, k=2: 1 iter 再跑）：
      post_diffs, cw_diffs, it_hw, it_gold, first_post_diff, neg_hw, neg_gold
  [29] 0x600D

判据：
  1. exit_code == 0x600D、timeout == 0；
  2. stub_err == 0；
  3. layers_failed == 0（42 层单层 post/msg 与 host 金版逐字一致）；
  4. 3 个解码 case 的 post_diffs == 0、cw_diffs == 0、it_hw == it_gold。
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

EXIT_MAGIC = 0x600D
NONE_U32 = 0xFFFFFFFF


def s32(v: int) -> int:
    return v - (1 << 32) if v & 0x80000000 else v


def main() -> int:
    ap = argparse.ArgumentParser(description="LDPC 分层差分门判定")
    ap.add_argument("dump")
    ap.add_argument("--json", default="")
    args = ap.parse_args()

    st = parse_dump(args.dump)
    w = words32(st)
    if len(w) < 30:
        print("[FAIL] dump 太短：%d 字（需要 30）" % len(w))
        return 2

    ok = True
    if st.get("timeout", 1) != 0:
        print("[FAIL] 仿真超时")
        ok = False
    if st.get("exit_code") != EXIT_MAGIC:
        print("[FAIL] exit_code=0x%X（期望 0x%X）" % (st.get("exit_code", 0), EXIT_MAGIC))
        ok = False
    if w[29] != EXIT_MAGIC:
        print("[FAIL] 结果区尾字=0x%X（期望 0x600D）" % w[29])
        ok = False

    layers_total, layers_failed = w[0], w[1]
    bad_layer, bad_kind, bad_idx = w[2], w[3], w[4]
    bad_hw, bad_gold, stub_err = w[5], w[6], w[7]
    print(f"单层差分: {layers_total - layers_failed}/{layers_total} 层一致"
          f"（失败 {layers_failed} 层），stub_err={stub_err}")
    if stub_err != 0:
        print("[FAIL] stub_err=%d" % stub_err)
        ok = False
    if layers_failed != 0:
        ok = False
        if bad_layer != NONE_U32:
            kind = "msg" if bad_kind == 1 else "post"
            print(f"  首个失败层 L={bad_layer} 类型={kind} 下标={bad_idx} "
                  f"hw={s32(bad_hw)} gold={s32(bad_gold)}")
    else:
        print("  PASS: 42 层单层 post/msg 与 host 金版逐字一致")

    names = ["1 iter", "2 iter", "1 iter 再跑"]
    for c in range(3):
        o = 8 + 7 * c
        post_bad, cw_bad, it_hw, it_gold = w[o], w[o + 1], w[o + 2], w[o + 3]
        first_diff, neg_hw, neg_gold = w[o + 4], w[o + 5], w[o + 6]
        good = (post_bad == 0 and cw_bad == 0 and it_hw == it_gold)
        print(f"解码 case{c}（{names[c]}）: post_diffs={post_bad} cw_diffs={cw_bad} "
              f"it_hw={it_hw} it_gold={it_gold} neg_hw={neg_hw} neg_gold={neg_gold}"
              f" -> {'PASS' if good else 'FAIL'}")
        if not good:
            ok = False
            if first_diff != NONE_U32:
                print(f"  首个 post 差异下标={first_diff}")
    print("[PASS]" if ok else "[FAIL]")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
