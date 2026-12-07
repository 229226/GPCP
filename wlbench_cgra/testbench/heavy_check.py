#!/usr/bin/env python3
"""重负载校验和回归：按固定配置跑 host，与 golden 逐值比较。

结果字来自新的自描述 32 字布局（include/wl_heavy.h），所有下标按字段名
从 ``contract.gen.py`` 读取；golden v3 额外断言 version / length。

用法：
  python3 testbench/heavy_check.py --host build/wlbench_host
  python3 testbench/heavy_check.py --host build/wlbench_host --write
"""
import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import result_spec as S  # noqa: E402

C = S.C
DEFAULT_GOLDEN = os.path.join(HERE, "heavy_golden.txt")
HL = C.HEAVY_LAYOUT

CASES = [
    {"name": "base", "fft_n": 8192, "ldpc_blocks": 2, "ldpc_iter": 6,
     "ldpc_schedule": "layered", "mimo_nrx": 4, "mimo_ntx": 4,
     "mimo_trials": 8, "seed": 1},
    {"name": "fft1536", "fft_n": 1536, "ldpc_blocks": 2, "ldpc_iter": 6,
     "ldpc_schedule": "layered", "mimo_nrx": 4, "mimo_ntx": 4,
     "mimo_trials": 8, "seed": 1},
    {"name": "flooding", "fft_n": 8192, "ldpc_blocks": 2, "ldpc_iter": 2,
     "ldpc_schedule": "flooding", "mimo_nrx": 4, "mimo_ntx": 4,
     "mimo_trials": 8, "seed": 1},
    {"name": "mimo2x2", "fft_n": 8192, "ldpc_blocks": 2, "ldpc_iter": 6,
     "ldpc_schedule": "layered", "mimo_nrx": 2, "mimo_ntx": 2,
     "mimo_trials": 8, "seed": 1},
]

INT_KEYS = [
    ("fft_n", "--heavy-fft"),
    ("ldpc_blocks", "--heavy-ldpc"),
    ("ldpc_iter", "--heavy-iter"),
    ("mimo_nrx", "--heavy-mimo-nrx"),
    ("mimo_ntx", "--heavy-mimo-ntx"),
    ("mimo_trials", "--heavy-mimo-trials"),
    ("seed", "--seed"),
]
CHECKSUMS = ("fft", "ldpc", "mimo")


def parse_golden(path):
    """解析 golden v3：顶层 schema/version/length + 每个 case 的配置与校验和。"""
    header = {}
    cases, cur = [], None
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if parts[0] == "schema":
                header["schema"] = parts[1]
                continue
            if parts[0] in ("version", "length"):
                header[parts[0]] = int(parts[1], 0)
                continue
            if parts[0] == "case":
                cur = {"name": parts[1]}
                cases.append(cur)
                continue
            if cur is None or len(parts) != 2:
                continue
            key, value = parts
            cur[key] = value if key == "ldpc_schedule" else int(value, 0)
    return header, {case["name"]: case for case in cases}


def parse_words(path):
    vals = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            parts = line.split()
            if len(parts) >= 2 and not line.startswith("#"):
                vals[int(parts[0], 0)] = int(parts[1], 0) & 0xFFFFFFFF
    return vals


def run_case(host, case, workdir):
    """运行一个 case 并读取自描述重负载结果字。"""
    heavy_path = os.path.join(workdir, "heavy.txt")
    args = [host, "--slots", "1", "--quiet", "--heavy", "on",
            "--heavy-result", heavy_path]
    for key, flag in INT_KEYS:
        args += [flag, str(case[key])]
    args += ["--heavy-schedule", case["ldpc_schedule"]]
    proc = subprocess.run(args, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout + proc.stderr)
        raise SystemExit("host 运行失败（exit %d）" % proc.returncode)
    w = parse_words(heavy_path)
    errors = []
    for name, expected in (
            ("magic", C.HEAVY_MAGIC), ("version", C.HEAVY_VERSION),
            ("length", C.HEAVY_RESULT_WORDS),
            ("field_count", C.HEAVY_FIELD_COUNT)):
        if w.get(HL[name]) != expected:
            errors.append("%s=%s expected=%s" % (name, w.get(HL[name]), expected))
    for name in ("fft", "ldpc", "mimo"):
        key = name + "_checksum"
        if key not in HL:
            errors.append("missing field %s" % key)
    return {"fft": w.get(HL["fft_checksum"], -1),
            "ldpc": w.get(HL["ldpc_checksum"], -1),
            "mimo": w.get(HL["mimo_checksum"], -1),
            "errors": errors}


def write_golden(path, results):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("# wlbench heavy golden v3（由 heavy_check.py --write 生成）\n")
        f.write("schema heavy-v3\n")
        f.write("version %d\n" % C.HEAVY_VERSION)
        f.write("length %d\n" % C.HEAVY_RESULT_WORDS)
        for case in CASES:
            name = case["name"]
            f.write("\ncase %s\n" % name)
            for key, _ in INT_KEYS:
                f.write("%s %d\n" % (key, case[key]))
            f.write("ldpc_schedule %s\n" % case["ldpc_schedule"])
            for key in CHECKSUMS:
                f.write("%s 0x%08x\n" % (key, results[name][key]))


def main(argv=None):
    ap = argparse.ArgumentParser(prog="wlbench-heavy-check")
    ap.add_argument("--host", default="build/wlbench_host")
    ap.add_argument("--golden", default=DEFAULT_GOLDEN)
    ap.add_argument("--write", action="store_true", help="重建 golden 而不是比较")
    a = ap.parse_args(argv)

    with tempfile.TemporaryDirectory() as td:
        results = {c["name"]: run_case(a.host, c, td) for c in CASES}

    if a.write:
        write_golden(a.golden, results)
        print("wrote %s (%d cases)" % (a.golden, len(CASES)))
        return 0

    if not os.path.exists(a.golden):
        raise SystemExit("缺少 golden：%s（先跑 --write）" % a.golden)
    header, want = parse_golden(a.golden)
    bad = 0
    if header.get("schema") != "heavy-v3":
        print("[FAIL] golden header schema = %s" % header.get("schema"))
        bad += 1
    else:
        print("[ OK ] golden header schema = heavy-v3")
    for name, expected in (("version", C.HEAVY_VERSION),
                           ("length", C.HEAVY_RESULT_WORDS)):
        ok = header.get(name) == expected
        print("[%s] golden header %-7s = %s" %
              (" OK " if ok else "FAIL", name, header.get(name)))
        if not ok:
            bad += 1

    for case in CASES:
        name = case["name"]
        result = results[name]
        for error in result["errors"]:
            print("[FAIL] %-9s header %s" % (name, error))
            bad += 1
        if name not in want:
            print("[FAIL] %-9s golden 缺该 case" % name)
            bad += 1
            continue
        for key in CHECKSUMS:
            g, got = want[name].get(key), result[key]
            ok = g == got
            print("[%s] %-9s %-4s golden=%08x got=%08x"
                  % (" OK " if ok else "FAIL", name, key,
                     g if g is not None else 0, got))
            if not ok:
                bad += 1

    print("heavy golden: %s" % ("PASS" if not bad else "FAIL"))
    return 0 if not bad else 1


if __name__ == "__main__":
    sys.exit(main())
