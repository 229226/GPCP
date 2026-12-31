"""compile-c / --auto 整文件混合编译管线（从 cli.py 机械搬出）。

`cmd_compile_c`（M2'：单函数 C → DFG → 调度）、`_compile_c_auto`（M7：
整文件扫描划分主机/内核 + hostgen 桩产出），以及它们共用的定标驱动
`_lower_with_cases`、切段入口 `_split_runs` 与微码网格解析 `_parse_prog`。
本模块底部从 cli 取 `_roots`/`_critical_path`（延迟到定义之后，两种导入
顺序都无半初始化环）；cli 底部再反向 re-export 本模块符号保持兼容。
"""
from __future__ import annotations

from .archreg import load_arch
from .quant import (_quant, _dequant, _qof, _iter_case_inputs, _case_ranges,
                    _fill_case, _read_case_out, _profile_sites)


def _enable_spad_indirect(model) -> None:
    """把目标模型声明的 spad 间接寻址能力接到 lowering（C-CGRACC-IND@1）。

    `lower_function` 只从 `CGRA_SPAD_IND`/`CGRA_SPAD_WORDS` 取使能与地址容量，
    所以这里把 model.store['spad'].indirect 落成环境变量；调用方显式设置的
    `CGRA_SPAD_IND` 优先（用于强制回退选择链做 A/B）。
    """
    import os

    spad = model.store.get("spad")
    if spad is None:
        return
    if "CGRA_SPAD_IND" not in os.environ:
        if not spad.indirect:
            return
        os.environ["CGRA_SPAD_IND"] = "1"
    os.environ.setdefault("CGRA_SPAD_WORDS",
                          str(spad.banks * spad.words_per_bank))


def _parse_prog(text: str):
    """从 emitter 输出里取出 (每段拍数, 每段 16 列网格)；单段/多段通用。"""
    import re
    words = [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{1,16})u", text)]
    m = re.search(r"_seg_cycles\[\d+\]\s*=\s*\{([^}]*)\}", text)
    if m:
        cycles = [int(x) for x in re.findall(r"\d+", m.group(1))]
    else:
        cycles = [int(re.search(r"_PROG_CYCLES (\d+)", text).group(1))]
    npes = int(re.search(r"_PROG_PES (\d+)", text).group(1))
    grids, i = [], 0
    for c in cycles:
        grids.append([words[i + k * npes: i + (k + 1) * npes] for k in range(c)])
        i += c * npes
    return cycles, grids


HW_LOOP_WINDOW = 2048     # imm[10:0] 的单轮地址窗口（字，跨页后 2 页共 2048）


def _hwloop_over_limit(parts, model) -> str:
    """循环段按单轮口径校验容量：返回回退原因，空串表示可用。

    硬件循环的微码只放一轮，被 loop_idx 标记的地址由硬件加 loop_idx 再取模，
    所以带宽/拍数都要按单轮算，而不是乘上迭代数。
    """
    max_run = model.time.max_run_cycles
    for i, p in enumerate(parts):
        if p.dfg.trip_count <= 1:
            continue
        cyc = p.sched.per_run_cycles(1)
        if cyc > max_run:
            return "段 s%d 单轮 %d 拍超过上限 %d" % (i, cyc, max_run)
        hi = 0
        for n in p.nodes:
            imm = n.get("imm")
            if n["op"] in ("ld", "st") and isinstance(imm, int):
                hi = max(hi, imm + 1)
        if hi > HW_LOOP_WINDOW:
            return "段 s%d 单轮数据 %d 字超过 %d 字窗口" % (i, hi, HW_LOOP_WINDOW)
    return ""


def _lower_with_cases(src: str, entry: str, ll: str, data, limit: int,
                      cases_label: str = "", includes=(),
                      max_unroll: int = 64, hw_loop: bool = False):
    """M6：用测试向量统计输入区间定标，再用实测中间值区间二次定标。"""
    import math
    import os

    from .frontend.llvm import compile_c

    def _spad_indirect_on() -> bool:
        return os.environ.get("CGRA_SPAD_IND", "").strip().lower() in (
            "1", "true", "on", "yes")

    lang = compile_c(src, entry, ll, lenient=True, includes=includes,
                     max_unroll=max_unroll, hw_loop=hw_loop)  # 第 1 遍：只为拿区间
    notes = []
    if data is not None:
        ranges = _case_ranges(data, lang)
        if ranges:
            lang = compile_c(src, entry, ll, ranges=ranges, includes=includes,
                             max_unroll=max_unroll, hw_loop=hw_loop)
            notes.append("输入区间来自 %s（%d 个参数），按区间选择每值 Q"
                         % (cases_label, len(ranges)))
            hints = _profile_sites(lang, data, limit)       # 第二遍：profile 实测区间
            if hints and _spad_indirect_on():
                # Q0 节点（运行期整数下标/整数数组）的值恒为整数：把 profile 的
                # ±2% 余量向内整数化（ceil/floor），否则 [0,3] 会被扩成
                # [-0.06, 3.06]，动态下标守卫误判"越界"、把间接 LD 退回选择链。
                # 只在间接寻址启用时做，无间接能力的 target 保持逐位不变。
                q0_sites = {s for nid, s in lang.node_site.items()
                            if lang.node_q.get(nid) == 0}
                hints = {s: (math.ceil(lo - 1e-9), math.floor(hi + 1e-9))
                         if s in q0_sites else (lo, hi)
                         for s, (lo, hi) in hints.items()}
            if hints:
                lang = compile_c(src, entry, ll, ranges=ranges, hints=hints,
                                 includes=includes, max_unroll=max_unroll,
                                 hw_loop=hw_loop)
                notes.append("中间值区间由 %d 条向量的实测结果给出（%d 个语义节点），二次定标"
                             % (min(limit, len(data["cases"])), len(hints)))
    lang.notes.extend(notes)
    return lang


def _with_route_cap_tries(fn, name: str = ""):
    """link-only 模式下按 kernel 自动试路由区容量：小的给段间区留空间，
    大的能装下更多本地 spill。哪个成功用哪个（CGRA_LINK_ROUTE_CAP=auto）。

    ``CGRA_LINK_ROUTE_CAP_<KERNEL>`` 可给单个内核固定容量，不影响其它内核。
    """
    import os
    if os.environ.get("CGRA_ROUTE_LINK_ONLY") != "1":
        return fn()
    if name:
        override = os.environ.get("CGRA_LINK_ROUTE_CAP_" + name.upper(), "")
        if override:
            prev = os.environ.get("CGRA_LINK_ROUTE_CAP")
            try:
                os.environ["CGRA_LINK_ROUTE_CAP"] = override
                return fn()
            finally:
                if prev is None:
                    os.environ.pop("CGRA_LINK_ROUTE_CAP", None)
                else:
                    os.environ["CGRA_LINK_ROUTE_CAP"] = prev
    want = os.environ.get("CGRA_LINK_ROUTE_CAP", "")
    if want not in ("", "auto"):
        return fn()
    prev = os.environ.get("CGRA_LINK_ROUTE_CAP")
    last = None
    try:
        for cap in ("2", "4", "8", "16", "32", "64"):
            os.environ["CGRA_LINK_ROUTE_CAP"] = cap
            try:
                return fn()
            except RuntimeError as e:
                last = e
    finally:
        if prev is None:
            os.environ.pop("CGRA_LINK_ROUTE_CAP", None)
        else:
            os.environ["CGRA_LINK_ROUTE_CAP"] = prev
    raise last


