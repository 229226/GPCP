#!/usr/bin/env python3
"""grid_exp2.py —— S1「真字长」精度实验网格定义（契约 C-EXP2@1）

全网格在代码中显式定义（非随机抽样）；sanity 子集是人工挑选的
~1/8 网格，覆盖验收所需的成对比较（f32 噪声、Q15 vs Q14、
i4<i6<i8 单调、bfp16 FFT 与既有结果同量级）。

用法：
  python3 grid_exp2.py --mode full   --out results2/grid_full.json
  python3 grid_exp2.py --mode sanity --out results2/grid_sanity.json

cell 结构：
  {"id","op","fmt","rnd","n","seed","params":{...}}
driver_exp2.py 只依赖该结构与 params 的键名。
"""
import argparse
import json
import os
import zlib

BASE_SEED = 12345

# ---------------- 维度定义 ----------------

MMSE_SNR = [0, 5, 10, 15, 20, 25, 30]
# 5 个格式/舍入组合：f32 参照 + i16q14/i16q15 × {RNE, half-away}
MMSE_FMT_RND = [
    ("f32", "rne"),
    ("i16q14", "rne"),
    ("i16q14", "half"),
    ("i16q15", "rne"),
    ("i16q15", "half"),
]

# 每个 QAM 的瀑布 SNR 点（步长 1 dB，合计 49 点）
DEMAP_SNR = {
    4:   list(range(0, 11)),
    16:  list(range(5, 16)),
    64:  list(range(10, 21)),
    256: list(range(15, 31)),
}
DEMAP_FMT = ["i4llr", "i6llr", "i8llr", "i16q14"]
# scale = 物理 LLR -> 存储 LSB 的增益（中值被 sanity 用作基准）
DEMAP_SCALES = {
    "i4llr":  [0.25, 0.5, 1.0],
    "i6llr":  [0.5, 1.0, 2.0],
    "i8llr":  [0.5, 1.0, 2.0],
    "i16q14": [1.0 / 2048, 1.0 / 4096, 1.0 / 8192],
}
# clip = 限幅门限（**scale 之后的 LSB 单位**，0=off）；第二档取半量程
DEMAP_CLIPS = {
    "i4llr":  [0.0, 4.0],
    "i6llr":  [0.0, 16.0],
    "i8llr":  [0.0, 64.0],
    "i16q14": [0.0, 1.0],
}

FFT_N = [64, 128, 256, 512, 1024, 2048, 4096]
FFT_BACKOFF = [0.0, -6.0, -12.0]
# (fmt, arith)：bfp16 专属 bfp；其余格式 unscaled/scaled 各一档
FFT_COMBOS = [
    ("f32", "unscaled"), ("f32", "scaled"),
    ("i16q14", "unscaled"), ("i16q14", "scaled"),
    ("f16", "unscaled"), ("f16", "scaled"),
    ("bf16", "unscaled"), ("bf16", "scaled"),
    ("bfp16", "bfp"),
]

CH_SNR = [0, 5, 10, 15, 20, 25, 30]
CH_FMT = ["f32", "i16q14", "i16q15"]
CH_EST = ["ls", "lmmse"]
CH_PROF = ["epa", "eva", "etu"]
CH_DOPPLER = ["low", "high"]

N_MMSE = 2000
N_DEMAP = 2000
N_FFT = 16
N_CHANNEL = 200

# ---------------- S2 LDPC 维度 ----------------
LDPC_BG = [1, 2]
LDPC_ZC = [2, 20, 64, 128, 384]
LDPC_RATE = [1.0 / 3.0, 0.5, 2.0 / 3.0, 0.75, 0.92]
LDPC_FMT = ["i4llr", "i6llr", "i8llr", "i16q14"]
LDPC_ALPHA = [0.75, 0.8125]
LDPC_CHAN = ["awgn", "tdlc"]
# 物理 LLR -> 存储整数/SQ14 输入的增益。i16q14 由 harness 显式施加。
LDPC_SCALE = {"i4llr": 0.5, "i6llr": 1.0, "i8llr": 2.0,
              "i16q14": 1.0 / 128.0}
