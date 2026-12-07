#!/usr/bin/env python3
"""audit_self.py —— 全函数 self 指令普查 + 未归属拆解（R2 unattributed 审计）。

复用 gcda2insn.py 的 objdump/gcov 解析口径（同一实现、同一 slot 拟合），对给定
ELF + 多 slot gcov 目录产出：

  1. 全函数 self(S) = Σ(函数体内指令实例 × 该行执行次数)，拟合 c0/c1
     → per-slot CPU 占比（口径与 per_operator_insn 完全一致，self 不含被调子函数）；
  2. 用 operator JSON 里各算子的 `fns`（精确名或 `name.*` 克隆前缀）标注"已归属"，
     其余函数即"未归属函数"（真实热点候选）；
  3. 残差 = total_c1 − Σ(全函数 c1)，并拆成：
       orphan_line —— 有 in-manifest 行归属但不在任何函数符号内的指令；
       no_line     —— 无行归属的指令（只能报静态指令数，动态量不可测）；
       outside     —— 行归属在清单外（libc/crt）的指令（不计入 total，仅报告）。

子命令：audit --wb DIR --elf FILE --gcov-root DIR --anchors 1 4
             --operator-json FILE --out FILE [--top N]
"""

import argparse
import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gcda2insn as g  # noqa: E402  单一实现，保证口径一致


def parse_elf_classes(elf, wb_root, allowed):
    """objdump -dl → (fn_keys, orphan_keys, no_line, outside, no_line_by_fn)。

    fn_keys/orphan_keys 的粒度是"一条静态指令实例"（与 gcda2insn.objdump_fn_line_keys
    一致）：同一源行可对应多条指令，每条各记一次。orphan_keys 是"有清单行归属但
    当前不在任何函数符号内"的实例；no_line 是清单内文件但无行归属的指令（动态不可测）；
    outside 是清单外文件（libc/crt）的指令，不计入 total。
    """
    fn_keys = {}
    orphan_keys = []
    no_line = 0
    outside = 0
    no_line_by_fn = {}
    cur_fn = None
    cur_key = None
    cur_outside = False
    p = subprocess.run([g.RISCV_OBJDUMP, "-dl", elf],
                       capture_output=True, text=True, check=True)
    for line in p.stdout.splitlines():
        m = g.OBJDUMP_FUNC.match(line)
        if m:
            cur_fn, cur_key, cur_outside = m.group(1), None, False
            continue
        if g.OBJDUMP_INSN.match(line):
            if cur_key is not None:
                if cur_fn is not None:
                    fn_keys.setdefault(cur_fn, []).append(cur_key)
                else:
                    orphan_keys.append(cur_key)
            elif cur_outside:
                outside += 1
            else:
                no_line += 1
                if cur_fn is not None:
                    no_line_by_fn[cur_fn] = no_line_by_fn.get(cur_fn, 0) + 1
            continue
        m = g.OBJDUMP_SRCLINE.match(line)
        if m:
            rel = g.norm_rel(m.group(1), wb_root)
            if rel is not None and rel in allowed:
                cur_key, cur_outside = (rel, int(m.group(2))), False
            elif rel is not None:
                cur_key, cur_outside = None, True
            else:
                cur_key, cur_outside = None, True
            continue
        cur_key, cur_outside = None, False
    return fn_keys, orphan_keys, no_line, outside, no_line_by_fn


def fit_slot(vals, anchors):
    if len(anchors) >= 2:
        c0, c1, _ = g.lsq_fit([(s, vals[s]) for s in anchors])
        return round(c0, 3), round(c1, 3)
    s = anchors[0]
    return 0.0, round(vals[s] / float(s), 3)


def owned_ops(fn, op_fns):
    """函数名 → 归属算子列表（精确名或 GCC 克隆前缀 `name.*`）。"""
    hits = []
    for op, fns in op_fns:
        for cand in fns:
            if fn == cand or fn.startswith(cand + "."):
                hits.append(op)
                break
    return hits