def _branch_loop_ok(model) -> bool:
    """目标是否支持分支循环（jmp/jtgt 逐 tile PC，无共享 LOOP_CTRL）。

    CGRA_BRANCH_LOOP=1/0 可强制开/关（A/B 对比用）；否则看架构的 branch 能力。
    """
    import os

    env = os.environ.get("CGRA_BRANCH_LOOP", "")
    if env == "1":
        return True
    if env == "0":
        return False
    return bool(getattr(model, "branch", False))


def _loop_struct_parts(lang, model, name):
    """尝试把内核的归约循环卷回成若干段 Part。

    分支目标优先走通用规划（多链 / 不同 trip / 常数操作数 / Q 缩放，寄存器
    压力大时自动拆 phase）；FIR 固定 tap 形态先试；失败回退旧路径，不匹配或
    放不下返回 None（调用方回退原路径）。
    """
    from .frontend.loopstruct import (reroll_reduction, loop_parts, reroll_fir,
                                      reroll_chain_plans, to_branch_loop,
                                      _all_chains, reroll_multi)
    from .frontend.segments import Part
    sp = model.store.get("spad")
    if sp is None or not getattr(sp, "private", False):
        return None
    if not lang.outputs:
        return None                      # 只支持写回输出数组的形态
    used = set()
    for _k, _b in lang.inputs.items():
        used |= set(range(_b, _b + int(lang.input_words.get(_k, 0))))
    for _k, _b in lang.outputs.items():
        used |= set(range(_b, _b + int(lang.output_words.get(_k, 0))))
    used |= set(lang.consts) | set(lang.scalars.values()) | set(lang.scales)
    if getattr(lang, "scratch", None):
        used |= set(range(lang.scratch[0], lang.scratch[1]))
    free_slots = [a for a in range(sp.words_per_tile) if a not in used]
    if not free_slots:
        return None
    carry = free_slots[0]
    out_addr = min(lang.outputs.values())
    branch_ok = _branch_loop_ok(model)
    chains = _all_chains(lang.nodes)

    def _parts(plan):
        return [Part([], dfg, sched, "") for dfg, sched in loop_parts(plan, model)]

    if branch_ok:
        # FIR（多 tap + 步长，h 地址循环重复）：Q 归一化版本，trip>=2 才算真循环
        try:
            if len(free_slots) >= 2:
                fp = reroll_fir(lang.nodes, free_slots[0], free_slots[1], out_addr,
                                scales=lang.scales, out_q=lang.scales.get(out_addr, 0))
                if fp.trip >= 2:
                    parts = _parts(fp)
                    if len(parts) == 3:
                        return parts
        except Exception:
            pass
        # 通用链规划：任意 trip/多链/不变操作数/Q 缩放；寄存器放不下自动拆 phase
        try:
            cache: dict[int, list] = {}

            def _chk(plan):
                cache[id(plan)] = _parts(plan)
                return True

            plans = reroll_chain_plans(lang.nodes, free_slots, out_base=out_addr,
                                       scales=lang.scales, sched_parts=_chk)
            parts = []
            for p in plans:
                parts.extend(cache.get(id(p)) or _parts(p))
            if parts:
                return parts
        except Exception:
            pass
        # 回退：旧多链（同 trip）卷回
        if len(chains) >= 2:
            if carry + 6 >= sp.words_per_tile:
                return None
            try:
                plan = reroll_multi(lang.nodes, carry, carry + 2, out_addr)
                parts = _parts(plan)
                return parts if len(parts) == 3 else None
            except Exception:
                pass
    elif len(chains) >= 2:
        # 多链卷回只有分支循环形态（jump=True）：无分支能力的目标回退展开路径
        return None
    plan = reroll_reduction(lang.nodes, carry, out_addr)
    if branch_ok:
        if carry + 2 >= sp.words_per_tile:
            return None
        plan = to_branch_loop(plan, carry + 1, carry + 2)
    parts = _parts(plan)
    if len(parts) != 3:
        return None
    return parts


def _split_runs_one(nodes, model, route, scheduler, name, const_addrs=None,
                    trip_count: int = 1):
    """切片核（wl_tslice_*）切段时启用细粒度切分。

    单 PE 只有 16 寄存器、私有 tile 每 tile 128 字：3 列以上的切片核
    （如 wl_tslice_ldpc6x3，每 tile 36 字数据 + 常量）在默认切法下
    「跨段值 = 并行边数 × 每边中间值」会超过剩下的传递区容量，需要
    按拓扑位置切到 1/16..1/64 + 原始 ld 重发（CGRA_FINE_CUT=1）。
    其它内核沿用目标默认（fp32 才开），不改变既有内核的切段结果。
    """
    if name.startswith("wl_tslice_"):
        os_mod = __import__("os")
        prev = os_mod.environ.get("CGRA_FINE_CUT")
        os_mod.environ["CGRA_FINE_CUT"] = "1"
        try:
            return _split_runs_one_inner(nodes, model, route, scheduler, name,
                                         const_addrs, trip_count)
        finally:
            if prev is None:
                os_mod.environ.pop("CGRA_FINE_CUT", None)
            else:
                os_mod.environ["CGRA_FINE_CUT"] = prev
    return _split_runs_one_inner(nodes, model, route, scheduler, name,
                                 const_addrs, trip_count)