# 瀑布区 3 个精度点：double BLER=30%/10%/3%（大 Zc 的瀑布宽 <1 dB，
# 固定 ±1 dB 会跑到 BLER<1e-4 的无统计区；按 BLER 定点更贴近"瀑布附近"）。
LDPC_POINTS = [(0, 0.30), (1, 0.10), (2, 0.03)]
N_LDPC = 6000000

LDPC_MC = {
    "max_iter": 30, "min_errors": 100, "min_bits": 1000000,
    "max_bits": 100000000, "agree_blocks": 100,
}


def _v(val):
    """把参数值格式化成 id 片段（保留可读性、去掉文件系统敏感字符）。"""
    if isinstance(val, float):
        s = repr(val)
    else:
        s = str(val)
    return s.replace("-", "m").replace(".", "p").replace("/", "d")


def _mk(op, fmt, rnd, n, params):
    key = "_".join("%s%s" % (k, _v(v)) for k, v in params.items())
    cid = "%s__%s__%s__%s" % (op, fmt, rnd, key)
    h = zlib.crc32(cid.encode("utf-8")) & 0x7FFFFFFF
    return {
        "id": cid,
        "op": op,
        "fmt": fmt,
        "rnd": rnd,
        "n": n,
        "seed": (BASE_SEED + h) & 0xFFFFFFFF,
        "params": params,
    }


def full_cells():
    cells = []
    # --- MMSE: 490 = 70(1x1) + 210(2x2) + 210(4x4) ---
    for na in (1, 2, 4):
        corrs = ["na"] if na == 1 else ["low", "mid", "high"]
        for corr in corrs:
            for norm in (0, 1):
                for snr in MMSE_SNR:
                    for fmt, rnd in MMSE_FMT_RND:
                        cells.append(_mk(
                            "mmse", fmt, rnd, N_MMSE,
                            {"nant": na, "nlay": na, "corr": corr,
                             "norm": norm, "snr_db": float(snr)}))
    # --- demap: 1176 = 49 SNR × 4 fmt × 3 scale × 2 clip ---
    for qam in (4, 16, 64, 256):
        for snr in DEMAP_SNR[qam]:
            for fmt in DEMAP_FMT:
                for scale in DEMAP_SCALES[fmt]:
                    for clip in DEMAP_CLIPS[fmt]:
                        cells.append(_mk(
                            "demap", fmt, "rne", N_DEMAP,
                            {"qam": qam, "snr_db": float(snr),
                             "llr_scale": scale, "llr_clip": clip}))
    # --- FFT: 189 = 7 N × 3 backoff × 9 fmt/arith ---
    for nfft in FFT_N:
        for bo in FFT_BACKOFF:
            for fmt, arith in FFT_COMBOS:
                cells.append(_mk(
                    "fft", fmt, "rne", N_FFT,
                    {"nfft": nfft, "arith": arith, "backoff_db": bo}))
    # --- channel: 252 = 2 est × 3 profile × 2 doppler × 7 SNR × 3 fmt ---
    for est in CH_EST:
        for prof in CH_PROF:
            for dop in CH_DOPPLER:
                for snr in CH_SNR:
                    for fmt in CH_FMT:
                        cells.append(_mk(
                            "channel", fmt, "rne", N_CHANNEL,
                            {"est": est, "chan": prof, "doppler": dop,
                             "snr_db": float(snr)}))
    return cells


