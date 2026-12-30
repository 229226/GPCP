"""cgracc 命令行：info / schedule / check / emit。"""
from __future__ import annotations

import argparse
import sys

from . import __version__
from .archreg import DEFAULT_ROOT, load_arch
from .conformance import run_all
from .ir.dfg import load_dfg
from .ir.schedule import load_schedule
from .sched.list_sched import ListScheduler
from .sched.mesh import MeshScheduler
from .sched.modulo import ModuloScheduler
from .search import search
from .verify.legality import check

SCHEDULERS = {"list": ListScheduler, "modulo": ModuloScheduler, "mesh": MeshScheduler}


def _roots(args):
    """--target-path 优先，--root 作为兼容别名；都没有时用默认搜索路径。"""
    roots = list(getattr(args, "target_path", None) or [])
    if getattr(args, "root", None):
        roots.append(args.root)
    return roots


def _load(args):
    model, emitter = load_arch(args.arch, _roots(args))
    dfg = load_dfg(args.dfg) if getattr(args, "dfg", None) else None
    return model, emitter, dfg


def cmd_info(args) -> int:
    model, _ = load_arch(args.arch, _roots(args))
    print(model.summary())
    return 0


def cmd_conformance(args) -> int:
    model, _ = load_arch(args.arch, _roots(args))
    results = run_all(model)
    bad = 0
    skipped = 0
    for r in results:
        if r.skipped:
            skipped += 1
            print(f"[SKIP] {r.name}")
        elif r.ok:
            print(f"[ OK ] {r.name}")
        else:
            bad += 1
            print(f"[FAIL] {r.name}")
            for f in r.failures:
                print(f"       {f}")
    tail = f", {skipped} skipped" if skipped else ""
    print(f"conformance: {len(results) - bad - skipped} passed, {bad} failed{tail}")
    return 1 if bad else 0


def cmd_schedule(args) -> int:
    model, _, dfg = _load(args)
    sched = SCHEDULERS[args.scheduler]().schedule(dfg, model)
    sched.save(args.out)
    print(f"schedule: {sched.run_cycles} cycles, {len(sched.slots)} slots -> {args.out}")
    return 0


def cmd_check(args) -> int:
    model, _, dfg = _load(args)
    sched = load_schedule(args.schedule)
    vs = check(sched, dfg, model)
    for v in vs:
        print(v)
    print(f"check: {len(vs)} violation(s)")
    return 1 if vs else 0


def cmd_search(args) -> int:
    model, _, dfg = _load(args)
    res = search(dfg, model, args.ii_window)
    print(f"{'candidate':<16} {'status':<10} cost")
    for c in res.candidates:
        if c.error:
            status, detail = "ERROR", c.error
        elif c.violations:
            status, detail = f"{len(c.violations)} viol", str(c.violations[0])
        else:
            status, detail = "ok", c.cost.line() if c.cost else ""
        print(f"{c.label:<16} {status:<10} {detail}")
    if res.best is None:
        print("search: 没有合法候选")
        return 1
    res.best.schedule.save(args.out)
    print(f"best: {res.best.label} -> {args.out}")
    return 0


def cmd_emit(args) -> int:
    model, emitter, dfg = _load(args)
    sched = load_schedule(args.schedule)
    text = emitter.emit(sched, dfg, model)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(text)
        print(f"emit: {args.out}")
    else:
        sys.stdout.write(text)
    return 0


def cmd_static(args) -> int:
    """M1：读普通 Python 源码，报告哪些函数可下沉、哪些只能在主机。"""
    from .frontend import analyze_file, format_report
    rep = analyze_file(args.src)
    print(format_report(rep))
    if args.json:
        import json
        from dataclasses import asdict
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(asdict(rep), f, ensure_ascii=False, indent=1)
        print(f"static: -> {args.json}")
    return 0