def _split_runs_one_inner(nodes, model, route, scheduler, name, const_addrs=None,
                    trip_count: int = 1):
    """切段 + 调度；寄存器压力过大时退回两阶段路由重试。

    共享常量会把多个独立的依赖分量并成一个大分量（私有寄存器要求整个分量
    落在同一颗 PE 上），不插跨 PE 中转就永远装不下——这是能力问题，不是
    QoR 偏好，所以默认路径失败后再试一次路由。
    """
    from .frontend.segments import split_into_runs
    if trip_count > 1:
        # 硬件循环整段就是一个循环体，切段/换映射轮次的重试路径对它无意义
        return split_into_runs(nodes, model, route=route, scheduler=scheduler,
                               name=name, const_addrs=const_addrs,
                               trip_count=trip_count), route
    try:
        return _with_route_cap_tries(lambda: split_into_runs(
            nodes, model, route=route, scheduler=scheduler,
            name=name, const_addrs=const_addrs), name=name), route
    except RuntimeError as e4:
        if name.startswith("wl_tslice_"):
            # 切片核固定单 PE 顺序调度，不允许退到跨 PE 路由（否则调度会
            # 把节点摊到别的 PE，发射器的 16 列广播就不再等价）。
            raise
        # 长串行链（如 wl_sqrt 的 48 次 Newton 迭代，深度 1245 拍）级联切段
        # 需要 >4 段，4 个段间传递区会被祖先段的值全部占死（区不安全）。
        # 改用 8 区重试：链式图每刀只有个位数的跨段值，8 区 × 小容量装得下。
        try:
            parts = split_into_runs(nodes, model, route=route, scheduler=scheduler,
                                    name=name, const_addrs=const_addrs,
                                    n_regions=8)
            print("  调度   4 区段间传递不足（%s），已改用 8 区切段" %
                  str(e4).split("；")[0][:60])
            return parts, route
        except RuntimeError:
            pass
        if route:
            raise
        parts = split_into_runs(nodes, model, route=True, scheduler=scheduler,
                                name=name, const_addrs=const_addrs)
        print("  调度   寄存器压力过大，已自动改用两阶段路由（粗映射 + 跨 PE 中转）")
        return parts, True


def _split_runs(nodes, model, route, scheduler, name, const_addrs=None,
                trip_count: int = 1):
    """切段 + 调度；逐内核 list/route 双路取总拍数更小者（零退化）。

    原默认路径（route=False 的 list 调度）成功时就固定用它，即便两阶段路由
    (route=True) 能靠跨 PE 并行调度出更短的跨度（实测 wl_fft_blk 62→45 拍）。
    这里在 list 路径**成功**后再试一次 route=True，仅当总拍数严格更小时采用，
    保证任何内核都不退化；route 只是通信层的等价变换，数值由 check 与逐值对账
    保证。硬件循环（trip_count>1）与已回退到 route 的情况不做双路。
    """
    if name.startswith("wl_tslice_"):
        # 切片核：单 PE 顺序调度 + 发射器广播到 16 个 tile；不做 list/route 双路。
        parts, used = _split_runs_one(nodes, model, False, "list", name,
                                      const_addrs, trip_count)
        return parts, used
    parts, used = _split_runs_one(nodes, model, route, scheduler, name,
                                  const_addrs, trip_count)
    if trip_count <= 1 and not used:
        cands = []
        try:
            p2, _u2 = _split_runs_one(nodes, model, True, scheduler, name,
                                      const_addrs, trip_count)
            cands.append((p2, True))
        except RuntimeError:
            pass
        # 候选：list 关键路径高度序（仅默认 list 调度时），与 list/route 同取 min。
        if scheduler == "list":
            try:
                p3, _u3 = _split_runs_one(nodes, model, False, "list_h", name,
                                          const_addrs, trip_count)
                cands.append((p3, False))
            except RuntimeError:
                pass
        if cands:
            bp, bu = min(cands, key=lambda t: sum(p.cycles for p in t[0]))
            if sum(p.cycles for p in bp) < sum(p.cycles for p in parts):
                return bp, bu
    return parts, used


