#!/usr/bin/env python3
"""crc24b 重新下沉回归守卫：真 RTL 上连续 8 次 crc24b_step 必须全对。

背景见 GPCP_RTL/docs/errata-cgra-run-boundary.md（状态已从 known-bug 翻转为
FIXED 回归守卫）。哨兵语义（2026-12-12 起反转）：

  · 8 次 crc24b_step(0x000000, 0x00000002) 全等于 0x00840121
    且每次调用的 post-STATUS 都是 done=1/cyc=522（证明 CGRA 真的跑了，
    不是 CPU 路径或者读了旧值）    → PASS，退出码 0。
  · 出现历史错误形状 840121,460100×7 → FAIL，退出码 1，
    报 "run 边界 bug 复发"（IMEM 写译码/spad 窗口重叠回归）。
  · 其它形状                        → FAIL，退出码 2（形状漂移，人工复核）。

dump 布局（tmp/wl_cgra_hist_probe.c，32 位字 o[]）：
  o[8..15]   = B 段（每次前插 20k 忙等的 8 次调用）
  o[24..31]  = A 段每次调用的 pre-STATUS
  o[32..39]  = A 段 8 次调用的返回值        ← 判定对象
  o[40..47]  = A 段每次调用的 post-STATUS   ← 连带校验

用法：check_wl_crc_resink.py <dump.txt>
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump                     # noqa: E402

GOOD = 0x00840121          # crc24b_step(0x000000, 0x00000002) 的 CPU 位串行参考值
BAD_SHAPE = [GOOD, 0x00460100, 0x00460100, 0x00460100,
             0x00460100, 0x00460100, 0x00460100, 0x00460100]


def _expand(words: list[int], lo: int, hi: int) -> list[int]:
    """dump 的 64 位字展开成 32 位字序列（低半在前），取 [lo, hi) 区间。"""
    vals: list[int] = []
    for w in words:
        vals.append(w & 0xFFFFFFFF)
        vals.append((w >> 32) & 0xFFFFFFFF)
    if len(vals) < hi:
        sys.exit("[FAIL] dump 太短：%d 个 32 位字，需要 %d" % (len(vals), hi))
    return vals[lo:hi]


def main() -> int:
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    st = parse_dump(sys.argv[1])
    words = st.get("words", [])

    got = _expand(words, 32, 40)          # A 段 8 个返回值（o[32..39]）
    post = _expand(words, 40, 48)         # A 段 post-STATUS（o[40..47]）
    bsec = _expand(words, 8, 16)          # B 段 8 个返回值（o[8..15]）

    print("哨兵（FIXED 回归守卫）：8 次 crc24b_step(0x000000, 0x00000002)")
    print("  期望        : " + " ".join("%06x" % GOOD for _ in range(8)))
    print("  复发形状    : " + " ".join("%06x" % v for v in BAD_SHAPE))
    print("  实测 A 段   : " + " ".join("%06x" % v for v in got))
    print("  实测 B 段   : " + " ".join("%06x" % v for v in bsec))
    print("  post-STATUS : " + " ".join("%08x" % v for v in post))

    # 守卫：CGRA 必须真的跑了 523 拍并正常完成（否则"全对"可能是 CPU 路径假象）
    post_ok = all(((v >> 16) == 522) and (v & 0x2) and not (v & 0x1) for v in post)
    if not post_ok:
        print("[FAIL] post-STATUS 不是 done=1/cyc=522：CGRA 没有按预期完成 run，"
              "本 dump 不能作为证据（请检查镜像是否为 5 核 CGRA 版）")
        return 2

    if all(v == GOOD for v in got) and all(v == GOOD for v in bsec):
        print("[OK] 8+8 次 crc24b_step 全对：run 边界 bug 未复发（IMEM/spad 写译码正常）")
        return 0

    if got == BAD_SHAPE or bsec == BAD_SHAPE:
        print("[FAIL] run 边界 bug 复发：出现 840121,460100×7 历史错误形状"
              "（检查 cgra_top.sv 的 IMEM 写窗口是否重新罩住 spad 窗口）")
        return 1

    print("[FAIL] 结果形状既非全对也非已知复发形状：人工复核")
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
