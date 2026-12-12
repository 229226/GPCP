#!/usr/bin/env python3
"""report_type_exp.py —— 类型矩阵聚合与判定（契约 C-REPORT@1）

输入：run_type_exp.sh 产出的中间 JSON（{"runs":[{op,dtype,status,metrics}]}）。
判据：
  元素类（mmse/demap/fft/channel） over2e3_frac <= 0.001
  判决类（ldpc/viterbi）            bit_agree    >= 0.999
  整数类（crc）                     exact_frac   == 1.0
缺失 (op,dtype) 记为 MISSING（不静默 PASS）。
输出：type_matrix.json（[{op,dtype,metrics,pass}]）与 type_matrix.md
（每算子一行、各 dtype 列、最低可用类型）。
"""
import argparse
import json
import os
import sys

ELEMENT_OPS = {"mmse", "demap", "fft", "channel"}
DECISION_OPS = {"ldpc", "viterbi"}
INTEGER_OPS = {"crc"}

# 展示列顺序（枚举顺序）
DTYPE_ORDER = ["double", "f32", "bf16", "f16", "q8", "q10", "q12", "q14",
               "q16", "q18", "q20", "q24", "bfp16"]
# 有效精度升序：用于取"最低可用类型"
PREC_ASC = ["q8", "bf16", "q10", "f16", "q12", "q14", "bfp16",
            "q16", "q18", "q20", "q24", "f32", "double"]

OP_ORDER = ["mmse", "demap", "fft", "channel", "ldpc", "viterbi", "crc"]

TOL_OVER = 0.001
TOL_AGREE = 0.999
SNR_FLOOR = 60.0   # FFT 这类变换：逐点 2e-3 在近零频点会误判，改用 SNR 判
FFT_OPS = {"fft"}


def op_class(op):
    if op in ELEMENT_OPS:
        return "element"
    if op in DECISION_OPS:
        return "decision"
    if op in INTEGER_OPS:
        return "integer"
    return "unknown"


def judge(op, metrics):
    """返回 (pass, 判据说明)；metrics 为 None 表示 MISSING。"""
    if metrics is None:
        return False, "MISSING"
    cls = op_class(op)
    if cls == "element":
        if op in FFT_OPS:
            v = metrics.get("snr_db")
            if v is None:
                return False, "MISSING"
            return v >= SNR_FLOOR, "snr_db>=%.0fdB" % SNR_FLOOR
        v = metrics.get("over2e3_frac")
        if v is None:
            return False, "MISSING"
        return v <= TOL_OVER, "over2e3_frac<=%.3g" % TOL_OVER
    if cls == "decision":
        v = metrics.get("bit_agree")
        if v is None:
            return False, "MISSING"
        return v >= TOL_AGREE, "bit_agree>=%.3g" % TOL_AGREE
    if cls == "integer":
        v = metrics.get("exact_frac")
        if v is None:
            return False, "MISSING"
        return abs(v - 1.0) < 1e-12, "exact_frac==1"
    # 未知算子：按现有 metric 名推断
    if "over2e3_frac" in metrics:
        return metrics["over2e3_frac"] <= TOL_OVER, "over2e3_frac<=%.3g" % TOL_OVER
    if "bit_agree" in metrics:
        return metrics["bit_agree"] >= TOL_AGREE, "bit_agree>=%.3g" % TOL_AGREE
    if "exact_frac" in metrics:
        return abs(metrics["exact_frac"] - 1.0) < 1e-12, "exact_frac==1"
    return False, "MISSING"


def cell_text(op, metrics):
    if metrics is None:
        return "MISSING"
    cls = op_class(op)
    if op in FFT_OPS:
        v = metrics.get("snr_db")
        return "—" if v is None else "%.1fdB" % v
    if cls == "element" or "over2e3_frac" in metrics:
        v = metrics.get("over2e3_frac")
        return "—" if v is None else "%.2e" % v
    if cls == "decision" or "bit_agree" in metrics:
        v = metrics.get("bit_agree")
        return "—" if v is None else "%.5f" % v
    v = metrics.get("exact_frac")
    return "—" if v is None else "%.4f" % v