def cmd_workload(args) -> int:
    """S0：workload 全局图 —— 描述符/manifest/partition 反填 + 查询 + 校验。"""
    from .ir.workload import Workload

    try:
        wl = Workload.from_artifacts(
            spec=args.spec or None, manifest=args.manifest or None,
            partition=args.partition or None,
            name=args.name or None, target=args.target or None)
    except (OSError, ValueError, KeyError) as e:
        print(f"workload: {e}")
        return 1
    model = None
    if args.arch:
        model, _ = load_arch(args.arch, _roots(args))
    issues = wl.validate(model)
    print(wl.summary())
    for msg in issues:
        print(f"[FAIL] {msg}")

    plan_issues: list[str] = []
    emit_c = getattr(args, "emit_c", "")
    sched_on = bool(getattr(args, "sched", False) or getattr(args, "emit_sched", ""))
    plan = None
    if getattr(args, "plan", False) or emit_c or sched_on:
        if model is None:
            print("[FAIL] --plan 需要 --arch（spad/dma 几何取自 target model.yaml）")
            return 1
        if issues:
            print("[FAIL] workload 校验未通过，跳过 memplan")
        else:
            from .memplan import plan_workload

            try:
                plan = plan_workload(wl, model)
            except ValueError as e:
                print(f"[FAIL] memplan: {e}")
                return 1
            if getattr(args, "plan", False) or emit_c:
                print()
                print(plan.summary())
                for msg in plan.issues:
                    print(f"[FAIL] {msg}")
                plan_issues = list(plan.issues)
                if getattr(args, "plan_json", ""):
                    plan.save(args.plan_json)
                    print(f"memplan -> {args.plan_json}")
                if emit_c:
                    from .memplan_gen import generate_file

                    n = generate_file(emit_c, plan,
                                      source=Path(args.spec).name if args.spec else "")
                    print(f"memplan C -> {emit_c} ({n} 行)")
                    if plan.issues:
                        # 规划有 issue 时生成物仍可读，但状态记失败
                        plan_issues = list(plan.issues)

    offload_issues: list[str] = []
    sched_engines: dict | None = None
    if getattr(args, "offload", False):
        if model is None:
            print("[FAIL] --offload 需要 --arch（SPAD 容量/DMA 几何取自 target model.yaml）")
            return 1
        if issues:
            print("[FAIL] workload 校验未通过，跳过代价驱动划分")
        else:
            from .partition import plan_partition

            pp = plan_partition(wl, model, allow_prior=not getattr(args, "no_prior", False))
            print()
            print(pp.summary())
            offload_issues = list(pp.issues)
            sched_engines = {d.op: d.engine_out for d in pp.decisions}
            if getattr(args, "offload_json", ""):
                pp.save(args.offload_json)
                print(f"offload plan -> {args.offload_json}")

    sched_issues: list[str] = []
    if sched_on:
        if model is None:
            print("[FAIL] --sched/--emit-sched 需要 --arch（能力/几何取自 target model.yaml）")
            return 1
        if issues:
            print("[FAIL] workload 校验未通过，跳过任务图调度")
        elif plan is not None:
            from .socsched import plan_schedule
            from .socsched_gen import generate_file as gen_sched

            cap_over: dict = {}
            if getattr(args, "no_async", False):
                cap_over = dict(array_async=False, dma_upload_async=False,
                                dma_download_async=False, dma_channels=1)
            sched = plan_schedule(wl, model, memplan=plan,
                                  engines=sched_engines, **cap_over)
            print()
            print(sched.summary())
            sched_issues = list(sched.issues)
            if getattr(args, "sched_json", ""):
                sched.save(args.sched_json)
                print(f"sched plan -> {args.sched_json}")
            if getattr(args, "emit_sched", ""):
                from pathlib import Path

                n = gen_sched(args.emit_sched, sched,
                              source=Path(args.spec).name if args.spec else "")
                print(f"sched C -> {args.emit_sched} ({n} 行)")

    if args.json:
        wl.save(args.json)
        print(f"workload -> {args.json}")
    bad = len(issues) + len(plan_issues) + len(offload_issues) + len(sched_issues)
    print(f"workload: {'OK' if not bad else f'{bad} issue(s)'}")
    return 1 if bad else 0


