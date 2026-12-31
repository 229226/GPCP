#!/usr/bin/env python3
"""P1.0 A/B 对比工具（Stage 级）。

输入两份 `wlbench_cgra_bm -DWL_PROFILE=1` dump（64-bit word 序列）：
  --a   CGRA-on 构建（tiled）
  --b   CGRA-off 构建（CPU 参考/基线）

输出：
  - Markdown 表：逐 stage 的 cycles 与 CPU/CGRA 比值、净基带合计、覆盖率
  - JSON：机器可读，便于后续 P3 性能主表复用

严格性声明：
  - `strict_same_binary=true` 只在 A/B 两份 ELF 逐字节相同（仅运行期开关不同）时成立；
  - 当前 V1c 基线是 `same_source_only`（编译宏不同），结论只能标 `proxy`；
  - 工具不改变任何构建，只读 dump。
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "GPCP_RTL" / "tools" / "checks"))
from checklib import parse_dump  # noqa: E402

STAGES = {
    0: "[0] TX 载荷/CRC/LDPC编码/速率匹配/加扰",
    1: "[1] 信道构建 + h_fft",
    2: "[2] 每符号 TX IFFT+CP+信道卷积",
    3: "[3] 每符号 RX 噪声 + 写 grid（仿真侧，不计净基带）",
    4: "[4] DMRS LS/CE/平滑/噪声估计",
    5: "[5] 均衡 + 解调(LLR)",
    6: "[6] 解扰/解速率匹配/LDPC 译码/CB CRC",
    7: "[6a] 其中 LDPC 译码（粗分，仅参考）",
    8: "[8] 每符号 QAM 映射/资源置换",
    9: "[9] 每符号 RX FFT",
    10: "[10] CRC 校验 + 统计收尾",
}


def read_profile(path: Path) -> dict:
    st = parse_dump(str(path))
    words = st.get("words", [])
    if len(words) < 236:
        raise SystemExit(f"[FAIL] {path}: 64-bit words={len(words)} < 236")
    base = 384 // 2
    init, run, pack = words[base], words[base + 1], words[base + 2]
    prof = [words[base + 3 + i] for i in range(12)]
    total = init + run + pack
    net = sum(prof[:11])  # 11 段合计，不含 [3]？—— 原始账本用 10 段；这里保留 raw
    return {
        "path": str(path),
        "cycles": st.get("cycles"),
        "init": init,
        "run": run,
        "pack": pack,
        "total": total,
        "prof": prof,
        "net_baseband": net,
    }


def fmt(n: int) -> str:
    return f"{n:,}"


def main() -> int:
    ap = argparse.ArgumentParser(description="P1.0 Stage 级 A/B 对比")
    ap.add_argument("--a", required=True, help="CGRA-on dump（tiled profile）")
    ap.add_argument("--b", required=True, help="CGRA-off dump（CPU 基线）")
    ap.add_argument("--label-a", default="CGRA-on (tiled)")
    ap.add_argument("--label-b", default="CGRA-off (CPU)")
    ap.add_argument("--out", default="docs/history/reports/P1.0-ab-baseline.md")
    ap.add_argument("--json", default="docs/history/data/P1.0-ab-baseline.json")
    ap.add_argument("--mode", choices=["proxy", "single_switch", "strict"], default="proxy",
                    help="对比强度：proxy=编译宏不同(默认)；single_switch=单宏切换同算法；strict=同一 ELF")
    ap.add_argument("--same-binary", action="store_true",
                    help="声明 A/B 两份 ELF 是 strict same-binary（仅运行期开关不同）")
    ap.add_argument("--strict", action="store_true", help="要求 strict_same_binary，否则非零退出")
    args = ap.parse_args()

    a_path = (ROOT / args.a).resolve() if not Path(args.a).is_absolute() else Path(args.a)
    b_path = (ROOT / args.b).resolve() if not Path(args.b).is_absolute() else Path(args.b)
    if not a_path.exists():
        print(f"[FAIL] A dump 不存在: {a_path}")
        return 2
    if not b_path.exists():
        print(f"[FAIL] B dump 不存在: {b_path}")
        return 2

    A = read_profile(a_path)
    B = read_profile(b_path)

    # 净基带：按 coverage ledger 口径剔除 [3]（仿真侧噪声）与 [11]（D$ 子集）
    net_a = sum(A["prof"][i] for i in range(11) if i != 3)
    net_b = sum(B["prof"][i] for i in range(11) if i != 3)

    rows = []
    for i in sorted(STAGES):
        if i == 7:
            continue  # [6a] 是粗分，不单列
        ca = A["prof"][i]
        cb = B["prof"][i]
        ratio = (cb / ca) if ca else None
        rows.append({
            "stage": i,
            "label": STAGES[i],
            "a_cycles": ca,
            "b_cycles": cb,
            "ratio_b_over_a": round(ratio, 3) if ratio else None,
            "a_share": round(ca / net_a * 100, 2) if net_a else None,
            "b_share": round(cb / net_b * 100, 2) if net_b else None,
        })

    total_ratio = round(B["total"] / A["total"], 3) if A["total"] else None
    net_ratio = round(net_b / net_a, 3) if net_a else None

    # coverage ledger（如果存在）
    cov = {}
    ledger = ROOT / "docs" / "coverage_ledger.json"
    if ledger.exists():
        d = json.loads(ledger.read_text(encoding="utf-8"))
        w = next((x for x in d.get("workloads", []) if x.get("id") == "nr_1prb_smoke"), {})
        stages = w.get("stages", [])
        stages = [s for s in stages if s.get("stage") != "3"]  # [3] 仿真侧，不计净基带
        cpu_total = sum(float(s.get("cpu_baseline_cycles") or 0) for s in stages)
        cur_total = sum(float(s.get("current_cycles") or 0) for s in stages)
        cpu_acc = sum(float(s.get("cpu_baseline_cycles") or 0) for s in stages if s.get("accelerated"))
        cur_acc = sum(float(s.get("current_cycles") or 0) for s in stages if s.get("accelerated"))
        cov = {
            "offload_coverage": round(cpu_acc / cpu_total * 100, 1) if cpu_total else None,
            "runtime_share": round(cur_acc / cur_total * 100, 1) if cur_total else None,
            "coverage_status": w.get("coverage_status"),
            "profile_cycles": w.get("profile_cycles"),
        }

    same_binary = bool(args.same_binary) or args.mode == "strict"
    report = {
        "schema": "gpcp.ab-baseline/1",
        "generated_at": "2026-12-24",
        "label_a": args.label_a,
        "label_b": args.label_b,
        "dump_a": str(a_path),
        "dump_b": str(b_path),
        "strict_same_binary": same_binary,
        "comparison_mode": args.mode,
        "stage_rows": rows,
        "totals": {
            "a_total": A["total"], "b_total": B["total"], "ratio_total": total_ratio,
            "a_net_baseband": net_a, "b_net_baseband": net_b, "ratio_net_baseband": net_ratio,
            "a_init": A["init"], "b_init": B["init"],
            "a_run": A["run"], "b_run": B["run"],
            "a_pack": A["pack"], "b_pack": B["pack"],
        },
        "coverage": cov,
    }

    out = ROOT / args.out
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(fmt_markdown(report), encoding="utf-8")
    jout = ROOT / args.json
    jout.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    print(f"A = {args.label_a}: total={fmt(A['total'])}  net={fmt(net_a)}")
    print(f"B = {args.label_b}: total={fmt(B['total'])}  net={fmt(net_b)}")
    print(f"B/A total = {total_ratio}×   net = {net_ratio}×")
    print(f"strict_same_binary = {same_binary}")
    print(f"written: {args.out}")
    if args.strict and not same_binary:
        print("[FAIL] 非 strict same-binary，按严格口径不可用于对外结论")
        return 1
    return 0


def fmt_markdown(r: dict) -> str:
    t = r["totals"]
    lines = [
        "# P1.0 A/B 基线（Stage 级）",
        "",
        f"> 生成：{r['generated_at']}。A = `{r['label_a']}`，B = `{r['label_b']}`。",
        f"> comparison_mode = **{r.get('comparison_mode', 'proxy')}**；"
        f"strict_same_binary = **{str(r['strict_same_binary']).lower()}**。"
        + (" **可作为对外主表。**" if r["strict_same_binary"] else
           (" 单宏切换、同算法（不是同一 ELF）→ 可用于内部分析，论文主表仍需 strict。" if r.get("comparison_mode") == "single_switch"
            else " 当前是 `same_source_only`（编译宏不同）→ **proxy，不可用于论文主表**。")),
        "",
        "## 1. 总账",
        "",
        "| 项 | A（CGRA-on） | B（CGRA-off） | B/A |",
        "|---|---:|---:|---:|",
        f"| 总拍（init+run+pack） | {fmt(t['a_total'])} | {fmt(t['b_total'])} | {t['ratio_total']}× |",
        f"| 净基带（11 段去 [3]） | {fmt(t['a_net_baseband'])} | {fmt(t['b_net_baseband'])} | {t['ratio_net_baseband']}× |",
        f"| init | {fmt(t['a_init'])} | {fmt(t['b_init'])} | — |",
        f"| run | {fmt(t['a_run'])} | {fmt(t['b_run'])} | — |",
        f"| pack | {fmt(t['a_pack'])} | {fmt(t['b_pack'])} | — |",
        "",
        "## 2. 分 stage",
        "",
        "| stage | A cycles | B cycles | B/A | A 占比 | B 占比 |",
        "|---|---:|---:|---:|---:|---:|",
    ]
    for row in r["stage_rows"]:
        ratio = f"{row['ratio_b_over_a']:.2f}×" if row["ratio_b_over_a"] else "—"
        a_sh = f"{row['a_share']:.2f}%" if row["a_share"] is not None else "—"
        b_sh = f"{row['b_share']:.2f}%" if row["b_share"] is not None else "—"
        lines.append(f"| {row['label']} | {fmt(row['a_cycles'])} | {fmt(row['b_cycles'])} | {ratio} | {a_sh} | {b_sh} |")
    lines += [
        "",
        "## 3. 覆盖率",
        "",
        f"- offload_coverage = **{r['coverage'].get('offload_coverage')}**",
        f"- runtime_share = **{r['coverage'].get('runtime_share')}**",
        f"- coverage_status = `{r['coverage'].get('coverage_status')}`",
        "",
        "## 4. 口径与限制",
        "",
        "1. 本表对比强度以 `comparison_mode` 为准：proxy 表示编译宏不同、算法不同；"
        "single_switch 表示同算法、只切一个实现开关；strict 表示同一 ELF。",
        "2. 当前 B 侧为 V1c（`WL_PHY_FX_FFT` 关闭 + `WL_LDPC_CPU_ONLY`）时，"
        "FFT/RX 走 double 参考路径、A 侧走 Q12 定点路径，`B/A` 不能拆成纯 CGRA 加速比。",
        "3. strict same-binary 的可行路径：在 tiled 构建内用运行期开关只替换 `_spad` 内核实现，"
        "保留 Q12 定点算法与 SPAD 数据布局；需新增 CPU 版 host stubs 与测试，见 `docs/history/P1.0-AB-PLAN.md`。",
        "4. 本报告只用于 P1 排期参考；对外主表必须等 strict A/B 通过。",
    ]
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    sys.exit(main())
