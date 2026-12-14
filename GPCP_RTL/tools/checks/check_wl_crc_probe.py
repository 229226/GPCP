#!/usr/bin/env python3
"""wl_crc_probe 对照判定器（纯诊断，不进任何门禁）。

比较两个 dump（同一份整数比特流，CPU CRC 版 / CGRA 桩版）里 ph_crc24 /
ph_crc24b / crc24*_step 的取值，定位最小复现输入：
  - seq   ：按 phy_run 顺序的调用序列（含 CRC24A/CRC24B 交替）
  - sweep ：(crc_in, word) 定点单步
  - chain ：4 步链式，逐级状态

任一不同 ⇒ CRC 通道不等价 ⇒ TB/CB 校验字段不同 ⇒ LDPC 码字 → 星座 →
接收 grid 全变，但 h_est/sigma2/nmse/snr（只看 DMRS）不变 —— 与实测的
"306/309 相同、只有 3 个 PHY 数值字不同" 完全吻合。

用法：check_wl_crc_probe.py <cpu_dump> <cgra_dump>
退出码：0 = 全同，1 = 有差异。
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump                     # noqa: E402

KIND = {0: "CRC24A", 1: "CRC24B"}


def load(path: Path) -> list[int]:
    st = parse_dump(str(path))
    words = st.get("words", [])
    if not words or words[0] != 0x57435243:
        sys.exit("[FAIL] %s: MAGIC=%s（期望 0x57435243）"
                 % (path, hex(words[0]) if words else "缺"))
    n_seq, n_sweep, n_bit, n_chain = words[1], words[2], words[3], words[4]
    need = 5 + n_seq * 4 + n_sweep * 4 + n_chain * 3 + n_bit * 4
    if len(words) < need:
        sys.exit("[FAIL] %s: 只有 %d 字，需要 %d（加大 --nwords）"
                 % (path, len(words), need))
    return words[:need]


def main() -> int:
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    a = load(Path(sys.argv[1]))     # cpu
    b = load(Path(sys.argv[2]))     # cgra
    n_seq, n_sweep, n_bit, n_chain = a[1], a[2], a[3], a[4]
    if (a[1], a[2], a[3], a[4]) != (b[1], b[2], b[3], b[4]):
        sys.exit("[FAIL] 两侧布局不一致：%s vs %s"
                 % ((a[1], a[2], a[3], a[4]), (b[1], b[2], b[3], b[4])))

    bad = 0
    pos = 5
    print("== seq（按 phy_run 顺序）==")
    for i in range(n_seq):
        k, ln, sd, cr = a[pos:pos + 4]
        k2, ln2, sd2, cr2 = b[pos:pos + 4]
        pos += 4
        same = (k, ln, sd, cr) == (k2, ln2, sd2, cr2)
        bad += 0 if same else 1
        print("  [%s] #%02d %-6s len=%4d seed=0x%04x cpu=0x%06x cgra=0x%06x"
              % ("OK" if same else "FAIL", i, KIND.get(k, str(k)), ln, sd, cr, cr2))

    print("== sweep（单步 (crc_in, word)）==")
    for i in range(n_sweep):
        k, ci, w, out = a[pos:pos + 4]
        k2, ci2, w2, out2 = b[pos:pos + 4]
        pos += 4
        same = out == out2
        bad += 0 if same else 1
        print("  [%s] %-6s crc_in=0x%06x word=0x%08x cpu=0x%06x cgra=0x%06x"
              % ("OK" if same else "FAIL", KIND.get(k, str(k)), ci, w, out, out2))

    print("== chain（4 步链式，从 crc=0）==")
    for i in range(n_chain):
        k, stp, cr = a[pos:pos + 3]
        k2, stp2, cr2 = b[pos:pos + 3]
        pos += 3
        same = cr == cr2
        bad += 0 if same else 1
        print("  [%s] %-6s step=%d cpu=0x%06x cgra=0x%06x"
              % ("OK" if same else "FAIL", KIND.get(k, str(k)), stp, cr, cr2))

    print("== bit1（CRC24B 单比特扫描：crc 的 24 位 / word 的 32 位各单独置 1）==")
    nbit_bad = 0
    for i in range(n_bit):
        k, ci, w, out = a[pos:pos + 4]
        k2, ci2, w2, out2 = b[pos:pos + 4]
        pos += 4
        same = out == out2
        if not same:
            nbit_bad += 1
        bad += 0 if same else 1
        if not same:
            print("  [FAIL] crc_in=0x%06x word=0x%08x cpu=0x%06x cgra=0x%06x"
                  "   <== 最小复现" % (ci, w, out, out2))
    print("  单比特：%d/%d 相同%s"
          % (n_bit - nbit_bad, n_bit,
             "（只有特定单比特就错 ⇒ 微码里某个 tap/常量写错，不是量化溢出）"
             if nbit_bad else "（全同）"))

    ok = bad == 0
    print("%s CRC 通道%s"
          % ("[OK]" if ok else "[FAIL]",
             "逐值一致（CPU CRC == CGRA 桩）" if ok
             else "不一致：%d 处不同" % bad))
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
