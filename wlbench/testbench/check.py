#!/usr/bin/env python3
"""wlbench testbench：同源对账与九种变异自检。

流程：
  1. 用主机运行器在同一份 C 源码上产生参考结果字；
  2. 读取待检结果字（``--against FILE``），省略时与参考自比较；
  3. 先校验头部自描述一致性，再按字段类别做分档容差比较。

所有下标、字段名、单位与类别来自 ``contract.gen.py``；退出码 0=PASS、1=FAIL。
"""
import argparse
import json
import os
import shlex
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import result_spec as S  # noqa: E402

C = S.C


def parse_words(path):
    """解析「索引 值」文本，跳过 # 注释，值规约到 32 位。"""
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
                idx = int(parts[0], 0)
                val = int(parts[1], 0)
            except ValueError:
                continue
            vals[idx] = val & 0xFFFFFFFF
    return vals


def run_host(host, host_args, result_path):
    cmd = [host] + host_args + ["--quiet", "--result", result_path]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        raise SystemExit("host 运行失败（exit %d）" % proc.returncode)
    return parse_words(result_path)


def validate_header(w):
    """返回头部自描述字段的错误列表；空列表表示通过。"""
    errors = []
    checks = [
        ("magic", C.MAGIC), ("version", C.SCHEMA),
        ("length", C.RESULT_WORDS), ("field_count", C.FIELD_COUNT),
        ("kpi_off", C.KPI_OFF), ("kpi_words", C.KPI_WORDS),
        ("ue_off", C.UE_OFF), ("ue_words", C.UE_WORDS),
        ("phy_off", C.PHY_OFF), ("phy_words", C.PHY_WORDS),
        ("class_off", C.CLASS_OFF), ("class_words", C.CLASS_WORDS),
        ("cc_off", C.CC_OFF), ("cc_words", C.CC_WORDS),
        ("cell_off", C.CELL_OFF), ("cell_words", C.CELL_WORDS),
        ("layer_off", C.LAYER_OFF), ("layer_words", C.LAYER_WORDS),
        ("section_count", C.SECTION_COUNT), ("head_reserved", 0),
    ]
    for name, expected in checks:
        got = w.get(C.LAYOUT[name])
        if got != expected:
            errors.append("%s: got=%s expected=%s" % (name, got, expected))
    if w.get(C.LAYOUT["config_hash"], 0) == 0:
        errors.append("config_hash must be non-zero")
    if not (0 < w.get(C.LAYOUT["slots"], 0) <= 0xFFFFFFFF):
        errors.append("slots out of range")
    if not (1 <= w.get(C.LAYOUT["ues"], 0) <= C.MAX_UE):
        errors.append("ues out of range")

    for prev_off, prev_words, next_off, label in (
            ("kpi_off", "kpi_words", "ue_off", "KPI/UE"),
            ("ue_off", "ue_words", "phy_off", "UE/PHY"),
            ("phy_off", "phy_words", "class_off", "PHY/CLASS"),
            ("class_off", "class_words", "cc_off", "CLASS/CC"),
            ("cc_off", "cc_words", "cell_off", "CC/CELL"),
            ("cell_off", "cell_words", "layer_off", "CELL/LAYER")):
        if w.get(C.LAYOUT[prev_off], -1) + w.get(C.LAYOUT[prev_words], -1) != \
                w.get(C.LAYOUT[next_off], -1):
            errors.append("%s 分区不连续" % label)
    if w.get(C.LAYOUT["layer_off"], -1) + w.get(C.LAYOUT["layer_words"], -1) != \
            C.RESULT_WORDS:
        errors.append("LAYER 分区未覆盖结果字末尾")
    return errors


def category_map():
    """字段名 -> 容差类别（含每 UE 展开名）。"""
    result = dict(C.CAT_OF)
    for _off, name, cat, _unit, _sign in C.UE_FIELDS:
        for ue in range(C.MAX_UE):
            result["ue%d_%s" % (ue, name)] = cat
    return result


CATEGORY = category_map()


def compare(golden, got, scale=1.0, strict=False, profile="default"):
    """按字段名逐项比较；返回 (field, golden, got, tolerance) 列表。"""
    gn = S.named_values(golden)
    gt = S.named_values(got)
    mismatches = []
    for name, g in gn.items():
        if name not in gt:
            mismatches.append((name, g, None, 0.0))
            continue
        value = gt[name]
        cat = CATEGORY.get(name, "exact")
        if cat in S.NON_CONFORMANCE_CATS:
            continue
        tol = 0.0 if strict else S.tolerance(cat, g, scale, profile)
        if abs(value - g) > tol:
            mismatches.append((name, g, value, tol))
    return mismatches


def print_report(mismatches, total):
    print("checked %d fields, %d mismatches" % (total, len(mismatches)))
    for name, g, v, tol in mismatches[:20]:
        if v is None:
            print("  [MISS] %-24s golden=%s" % (name, g))
        else:
            print("  [DIFF] %-24s golden=%-12s got=%-12s |d|=%-10s tol=%.1f"
                  % (name, g, v, abs(v - g), tol))
    if len(mismatches) > 20:
        print("  ... and %d more" % (len(mismatches) - 20))