def _critical_path(dfg) -> int:
    """无限 PE 下的下界：DAG 最长依赖链（拍）。"""
    succ = dfg.forward_edges()
    memo = {}

    def h(u):
        if u not in memo:
            memo[u] = 1 + max([h(s) for s in succ.get(u, ())] or [0])
        return memo[u]

    return max((h(n.id) for n in dfg.nodes), default=0)


# ---------------- M6：按地址的 Q 格式 ----------------
def _quant(v: float, qq: int) -> int:
    return int(round(v * (1 << qq)))


def _dequant(x: int, qq: int) -> float:
    return x / float(1 << qq)


def _qof(lang, addr: int, default: int = 15) -> int:
    return lang.scales.get(addr, default)


def _iter_case_inputs(case):
    """案例 → [(指针参数序号, 展平后的输入数组)]；兼容 mmse 的 h/y 复数格式。"""
    if "args" in case:
        return list(enumerate(case["args"]))
    return [(0, [x for p in case["h"] for x in p]),
            (1, [x for p in case["y"] for x in p])]


def _case_ranges(data, lang) -> dict:
    """用测试向量统计每个输入元素/标量的实值区间（profile 引导的自动定标）。"""
    keys = list(lang.inputs)
    scal_keys = list(lang.scalars)
    seen: dict[str, dict[int, tuple[float, float]]] = {}
    sseen: dict[str, tuple[float, float]] = {}
    smin = smax = None
    for case in data["cases"]:
        for ai, arr in _iter_case_inputs(case):
            if ai >= len(keys):
                continue
            dd = seen.setdefault(keys[ai], {})
            for i, v in enumerate(arr):
                lo, hi = dd.get(i, (v, v))
                dd[i] = (min(lo, v), max(hi, v))
        for si, v in enumerate(case.get("scalars", [])):     # 运行期标量（如动态下标）
            if si < len(scal_keys):
                lo, hi = sseen.get(scal_keys[si], (v, v))
                sseen[scal_keys[si]] = (min(lo, v), max(hi, v))
        s = data.get("sigma2")
        if s is not None:
            smin = s if smin is None else min(smin, s)
            smax = s if smax is None else max(smax, s)
    out = {k: [dd[i] for i in sorted(dd)] for k, dd in seen.items()}
    out.update(sseen)
    if smin is not None and lang.scalars and not sseen:
        out[scal_keys[0]] = (smin, smax)
    return out


def _fill_case(lang, keys, saddr, data, case, spad) -> list[complex]:
    """按用例往 spad 填输入（各自 Q），返回期望输出（复数）。"""
    def fill_scalars(default):
        if case.get("scalars") is not None:
            for addr, v in zip(lang.scalars.values(), case["scalars"]):
                spad[addr] = _quant(v, _qof(lang, addr))
        elif saddr >= 0:
            spad[saddr] = _quant(default, _qof(lang, saddr))

    if "args" in case:
        for ai, arr in enumerate(case["args"]):
            base = lang.inputs[keys[ai]]
            for i, v in enumerate(arr):
                a = base + i
                spad[a] = _quant(v, _qof(lang, a))
        fill_scalars(data.get("sigma2", 0.0))
        return [complex(v, 0.0) for v in case["expected"]]
    for ai, src in ((0, "h"), (1, "y")):
        flat = [x for pair in case[src] for x in pair]
        base = lang.inputs[keys[ai]]
        for i, v in enumerate(flat):
            a = base + i
            spad[a] = _quant(v, _qof(lang, a))
    fill_scalars(data.get("sigma2", 0.1))
    return [complex(v[0], v[1]) for v in case["expected"]]