def cmd_compile_c(args) -> int:
    """M2'：C 源码 → clang IR → DFG → 调度；装不下就自动切段（M5）。"""
    import json
    import math
    import os

    from .frontend.execute import execute
    from .frontend.llvm import compile_c
    from .frontend.split import node_depth, split_by_depth
    from .ir.dfg import DFG, Node

    if args.auto:
        return _compile_c_auto(args)

    if not args.entry:
        print("compile-c: 需要 --function，或用 --auto 扫描整个文件")
        return 1
    if not args.src and not (args.ll and os.path.isfile(args.ll)):
        print("compile-c: 需要 --src，或用 --ll 指定已存在的 .ll")
        return 1

    data = None
    if args.cases:
        with open(args.cases, encoding="utf-8") as f:
            data = json.load(f)

    hw_loop = bool(getattr(args, "hw_loop", False))

    def _prepare(lang):
        """--split / --replicas 的图改写；回退重编后要原样再来一次。"""
        if args.split > 0:
            before = node_depth(lang.nodes)
            lang.nodes = split_by_depth(lang.nodes, args.split)
            lang.notes.append("每 %d 层插 spad 中转（%d → %d 节点）"
                              % (args.split, len(before), len(lang.nodes)))
        if args.replicas > 1:
            from .frontend.route import replicate
            lang.nodes = replicate(lang.nodes, args.replicas)
            lang.notes.append("复制 %d 份（地址步进 512B，共 %d 节点）"
                              % (args.replicas, len(lang.nodes)))
        return lang

    def _lower(hw: bool):
        return _prepare(_lower_with_cases(
            args.src, args.entry, args.ll, data, args.limit, args.cases,
            includes=getattr(args, "include", []),
            max_unroll=getattr(args, "max_unroll", 64), hw_loop=hw))

    # 模型要先于 lowering 读出：spad 是否支持 imm[13] 间接寻址决定 index_ld 走
    # 单条间接 LD 还是展开选择链，必须在生成 DFG 之前生效。
    model, emitter = load_arch(args.arch, _roots(args))
    _enable_spad_indirect(model)

    lang = _lower(hw_loop)
    if data is not None:
        lang.notes.append("测试向量见 %s" % args.cases)

    # 硬件循环：整段即循环体，切段与容量都按单轮口径校验；不成立就整函数
    # 回退到展开路径——--hw-loop 只是使能开关，不是强制。
    parts = None
    used_route = False
    trip = int(getattr(lang, "trip_count", 1) or 1) if hw_loop else 1
    if trip > 1:
        cand, cand_route = None, False
        try:
            cand, cand_route = _split_runs(lang.nodes, model, args.route,
                                           args.scheduler, "%s_c" % args.entry,
                                           const_addrs=lang.consts,
                                           trip_count=trip)
            reason = _hwloop_over_limit(cand, model)
        except RuntimeError as e:
            reason = str(e).split("；")[0][:120]
        if reason:
            print(f"[hw-loop] {args.entry}: 单轮回退（{reason}）")
            hw_loop = False
            lang = _lower(False)
            trip = 1
        else:
            parts, used_route = cand, cand_route

    ops = {}
    for n in lang.nodes:
        ops[n["op"]] = ops.get(n["op"], 0) + 1
    print(f"compile-c: {args.entry}")
    print(f"  IR     clang -O1 → {len(lang.inputs)} 个数组参数、{len(lang.scalars)} 个标量")
    print(f"  DFG    {len(lang.nodes)} 节点  " + "  ".join("%s=%d" % kv for kv in sorted(ops.items())))
    qs = sorted(set(lang.scales.values()))
    if qs:
        print("  定标   Q%d…Q%d（%d 个地址，按区间自动选择）"
              % (qs[0], qs[-1], len(lang.scales)))
    for note in lang.notes:
        print(f"  约定   {note}")

    if parts is None:
        try:
            parts, used_route = _split_runs(lang.nodes, model, args.route,
                                            args.scheduler, "%s_c" % args.entry,
                                            const_addrs=lang.consts,
                                            trip_count=trip)
        except RuntimeError as e:
            print(f"  调度   失败：{e}")
            print("  诊断   按深度切段后仍有段装不下：关键路径或段内串行依赖超过单次 run 上限")
            return 2

    all_nodes = [n for p in parts for n in p.nodes]
    combined = DFG(name="%s_all" % args.entry,
                   nodes=tuple(Node(id=n["id"], op=n["op"], inputs=tuple(n["inputs"]),
                                    imm=n.get("imm")) for n in all_nodes))
    cp = _critical_path(combined)
    cyc = [p.cycles for p in parts]
    if len(parts) == 1:
        print(f"  调度   {cyc[0]} 拍（上限 {model.time.max_run_cycles}，"
              f"关键路径 {cp} 拍 → 平均并行度 {len(all_nodes) / max(cp, 1):.1f}）"
              f"  调度器 {'mesh+route' if used_route else args.scheduler}")
    else:
        print(f"  分段   {len(parts)} 段 {cyc} 拍，共 {sum(cyc)} 拍"
              f"（单段上限 {model.time.max_run_cycles}，关键路径 {cp} 拍）")
        for i, p in enumerate(parts):
            print(f"    s{i}  {p.cycles} 拍，{len(p.dfg.nodes)} 节点  {p.note}")

    base_out = ""
    if args.out:
        import os
        os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump({"name": "%s_c" % args.entry, "nodes": all_nodes}, f, indent=1)
        print(f"  DFG -> {args.out}")
        base_out = args.out[:-5] if args.out.endswith(".json") else args.out
        if len(parts) == 1:
            sp = base_out + ".sched.json"
            parts[0].sched.save(sp)
            print(f"  调度 -> {sp}")
        else:
            for i, p in enumerate(parts):
                p.sched.save("%s.run%d.sched.json" % (base_out, i))
            print(f"  调度 -> {base_out}.run*.sched.json")

    if args.emit:
        from .frontend.regalloc import allocate
        prepared = []
        for p in parts:
            dst = allocate(p.dfg, p.sched, model)
            nodes = tuple(Node(id=n.id, op=n.op, inputs=n.inputs, imm=n.imm,
                               dst=dst.get(n.id), space=n.space,
                               loop_idx=n.loop_idx) for n in p.dfg.nodes)
            prepared.append(DFG(name=p.dfg.name, nodes=nodes,
                                trip_count=p.dfg.trip_count))
        if len(prepared) == 1:
            text = emitter.emit(parts[0].sched, prepared[0], model)
        else:
            text = emitter.emit_segments(
                [(prepared[i], parts[i].sched) for i in range(len(parts))],
                model, name="%s_c" % args.entry)
        import os as _os
        _os.makedirs(_os.path.dirname(args.emit) or ".", exist_ok=True)
        with open(args.emit, "w", encoding="utf-8") as f:
            f.write(text)
        print(f"  微码   -> {args.emit}")

        if args.cases and trip > 1:
            # 循环微码只含一轮，IMEM 模拟器（imemsim）不做 loop_idx 平移，跳过以免给出假 EVM
            print(f"[hw-loop] {args.entry}: IMEM 闭环跳过（硬件循环需 RTL/参考模型执行）")
        elif args.cases:                   # 闭环：直接在 IMEM 指令流上执行一遍
            from .frontend.imemsim import run_prog
            segs, grids = _parse_prog(text)
            keys = list(lang.inputs)
            out_keys = list(lang.outputs)
            saddr0 = list(lang.scalars.values())[0] if lang.scalars else -1
            num = den = 0.0
            for case in data["cases"][:args.limit]:
                spad = {a: _quant(v, _qof(lang, a)) for a, v in lang.consts.items()}
                exp = _fill_case(lang, keys, saddr0, data, case, spad)
                for g in grids:
                    run_prog(g, spad)
                est = _read_case_out(lang, out_keys, case, spad)
                num += sum(abs(a - b) ** 2 for a, b in zip(est, exp))
                den += sum(abs(b) ** 2 for b in exp)
            evm = math.sqrt(num / max(den, 1e-30)) * 100
            n = min(args.limit, len(data["cases"]))
            tag = ("%d 段 " % len(segs)) if len(segs) > 1 else ""
            print(f"  IMEM   {tag}模拟 {n} 条，EVM {evm:.3f}%")

    if data is not None:
        # 间接 ld/st 的判别形状：带 indirect 键，或无立即数地址（切段会丢键）
        has_ind = any(n.get("indirect") or
                      (n["op"] in ("ld", "st") and "imm" not in n and n["inputs"])
                      for p in parts for n in p.nodes)
        if has_ind:
            # DFG 解释器（execute）不支持 imm[13] 间接寻址，硬跑会读出 0 并
            # 打印假的 EVM；数值以 --emit 时的 IMEM 闭环（imemsim）为准。
            print("  数值   DFG 解释器不支持间接寻址（imm[13]），"
                  "数值校验见 IMEM 闭环/RTL")
        else:
            keys = list(lang.inputs)
            out_keys = list(lang.outputs)
            saddr = list(lang.scalars.values())[0] if lang.scalars else -1
            num = den = 0.0
            for case in data["cases"][:args.limit]:
                spad = {a: _quant(v, _qof(lang, a)) for a, v in lang.consts.items()}
                exp = _fill_case(lang, keys, saddr, data, case, spad)
                for p in parts:                 # 段按顺序执行（spad 跨段保持）
                    execute(p.nodes, spad)
                est = _read_case_out(lang, out_keys, case, spad)
                num += sum(abs(a - b) ** 2 for a, b in zip(est, exp))
                den += sum(abs(b) ** 2 for b in exp)
            evm = math.sqrt(num / max(den, 1e-30)) * 100
            print(f"  数值   {min(args.limit, len(data['cases']))} 条，EVM {evm:.3f}%")
    return 0


def _parse_region(spec: str) -> tuple[str, str, str]:
    """解析 --outline-region FUNC:ENTRY:EXIT（显式子内核提取配置）。"""
    parts = spec.split(":")
    if len(parts) != 3:
        raise SystemExit("--outline-region 需要 FUNC:ENTRY:EXIT 格式: %s" % spec)
    return parts[0], parts[1], parts[2]


