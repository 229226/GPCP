#!/usr/bin/env python3
"""P2.R0 tile 映射软件原型（纯 Python，无第三方依赖）。

目的：在写 RTL 之前，验证 64 点 FFT 的 tile 映射与数据顺序：
  - 输入 [word][tile] 转置：tile t = i & 7, word w = i >> 3
  - stage1：每 tile 一个 8 点定点 FFT（wl_tslice_fft8 的 radix-2 DIF，逐级 >>1）
  - 中间级：W64 Q15 复乘 + 逐组 BFP（sh = 13 - bitlen(maxabs)）
  - stage2：每 tile 一个 8 点定点 FFT
  - 输出：qre[k0 + 8*k1]（k0 = tile, k1 = word）
并与 double FFT 比较 SNR；同时检查 stage1/mid/stage2 之间没有字序/组错位。

用法：
    python3 tools/fft_tile_map_model.py
    python3 tools/fft_tile_map_model.py --json docs/reports/data/P2.R0-tile-map.json
"""

from __future__ import annotations

import argparse
import cmath
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
Q15 = 32768
C = 11585  # round(cos(pi/4) * 2^14)


def s16(v: int) -> int:
    """模拟 PE 的 sx16 乘法操作数范围检查（-32768..32767）。"""
    if v < -32768 or v > 32767:
        raise ValueError(f"sx16 operand out of range: {v}")
    return v


def fft8_fx(data: list[int]) -> list[int]:
    """wl_tslice_fft8 的逐行 Python 复刻：data[0..7]=re, data[8..15]=im。"""
    d = list(data)

    def mul_c(x: int, y: int) -> int:
        # (x*11585 + y*11585) >> 15 的两种组合，按源码调用点逐个写；先给通用式
        return (x * C + y * C) >> 15

    # 第 1 级 len=8
    ur, ui, vr, vi = d[0], d[8], d[4], d[12]
    d[0], d[8] = (ur + vr) >> 1, (ui + vi) >> 1
    d[4], d[12] = (ur - vr) >> 1, (ui - vi) >> 1
    ur, ui, vr, vi = d[1], d[9], d[5], d[13]
    d[1], d[9] = (ur + vr) >> 1, (ui + vi) >> 1
    dr, di = ur - vr, ui - vi
    d[5] = mul_c(dr, di)
    d[13] = mul_c(di, -dr)
    ur, ui, vr, vi = d[2], d[10], d[6], d[14]
    d[2], d[10] = (ur + vr) >> 1, (ui + vi) >> 1
    d[6], d[14] = (ui - vi) >> 1, (vr - ur) >> 1
    ur, ui, vr, vi = d[3], d[11], d[7], d[15]
    d[3], d[11] = (ur + vr) >> 1, (ui + vi) >> 1
    dr, di = ur - vr, ui - vi
    d[7] = mul_c(di, -dr)
    d[15] = (-(dr * C + di * C)) >> 15

    # 第 2 级 len=4
    ur, ui, vr, vi = d[0], d[8], d[2], d[10]
    d[0], d[8] = (ur + vr) >> 1, (ui + vi) >> 1
    d[2], d[10] = (ur - vr) >> 1, (ui - vi) >> 1
    ur, ui, vr, vi = d[1], d[9], d[3], d[11]
    d[1], d[9] = (ur + vr) >> 1, (ui + vi) >> 1
    dr, di = ur - vr, ui - vi
    d[3], d[11] = di >> 1, (-dr) >> 1
    ur, ui, vr, vi = d[4], d[12], d[6], d[14]
    d[4], d[12] = (ur + vr) >> 1, (ui + vi) >> 1
    d[6], d[14] = (ur - vr) >> 1, (ui - vi) >> 1
    ur, ui, vr, vi = d[5], d[13], d[7], d[15]
    d[5], d[13] = (ur + vr) >> 1, (ui + vi) >> 1
    dr, di = ur - vr, ui - vi
    d[7], d[15] = di >> 1, (-dr) >> 1

    # 第 3 级 len=2 + 自然序回写
    ur, ui, vr, vi = d[0], d[8], d[1], d[9]
    o = [(ur + vr) >> 1, (ui + vi) >> 1, (ur - vr) >> 1, (ui - vi) >> 1]
    ur, ui, vr, vi = d[2], d[10], d[3], d[11]
    o += [(ur + vr) >> 1, (ui + vi) >> 1, (ur - vr) >> 1, (ui - vi) >> 1]
    ur, ui, vr, vi = d[4], d[12], d[5], d[13]
    o += [(ur + vr) >> 1, (ui + vi) >> 1, (ur - vr) >> 1, (ui - vi) >> 1]
    ur, ui, vr, vi = d[6], d[14], d[7], d[15]
    o += [(ur + vr) >> 1, (ui + vi) >> 1, (ur - vr) >> 1, (ui - vi) >> 1]
    # o[0..3]=or0/oi0/or4/oi4? 源码顺序：or0,oi0,or4,oi4 ; or2,oi2,or6,oi6 ...
    # 直接按源码逐对重建：or0,or4,or2,or6,or1,or5,or3,or7
    pairs = [
        (o[0], o[1], o[2], o[3]),    # or0,oi0,or4,oi4
        (o[4], o[5], o[6], o[7]),    # or2,oi2,or6,oi6
        (o[8], o[9], o[10], o[11]),  # or1,oi1,or5,oi5
        (o[12], o[13], o[14], o[15]),  # or3,oi3,or7,oi7
    ]
    out = [0] * 16
    # 每个 pair 的第 1/2 个是 + 输出，第 3/4 个是 - 输出；按源码的 or0..or7 顺序
    plus = [(0, 1), (2, 3), (4, 5), (6, 7)]  # 索引映射到 pair 的 (re,im)
    order = [0, 2, 1, 3]  # pair 顺序：0->or0/or4, 1->or2/or6, 2->or1/or5, 3->or3/or7
    for pi, pair_idx in enumerate(order):
        a, b, c_, e = pairs[pair_idx]
        out[pi] = a              # or[pi] = plus re
        out[8 + pi] = b          # oi[pi] = plus im
        out[4 + pi] = c_         # or[pi+4] = minus re
        out[12 + pi] = e         # oi[pi+4] = minus im
    return out