def _read_case_out(lang, keys, case, spad) -> list[complex]:
    """从 spad 读出结果，按每个地址自己的 Q 还原。"""
    base = lang.outputs[keys[0]]
    if "args" in case:
        return [complex(_dequant(spad[base + i], _qof(lang, base + i)), 0.0)
                for i in range(len(case["expected"]))]
    return [complex(_dequant(spad[base], _qof(lang, base)),
                    _dequant(spad[base + 1], _qof(lang, base + 1))),
            complex(_dequant(spad[base + 2], _qof(lang, base + 2)),
                    _dequant(spad[base + 3], _qof(lang, base + 3)))]


def _profile_sites(lang, data, limit) -> dict:
    """跑一遍测试向量，统计每个语义节点的实值区间（M6 第二遍定标用）。"""
    from .frontend.execute import execute
    keys = list(lang.inputs)
    saddr = list(lang.scalars.values())[0] if lang.scalars else -1
    span: dict[int, tuple[float, float]] = {}
    for case in data["cases"][:limit]:
        spad = {a: _quant(v, _qof(lang, a)) for a, v in lang.consts.items()}
        _fill_case(lang, keys, saddr, data, case, spad)
        trace: dict[str, int] = {}
        execute(lang.nodes, spad, trace)
        for nid, site in lang.node_site.items():
            x = trace.get(nid)
            if x is None:
                continue
            val = _dequant(x, lang.node_q[nid])
            if site in span:
                lo, hi = span[site]
                span[site] = (min(lo, val), max(hi, val))
            else:
                span[site] = (val, val)
    # 留 2% 余量，避免第二轮舍入把观测区间顶出去
    return {site: (lo - 0.02 * max(abs(lo), abs(hi)) - 1e-9,
                   hi + 0.02 * max(abs(lo), abs(hi)) + 1e-9)
            for site, (lo, hi) in span.items()}



def cmd_compile(args) -> int:
    """M2：普通 Python 函数 → IR → DFG → 调度；可选数值验证。"""
    import ast
    import json
    import math

    from .frontend.build import LoweringError, build_function
    from .frontend.execute import execute
    from .frontend.lower import lower
    from .ir.dfg import DFG, Node

    with open(args.src, encoding="utf-8") as f:
        tree = ast.parse(f.read(), filename=args.src)
    fn = next((n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == args.entry), None)
    if fn is None:
        print(f"compile: 找不到函数 {args.entry}")
        return 1

    try:
        ir = build_function(fn)
    except LoweringError as e:
        print(f"compile: 前端拒绝 —— {e}")
        return 1
    lang = lower(ir)

    nodes = tuple(Node(id=n["id"], op=n["op"], inputs=tuple(n["inputs"]), imm=n.get("imm"))
                  for n in lang.nodes)
    dfg = DFG(name="%s_auto" % args.func, nodes=nodes)
    model, _ = load_arch(args.arch, _roots(args))

    ops = {}
    for n in lang.nodes:
        ops[n["op"]] = ops.get(n["op"], 0) + 1
    print(f"compile: {args.entry}")
    print(f"  签名   " + "  ".join("%s=%s%d(%s)" % (k, v[0], v[1], v[2])
                                   for k, v in ir.sig.params.items()))
    print(f"  DFG    {len(lang.nodes)} 节点  " + "  ".join("%s=%d" % kv for kv in sorted(ops.items())))
    print(f"  常量   {len(lang.consts)} 个  输入 {len(lang.inputs)} 字  输出 {len(lang.outputs)} 字")
    for note in lang.notes:
        print(f"  约定   {note}")

    try:
        sched = ListScheduler().schedule(dfg, model)
        cp = _critical_path(dfg)
        print(f"  调度   {sched.run_cycles} 拍（上限 {model.time.max_run_cycles}，"
              f"关键路径 {cp} 拍 → 平均并行度 {len(lang.nodes) / max(cp, 1):.1f}）")
    except RuntimeError as e:
        print(f"  调度   失败：{e}")
        print(f"  诊断   图有 {len(lang.nodes)} 个节点，单 PE 串行超过单次 run 上限；"
              f"需要把图拆成多次 run，或提高跨 PE 并行")
        return 2

    if args.out:
        import os
        os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump({"name": dfg.name, "nodes": lang.nodes}, f, indent=1)
        print(f"  DFG -> {args.out}")

    if args.cases:
        with open(args.cases, encoding="utf-8") as f:
            data = json.load(f)

        def put(name, v):
            a = lang.inputs[name]
            spad[a] = _quant(v, _qof(lang, a))

        num = den = 0.0
        for case in data["cases"][:args.limit]:
            spad = {addr: _quant(v, _qof(lang, addr)) for addr, v in lang.consts.items()}
            for i, hv in enumerate(case["h"]):
                put("h.%d.re" % i, hv[0])
                put("h.%d.im" % i, hv[1])
            for i, yv in enumerate(case["y"]):
                put("y.%d.re" % i, yv[0])
                put("y.%d.im" % i, yv[1])
            put("sigma2", data.get("sigma2", 0.1))
            execute(lang.nodes, spad)

            def val(name):
                a = lang.outputs[name]
                return _dequant(spad[a], _qof(lang, a))

            est = [complex(val("ret0.re"), val("ret0.im")),
                   complex(val("ret1.re"), val("ret1.im"))]
            exp = [complex(v[0], v[1]) for v in case["expected"]]
            num += sum(abs(a - b) ** 2 for a, b in zip(est, exp))
            den += sum(abs(b) ** 2 for b in exp)
        evm = math.sqrt(num / max(den, 1e-30)) * 100
        print(f"  数值   {min(args.limit, len(data['cases']))} 条，EVM {evm:.3f}%")
    return 0