def _parse_bound(spec: str) -> tuple[str, tuple[float, float]]:
    """解析 --outline-bound [FUNC:]%PARAM=LO:HI → ("PARAM", (lo, hi))。

    可选的 FUNC: 前缀表示该区间只作用于指定函数（各函数同序号参数含义
    不同，全局区间会串味——如 map 的 %1=nbits 与 slice 的 %1=qm）。
    """
    lhs, _, rhs = spec.partition("=")
    lo_s, _, hi_s = rhs.partition(":")
    return lhs.strip().lstrip("%"), (float(lo_s), float(hi_s))


def _split_func_bound(spec: str) -> tuple[str | None, str]:
    """从 [FUNC:]%P=LO:HI 中拆出 (函数名|None, %P=LO:HI)。"""
    if ":" not in spec.split("=", 1)[0]:
        return None, spec
    fn, _, rest = spec.partition(":")
    return fn.strip(), rest


def _c_functions(src_path: str) -> dict[str, list[str]]:
    """粗解析 C 源里的函数参数名（只用于 --shape 名字→序号映射）。"""
    import re
    from pathlib import Path
    try:
        text = Path(src_path).read_text(encoding="utf-8", errors="replace")
    except OSError:
        return {}
    out: dict[str, list[str]] = {}
    for m in re.finditer(r"\b([A-Za-z_]\w*)\s*\(([^;{}]*)\)\s*\{", text):
        name, params = m.group(1), m.group(2).strip()
        if name in ("if", "for", "while", "switch", "return", "sizeof"):
            continue
        if not params or params == "void":
            out[name] = []
            continue
        out[name] = [p.strip() for p in params.split(",")]
    return out


def _c_param_index(params: list[str], token: str) -> int | None:
    """参数 token（名或 %序号）→ 0-based 参数序号。"""
    import re
    t = token.strip()
    if t.startswith("%"):
        t = t[1:]
    if t.isdigit():
        return int(t)
    for i, p in enumerate(params):
        m = re.search(r"([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*$", p)
        if m and m.group(1) == t:
            return i
    return None


def _parse_shape_specs(specs, src_path: str):
    """--shape [FUNC:]PARAM=N → {func: {%param: (N,N)}}。"""
    funcs = _c_functions(src_path)
    out: dict[str, dict[str, tuple[float, float]]] = {}
    for spec in specs or []:
        lhs, _, rhs = spec.partition("=")
        if not rhs:
            raise SystemExit("--shape 需要 [FUNC:]PARAM=N 格式：%s" % spec)
        fn = None
        tok = lhs.strip()
        if ":" in tok:
            fn, _, tok = tok.partition(":")
            fn = fn.strip()
        try:
            val = float(rhs)
        except ValueError:
            raise SystemExit("--shape 的 N 必须是数字：%s" % spec)
        names = [fn] if fn else list(funcs)
        for f in names:
            params = funcs.get(f)
            if params is None:
                continue
            idx = _c_param_index(params, tok)
            if idx is None:
                continue
            out.setdefault(f, {})["%" + str(idx)] = (val, val)
    return out


def _failure_note(e: RuntimeError) -> "tuple[str, str]":
    """按异常类型归类内核编译失败（C-CLIC@1）。

    返回 `(failures 记录文案, 打印说明)`：`ResourceInfeasible` 表示细化后仍资源
    不可行、`SearchBudgetExceeded` 表示搜索预算耗尽，两者都判主机；其它
    `RuntimeError` 保持原有的“调度失败”语义。
    """
    from .sched.base import ResourceInfeasible, SearchBudgetExceeded

    detail = str(e).split("；")[0][:120]
    if isinstance(e, ResourceInfeasible):
        return ("资源不足，已尝试细化仍不可行：%s" % detail,
                "保留主机（资源不足）：%s" % detail)
    if isinstance(e, SearchBudgetExceeded):
        return ("资源不足，已尝试细化仍不可行：%s" % detail,
                "保留主机（搜索预算耗尽）：%s" % detail)
    return str(e), "调度失败：%s" % e