def selftest(host, host_args):
    """九种注入：头部四类 + 数据四类 + 保留区一类，检查器必须全部捕获。"""
    ok = True
    with tempfile.TemporaryDirectory() as td:
        golden_path = os.path.join(td, "golden.txt")
        golden = run_host(host, host_args, golden_path)
        if not golden:
            print("[FAIL] host 没有产出结果字")
            return 1
        if len(golden) < C.RESULT_WORDS:
            print("[FAIL] 结果字不足：%d < %d" % (len(golden), C.RESULT_WORDS))
            return 1

        header_errors = validate_header(golden)
        print("[%s] 头部自描述一致" % (" OK " if not header_errors else "FAIL"))
        for error in header_errors:
            print("      %s" % error)
        ok = ok and not header_errors

        same = compare(golden, golden, strict=True)
        print("[%s] golden 自比较" % (" OK " if not same else "FAIL"))
        ok = ok and not same

        L = C.LAYOUT

        def mutate(idx, delta=1):
            bad = dict(golden)
            bad[idx] = (bad.get(idx, 0) + delta) & 0xFFFFFFFF
            return bad

        mutations = [
            ("version", L["version"], 1, "version"),
            ("length", L["length"], 1, "length"),
            ("field_count", L["field_count"], 1, "field_count"),
            ("magic", L["magic"], 1, "magic"),
            ("count 数据", L["nr_dl_tb"], 1000, "nr_dl_tb"),
            ("bits 数据", L["nr_dl_bits_lo"], 1000000, "nr_dl_bits"),
            ("UE 数据", C.UE_OFF + C.UE_STRIDE + 8, 10000,
             "ue1_olla_mdb"),
            ("PHY 数据", L["phy_tb_ok"], 1234, "phy_tb_ok"),
            ("保留区", L["head_reserved"], 1, "head_reserved"),
        ]
        for label, idx, delta, field in mutations:
            bad = mutate(idx, delta)
            caught = bool(validate_header(bad)) or any(
                x[0] == field for x in compare(golden, bad))
            print("[%s] 变异 %-12s(%s) 被捕获"
                  % (" OK " if caught else "FAIL", field, label))
            ok = ok and caught

    print("selftest: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


def _glue_args_option(argv):
    """把 ``--args <以 - 开头的值>`` 合并为 ``--args=<值>``。

    argparse 会把 ``--args --smoke`` 里的 ``--smoke`` 当成新选项，导致
    ``--args: expected one argument``；合并后 ``--args "--smoke"`` 可用。
    """
    glued = []
    i = 0
    while i < len(argv):
        nxt = argv[i + 1] if i + 1 < len(argv) else None
        numeric = nxt is not None and nxt.lstrip("-").replace(".", "").isdigit()
        if argv[i] == "--args" and nxt is not None and nxt.startswith("-") and not numeric:
            glued.append("--args=" + nxt)
            i += 2
        else:
            glued.append(argv[i])
            i += 1
    return glued


def main(argv=None):
    ap = argparse.ArgumentParser(prog="wlbench-testbench")
    ap.add_argument("--host", default="build/wlbench_host",
                    help="主机版 wlbench_host 路径")
    ap.add_argument("--against", help="待检结果字文件（index value）；省略则自比较")
    ap.add_argument("--args", default="--scenario mixed --slots 200 --seed 1",
                    help="传给 host 的场景参数")
    ap.add_argument("--strict", action="store_true", help="所有字段要求逐值相等")
    ap.add_argument("--smoke", action="store_true",
                    help="给 host 参考追加 --smoke（最小工作点）")
    ap.add_argument("--tol-scale", type=float, default=1.0, help="容差整体缩放")
    ap.add_argument("--tol-profile", choices=sorted(S.PROFILES),
                    default="default", help="容差档位（默认 default）")
    ap.add_argument("--json", help="把结论写到 JSON")
    ap.add_argument("--selftest", action="store_true", help="跑变异自检")
    ap.add_argument("--print-names", action="store_true", help="打印下标与字段名")
    a = ap.parse_args(_glue_args_option(sys.argv[1:] if argv is None else argv))

    if a.print_names:
        for idx in range(C.RESULT_WORDS):
            print("%d %s" % (idx, S.INDEX_NAMES.get(idx, "?")))
        return 0

    if a.selftest:
        return selftest(a.host, shlex.split(a.args))

    host_args = shlex.split(a.args)
    if a.smoke and "--smoke" not in host_args:
        host_args.append("--smoke")
    with tempfile.TemporaryDirectory() as td:
        golden_path = os.path.join(td, "golden.txt")
        golden = run_host(a.host, host_args, golden_path)
        if not golden:
            raise SystemExit("host 没有产出结果字")
        got = parse_words(a.against) if a.against else golden

    header_errors = validate_header(golden) + validate_header(got)
    for error in header_errors:
        print("[HEADER] %s" % error)
    if header_errors:
        correct = False
        mismatches = []
        total = len(S.named_values(golden))
    else:
        mismatches = compare(golden, got, a.tol_scale, a.strict, a.tol_profile)
        total = len(S.named_values(golden))
        correct = not mismatches

    print_report(mismatches, total)
    verdict = "PASS" if correct else "FAIL"
    print("verdict: %s (tol-profile=%s%s)" %
          (verdict, a.tol_profile, ", strict" if a.strict else ""))
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump({
                "schema": "wlbench-check/1",
                "correct": correct,
                "verdict": verdict,
                "header_errors": header_errors,
                "checked": total,
                "mismatches": [
                    {"field": n, "golden": g, "got": v, "tol": t}
                    for n, g, v, t in mismatches
                ],
            }, f, indent=2, ensure_ascii=False)
            f.write("\n")
    return 0 if correct else 1


if __name__ == "__main__":
    sys.exit(main())