def audit(args):
    wb_root = os.path.abspath(args.wb)
    elf = os.path.abspath(args.elf)
    gcov_root = os.path.abspath(args.gcov_root)
    anchors = args.anchors

    fp = g.fingerprint(wb_root)
    allowed = set(fp["files"].keys())
    static_insn, _ = g.parse_objdump(elf, wb_root)

    slot_dirs = {}
    for d in sorted(os.listdir(gcov_root)):
        m = re.match(r"^slots(\d+)$", d)
        if m and os.path.isdir(os.path.join(gcov_root, d)):
            slot_dirs[int(m.group(1))] = os.path.join(gcov_root, d)
    missing = [s for s in anchors if s not in slot_dirs]
    if missing:
        raise SystemExit("missing slot dirs %s (have %s)"
                         % (missing, sorted(slot_dirs)))

    total_vals, exec_by_slot = {}, {}
    for s in anchors:
        total, execs = g.dynamic_insn_for_slot(slot_dirs[s], wb_root, static_insn)
        total_vals[s], exec_by_slot[s] = total, execs

    fn_keys, orphan_keys, no_line, outside, no_line_by_fn = parse_elf_classes(
        elf, wb_root, allowed)

    fn_vals = {}
    for fn, keys in fn_keys.items():
        vals = {s: sum(exec_by_slot[s].get(k, 0) for k in keys) for s in anchors}
        if any(vals.values()):
            fn_vals[fn] = vals
    orphan_vals = {s: sum(exec_by_slot[s].get(k, 0) for k in orphan_keys)
                   for s in anchors}

    t0, t1 = fit_slot(total_vals, anchors)
    if t1 <= 0:
        raise SystemExit("non-positive total c1: %s" % t1)

    op_fns = []
    if args.operator_json:
        with open(args.operator_json, "r", encoding="utf-8") as fh:
            opj = json.load(fh)
        for o in opj.get("operators", []):
            op_fns.append((o["op"], list(o.get("fns", []))))
        ref_total = opj.get("total_model", {})
        print("ref total_model: c0=%s c1=%s (audit: c0=%s c1=%s)"
              % (ref_total.get("c0"), ref_total.get("c1"), t0, t1),
              file=sys.stderr)

    fns = []
    for fn, vals in fn_vals.items():
        c0, c1 = fit_slot(vals, anchors)
        fns.append({
            "fn": fn, "c0": c0, "c1": c1,
            "share_pct_per_slot": round(100.0 * c1 / t1, 4),
            "owned_ops": owned_ops(fn, op_fns),
            "anchors": {str(s): vals[s] for s in anchors},
        })
    fns.sort(key=lambda x: -x["c1"])

    all_fn_c1 = round(sum(f["c1"] for f in fns), 3)
    owned_c1 = round(sum(f["c1"] for f in fns if f["owned_ops"]), 3)
    unowned = [f for f in fns if not f["owned_ops"]]
    unowned_c1 = round(sum(f["c1"] for f in unowned), 3)
    o0, o1 = fit_slot(orphan_vals, anchors)
    residual = round(t1 - all_fn_c1 - o1, 3)

    # per-operator 对账（用本审计的实际函数集合复算，验证与 R2 JSON 同口径）
    op_recalc = []
    for op, cands in op_fns:
        v = 0.0
        for f in fns:
            if op in f["owned_ops"]:
                v += f["c1"]
        op_recalc.append({"op": op, "c1_recalc": round(v, 3),
                          "share_pct_per_slot": round(100.0 * v / t1, 4)})

    payload = {
        "schema": "cgra-self-audit/1",
        "wb": wb_root, "elf": elf, "gcov_root": gcov_root,
        "anchors": anchors,
        "total_model": {"c0": t0, "c1": t1,
                        "anchors": {str(s): total_vals[s] for s in anchors}},
        "static_in_manifest": sum(static_insn.values()),
        "static_no_line": no_line,
        "static_no_line_by_fn": sorted(no_line_by_fn.items(), key=lambda kv: -kv[1]),
        "static_outside_manifest": outside,
        "all_fn_self_c1": all_fn_c1,
        "all_fn_self_share_pct": round(100.0 * all_fn_c1 / t1, 4),
        "owned_self_c1": owned_c1,
        "owned_self_share_pct": round(100.0 * owned_c1 / t1, 4),
        "unowned_self_c1": unowned_c1,
        "unowned_self_share_pct": round(100.0 * unowned_c1 / t1, 4),
        "orphan_line_self": {"c0": o0, "c1": o1,
                             "share_pct_per_slot": round(100.0 * o1 / t1, 4)},
        "residual_c1": residual,
        "residual_share_pct": round(100.0 * residual / t1, 4),
        "op_recalc": op_recalc,
        "functions": fns,
    }
    out = os.path.abspath(args.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as fh:
        json.dump(payload, fh, ensure_ascii=False, indent=2)
        fh.write("\n")

    top = max(args.top, 1)
    print("\n== total c1=%.3f  Σfn=%.3f (%.2f%%)  owned=%.2f%%  unowned=%.2f%%  "
          "orphan=%.2f%%  residual=%.2f%%"
          % (t1, all_fn_c1, 100.0 * all_fn_c1 / t1, 100.0 * owned_c1 / t1,
             100.0 * unowned_c1 / t1, 100.0 * o1 / t1, 100.0 * residual / t1))
    print("== static: in-manifest=%d no-line=%d outside(libc/crt)=%d"
          % (sum(static_insn.values()), no_line, outside))
    print("\n%-4s %-48s %10s %8s  %s" % ("#", "function", "c1", "%slot", "owned"))
    for i, f in enumerate(fns[:top], 1):
        print("%-4d %-48s %10.3f %8.4f  %s"
              % (i, f["fn"], f["c1"], f["share_pct_per_slot"],
                 ",".join(f["owned_ops"]) or "--"))
    print("\nwrote %s" % out, file=sys.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd")
    a = sub.add_parser("audit", help="全函数 self 普查 + 未归属拆解")
    a.add_argument("--wb", required=True)
    a.add_argument("--elf", required=True)
    a.add_argument("--gcov-root", required=True)
    a.add_argument("--anchors", type=int, nargs="+", default=[1, 4])
    a.add_argument("--operator-json", default="")
    a.add_argument("--out", required=True)
    a.add_argument("--top", type=int, default=40)
    args = ap.parse_args()
    if args.cmd != "audit":
        ap.error("需要 audit 子命令")
    audit(args)


if __name__ == "__main__":
    main()