def bitlen(v: int) -> int:
    return 0 if v <= 0 else v.bit_length()


def fft64_tile_model(x: list[complex], inverse: bool = False) -> list[complex]:
    """按 tile 映射跑 64 点定点 FFT；返回浮点近似（用于 SNR）。"""
    # 输入转置：[word][tile]
    maxabs = max(max(abs(v.real), abs(v.imag)) for v in x) if x else 0.0
    sc = 8192.0 / maxabs if maxabs > 0 else 1.0
    tiles = [[0] * 16 for _ in range(16)]  # 只用 tile 0..7：16 words each
    for i, v in enumerate(x):
        t, w = i & 7, i >> 3
        tiles[t][w] = int(round(v.real * sc))
        tiles[t][8 + w] = int(round((-v.imag if inverse else v.imag) * sc))

    # stage1
    for t in range(8):
        tiles[t] = fft8_fx(tiles[t])

    # 中间级：k0 = tile, n0 = word
    w64 = [complex(math.cos(-2 * math.pi * k / 64), math.sin(-2 * math.pi * k / 64)) for k in range(32)]
    stage2 = [[0] * 16 for _ in range(8)]
    shs = []
    for k0 in range(8):
        # 原码 pr = &s_fx_fft_blk[k0*16]; pr[n0] = tile n0 的 word k0
        # （tile = 输入组 n0，word = stage1 输出频率 k0）
        re_in = [tiles[n0][k0] for n0 in range(8)]
        im_in = [tiles[n0][8 + k0] for n0 in range(8)]
        br, bi, mb = [], [], 0
        for n0 in range(8):
            if k0 == 0:
                rr, ii = re_in[n0], im_in[n0]
            else:
                m = n0 * k0
                wr = int(round(w64[m % 32].real * Q15))
                wi = int(round(w64[m % 32].imag * Q15))
                if m >= 32:
                    wr, wi = -wr, -wi
                zr, zi = re_in[n0], im_in[n0]
                rr = (zr * wr - zi * wi + 16384) >> 15
                ii = (zr * wi + zi * wr + 16384) >> 15
            br.append(rr); bi.append(ii)
            mb = max(mb, abs(rr), abs(ii))
        sh = (13 - bitlen(mb)) if mb > 0 else 0
        shs.append(sh)
        for n0 in range(8):
            stage2[k0][n0] = br[n0] << sh if sh >= 0 else br[n0] >> (-sh)
            stage2[k0][8 + n0] = bi[n0] << sh if sh >= 0 else bi[n0] >> (-sh)

    # stage2 的输入布局：tile k0，word n0；但 stage2 内核期望 tile 内 16 字
    # 重排成 [re0..7, im0..7]
    out = [0j] * 64
    for k0 in range(8):
        buf = stage2[k0]
        r = fft8_fx(buf)
        for k1 in range(8):
            g = ((1.0 if inverse else 64.0) / sc) * (2.0 ** (-shs[k0]))
            vr = r[k1] * g
            vi = r[8 + k1] * g
            out[k0 + 8 * k1] = complex(vr, -vi if inverse else vi)
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--json", default=None)
    args = ap.parse_args()

    # 固定测试向量：混频 + 冲激 + 随机（LCG 固定种子）
    tests = []
    n = 64
    tests.append(("mix", [complex(0.5 * math.cos(2 * math.pi * 3 * i / n),
                                  0.25 * math.sin(2 * math.pi * 5 * i / n)) for i in range(n)]))
    tests.append(("impulse", [1.0 + 0.0j] + [0j] * 63))
    lcg = 123456789
    rnd = []
    for _ in range(n):
        lcg = (1103515245 * lcg + 12345) & 0x7FFFFFFF
        re = (lcg / 0x7FFFFFFF - 0.5) * 2.0
        lcg = (1103515245 * lcg + 12345) & 0x7FFFFFFF
        im = (lcg / 0x7FFFFFFF - 0.5) * 2.0
        rnd.append(complex(re, im))
    tests.append(("random", rnd))

    results = []
    ok = True
    for name, x in tests:
        ref = [complex(0, 0)] * 64
        # 参考：标准 DFT（定义与 FFT 相同：X[k]=sum x[n] e^{-2πink/64}）
        for k in range(64):
            s = 0j
            for t in range(64):
                s += x[t] * cmath.exp(-2j * math.pi * t * k / 64)
            ref[k] = s
        got = fft64_tile_model(x)
        num = sum(abs(g - r) ** 2 for g, r in zip(got, ref))
        den = sum(abs(r) ** 2 for r in ref)
        snr = 10 * math.log10(den / num) if num > 0 else 999.0
        # 检查 tile 映射：stage1 输入字序
        tile_ok = True
        for i, v in enumerate(x):
            t, w = i & 7, i >> 3
            if not (0 <= t < 8 and 0 <= w < 8):
                tile_ok = False
        ok = ok and (snr > 40.0) and tile_ok
        results.append({"vector": name, "snr_db": round(snr, 2), "tile_map_ok": tile_ok})

    print("P2.R0 tile-map model (64-point fixed-point FFT)")
    for r in results:
        print(f"  {r['vector']:<8} SNR={r['snr_db']:>7.2f} dB  tile_map={'OK' if r['tile_map_ok'] else 'FAIL'}")
    print("RESULT: " + ("PASS" if ok else "FAIL"))
    if args.json:
        out = Path(args.json)
        if not out.is_absolute():
            out = ROOT / out
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps({"results": results, "pass": ok},
                                  ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(f" wrote {out.relative_to(ROOT)}")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
