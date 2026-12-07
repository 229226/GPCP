#!/usr/bin/env python3
"""按算子汇总重负载结果字（自描述布局，字段名来自 contract.gen.py）。

周期不属于结果字：运行方若在计时区测得周期，请交给 eval/score.py；
本工具只报告 FFT / LDPC BG2 / MMSE MIMO 的操作数、校验和与误码率。
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "testbench"))
import result_spec as S  # noqa: E402

C = S.C
HL = C.HEAVY_LAYOUT

BYTES_PER = {"fft": 32.0, "ldpc": 8.0, "mimo": 16.0}


def parse(path):
    """解析「索引 值」文本，值规约到 32 位。"""
    vals = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) < 2:
                continue
            try:
                vals[int(parts[0], 0)] = int(parts[1], 0) & 0xFFFFFFFF
            except ValueError:
                continue
    return vals


def c64(v, lo, hi):
    return v.get(lo, 0) | (v.get(hi, 0) << 32)


def ratio(num, den):
    return "%.3f" % (num / float(den)) if den else "-"


def main(argv=None):
    ap = argparse.ArgumentParser(prog="wlbench-heavy-report")
    ap.add_argument("--result", required=True, help="重负载自描述结果字文件")
    ap.add_argument("--max-ldpc-ber", type=float, help="LDPC BER 上限（gate）")
    ap.add_argument("--max-mimo-ser", type=float, help="MIMO SER 上限（gate）")
    ap.add_argument("--json", help="把结果写成 JSON")
    a = ap.parse_args(argv)

    v = parse(a.result)
    if len(v) < C.HEAVY_RESULT_WORDS:
        raise SystemExit("结果字不完整：至少需要 %d 个字，实际 %d"
                         % (C.HEAVY_RESULT_WORDS, len(v)))

    get = lambda name: v.get(HL[name], 0)
    if get("magic") != C.HEAVY_MAGIC or \
            get("version") != C.HEAVY_VERSION or \
            get("length") != C.HEAVY_RESULT_WORDS:
        raise SystemExit("重负载结果字头部不匹配契约")

    fft_ops = get("fft_ops")
    edges = c64(v, HL["ldpc_edges_lo"], HL["ldpc_edges_hi"])
    mimo_ops = get("mimo_ops")
    ldpc_bits = c64(v, HL["ldpc_bits_lo"], HL["ldpc_bits_hi"])
    ldpc_iters = c64(v, HL["ldpc_iters_lo"], HL["ldpc_iters_hi"])
    ldpc_err = get("ldpc_errors")
    mimo_err = get("mimo_errors")
    mimo_syms = get("mimo_syms")
    ldpc_ber = ldpc_err / float(ldpc_bits) if ldpc_bits else None
    mimo_ser = mimo_err / float(2 * mimo_syms) if mimo_syms else None

    print("wlbench heavy · schema %d · %d words · seed %d"
          % (get("version"), get("length"), get("seed")))
    print("  FFT  %d 点  %8d 蝶形  %d B/蝶形  checksum %08x"
          % (get("fft_n"), fft_ops, BYTES_PER["fft"], get("fft_checksum")))
    print("  LDPC %d 块  %8d 边更新  迭代 %d  checksum %08x  错误 %d 未收敛 %d%s"
          % (get("ldpc_blocks"), edges, ldpc_iters, get("ldpc_checksum"),
             ldpc_err, get("ldpc_uncorrected"),
             "" if ldpc_ber is None else "  BER %.4f" % ldpc_ber))
    print("  MIMO %dx%d  %d 试次  %8d 复数乘加  checksum %08x  符号错误 %d%s"
          % (get("mimo_nrx"), get("mimo_ntx"), get("mimo_trials"), mimo_ops,
             get("mimo_checksum"), mimo_err,
             "" if mimo_ser is None else "  SER %.4f" % mimo_ser))
    print("  schedule %s" % ("layered" if get("schedule") else "flooding"))

    bad = 0
    checks = {}
    if a.max_ldpc_ber is not None:
        good = ldpc_ber is not None and ldpc_ber <= a.max_ldpc_ber
        checks["ldpc_ber"] = good
        print("[%s] LDPC BER %s <= %.4f"
              % (" OK " if good else "FAIL",
                 "-" if ldpc_ber is None else "%.4f" % ldpc_ber,
                 a.max_ldpc_ber))
        bad += 0 if good else 1
    if a.max_mimo_ser is not None:
        good = mimo_ser is not None and mimo_ser <= a.max_mimo_ser
        checks["mimo_ser"] = good
        print("[%s] MIMO SER %s <= %.4f"
              % (" OK " if good else "FAIL",
                 "-" if mimo_ser is None else "%.4f" % mimo_ser,
                 a.max_mimo_ser))
        bad += 0 if good else 1

    if a.json:
        doc = {
            "schema": "wlbench-heavy/2",
            "correct": not bad,
            "verdict": "PASS" if not bad else "FAIL",
            "fft": {"n": get("fft_n"), "ops": fft_ops,
                    "bytes": fft_ops * BYTES_PER["fft"],
                    "checksum": get("fft_checksum")},
            "ldpc": {"blocks": get("ldpc_blocks"), "edges": edges,
                     "iters": ldpc_iters, "bits": ldpc_bits or None,
                     "errors": ldpc_err, "uncorrected": get("ldpc_uncorrected"),
                     "ber": ldpc_ber, "checksum": get("ldpc_checksum")},
            "mimo": {"nrx": get("mimo_nrx"), "ntx": get("mimo_ntx"),
                     "trials": get("mimo_trials"), "ops": mimo_ops,
                     "symbols": mimo_syms, "errors": mimo_err,
                     "ser": mimo_ser, "checksum": get("mimo_checksum")},
            "schedule": "layered" if get("schedule") else "flooding",
            "gate": checks,
        }
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(doc, f, indent=2, ensure_ascii=False)
            f.write("\n")
    return 0 if not bad else 1


if __name__ == "__main__":
    sys.exit(main())