def main(argv=None):
    ap = argparse.ArgumentParser(description="aggregate type experiment metrics")
    ap.add_argument("--raw", required=True, help="type_exp_raw.json 路径")
    ap.add_argument("--out-dir", required=True, help="输出目录")
    args = ap.parse_args(argv)

    with open(args.raw, "r", encoding="utf-8") as f:
        data = json.load(f)
    runs = data.get("runs", []) if isinstance(data, dict) else data

    table = {}
    ops_seen = []
    for run in runs:
        op = run.get("op")
        dt = run.get("dtype")
        if op is None or dt is None:
            continue
        m = run.get("metrics")
        if run.get("status", 0) != 0:
            m = None  # 运行失败按缺失处理，不静默 PASS
        table[(op, dt)] = m
        if op not in ops_seen:
            ops_seen.append(op)

    ops = [o for o in OP_ORDER if o in ops_seen] + \
          sorted(o for o in ops_seen if o not in OP_ORDER)
    dtypes = [d for d in DTYPE_ORDER if any((o, d) in table for o in ops)]
    extra = sorted({d for (o, d) in table if d not in DTYPE_ORDER})
    dtypes += extra

    rows = []
    for op in ops:
        for dt in dtypes:
            key = (op, dt)
            metrics = table.get(key)
            ok, _why = judge(op, metrics)
            rows.append({
                "op": op,
                "dtype": dt,
                "metrics": metrics if metrics is not None else {},
                "pass": bool(ok) if key in table else False,
                "missing": key not in table,
            })

    os.makedirs(args.out_dir, exist_ok=True)
    json_path = os.path.join(args.out_dir, "type_matrix.json")
    with open(json_path, "w", encoding="utf-8") as f:
        json.dump([{k: r[k] for k in ("op", "dtype", "metrics", "pass")} for r in rows],
                  f, indent=2, sort_keys=False)
        f.write("\n")

    # ---- Markdown 总表 ----
    lines = ["# 数据类型精度矩阵", ""]
    lines.append("判据：元素类 `over2e3_frac <= 0.1%`（FFT 改用 `snr_db >= 60dB`，"
                 "逐点 2e-3 在近零频点会误判）；判决类 `bit_agree >= 99.9%`；"
                 "整数类 `exact_frac == 1.0`。")
    lines.append("")
    lines.append("| op | " + " | ".join(dtypes) + " | 最低可用类型 |")
    lines.append("|" + "---|" * (len(dtypes) + 2))
    for op in ops:
        cells = []
        for dt in dtypes:
            key = (op, dt)
            if key not in table:
                cells.append("MISSING")
                continue
            ok, _ = judge(op, table[key])
            cells.append("%s %s" % (cell_text(op, table[key]), "✓" if ok else "✗"))
        min_ok = "—"
        for dt in PREC_ASC:
            key = (op, dt)
            if key in table and judge(op, table[key])[0]:
                min_ok = dt
                break
        lines.append("| %s | %s | **%s** |" % (op, " | ".join(cells), min_ok))
    lines.append("")

    # ---- 先验 vs 实测（R3） ----
    mmse_f32 = table.get(("mmse", "f32"))
    mmse_q14 = table.get(("mmse", "q14"))
    lines.append("## 先验 vs 实测（MMSE 校准门禁）")
    lines.append("")
    lines.append("- 先验（§1/网络常识）：float32 足够；int32 Q14 定点不足（约 4.6~4.8% 超 2e-3）。")
    if mmse_f32 is not None and mmse_q14 is not None:
        v32 = mmse_f32.get("over2e3_frac")
        v14 = mmse_q14.get("over2e3_frac")
        lines.append("- 实测（本地 harness，200k 样本、10/20 dB 汇总）："
                     "f32 = %.4f%%（%s），q14 = %.4f%%（%s）。"
                     % (100.0 * (v32 or 0.0), "一致" if (v32 or 0) <= TOL_OVER else "不一致",
                        100.0 * (v14 or 0.0),
                        "一致" if v14 is not None and 0.046 <= v14 <= 0.048 else "偏离"))
    else:
        lines.append("- 实测：缺少 mmse f32/q14 结果，校准门禁未完成。")
    lines.append("")

    md_path = os.path.join(args.out_dir, "type_matrix.md")
    with open(md_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")

    print("written: %s" % json_path)
    print("written: %s" % md_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())