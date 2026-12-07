#!/usr/bin/env python3
"""wlbench_cgra 分层对账：整数/定点核逐字、浮点核按声明容差。

分层依据是结果字字段的来源核：
  * 逐字层（exact/count/bits/milli/UE 计数）：头部自描述与整数计数器
    （CRC、result pack、LDPC 迭代/规模等），必须与基线完全一致；
  * 容差层（ppm/mdb）：浮点统计（EVM/NMSE/SNR/BER），按核的声明容差比对
    —— FFT/MMSE 相关 rel <= 2e-3，16/64QAM demap 相关 rel <= 5e-3，
    另有每类绝对下限，避免小值域被相对容差误判。

用法：
  # 与变体 golden 对比当前 host（块核路径自比较）
  python tools/check_layered.py --host build/wlbench_cgra_host
  # 块核路径 vs 参考路径（WL_CGRA_LEAF=0 生成的 ref.txt）：
  #   --ref 提供参考基线，--got 提供块核路径结果（省略则运行 --host 生成块核结果）
  python tools/check_layered.py --ref /tmp/ref.txt \\
      --got testbench/golden/default_s200_seed1.txt

退出码 0=PASS、1=FAIL、2=输入缺失。
"""
import argparse
import json
import os
import shlex
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "testbench"))
import result_spec as S  # noqa: E402

C = S.C
DEFAULT_GOLDEN = os.path.join(ROOT, "testbench", "golden", "default_s200_seed1.txt")

# 整数/定点来源的字段类别：要求逐字相等。
EXACT_CATS = {"exact", "count", "bits", "milli", "ue_bits", "ue_count", "ue_queue"}

# 浮点核的声明容差（相对），与 design.md C-FFT@1 / C-MMSE@1 / C-DEMAP@1 一致。
# 块核路径（C-BLK@1，double 精确）vs 参考浮点路径同样沿用这组上界。
REL_FFT_MMSE = 2e-3
REL_DEMAP_16_64 = 5e-3
FIELD_REL = {
    "phy_evm_mdb": REL_DEMAP_16_64,
    "phy_raw_ber_ppm": REL_DEMAP_16_64,
    "phy_post_ber_ppm": REL_DEMAP_16_64,
    "phy_bler_ppm": REL_DEMAP_16_64,
    "phy_nmse_mdb": REL_FFT_MMSE,
    "phy_snr_est_mdb": REL_FFT_MMSE,
}

# 每类浮点字段的绝对下限（单位同结果字：ppm / 毫分贝）。
ABS_FLOOR = {
    "ppm": 1000.0, "ppm_signed": 2000.0, "mdb": 100.0,
    "ue_ppm": 1000.0, "ue_ppm_signed": 2000.0, "ue_mdb": 100.0,
}


def parse_words(path):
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


def run_host(host, host_args):
    with tempfile.TemporaryDirectory() as td:
        out = os.path.join(td, "result.txt")
        cmd = [host] + host_args + ["--result", out]
        proc = subprocess.run(cmd, capture_output=True, text=True)
        if proc.returncode != 0:
            sys.stderr.write(proc.stdout)
            sys.stderr.write(proc.stderr)
            raise SystemExit("host 运行失败（exit %d）" % proc.returncode)
        return parse_words(out)


def category_map():
    cats = dict(C.CAT_OF)
    for _off, name, cat, _unit, _sign in C.UE_FIELDS:
        for ue in range(C.MAX_UE):
            cats["ue%d_%s" % (ue, name)] = cat
    return cats


CATEGORY = category_map()


def header_errors(words):
    errors = []
    for name, expected in (("magic", C.MAGIC), ("version", C.SCHEMA),
                           ("length", C.RESULT_WORDS),
                           ("field_count", C.FIELD_COUNT)):
        got = words.get(C.LAYOUT[name])
        if got != expected:
            errors.append("%s: got=%s expected=%s" % (name, got, expected))
    if len(words) < C.RESULT_WORDS:
        errors.append("结果字不足：%d < %d" % (len(words), C.RESULT_WORDS))
    return errors