def sanity_cells():
    """~1/8 人工子集：覆盖验收对比，不做随机抽样。"""
    cells = []
    # MMSE：1x1 全 norm；2x2/4x4 取 low/high；SNR {10,25}；fmt {f32,q14,q15} RNE
    for na in (1, 2, 4):
        corrs = ["na"] if na == 1 else ["low", "high"]
        for corr in corrs:
            for norm in (0, 1):
                for snr in (10, 25):
                    for fmt, rnd in (("f32", "rne"), ("i16q14", "rne"),
                                     ("i16q15", "rne")):
                        cells.append(_mk(
                            "mmse", fmt, rnd, N_MMSE,
                            {"nant": na, "nlay": na, "corr": corr,
                             "norm": norm, "snr_db": float(snr)}))
    # 舍入对照锚点（half-away）：2x2 mid / 4x4 high 各一对
    for na, corr, norm, snr in ((2, "mid", 1, 20), (4, "high", 0, 25)):
        for fmt in ("i16q14", "i16q15"):
            cells.append(_mk(
                "mmse", fmt, "half", N_MMSE,
                {"nant": na, "nlay": na, "corr": corr,
                 "norm": norm, "snr_db": float(snr)}))

    # demap：每 QAM 取 3 个 SNR，中档 scale、clip off（单调性主证据）
    mid = {f: s[1] for f, s in DEMAP_SCALES.items()}
    san_snrs = {4: [0, 5, 10], 16: [5, 10, 15],
                64: [10, 15, 20], 256: [15, 25, 30]}
    for qam, snrs in san_snrs.items():
        for snr in snrs:
            for fmt in DEMAP_FMT:
                cells.append(_mk(
                    "demap", fmt, "rne", N_DEMAP,
                    {"qam": qam, "snr_db": float(snr),
                     "llr_scale": mid[fmt], "llr_clip": 0.0}))
    # clip=on 对照：每 QAM 最高 SNR × 4 格式
    for qam, snrs in san_snrs.items():
        for fmt in DEMAP_FMT:
            cells.append(_mk(
                "demap", fmt, "rne", N_DEMAP,
                {"qam": qam, "snr_db": float(snrs[-1]),
                 "llr_scale": mid[fmt],
                 "llr_clip": DEMAP_CLIPS[fmt][1]}))
    # scale 对照：QPSK@10 与 256QAM@25 的低/高档
    for qam, snr in ((4, 10), (256, 25)):
        for fmt in DEMAP_FMT:
            for si in (0, 2):
                cells.append(_mk(
                    "demap", fmt, "rne", N_DEMAP,
                    {"qam": qam, "snr_db": float(snr),
                     "llr_scale": DEMAP_SCALES[fmt][si],
                     "llr_clip": 0.0}))

    # FFT：N=64 全 backoff×9 组合；另加 N=512/4096 的 backoff=0 全组合
    for bo in FFT_BACKOFF:
        for fmt, arith in FFT_COMBOS:
            cells.append(_mk(
                "fft", fmt, "rne", N_FFT,
                {"nfft": 64, "arith": arith, "backoff_db": bo}))
    for nfft in (512, 4096):
        for fmt, arith in FFT_COMBOS:
            cells.append(_mk(
                "fft", fmt, "rne", N_FFT,
                {"nfft": nfft, "arith": arith, "backoff_db": 0.0}))

    # channel：SNR {10,25} 全组合（LS/LMMSE × 3 profile × 2 doppler × 3 fmt）
    for est in CH_EST:
        for prof in CH_PROF:
            for dop in CH_DOPPLER:
                for snr in (10, 25):
                    for fmt in CH_FMT:
                        cells.append(_mk(
                            "channel", fmt, "rne", N_CHANNEL,
                            {"est": est, "chan": prof, "doppler": dop,
                             "snr_db": float(snr)}))
    return cells


def _ldpc_base(bg, zc, rate, fading, alpha):
    p = {"bg": bg, "zc": zc, "rate": float(rate), "fading": fading,
         "alpha": float(alpha)}
    p.update(LDPC_MC)
    return p


def _mk_ldpc(fmt, tag, params, seed=None):
    """LDPC cell id 用紧凑 tag：ref 会嵌入 cell id，完整参数串会超文件名上限。

    同一 (bg,zc,rate,fading) 配置的所有 cell（calib/prec/bler/iter、全部
    格式与 alpha）共享一个 seed，即 common random numbers：各格式看到
    相同的信道/噪声实现。ΔSNR 是成对比较，可消除"每个 cell 独立抽样"
    在浅瀑布（TDL-C 块衰落下）引入的 1~2 dB 伪差异。
    """
    cid = "ldpc__%s__%s" % (fmt, tag)
    if seed is None:
        h = zlib.crc32(cid.encode("utf-8")) & 0x7FFFFFFF
        seed = (BASE_SEED + h) & 0xFFFFFFFF
    return {"id": cid, "op": "ldpc", "fmt": fmt, "rnd": "rne",
            "n": N_LDPC, "seed": seed, "params": params}