def _compile_c_auto(args) -> int:
    """M7：扫描整个 C 文件，自动划分主机/内核并产出多内核头文件。

    没有任何标注：能完整降低成 DFG 的函数是内核，含 call/未展开循环/不支持
    类型的函数判为主机（失败原因就是证据），并列出「主机 → 内核」的调用边。
    """
    import json
    import math
    import os

    from .frontend.llvm import _sig_return, compile_c_scan
    from .ir.dfg import DFG, Node

    includes = list(getattr(args, "include", []) or [])
    hw_loop = bool(getattr(args, "hw_loop", False))
    if not args.src and not (args.ll and os.path.isfile(args.ll)):
        print("compile-c --auto: 需要 --src，或用 --ll 指定已存在的 .ll")
        return 1
    data = None
    if args.cases:
        with open(args.cases, encoding="utf-8") as f:
            data = json.load(f)

    # --outline-bound 支持 [FUNC:]%P=LO:HI：带函数名的只作用于该函数，
    # 无前缀的是全局区间（保持原有语义，供 outline 子内核预检用）。
    all_bounds = getattr(args, "outline_bound", []) or []
    global_bounds = {("%" + k): v for k, v in
                     (_parse_bound(x) for x in all_bounds
                      if _split_func_bound(x)[0] is None)}
    func_ranges: dict[str, dict[str, tuple[float, float]]] = {}
    for spec_ in all_bounds:
        fn_, body_ = _split_func_bound(spec_)
        if fn_ is not None:
            k_, v_ = _parse_bound(body_)
            func_ranges.setdefault(fn_, {})["%" + k_] = v_
    # --shape：静态 shape 特化，映射为对应参数的 (N,N) 区间。
    for fn_, kv_ in _parse_shape_specs(getattr(args, "shape", []) or [],
                                       args.src).items():
        func_ranges.setdefault(fn_, {}).update(kv_)
    func_inwords: dict[str, dict[str, int]] = {}
    for spec_ in getattr(args, "outline_inwords", []) or []:
        fn_, body_ = _split_func_bound(spec_)
        if fn_ is None or "=" not in body_:
            raise SystemExit("--outline-inwords 需要 FUNC:%PARAM=N 格式：%s" % spec_)
        p_, n_ = body_.split("=", 1)
        if not p_.startswith("%"):
            p_ = "%" + p_
        try:
            func_inwords.setdefault(fn_, {})[p_] = int(n_, 0)
        except ValueError:
            raise SystemExit("--outline-inwords 字数不是整数：%s" % spec_)
    # 扫描/补充 lowering 之前先按目标模型打开 spad 间接寻址（见 cmd_compile_c）
    _m0 = load_arch(args.arch, _roots(args))[0]
    _enable_spad_indirect(_m0)
    os.environ["CGRA_HAS_DIV"] = "1" if "div" in _m0.compute.ops else "0"
    os.environ["CGRA_HAS_MINMAX"] = (
        "1" if ("min" in _m0.compute.ops and "max" in _m0.compute.ops) else "0")
    os.environ["CGRA_HAS_ISA_V2"] = (
        "1" if all(o in _m0.compute.ops for o in
                   ("abs", "shlv", "shrv", "clz", "popc", "bswap")) else "0")
    os.environ["CGRA_FP32_LOWER"] = (
        "1" if str(getattr(_m0, "datapath", "int")) == "float32" else "0")
    os.environ["CGRA_FINE_CUT"] = (
        "1" if str(getattr(_m0, "datapath", "int")) == "float32" else "0")
    kernels, hosts, meta = compile_c_scan(
        args.src, args.ll, includes,
        max_unroll=getattr(args, "max_unroll", 64),
        outline=getattr(args, "outline", False),
        outline_regions=[_parse_region(x) for x in
                         getattr(args, "outline_region", []) or []],
        outline_ranges=(global_bounds or None),
        func_ranges=func_ranges or None,
        func_inwords=func_inwords or None,
        hw_loop=hw_loop)
    focus = args.entry or (data or {}).get("kernel", "")

    # 有些函数不该下沉：参数域超出默认 ±1、或内部算法依赖宽动态范围
    # （例如 wlbench 的 wl_exp：没有区间会按 [-1,1] 特化，给了区间又撞
    # 16 位乘法上限）。这类函数由调用方显式排除，保留主机实现。
    excluded = set()
    for item in getattr(args, "exclude", []) or []:
        excluded |= {x.strip() for x in item.split(",") if x.strip()}

    # 有测试向量的函数一定要试一次：动态下标的取值范围只能从向量里得到，
    # 扫描阶段（没有区间）会把它判成主机，这里有向量就能下沉。
    pre = {}
    pre_msg = ""
    if data is not None and focus and focus not in [k[0] for k in kernels]:
        try:
            pre[focus] = _lower_with_cases(args.src, focus, args.ll, data, args.limit,
                                           args.cases, includes=includes,
                                           max_unroll=getattr(args, "max_unroll", 64),
                                           hw_loop=hw_loop)
            kernels.append((focus, pre[focus]))
            hosts = [h for h in hosts if h[0] != focus]
            pre_msg = f"  补充   内核 {focus}()：含运行期标量，按测试向量的取值区间编译"
        except RuntimeError as e:
            pre_msg = f"  补充   内核 {focus}() 仍无法编译：{e}"

    print(f"compile-c --auto: {args.src or args.ll}")
    if pre_msg:
        print(pre_msg)
    report = meta.get("__outline_report__", {})
    if report:
        kept = [n for n, v in report.items() if v[0] == "kernel"]
        print(f"  提取   子内核候选 {len(report)} 个，预检通过 {len(kept)} 个")
        for n, (st, why, mt) in sorted(report.items()):
            if st == "kernel":
                dens = mt.get("density", 0.0)
                mark = "✓ 下沉" if dens >= 0.5 else "△ 沉但访存密集"
                tail = (f"（算术密度 {dens:.2f}，{mt.get('nodes')} 节点，"
                        f"{mt.get('stores')} 个写地址）")
            else:
                mark, tail = "✗ 回滚", f"：{why}"
            print(f"    {mark} {n}{tail}")
    print(f"  扫描   内核 {len(kernels)} 个，主机函数 {len(hosts)} 个")
    for name, reason, calls in hosts:
        tail = ("（调用 %s）" % "、".join(calls)) if calls else ""
        print(f"    主机 {name + '()':<20} {reason}{tail}")

    def eligible(lang) -> tuple[bool, str]:
        """能否生成本次构建可直接链接的主机桩。"""
        if "%struct." in lang.sig:
            # 纯 i32 结构体整块搬运；混合字段按 (字偏移, 字节偏移) 逐字段搬运
            from .frontend.llvm import _params
            fname = lang.sig.split("@", 1)[1].split("(", 1)[0]
            keys = (set(getattr(lang, "struct_params", {}))
                    | set(getattr(lang, "struct_fields", {})))
            bad = [pi for ptype, pi in _params(lang.sig, fname)
                   if ptype.startswith("%struct.") and ("%" + str(pi)) not in keys]
            if bad:
                return False, "结构体参数含不支持的字段，主机搬运暂不支持"
        if _sig_return(lang.sig) not in ("void", "double", "float", "i32"):
            return False, "返回值类型暂不支持（%s）" % _sig_return(lang.sig)
        if not lang.nodes:
            return False, "没有可执行节点（常量/空函数）"
        return True, ""

    model, emitter = load_arch(args.arch, _roots(args))
    mode = getattr(args, "spad_addressing", "") or ""
    if mode:
        # Space 是 frozen dataclass：重建 store，而不是就地改字段
        from dataclasses import replace as _dc_replace
        model = _dc_replace(model, store={
            k: _dc_replace(v, addressing=mode) for k, v in model.store.items()})
    focus = focus or (kernels[0][0] if kernels else "")
    built = []
    failures: dict[str, str] = {}
    for name, lang in kernels:
        if name in excluded:
            failures[name] = "--exclude：按调用方要求保留主机"
            print(f"    内核 {name + '()':<20} 保留主机：--exclude")
            continue
        if name in pre:
            lang = pre[name]
        elif data is not None and name == focus:     # 只有有向量的那个走 M6
            lang = _lower_with_cases(args.src, name, args.ll, data, args.limit,
                                     args.cases, includes=includes,
                                     max_unroll=getattr(args, "max_unroll", 64),
                                     hw_loop=hw_loop)
        ok, why = eligible(lang)
        if not ok:
            print(f"    内核 {name + '()':<20} 保留主机：{why}")
            continue
        if mode == "replicate":
            from .frontend.compact import compact_spad
            try:
                compact_spad(lang, next(iter(model.store.values())))
            except RuntimeError as e:
                failures[name] = str(e)
                print(f"    内核 {name + '()':<20} 保留主机：{e}")
                continue
        trip = int(getattr(lang, "trip_count", 1) or 1) if hw_loop else 1
        parts = None
        if getattr(args, "loop_struct", False):
            try:
                lp = _loop_struct_parts(lang, model, name)
            except Exception as e:                       # 形态不匹配就回退
                lp = None
                print(f"  [loop-struct] {name}: {e}")
            if lp is not None:
                parts = lp
                _trips = [p.dfg.trip_count for p in lp
                          if getattr(p.dfg, "jump", False)]
                _phases = max(len(lp) // 3, 1)
                print(f"  循环   {name + '()':<20} 卷回为 prologue/body/epilogue"
                      f"（{_phases} 个 phase，trip={'+'.join(str(t) for t in _trips) or '1'}）")
        if parts is None and trip > 1:
            try:
                cand, _used0 = _split_runs(lang.nodes, model, args.route,
                                           args.scheduler, "%s_c" % name,
                                           const_addrs=lang.consts,
                                           trip_count=trip)
                reason = _hwloop_over_limit(cand, model)
            except RuntimeError as e:
                reason = str(e).split("；")[0][:120]
            if reason:
                # 整函数回退：该内核按展开路径重编（--hw-loop 只是使能）
                print(f"[hw-loop] {name}: 单轮回退（{reason}）")
                trip = 1
                try:
                    lang = _lower_with_cases(
                        args.src, name, args.ll,
                        data if name == focus else None, args.limit,
                        args.cases, includes=includes,
                        max_unroll=getattr(args, "max_unroll", 64),
                        hw_loop=False)
                except (RuntimeError, ValueError) as e:
                    failures[name] = str(e)
                    print(f"    内核 {name + '()':<20} 调度失败：{e}")
                    continue
            else:
                parts = cand
        if parts is None:
            try:
                parts, _used = _split_runs(lang.nodes, model, args.route,
                                           args.scheduler, "%s_c" % name,
                                           const_addrs=lang.consts,
                                           trip_count=trip)
            except (RuntimeError, ValueError) as e:
                failures[name], note = _failure_note(e)
                print(f"    内核 {name + '()':<20} {note}")
                continue

        cyc = [p.cycles for p in parts]
        prog_words = sum(cyc) * model.compute.units
        cap = getattr(args, "max_prog_words", 0)
        if cap and prog_words > cap:
            reason = ("微码 %d 字超过 --max-prog-words %d"
                      "（%d 段共 %d 拍 × %d PE）"
                      % (prog_words, cap, len(parts), sum(cyc),
                         model.compute.units))
            failures[name] = reason
            print(f"    内核 {name + '()':<20} 保留主机：{reason}")
            continue

        qs = sorted(set(lang.scales.values()))
        qtxt = ("Q%d…Q%d" % (qs[0], qs[-1])) if qs else "无存储"
        abi = "输入 %d 字 @%d，输出 %d 字 @%d，标量 %d" % (
            sum(lang.input_words.values()),
            min(lang.inputs.values()) if lang.inputs else 0,
            sum(lang.output_words.values()),
            min(lang.outputs.values()) if lang.outputs else 0,
            len(lang.scalars))
        print(f"  内核 {name + '()':<20} {len(lang.nodes):>4} 节点  "
              f"{sum(cyc):>4} 拍  微码 {prog_words:>5} 字"
              + (f"（{len(parts)} 段 {cyc}）" if len(parts) > 1 else "")
              + f"  {qtxt}  {abi}")
        built.append({"name": name, "lang": lang, "parts": parts})

    if args.out:
        os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump({
                "src": args.src,
                "kernels": [{"name": b["name"],
                             "nodes": [n for p in b["parts"] for n in p.nodes],
                             "segments": [p.cycles for p in b["parts"]]}
                            for b in built],
                "hosts": [{"name": n, "reason": r, "calls": c} for n, r, c in hosts],
            }, f, indent=1)
        print(f"  DFG    -> {args.out}")

    if getattr(args, "partition", ""):
        os.makedirs(os.path.dirname(args.partition) or ".", exist_ok=True)
        by_name = {b["name"]: b for b in built}
        functions = []
        for name, lang in kernels:
            info = meta.get(name, {})
            b = by_name.get(name)
            ok, why = eligible(lang)
            functions.append({
                "name": name,
                # 调度失败 / 微码超预算的内核没有桩，原函数保留在主机
                "kind": "kernel" if b is not None else "host",
                "linkage": info.get("linkage"),
                "return": info.get("return"),
                "nodes": len(lang.nodes),
                "segments": [p.cycles for p in b["parts"]] if b else [],
                "stub": b is not None,
                "reason": why or failures.get(name, ""),
                "features": sorted(info.get("features", [])),
            })
        for name, reason, calls in hosts:
            info = meta.get(name, {})
            functions.append({
                "name": name,
                "kind": "host",
                "reason": reason,
                "blockers": info.get("blockers", []),
                "features": sorted(info.get("features", [])),
                "calls": calls,
            })
        functions.sort(key=lambda f: (f["kind"], f["name"]))
        payload = {
            "schema": 1,
            "src": os.path.abspath(args.src),
            "target": args.arch,
            "summary": {
                "functions": len(functions),
                "kernels": sum(1 for f in functions if f["kind"] == "kernel"),
                "hosts": sum(1 for f in functions if f["kind"] == "host"),
                "stubs": sum(1 for f in functions if f.get("stub")),
            },
            "functions": functions,
        }
        with open(args.partition, "w", encoding="utf-8") as f:
            json.dump(payload, f, indent=1, ensure_ascii=False)
        print(f"  划分   -> {args.partition}")

    emit_host = args.emit_host or (getattr(args, "emit_build", "") if built else "")

    if getattr(args, "emit_build", ""):
        from .buildgen import render as render_build_mk

        bdir = args.emit_build
        os.makedirs(bdir, exist_ok=True)
        incs = [os.path.dirname(os.path.abspath(args.src)), *includes,
                emit_host or bdir]
        # outline 提取的 sub_* 内核在 C 源码里没有函数定义，目标文件中无符号
        # 可弱化；它们对原函数的调用是未定义引用，链接时自动绑到桩。故不列入
        # weak（否则 objcopy --globalize-symbol 会因符号不存在而失败）。
        weak_kernels = ([b["name"] for b in built
                         if not b["name"].startswith("sub_")]
                        if getattr(args, "outline", False)
                        else [b["name"] for b in built])
        mk = render_build_mk(args.src, weak_kernels, incs,
                             emit_host or bdir)
        with open(os.path.join(bdir, "partition.mk"), "w", encoding="utf-8") as f:
            f.write(mk)
        print(f"  构建   -> {os.path.join(bdir, 'partition.mk')}")

    if not built:
        print("  结论   没有可替换内核；整文件保留在主机执行")
        return 0

    if args.emit or emit_host:
        from .frontend.regalloc import allocate
        for b in built:
            prepared = []
            for p in b["parts"]:
                dst = allocate(p.dfg, p.sched, model)
                prepared.append(DFG(
                    name=p.dfg.name,
                    nodes=tuple(Node(id=n.id, op=n.op, inputs=n.inputs, imm=n.imm,
                                     dst=dst.get(n.id), space=n.space,
                                     indirect=n.indirect, loop_idx=n.loop_idx)
                                for n in p.dfg.nodes),
                    trip_count=p.dfg.trip_count, jump=p.dfg.jump))
            b["prepared"] = prepared

    if emit_host:
        from . import hostgen
        from . import tiled_big

        hdir = emit_host
        os.makedirs(hdir, exist_ok=True)
        text = emitter.emit_multi(
            [{"name": b["name"], "lang": b["lang"],
              "parts": [(b["prepared"][i], b["parts"][i].sched)
                        for i in range(len(b["parts"]))]}
             for b in built],
            model, name="kernels")
        # tiled LDPC 大层：常量池重定位 + 微码链 jmp 补丁。
        # 仅在 CGRACC_TILED_BIG_CHAIN=1 的 tiled emit 下生效。
        text = tiled_big.patch_kernels_h(text, built, chain=True)
        text = _add_bcast_prog_arrays(text)
        text = tiled_big.add_chain_prog_array(text, built)
        text = tiled_big.add_extra_chain_arrays(text, built)
        with open(os.path.join(hdir, "kernels.h"), "w", encoding="utf-8") as f:
            f.write(text)
        spad = model.store.get("spad") or next(iter(model.store.values()), None)
        spad_words = (spad.banks * spad.words_per_bank) if spad else 2048
        stubs = hostgen.render(
            [{"name": b["name"], "lang": b["lang"], "parts": b["parts"]} for b in built],
            spad_words=spad_words,
            float32=(getattr(model, "datapath", "int") == "float32"),
            spad_tiles=(spad.tiles if spad else 1),
            spad_words_per_tile=(spad.words_per_tile if spad and spad.private else 0))
        with open(os.path.join(hdir, "host_stubs.c"), "w", encoding="utf-8") as f:
            f.write(stubs)
        with open(os.path.join(hdir, hostgen.RUNTIME_HEADER), "w", encoding="utf-8") as f:
            f.write(hostgen.runtime_header())
        with open(os.path.join(hdir, "manifest.json"), "w", encoding="utf-8") as f:
            json.dump([{"name": b["name"], "sig": b["lang"].sig,
                        "segments": [p.cycles for p in b["parts"]],
                        "inputs": b["lang"].inputs, "input_words": b["lang"].input_words,
                        "outputs": b["lang"].outputs, "output_words": b["lang"].output_words,
                        "scalars": b["lang"].scalars} for b in built], f, indent=1)
        print(f"  主机桩 -> {hdir}/host_stubs.c（{len(built)} 个内核，同名同签名）")
        print(f"  微码   -> {hdir}/kernels.h")

    if args.emit:
        import os

        name = args.emit_name or os.path.splitext(os.path.basename(args.emit))[0]
        text = emitter.emit_multi(
            [{"name": b["name"], "lang": b["lang"],
              "parts": [(b["prepared"][i], b["parts"][i].sched)
                        for i in range(len(b["parts"]))]}
             for b in built],
            model, name=name)
        os.makedirs(os.path.dirname(args.emit) or ".", exist_ok=True)
        with open(args.emit, "w", encoding="utf-8") as f:
            f.write(text)
        print(f"  微码   -> {args.emit}（{len(built)} 个内核共用一个头文件）")

        # 有测试向量的内核做一次 IMEM 闭环（单独成头，便于解析每段网格）
        fk = next((b for b in built if b["name"] == focus), None)
        if (data is not None and fk is not None
                and int(getattr(fk["lang"], "trip_count", 1) or 1) > 1):
            # 循环微码只含一轮，imemsim 不做 loop_idx 平移，跳过以免给出假 EVM
            print(f"[hw-loop] {focus}: IMEM 闭环跳过（硬件循环需 RTL/参考模型执行）")
        elif data is not None and fk is not None:
            from .frontend.imemsim import run_prog
            plist = [(fk["prepared"][i], fk["parts"][i].sched)
                     for i in range(len(fk["parts"]))]
            if len(plist) == 1:
                one = emitter.emit(plist[0][1], plist[0][0], model)
            else:
                one = emitter.emit_segments(plist, model, name="%s_c" % focus)
            segs, grids = _parse_prog(one)
            lang = fk["lang"]
            keys = list(lang.inputs)
            out_keys = list(lang.outputs)
            saddr0 = list(lang.scalars.values())[0] if lang.scalars else -1
            num = den = 0.0
            for case in data["cases"][:args.limit]:
                spad = {a: _quant(v, _qof(lang, a)) for a, v in lang.consts.items()}
                exp = _fill_case(lang, keys, saddr0, data, case, spad)
                for g in grids:
                    run_prog(g, spad)
                est = _read_case_out(lang, out_keys, case, spad)
                num += sum(abs(a - b) ** 2 for a, b in zip(est, exp))
                den += sum(abs(b) ** 2 for b in exp)
            evm = math.sqrt(num / max(den, 1e-30)) * 100
            tag = (f"{len(segs)} 段 ") if len(segs) > 1 else ""
            print(f"  IMEM   {focus}：{tag}模拟 {min(args.limit, len(data['cases']))} 条，"
                  f"EVM {evm:.3f}%")
    return 0


# cli 的辅助在 cli 模块底部才需要（本模块函数体运行时才解析全局名），
# 放在文件末尾保证 cli ↔ clic 双向导入都安全。
from .cli import _critical_path, _roots
def _add_bcast_prog_arrays(text: str) -> str:
    """给 `wl_tslice_*` 的 16-tile 完全相同的微码补一份紧凑数组。

    原始 `*_prog` 是 [row][tile] 布局（每行 16 个重复槽）；IMEM 广播装载
    只需要每行一份，`*_prog_b` 就是取每行 tile0 的紧凑数组，主机侧可直接
    用 DMA 一行一个 beat 广播写 16 个 tile。
    """
    import re
    extra = []
    pat = re.compile(
        r"static const uint64_t (\w+_prog)\[(\d+)\][^{]*\{(.*?)\};", re.S)
    for m in pat.finditer(text):
        name, n, body = m.group(1), int(m.group(2)), m.group(3)
        if "wl_tslice" not in name or n % 16 != 0:
            continue
        vals = re.findall(r"0x[0-9a-fA-F]+u", body)
        if len(vals) != n:
            continue
        rows = n // 16
        compact = vals[0::16]
        lines = []
        for i in range(0, rows, 16):
            lines.append(",".join(compact[i:i + 16]))
        extra.append(
            "static const uint64_t %s_b[%d]\n"
            "    __attribute__((aligned(8))) = {\n%s\n};\n" %
            (name, rows, ",\n".join(lines)))
    return text + "\n" + "\n".join(extra)