# 机械拆出的管线模块；显式 re-export 保持 `from cgracc.cli import X` 兼容
# （tests/test_bitwise.py 的 _parse_prog、build_parser 的 cmd_compile_c）。
from .clic import (_parse_prog, _lower_with_cases, _split_runs, cmd_compile_c,
                   _parse_region, _parse_bound, _split_func_bound,
                   _compile_c_auto)


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(prog="cgracc", description="architecture-agnostic CGRA compiler")
    ap.add_argument("--version", action="version", version=f"cgracc {__version__}")
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--target-path", action="append", default=[], metavar="DIR",
                        help="target 根目录，可重复；也可用环境变量 CGRA_TARGET_PATH")
    common.add_argument("--root", default=DEFAULT_ROOT,
                        help="（兼容）单个 target 根目录；等价于一次 --target-path")
    sub = ap.add_subparsers(dest="cmd", required=True)

    s = sub.add_parser("info", parents=[common], help="打印架构模型摘要")
    s.add_argument("--arch", required=True)
    s.set_defaults(func=cmd_info)

    s = sub.add_parser("conformance", parents=[common], help="跑接入验收用例（6 正向 + 4 负向）")
    s.add_argument("--arch", required=True)
    s.set_defaults(func=cmd_conformance)

    s = sub.add_parser("schedule", parents=[common], help="DFG -> Schedule")
    s.add_argument("--arch", required=True)
    s.add_argument("--dfg", required=True)
    s.add_argument("--scheduler", default="list", choices=sorted(SCHEDULERS))
    s.add_argument("-o", "--out", default="build/schedule.json")
    s.set_defaults(func=cmd_schedule)

    s = sub.add_parser("search", parents=[common], help="候选搜索：list/modulo × II，按代价选最优")
    s.add_argument("--arch", required=True)
    s.add_argument("--dfg", required=True)
    s.add_argument("--ii-window", type=int, default=4, help="modulo 候选枚举的 II 个数")
    s.add_argument("-o", "--out", default="build/best.json")
    s.set_defaults(func=cmd_search)

    s = sub.add_parser("check", parents=[common], help="合法性检查")
    s.add_argument("--arch", required=True)
    s.add_argument("--dfg", required=True)
    s.add_argument("--schedule", required=True)
    s.set_defaults(func=cmd_check)

    s = sub.add_parser("emit", parents=[common], help="Schedule -> 架构产物")
    s.add_argument("--arch", required=True)
    s.add_argument("--dfg", required=True)
    s.add_argument("--schedule", required=True)
    s.add_argument("-o", "--out")
    s.set_defaults(func=cmd_emit)

    s = sub.add_parser("static", parents=[common], help="M1：Python 源码可静态化判定")
    s.add_argument("--src", required=True, help="普通 Python 源文件")
    s.add_argument("--json", default="", help="可选：报告落盘")
    s.set_defaults(func=cmd_static)

    s = sub.add_parser("workload", parents=[common],
                       help="S0：workload 全局图（manifest/partition/描述符 反填 + 查询/校验）")
    s.add_argument("--spec", default="",
                   help="整链描述符 JSON（如 cgracc/workloads/lte_pdsch_chain.json）")
    s.add_argument("--manifest", default="", help="--emit-host 产出的 manifest.json")
    s.add_argument("--partition", default="", help="--auto --partition 产出的 partition.json")
    s.add_argument("--arch", default="", help="可选：配合 --target-path 做 SPAD 容量校验")
    s.add_argument("--name", default="", help="可选：覆盖 workload 名字")
    s.add_argument("--target", default="", help="可选：覆盖 target 名")
    s.add_argument("--json", default="", help="可选：规范化 workload 图落盘")
    s.add_argument("--plan", action="store_true",
                   help="S1：再做全程序内存/搬运规划（DDR 复用 + SPAD 分块 + 双缓冲预取，需 --arch）")
    s.add_argument("--plan-json", default="", help="可选：memplan 规划结果 JSON 落盘")
    s.add_argument("--emit-c", default="",
                   help="S1.4：把 MemPlan 生成为 C 头（DDR 分配表 + 块表 + 分块/双缓冲搬运驱动；需 --arch）")
    s.add_argument("--offload", action="store_true",
                   help="S2：代价驱动的 offload 划分 + Roofline（CPU vs CGRA 含启动/搬运开销；需 --arch）")
    s.add_argument("--offload-json", default="", help="可选：划分结果 JSON 落盘")
    s.add_argument("--no-prior", action="store_true",
                   help="S2：--offload 时不用 coverage ledger 先验估计缺 CPU 实测的算子")
    s.add_argument("--sched", action="store_true",
                   help="S3：任务图调度（多引擎并发/重叠 + 事件屏障；需 --arch；与 --offload 同用时按划分引擎调度）")
    s.add_argument("--sched-json", default="", help="可选：调度结果 JSON 落盘")
    s.add_argument("--emit-sched", default="",
                   help="S3：把 SchedPlan 生成为 C 头（步骤表 + 事件/依赖 + s3_run；需 --arch，"
                        "先 include --emit-c 的头）")
    s.add_argument("--no-async", action="store_true",
                   help="S3：--sched 时关闭全部异步能力（同步调度基准）")
    s.set_defaults(func=cmd_workload)

    s = sub.add_parser("compile", parents=[common], help="M2：普通 Python 函数 → DFG → 调度")
    s.add_argument("--src", required=True)
    s.add_argument("--function", required=True, dest="entry")
    s.add_argument("--arch", required=True)
    s.add_argument("--cases", default="", help="可选：测试向量，用于数值验证")
    s.add_argument("--limit", type=int, default=200)
    s.add_argument("-o", "--out", default="")
    s.set_defaults(func=cmd_compile)

    s = sub.add_parser("compile-c", parents=[common],
                       help="M2'：C 源码（clang IR）→ DFG → 调度")
    s.add_argument("--src", default="",
                   help="C 源文件；给了已存在的 --ll 时可省略")
    s.add_argument("--function", default="", dest="entry",
                   help="只编译这一个函数；配合 --auto 时可指定有测试向量的焦点内核")
    s.add_argument("--auto", action="store_true",
                   help="M7：扫描整个文件，自动划分主机/内核并产出多内核头文件")
    s.add_argument("-I", "--include", action="append", default=[], metavar="DIR",
                   help="额外头文件搜索目录（可重复），用于 include/ 分目录的工程")
    s.add_argument("--partition", default="",
                   help="整文件划分清单 JSON（内核/主机、阻塞特性、调用边）")
    s.add_argument("--emit-build", default="", dest="emit_build",
                   help="生成整文件混合编译的 partition.mk（可 include 进硬件构建）")
    s.add_argument("--emit-host", default="", dest="emit_host",
                   help="M9：生成主机调用桩与 kernels.h 到指定目录（CVA6 直接链接）")
    s.add_argument("--emit-name", default="kernels", help="多内核头文件的宏/符号前缀")
    s.add_argument("--arch", required=True)
    s.add_argument("--ll", default="", help="可选：直接使用已有的 .ll")
    s.add_argument("--split", type=int, default=0, help="每 N 层插一次 spad 中转（0 = 不切）")
    s.add_argument("--loop-struct", action="store_true", dest="loop_struct",
                   help="把可识别的归约循环卷回成 prologue/body/epilogue 三段"
                        "（携带值经 spad，body 走模调度 + 硬件循环）")
    s.add_argument("--spad-addressing", choices=["", "partition", "replicate"],
                   default="", help="覆盖模型的 spad 编址语义：replicate 允许"
                        "空间调度（配合每 tile 全量副本 + 地址压缩）")
    s.add_argument("--max-prog-words", type=int, default=0,
                   help="--auto 时单内核微码上限（words，0=不限）："
                        "超过则保留主机，用于小 RAM SoC")
    s.add_argument("--max-unroll", type=int, default=64,
                   help="循环展开轮数上限（默认 64）：调大可让参数上界循环下沉，"
                        "但会放大微码体积，配合 --max-prog-words 使用")
    s.add_argument("--outline", action="store_true",
                   help="--auto 时先做子内核提取：把函数内规则数据并行自环 "
                        "outline 成独立 sub_* 内核下沉，原函数留主机调用")
    s.add_argument("--outline-region", action="append", default=[],
                   metavar="FUNC:ENTRY:EXIT",
                   help="显式指定要提取的多块循环 region（可重复）；"
                        "不带它时 --outline 自动找单块自环")
    s.add_argument("--outline-bound", action="append", default=[],
                   metavar="PARAM=LO:HI",
                   help="预检/编译用的循环上界区间（可重复，如 %834=1:4）；"
                        "与真实编译同一套区间，保证预检判定一致")
    s.add_argument("--outline-inwords", action="append", default=[],
                   metavar="FUNC:%PARAM=N",
                   help="显式指定子内核输入参数字数（可重复，如 "
                        "sub_fft_one:%%0=16）；region 切分后动态下标无法在"
                        "布局前推断跨度时用它，避免输入区与标量区重叠")
    s.add_argument("--exclude", action="append", default=[], metavar="FUNC",
                   help="--auto 时强制保留主机的函数（可重复，也可逗号分隔）")
    s.add_argument("--replicas", type=int, default=1, help="复制 N 份独立副本（批量吞吐）")
    s.add_argument("--scheduler", default="list", choices=sorted(SCHEDULERS))
    s.add_argument("--route", action="store_true",
                   help="两阶段路由：粗映射 + 逐跳 mov + mesh 重调度")
    s.add_argument("--hw-loop", action="store_true", dest="hw_loop",
                   help="硬件循环：满足候选条件的自环只发射一轮微码，"
                        "由 imm[14]+loop_idx 让硬件平移地址（默认关）")
    s.add_argument("--emit", default="", help="输出可装 IMEM 的 C 头文件")
    s.add_argument("--cases", default="")
    s.add_argument("--shape", action="append", default=[],
                   metavar="[FUNC:]PARAM=N",
                   help="静态 shape 特化（可重复，如 h_dotn_q15:n=16 或 %%3=16）："
                        "把运行期循环上界固定为 N 并生成对应 kernel")
    s.add_argument("--limit", type=int, default=200)
    s.add_argument("-o", "--out", default="")
    s.set_defaults(func=cmd_compile_c)
    return ap


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    return args.func(args)