def _ldpc_cfg_seed(bg, zc, rate, fading):
    key = "ldpc_cfg_" + _ldpc_tag(bg, zc, rate, fading)
    h = zlib.crc32(key.encode("utf-8")) & 0x7FFFFFFF
    return (BASE_SEED + h) & 0xFFFFFFFF


def _ldpc_tag(bg, zc, rate, fading):
    return "b%d_z%d_r%s_%s" % (bg, zc, _v(float(rate)), fading)


def _ldpc_calib(bg, zc, rate, fading):
    p = _ldpc_base(bg, zc, rate, fading, 0.8125)
    p.update({"mode": "calib", "early_stop": 1, "agree_blocks": 0,
              "llr_scale": 1.0, "llr_clip": 0.0})
    seed = _ldpc_cfg_seed(bg, zc, rate, fading)
    return _mk_ldpc("double", "cal_" + _ldpc_tag(bg, zc, rate, fading),
                    p, seed)


def _ldpc_cell(bg, zc, rate, fading, alpha, fmt, point, target, calib,
               mode="prec", max_iter=30, early_stop=0):
    p = _ldpc_base(bg, zc, rate, fading, alpha)
    p.update({"mode": mode, "early_stop": early_stop,
              "max_iter": max_iter, "point": point,
              "bler_target": float(target), "offset_db": 0.0,
              "ref": calib["id"], "llr_scale": LDPC_SCALE.get(fmt, 1.0),
              "llr_clip": 0.0})
    tag = "%s_%s_a%s_p%d" % (mode, _ldpc_tag(bg, zc, rate, fading),
                             _v(float(alpha)), point)
    if mode == "iter":
        tag += "_it%d" % max_iter
    return _mk_ldpc(fmt, tag, p, calib["seed"])


def _ldpc_bler(bg, zc, rate, fading, fmt, calib):
    p = _ldpc_base(bg, zc, rate, fading, 0.8125)
    p.update({"mode": "bler", "early_stop": 0, "ref": calib["id"],
              "llr_scale": LDPC_SCALE[fmt], "llr_clip": 0.0})
    tag = "bler_%s_a0p8125" % _ldpc_tag(bg, zc, rate, fading)
    return _mk_ldpc(fmt, tag, p, calib["seed"])


def ldpc_full_cells():
    """S2 全网格：100 组配置 + 3 精度点 + 4 格式 × 2 alpha + refs，
    96 个 BLER 核心点，20 个迭代点。"""
    cells, calibs = [], {}
    for bg in LDPC_BG:
        for zc in LDPC_ZC:
            for rate in LDPC_RATE:
                for fading in LDPC_CHAN:
                    cal = _ldpc_calib(bg, zc, rate, fading)
                    calibs[(bg, zc, round(rate, 6), fading)] = cal
                    cells.append(cal)
    for bg in LDPC_BG:
        for zc in LDPC_ZC:
            for rate in LDPC_RATE:
                for fading in LDPC_CHAN:
                    cal = calibs[(bg, zc, round(rate, 6), fading)]
                    for point, target in LDPC_POINTS:
                        for fmt in ("double", "f32"):
                            cells.append(_ldpc_cell(
                                bg, zc, rate, fading, 0.8125, fmt,
                                point, target, cal))
                        for fmt in LDPC_FMT:
                            for alpha in LDPC_ALPHA:
                                cells.append(_ldpc_cell(
                                    bg, zc, rate, fading, alpha, fmt,
                                    point, target, cal))
    for bg in (1, 2):
        for zc in (64, 384):
            for rate in (0.5, 2.0 / 3.0, 0.75):
                for fading in LDPC_CHAN:
                    cal = calibs[(bg, zc, round(rate, 6), fading)]
                    for fmt in LDPC_FMT:
                        cells.append(_ldpc_bler(bg, zc, rate, fading, fmt,
                                                cal))
    cal = calibs[(2, 64, 0.5, "awgn")]
    # 迭代/吞吐点不参与精度判定：开早停，iters_mean 才能反映收敛所需迭代
    # （精度网格统一 max_iter=30、早停关）。
    for fmt in ("i8llr", "i16q14"):
        for it in (1, 2, 5, 6, 10):
            cells.append(_ldpc_cell(
                2, 64, 0.5, "awgn", 0.8125, fmt, 1, 0.10, cal,
                mode="iter", max_iter=it, early_stop=1))
    return dedup(cells)


