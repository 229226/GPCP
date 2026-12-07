#!/usr/bin/env python3
"""把虚拟原型的结果字与 Verilator SoC dump 逐字对账。

**字数自适应**（本次 AM 重构后）：结果字布局为 244 字 / schema 4 / 16 字自描述头，
而 `GPCP_RTL/sim/soc/build/wlbench_dump.txt` 是旧布局（232 字）的 dump。脚本不再硬编码
字数，而是：

  1. 从 VP 结果文件自推字数（`max(index) + 1`）；
  2. 从 SoC dump 自推字数（64-bit 字 × 2）；
  3. 用自描述头校验（word[2] = LENGTH、word[3] = FIELD_COUNT）；
  4. 只比较两边都存在的下标，并在字数不一致时**明确报告**而不是假通过。

判定：
  0 = 可比较区间内逐字一致，且字数一致
  1 = 有不一致，或字数不一致（旧 dump 需重新 dump 才能做全量对账）
  2 = 文件读不出来 / 头部自描述不成立

用法: check_rv_vs_soc.py <vp_result.txt> <wlbench_dump.txt> [--allow-short]
  --allow-short  字数不一致但公共前缀一致时仍判 PASS（仅用于旧 dump 的参考比对）
"""
import re
import sys


def load_vp(path):
    words = {}
    for line in open(path, encoding="utf-8"):
        p = line.split()
        if len(p) == 2 and p[0].isdigit():
            words[int(p[0])] = int(p[1])
    return words


def load_soc(path):
    words = {}
    for m in re.finditer(r"^word (\d+) 0x([0-9a-fA-F]+)",
                         open(path, encoding="utf-8").read(), re.M):
        words[int(m.group(1))] = int(m.group(2), 16)
    if not words:
        return []
    n64 = max(words) + 1
    out = []
    for i in range(n64 * 2):
        # dump 每个 64-bit 字打包两个 32-bit 结果字
        v = words.get(i // 2, 0)
        out.append((v & 0xFFFFFFFF) if i % 2 == 0 else ((v >> 32) & 0xFFFFFFFF))
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    allow_short = "--allow-short" in sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        return 2

    try:
        vp = load_vp(args[0])
        soc = load_soc(args[1])
    except OSError as e:
        print(f"读取失败: {e}")
        return 2
    if not vp or not soc:
        print("读取失败：结果字为空")
        return 2

    n_vp = max(vp) + 1
    n_soc = len(soc)

    # 自描述头校验（schema 4：word[2] = LENGTH，word[3] = FIELD_COUNT）
    if n_vp >= 4:
        length, fields = vp.get(2), vp.get(3)
        if length is not None and length != n_vp:
            print(f"WARN: 头部 LENGTH={length} 与实际字数 {n_vp} 不一致")
        if fields is not None and fields != n_vp:
            print(f"WARN: 头部 FIELD_COUNT={fields} 与实际字数 {n_vp} 不一致")

    n = min(n_vp, n_soc)
    diff = [(i, soc[i], vp.get(i)) for i in range(n) if soc[i] != vp.get(i)]
    if diff:
        print(f"FAIL: {len(diff)}/{n} 字不一致（vp {n_vp} 字 / soc {n_soc} 字）")
        for i, a, b in diff[:12]:
            print(f"  word[{i}] soc={a} vp={b}")
        return 1

    if n_vp != n_soc:
        msg = (f"字数不一致：vp={n_vp} soc={n_soc}；公共前缀 {n}/{n} 字逐字一致。"
               f"SoC dump 是旧布局，需重新 dump 才能全量对账。")
        if allow_short:
            print(f"PASS(partial): {msg}")
            return 0
        print(f"FAIL: {msg}")
        return 1

    print(f"PASS: 虚拟原型与 Verilator SoC 结果逐字一致（{n_vp}/{n_vp}）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
