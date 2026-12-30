#!/usr/bin/env python3
"""Check WiFi LDPC 描述符运行时多 shape（S4）tiled differential bench dump.

单镜像、运行期按码长查描述符：3 shape（N648/N1296/N1944，Z=27/54/81）×
max_iter 1/2/3，均对通用 golden（基图 + Z 驱动）逐位一致。

结果区（32-bit words，dump 里 64-bit 打包低半在前，共 67 字 → nwords 34）：
  [0] RD_N_SHAPES  [1] cgracc_stub_err  [2] lookup_cycles  [3] lookup_iters
  [4] sched_n_jobs [5] sched_makespan_est [6] rt_err  [7] 0x600D
  per shape s (stride 20):
    [8+s*20 + 0..3] = n, z, groups, msg_words
    [8+s*20 + 4 + k*5 + 0..4] = post_diffs, cw_diffs, it_hw, it_ref, cycles
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

# 与 cgracc/workloads/wifi_ldpc_shapes.json 推导结果一致（groups/msg_words）
EXPECT_SHAPES = {
    648: (27, 24, 2816),
    1296: (54, 48, 5568),
    1944: (81, 72, 8256),
}


def main() -> int:
    ap = argparse.ArgumentParser(description="WiFi LDPC 描述符运行时多 shape 校验")
    ap.add_argument("dump")
    args = ap.parse_args()

    st = parse_dump(args.dump)
    res = words32(st)
    fail = 0
    if st.get("timeout", 0) != 0:
        print(f"FAIL: timeout={st.get('timeout')}")
        fail += 1
    ec = st.get("exit_code")
    if not isinstance(ec, int) or ec != 0x600D:
        print(f"FAIL: exit_code={ec}")
        fail += 1
    if len(res) < 8 + 3 * 20:
        print(f"FAIL: dump 字数不足 ({len(res)})")
        return 1

    print("WiFi LDPC 描述符运行时（S4）多 shape 单镜像差分门：")
    print(f"  n_shapes={res[0]} stub_err={res[1]} rt_err={res[6]} "
          f"sched_jobs={res[4]} makespan_est={res[5]} magic=0x{res[7]:x}")
    print(f"  描述符查表：{res[3]} 次 / {res[2]} 拍"
          f"（均 {res[2] / max(res[3], 1):.1f} 拍/次）")
    if res[7] != 0x600D:
        print(f"FAIL: magic=0x{res[7]:x} (expect 0x600d)")
        fail += 1
    if res[0] != 3:
        print(f"FAIL: n_shapes={res[0]} (expect 3)")
        fail += 1
    if res[1] != 0:
        print(f"FAIL: stub_err={res[1]}")
        fail += 1
    if res[6] != 0:
        print(f"FAIL: rt_err={res[6]}（运行时校验/调度失败）")
        fail += 1
    if res[3] == 0 or res[2] == 0:
        print(f"FAIL: 查表计时无效 cycles={res[2]} iters={res[3]}")
        fail += 1
    if res[4] != 9:
        print(f"FAIL: sched_n_jobs={res[4]} (expect 9)")
        fail += 1
    if res[5] == 0:
        print(f"FAIL: makespan_est={res[5]} (expect > 0)")
        fail += 1

    seen = set()
    for s in range(3):
        base = 8 + s * 20
        n, z, groups, msg_words = res[base:base + 4]
        exp = EXPECT_SHAPES.get(n)
        if exp is None:
            print(f"FAIL: shape[{s}] 未知 n={n}")
            fail += 1
            continue
        seen.add(n)
        if (z, groups, msg_words) != exp:
            print(f"FAIL: shape n={n} 元数据 ({z},{groups},{msg_words}) != {exp}")
            fail += 1
        print(f"  shape {n} (Z={z}, groups={groups}, msg_words={msg_words}):")
        for k in range(3):
            off = base + 4 + k * 5
            pd, cd, it_hw, it_ref, cyc = res[off:off + 5]
            print(f"    max_iter={k + 1}: post_diffs={pd} cw_diffs={cd} "
                  f"it_hw={it_hw} it_gold={it_ref} cycles={cyc} "
                  f"({cyc // (k + 1)}/iter)")
            if pd or cd or it_hw != it_ref or it_hw < 1 or cyc == 0:
                fail += 1
    if seen != set(EXPECT_SHAPES):
        print(f"FAIL: shape 集合 {sorted(seen)} != {sorted(EXPECT_SHAPES)}")
        fail += 1
    print("[PASS]" if fail == 0 else "[FAIL]")
    return 0 if fail == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