def ldpc_sanity_cells():
    cells = []
    cal_a = _ldpc_calib(2, 64, 0.5, "awgn")
    cells.append(cal_a)
    for point, target in LDPC_POINTS:
        cells.append(_ldpc_cell(2, 64, 0.5, "awgn", 0.8125, "double",
                                point, target, cal_a))
    cells.append(_ldpc_cell(2, 64, 0.5, "awgn", 0.8125, "f32", 1, 0.10,
                            cal_a))
    for fmt in LDPC_FMT:
        cells.append(_ldpc_cell(2, 64, 0.5, "awgn", 0.8125, fmt, 1, 0.10,
                                cal_a))
        cells.append(_ldpc_bler(2, 64, 0.5, "awgn", fmt, cal_a))
    for bg, zc, rate, fading in ((2, 64, 0.5, "tdlc"),
                                 (1, 64, 1.0 / 3.0, "tdlc")):
        cal = _ldpc_calib(bg, zc, rate, fading)
        cells.append(cal)
        cells.append(_ldpc_cell(bg, zc, rate, fading, 0.8125, "double",
                                1, 0.10, cal))
    return dedup(cells)


def ldpc_mode_counts(cells):
    by = {}
    for c in cells:
        if c["op"] != "ldpc":
            continue
        m = c["params"].get("mode", "?")
        by[m] = by.get(m, 0) + 1
    return by


def dedup(cells):
    out, seen = [], set()
    for c in cells:
        if c["id"] in seen:
            continue
        seen.add(c["id"])
        out.append(c)
    return out


def counts(cells):
    by_op = {}
    for c in cells:
        by_op[c["op"]] = by_op.get(c["op"], 0) + 1
    return {"total": len(cells), "by_op": by_op}


def main():
    ap = argparse.ArgumentParser(description="exp2 grid definition")
    ap.add_argument("--mode",
                    choices=["full", "sanity", "ldpc-full", "ldpc-sanity"],
                    default="sanity")
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    if args.mode == "ldpc-full":
        cells, full = ldpc_full_cells(), ldpc_full_cells()
    elif args.mode == "ldpc-sanity":
        cells, full = ldpc_sanity_cells(), ldpc_full_cells()
    elif args.mode == "full":
        cells, full = full_cells(), full_cells()
    else:
        cells, full = dedup(sanity_cells()), full_cells()
    cs = counts(cells)
    cs["full_total"] = len(full)
    cs["full_by_op"] = counts(full)["by_op"]
    cs["ldpc_by_mode"] = ldpc_mode_counts(cells)
    cs["ldpc_full_by_mode"] = ldpc_mode_counts(full)

    # 网格完整性断言：防止后续改维度时悄悄漂移
    if args.mode in ("full", "sanity"):
        want = {"mmse": 490, "demap": 1176, "fft": 189, "channel": 252}
        got = counts(full)["by_op"]
        if got != want:
            raise SystemExit("grid definition drift: %r != %r"
                             % (got, want))
    else:
        want_modes = {"calib": 100, "prec": 3000, "bler": 96, "iter": 10}
        if ldpc_mode_counts(full) != want_modes:
            raise SystemExit("ldpc full grid drift: %r != %r"
                             % (ldpc_mode_counts(full), want_modes))
        if args.mode == "ldpc-sanity" and len(cells) != 17:
            raise SystemExit("ldpc sanity grid drift: %d != 17" % len(cells))

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    doc = {"mode": args.mode, "base_seed": BASE_SEED,
           "counts": cs, "cells": cells}
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(doc, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("grid %s: %d cells %r -> %s" %
          (args.mode, cs["total"], cs["by_op"], args.out))


if __name__ == "__main__":
    main()
