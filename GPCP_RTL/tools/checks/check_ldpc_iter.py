#!/usr/bin/env python3
"""解析 LDPC 迭代扩展性基准 dump（wlbench_ldpc_iter_bm）。

结果区 32-bit 字（dump 里按 64-bit 打包，word[i] = res[2i] | res[2i+1]<<32）：
  res[0..3]   max_iter = 1/2/4/8 的 rdcycle
  res[4..7]   对应 array_busy
  res[8..11]  对应实际迭代数
  res[12]     cgracc_stub_err
  res[13]     0x600D
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump  # noqa: E402

ITERS = (1, 2, 4, 8)


def main() -> int:
    ap = argparse.ArgumentParser(description="LDPC 迭代扩展性基准解析")
    ap.add_argument("dump")
    args = ap.parse_args()

    st = parse_dump(args.dump)
    words = st.get("words", [])
    if len(words) < 7:
        print("[FAIL] dump 64-bit words=%d 不够（需要 >=7）" % len(words))
        return 2
    # dump 的 64-bit word i = res[2i]（低 32 位）| res[2i+1]（高 32 位）
    res = []
    for i in range(7):
        res.append(words[i] & 0xFFFFFFFF)
        res.append(words[i] >> 32)

    cyc = res[0:4]
    busy = res[4:8]
    it = res[8:12]
    err = res[12]
    magic = res[13]

    print("LDPC 迭代扩展性（Zc=80 / BG2 / tiled 全切片核，预热后稳态）")
    print("  max_iter   rdcycle   array_busy   实际迭代   边际拍/迭代")
    prev = None
    for k in range(4):
        marg = "-"
        if prev is not None and it[k] > it[k - 1]:
            marg = "%d" % ((cyc[k] - prev) // (it[k] - it[k - 1]))
        print("  %8d %9d %12d %10d %10s"
              % (ITERS[k], cyc[k], busy[k], it[k], marg))
        prev = cyc[k]

    ok = True
    ec = st.get("exit_code", 0)
    ec_ok = (ec == 0x600D) if isinstance(ec, int) else \
            (str(ec).lower() in ("600d", "0x600d"))
    if magic != 0x600D or not ec_ok:
        print("[FAIL] 结尾字/exit code 不是 0x600D（magic=0x%X exit=%s）"
              % (magic, st.get("exit_code")))
        ok = False
    if err != 0:
        print("[FAIL] stub_err=%d（应为 0）" % err)
        ok = False
    for k in range(1, 4):
        if cyc[k] <= cyc[k - 1]:
            print("[FAIL] rdcycle 未随迭代数增长：%d -> %d" % (cyc[k - 1], cyc[k]))
            ok = False
        if it[k] < ITERS[k]:
            print("[FAIL] max_iter=%d 只返回 %d 次迭代" % (ITERS[k], it[k]))
            ok = False
    # 边际成本：第 2 次迭代起（>1 迭代才走 msg gather/scatter）应与后续一致
    m2 = cyc[1] - cyc[0]
    m34 = (cyc[2] - cyc[1]) / (it[2] - it[1]) if it[2] > it[1] else 0.0
    m48 = (cyc[3] - cyc[2]) / (it[3] - it[2]) if it[3] > it[2] else 0.0
    b2 = busy[1] - busy[0]
    b48 = (busy[3] - busy[2]) / (it[3] - it[2]) if it[3] > it[2] else 0.0
    print("  第 2 次迭代 %.0f 拍（切换 msg 搬运算起），其后稳态边际 %.0f/%.0f 拍/迭代"
          % (m2, m34, m48))
    print("  其中阵列 %.0f 拍/迭代，其余 %.0f 拍/迭代 = msg gather+scatter（AGU 吞吐）"
          % (b48, m48 - b48))
    if m48 <= 0 or b48 <= 0:
        ok = False
    print("[PASS] LDPC 迭代扩展性：四点单调、stub_err=0、边际成本可分离"
          if ok else "[FAIL] LDPC 迭代扩展性")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())