def compare(base, got):
    """返回 (exact_mismatches, tol_mismatches)，元素为 (field, base, got, tol)。"""
    bn = S.named_values(base)
    gt = S.named_values(got)
    exact, tol = [], []
    for name, g in bn.items():
        if name not in gt:
            (exact if CATEGORY.get(name, "exact") in EXACT_CATS else tol).append(
                (name, g, None, 0.0))
            continue
        v = gt[name]
        cat = CATEGORY.get(name, "exact")
        delta = abs(v - g)
        if cat in EXACT_CATS:
            if delta != 0:
                exact.append((name, g, v, 0.0))
        else:
            allowed = max(ABS_FLOOR.get(cat, 0.0),
                          abs(g) * FIELD_REL.get(name, REL_DEMAP_16_64))
            if delta > allowed:
                tol.append((name, g, v, allowed))
    return exact, tol


def print_layer(tag, rows):
    print("layer %-5s: %d mismatch" % (tag, len(rows)))
    for name, g, v, t in rows[:10]:
        if v is None:
            print("  [MISS] %-24s base=%s" % (name, g))
        else:
            print("  [DIFF] %-24s base=%-12s got=%-12s |d|=%-10s tol=%.1f"
                  % (name, g, v, abs(v - g), t))
    if len(rows) > 10:
        print("  ... and %d more" % (len(rows) - 10))


def first_diff(exact, tol):
    for tag, rows in (("exact", exact), ("tol", tol)):
        if rows:
            name, g, v, t = rows[0]
            return {"layer": tag, "field": name, "base": g, "got": v, "tol": t}
    return None


def main(argv=None):
    ap = argparse.ArgumentParser(prog="wlbench-cgra-check-layered")
    ap.add_argument("--golden", default=DEFAULT_GOLDEN,
                    help="基线结果字（默认变体 golden）")
    ap.add_argument("--ref",
                    help="参考路径结果字（WL_CGRA_LEAF=0 生成）；设置后启用"
                         "“块核路径 vs 参考路径”容差比对，优先于 --golden")
    ap.add_argument("--got", help="待检结果字；省略则运行 --host 生成")
    ap.add_argument("--host", default=os.path.join(ROOT, "build", "wlbench_cgra_host"))
    ap.add_argument("--args", default="--preset default --slots 200 --seed 1",
                    help="host 运行参数")
    ap.add_argument("--json", help="把结论写到 JSON")
    a = ap.parse_args(argv)

    # 块核路径 vs 参考路径：--ref 作为基线，--got/--host（块核路径）作为待检。
    mode = "blk-vs-ref" if a.ref else "self"
    base_path = a.ref if a.ref else a.golden
    if not os.path.exists(base_path):
        sys.stderr.write("缺少基线结果字 %s（先 make golden）\n" % base_path)
        return 2

    print("mode: %s" % mode)
    base = parse_words(base_path)
    got = parse_words(a.got) if a.got else run_host(a.host, shlex.split(a.args))

    errors = header_errors(base) + header_errors(got)
    for err in errors:
        print("[HEADER] %s" % err)

    exact, tol = compare(base, got)
    checked = len(S.named_values(base))
    print("checked %d fields" % checked)
    print_layer("exact", exact)
    print_layer("tol", tol)
    diff = first_diff(exact, tol)
    if diff is None:
        print("first diff : none")
    elif diff["got"] is None:
        print("first diff [%s] %s base=%s got=MISSING"
              % (diff["layer"], diff["field"], diff["base"]))
    else:
        print("first diff [%s] %s base=%s got=%s |d|=%s tol=%.1f"
              % (diff["layer"], diff["field"], diff["base"], diff["got"],
                 abs(diff["got"] - diff["base"]), diff["tol"]))

    verdict = "PASS" if not errors and not exact and not tol else "FAIL"
    print("verdict: %s" % verdict)
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump({
                "schema": "wlbench-cgra-check-layered/1",
                "mode": mode,
                "verdict": verdict,
                "checked": checked,
                "header_errors": errors,
                "exact_mismatches": [
                    {"field": n, "base": g, "got": v} for n, g, v, _t in exact],
                "tol_mismatches": [
                    {"field": n, "base": g, "got": v, "tol": t}
                    for n, g, v, t in tol],
                "first_diff": diff,
            }, f, indent=2, ensure_ascii=False)
            f.write("\n")
    return 0 if verdict == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())