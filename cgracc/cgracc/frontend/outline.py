"""子内核提取：从 LLVM IR 函数里把规则数据并行循环段 outline 成独立函数。

这是降低（lower_function）之前的一道 IR 变换。提取出的 ``sub_*`` 函数可以
独立下沉到 CGRA，原函数留主机、在循环位置调用它。源码零改动。

MVP 范围：单块自环的规范计数循环（对应 llvm._loop_info 的形态），循环体直线、
无 call/嵌套控制流、只有归纳变量是跨迭代标量依赖（数据并行）。全局数组作为
额外指针参数传入，不假设其值。
"""
from __future__ import annotations

import math
import re

from .llvm import _params, _split_fields

# 循环体里这些指令开头视为"有副作用/控制流"，不提取
_BAD_IN = ("call ", "invoke ", "ret ", "switch ", "indirectbr ", "resume ")


def _blocks(body: list[str]) -> tuple[list[str], dict[str, list[str]]]:
    """把一个函数体切成 (块顺序, label->指令行)。入口块叫 '__entry__'。"""
    order: list[str] = ["__entry__"]
    blocks: dict[str, list[str]] = {"__entry__": []}
    cur = "__entry__"
    for ln in body:
        s = ln.strip()
        if not s or s.startswith(";"):
            continue
        lm = re.match(r"^([-\w.$]+):", s)
        if lm:
            cur = lm.group(1)
            order.append(cur)
            blocks[cur] = []
            continue
        blocks[cur].append(ln.strip())
    # 去掉空入口块（clang 常把第一条指令直接放入口）
    if not blocks["__entry__"]:
        order.remove("__entry__")
        blocks.pop("__entry__")
    return order, blocks


def _self_loop(label: str, instrs: list[str]):
    """单块自环：终结 br 的一支回到本块，且头上有 phi 归纳变量。

    返回 (归纳变量名, 初值 token, 上界 token) 或 None。
    """
    if not instrs:
        return None
    term = instrs[-1]
    bm = re.match(r"br i1 (%[\w.]+), label %([-\w.$]+), label %([-\w.$]+)"
                  r"(?:,\s*!.*)?$", term)
    if bm is None or label not in (bm.group(2), bm.group(3)):
        return None
    exit_label = bm.group(3) if bm.group(2) == label else bm.group(2)
    cond = bm.group(1)
    cm = next((ln for ln in instrs if ln.startswith(cond + " = icmp ")), None)
    if cm is None:
        return None
    # 找归纳变量 phi：[ini, preheader], [nxt, self]
    for ln in instrs:
        pm = re.match(r"(%[\w.]+) = phi i\d+ \[ ([^,]+), %([-\w.$]+) \], "
                      r"\[ ([^,]+), %([-\w.$]+) \]", ln)
        if not pm or pm.group(5) != label:
            continue
        ini, nxt = pm.group(2).strip(), pm.group(4).strip()
        if not re.match(r"-?\d+$", ini):
            return None
        return {"label": label, "exit": exit_label, "cond": cond,
                "ind": pm.group(1), "ini": ini, "nxt": nxt,
                "instrs": instrs}
    return None


def _defs_of(instrs: list[str]) -> set[str]:
    out = set()
    for ln in instrs:
        m = re.match(r"(%[\w.]+) = ", ln)
        if m:
            out.add(m.group(1))
    return out


def _uses_of(instrs: list[str], labels: set[str]) -> set[str]:
    """指令里引用的 SSA 值；排除块标签（label %x / phi 的 [v, %label]）。"""
    out: set[str] = set()
    for ln in instrs:
        # 去掉 label %x 引用
        s = re.sub(r"label %[\w.$]+", "", ln)
        # 去掉 phi 的 [ value, %label ] 整对：value 是体内 SSA（defs 里有），
        # label 不是 SSA；这里只需避免把 label 当 live-in。
        def strip_label(m):
            return m.group(1).strip()
        s = re.sub(r"\[\s*([^,\]]+),\s*%[\w.$]+\s*\]", strip_label, s)
        for t in re.findall(r"%[\w.$]+", s):
            out.add(t)
    return out


def _mem_access(ln: str) -> tuple[str, str] | None:
    """load/store 的 (指针基址 token, 类型) —— 只认 GEP 到 %参数 的形式。"""
    m = re.match(r"(?:%\w+ = )?(?:load|store) .*?\* (%[\w.]+)"
                 r"(?:, align|$| !)", ln)
    if m:
        return m.group(1), "ptr"
    return None


def extract_loops(sig: str, body: list[str], origin: str,
                  counter: list[int] | None = None) -> tuple[list[str], list[tuple[str, str]]]:
    """outline 函数体里所有可提取的自环。

    返回 ``(新函数体列表, [(新函数名, 调用行)])``。调用行是要替换原循环段的
    ``call void @sub_...(...)``，由调用方拼回原函数。
    """
    counter = counter if counter is not None else [0]
    order, blocks = _blocks(body)
    label_set = {"%" + x for x in blocks if x != "__entry__"}
    new_funcs: list[str] = []
    replacements: list[tuple[str, str]] = []

    for label in order:
        loop = _self_loop(label, blocks[label])
        if loop is None:
            continue
        instrs = loop["instrs"]
        if any(any(ln.startswith(b) for b in _BAD_IN) for ln in instrs[:-1]):
            continue
        # 段内只允许 llvm.* intrinsic（fmuladd/smax/...）；真正的函数调用说明
        # 这段不是纯数据并行，留给主机。
        if any(re.search(r"\bcall\b[^@]*@(?!llvm\.)", ln) for ln in instrs[:-1]):
            continue
        ind = loop["ind"]
        defs = _defs_of(instrs)
        uses = _uses_of(instrs, label_set)
        # live-in：体外定义、体内使用；排除归纳变量自己及其自增。
        # 结构体类型名（%struct.X）只是 GEP 的类型文本，不是 SSA 值。
        live = sorted((t for t in uses - defs - {ind, loop["nxt"].lstrip("%")}
                       if t.startswith("%") and not t.startswith("%struct.")),
                      key=_ssa_key)
        # 模块级全局表（@s_tw 等）不是参数：sub 函数能直接引用，spad 地址与
        # 主机上传由 lower 的 global_base / hostgen 负责（C-RTGLOB@1）。
        arg_names = live
        sig_types = {"%" + str(idx): t for t, idx in _params(sig, origin)}
        arg_types = [sig_types.get(t) or _infer_type(t, instrs + body)
                     for t in arg_names]

        counter[0] += 1
        sub = "sub_%s_%d" % (origin, counter[0])
        params_txt = ", ".join("%s noundef %s" % (t, a)
                               for t, a in zip(arg_types, arg_names))
        sub_sig = "define dso_local void @%s(%s) {" % (sub, params_txt)

        # 新函数体：无标签入口块（lower_function 约定）→ 循环块 → 退出块 → ret。
        # phi 首前驱用 %entry（_norm_lb 会归一到 __entry__），回边指向循环块；
        # 终结 br 必须保留（回边是循环语义），只把退出目标改到 sub_exit。
        sub_body = ["  br label %sub_loop", "sub_loop:"]
        for ln in instrs[:-1]:
            sub_body.append("  " + _rewrite_phi_labels(ln, ind, "entry", "sub_loop"))
        sub_body.append("  " + _rewrite_exit_br(
            instrs[-1], label, "sub_loop", loop["exit"], "sub_exit"))
        sub_body += ["sub_exit:", "  ret void", "}"]
        new_funcs.append(sub_sig + "\n" + "\n".join(sub_body))

        # 原函数：整个循环块换成一次调用（调用方据此清洗 CFG）
        call = "  call void @%s(%s)" % (sub, ", ".join(arg_names))
        replacements.append((label, call))

    return new_funcs, replacements


def extract_region(sig: str, body: list[str], origin: str,
                   entry: str, exit_label: str, sub_name: str,
                   extra_ptrs: list[str] | None = None,
                   types: dict | None = None) -> tuple[str, str, list[str]]:
    """把一个多块循环 region（可嵌套）提取成独立函数。

    `entry` 是 region 的第一个循环头，`exit_label` 是 region 的唯一出口块。
    region = 从 entry 出发、不经过 exit_label 可达的所有块。

    返回 ``(新函数文本, 调用行, region 内的块标签列表)``。
    """
    order, blocks = _blocks(body)
    label_set = {"%" + x for x in blocks if x != "__entry__"}
    types = types or {}
    # region 可达块（正向遍历，遇出口停）
    region: list[str] = []
    stack = [entry]
    seen = set()
    while stack:
        lb = stack.pop()
        if lb in seen or lb == exit_label or lb == "__entry__":
            continue
        seen.add(lb)
        region.append(lb)
        for t in re.findall(r"label %([-\w.$]+)", "\n".join(blocks.get(lb, []))):
            if t != exit_label and t not in seen:
                stack.append(t)
    region_set = set(region)
    # 保持源码顺序
    region = [lb for lb in order if lb in region_set]
    if not region:
        raise RuntimeError("region 为空：入口 %s 出口 %s" % (entry, exit_label))

    instrs = [ln for lb in region for ln in blocks[lb]
              if "call void @llvm.lifetime." not in ln]
    defs = _defs_of(instrs)
    uses = _uses_of(instrs, label_set)
    struct_names = {k[1:] if k.startswith("%") else k for k in types}
    live = sorted((t for t in (uses - defs)
                   if t.startswith("%") and t[1:] not in struct_names
                   and re.match(r"%[\w.]+", t)), key=_ssa_key)
    # 全局表是模块级符号，sub 函数可直接引用（同模块可见），无需作参数；
    # 它的 spad 上传由 hostgen/HAL 负责（见设计文档"后续"）。
    extra = [p for p in (extra_ptrs or []) if p.startswith("%")]
    # 局部数组内联：region 常引用前导块定义的 alloca 数组及其常量 GEP（demap
    # 的 `double yv[2]`）。把定义行搬进子函数，而不是当参数传——`[2 x double]*`
    # 这种数组指针参数 lower 压根解析不出 spad 地址（子内核有自己的暂存区，
    # alloca 本来就该落在那儿）。只内联依赖都已被内联的纯声明/GEP/bitcast。
    _fn_defs: dict[str, str] = {}
    for _ln in body:
        _m = re.match(r"\s*(%[\w.]+) = (.+)$", _ln)
        if _m:
            _fn_defs.setdefault(_m.group(1), _m.group(2).strip())
    _inline: dict[str, str] = {}
    # 候选集 = live-in 的「定义闭包」：live 引用到的中间值（如 demap 的
    # %9/%10 供 %11 用）也得参与内联，否则 live 自己因依赖不满足而内联不了。
    _cand = set(live)
    _stack = list(live)
    while _stack:
        _t = _stack.pop()
        for _dd in re.findall(r"%[\w.]+", _fn_defs.get(_t, "")):
            if _dd in _fn_defs and _dd not in _cand:
                _cand.add(_dd)
                _stack.append(_dd)
    _left = _cand
    _orig_params = {"%" + str(i) for _t, i in _params(sig, origin)} | set(extra)
    # 可内联的「纯计算」前导行：alloca/GEP/算术/类型转换（含 llvm.smax 等
    # intrinsic）。子内核自己重算，避免把一堆派生标量当参数、还缺区间
    # （demap 的 m/M/norm/inv 链就是这样，region 提取时全靠它）。
    _PURE = re.compile(
        r"(alloca |getelementptr |bitcast |add |sub |mul |shl |lshr |ashr |"
        r"sdiv |udiv |and |or |xor |sext |zext |trunc |fneg |sitofp |uitofp |"
        r"fadd |fsub |fmul |fdiv |fcmp |select |icmp |call i\d+ @llvm\.)")
    _changed = True
    while _changed:
        _changed = False
        for _t in list(_left):
            _e = _fn_defs.get(_t)
            if _e is None or not _PURE.match(_e):
                continue
            if " = phi " in _e or "call void" in _e:
                continue
            _deps = set(re.findall(r"%[\w.]+", _e)) - {_t}
            if _deps <= (_inline.keys() | _orig_params):
                _inline[_t] = _e
                _left.discard(_t)
                _changed = True
    arg_names = [t for t in live if t not in _inline] + extra
    # 内联行引用到的原函数参数要补回参数表（它们原来不算 live-in）
    _need = set()
    for _e in _inline.values():
        _need |= set(re.findall(r"%[\w.]+", _e))
    for _p in sorted(_orig_params - set(arg_names),
                     key=lambda x: int(x[1:]) if x[1:].isdigit() else 0):
        if _p in _need:
            arg_names.append(_p)
    # 优先用原函数签名里的参数类型（live-in 常就是原参数），其次按用法推断。
    sig_types = {}
    for t, idx in _params(sig, origin):
        sig_types["%" + str(idx)] = t
    arg_types = [sig_types.get(t) or _infer_type(t, instrs + body)
                 for t in arg_names]

    # 字段指针提升：若某 live-in 是「指向大结构体的指针」，且段内对它的所有
    # GEP 都走同一个常量字段前缀（如 ctx->h_ir[i]），把该字段提升为独立指针
    # 参数，避免搬运整个大结构体（可能几万字）。这是 outline 可用的关键。
    lifted = _find_lifted_fields(arg_names, arg_types, blocks, region, types)
    final_types = [lifted[a][0] if a in lifted else t
                   for a, t in zip(arg_names, arg_types)]

    sig_txt = "define dso_local void @%s(%s) {" % (
        sub_name,
        ", ".join("%s noundef %s" % (t, a) for t, a in zip(final_types, arg_names)))
    # 新函数体：无标签入口 → region 各块（phi 前驱在 region 外的改 sub_entry）→ 出口 ret。
    body_out = []
    for _ln in body:                       # alloca/GEP 需在入口块内、br 之前
        _m = re.match(r"\s*(%[\w.]+) = ", _ln)
        if _m and _m.group(1) in _inline:
            body_out.append("  " + _ln.strip())
    body_out.append("  br label %" + region[0])
    for lb in region:
        body_out.append(lb + ":")
        for ln in blocks[lb]:
            ln2 = _strip_lifted_prefix(ln, lifted)
            body_out.append("  " + _rewrite_phi_for_entry(ln2, region_set, "sub_entry"))
    body_out.append(exit_label + ":")
    body_out.append("  ret void")
    body_out.append("}")
    sub_func = sig_txt + "\n" + "\n".join(body_out)

    # 调用行：提升过的参数改传「字段基址 GEP」（在调用点算一次），其余原样。
    call_args = []
    for a in arg_names:
        if a in lifted:
            _fty, old_ty, field_idx, elem_ty = lifted[a]
            call_args.append("getelementptr inbounds %s, %s* %s, i64 0, i32 %d"
                             % (old_ty, old_ty, a, field_idx))
        else:
            call_args.append(a)
    call = "  call void @%s(%s)" % (sub_name, ", ".join(call_args))
    return sub_func, call, region


def _find_lifted_fields(arg_names: list[str], arg_types: list[str],
                        blocks: dict, region: list[str], types: dict) -> dict:
    """找可提升的结构体字段指针参数。

    条件：参数是 `%struct.X*`；段内对它的每次 GEP 都以 `i64 0, i32 F`（同一 F）
    开头，且字段 F 是数组。返回 {arg: (新指针类型, 旧结构体类型, F, 元素类型)}。
    """
    lifted = {}
    instrs = [ln for lb in region for ln in blocks.get(lb, [])]
    for a, ty in zip(arg_names, arg_types):
        sm = re.match(r"%(struct\.[\w.$]+)\*$", ty)
        if not sm:
            continue
        st_name = sm.group(1)
        st = types.get("%" + st_name)
        if not st or st[0] != "struct":
            continue
        fields = set()
        hits = 0
        for ln in instrs:
            gm = re.match(r".*getelementptr inbounds %" + re.escape(st_name)
                          + r", %" + re.escape(st_name) + r"\* "
                          + re.escape(a) + r", i64 0, i32 (\d+)(.*)$", ln)
            if gm:
                fields.add(int(gm.group(1)))
                hits += 1
        if hits == 0 or len(fields) != 1:
            continue
        fidx = next(iter(fields))
        fld = st[1][fidx] if fidx < len(st[1]) else None
        if not fld or fld[0] != "array":
            continue
        elem = fld[2]                       # ('scalar', '%struct.wl_ph_c') 等
        if elem[0] != "scalar":
            continue
        elem_name = elem[1]                 # 如 %struct.wl_ph_c / i32 / double
        ptr_ty = (elem_name if elem_name.startswith("%") else "%" + elem_name) + "*"
        lifted[a] = (ptr_ty, "%" + st_name, fidx, elem_name)
    return lifted


def _strip_lifted_prefix(ln: str, lifted: dict) -> str:
    """把段内 GEP 的 `i64 0, i32 F` 字段前缀去掉，基址换成提升后的参数。"""
    for a, (newty, oldty, fidx, elem) in lifted.items():
        pat = (r"(getelementptr inbounds )" + re.escape(oldty) + r", "
               + re.escape(oldty) + r"\* " + re.escape(a)
               + r", i64 0, i32 " + str(fidx) + r",")
        elem_ty = elem if elem.startswith("%") else "%" + elem
        repl = r"\1" + elem_ty + ", " + newty + " " + a + ","
        ln = re.sub(pat, repl, ln)
    return ln


def _rewrite_phi_for_entry(ln: str, region_set: set[str], entry_label: str) -> str:
    """phi 的前驱若不在 region 内，改指向 sub 入口；在 region 内保持。"""
    pm = re.match(r"(%[\w.]+) = phi (.*)$", ln)
    if not pm:
        return ln
    pairs = re.findall(r"\[ ([^,]+), %([-\w.$]+) \]", pm.group(2))
    if not pairs:
        return ln
    typ = re.sub(r"\[ .*", "", pm.group(2)).strip()
    newpairs = ["[ %s, %%%s ]" % (v.strip(), lb if lb in region_set else entry_label)
                for v, lb in pairs]
    return "%s = phi %s %s" % (pm.group(1), typ, ", ".join(newpairs))


def _ssa_key(tok: str):
    m = re.match(r"%(\d+)$", tok)
    return (0, int(m.group(1))) if m else (1, tok)


def _infer_type(tok: str, instrs: list[str]) -> str:
    """从使用上下文推断 SSA token 的 LLVM 类型（够签名用即可）。

    优先看定义行（最准），再看用法：fmul/fadd/load double 等都能定类型。
    """
    # 1) 定义行：`%832 = fmul double ...` / `= phi double ...` / `= load double, ...`
    for ln in instrs:
        dm = re.match(re.escape(tok) + r" = (\w+|\w+\s+\w+) ", ln.strip())
        if not dm:
            continue
        rhs = dm.group(1)
        fm = re.match(r"(?:fmul|fadd|fsub|fdiv|fneg|sitofp|uitofp|load)\s+"
                      r"(double|float)", rhs)
        if fm:
            return fm.group(1)
        im = re.match(r"(?:add|sub|mul|shl|lshr|ashr|and|or|xor|sdiv|udiv)\s+"
                      r"i(\d+)", rhs)
        if im:
            return "i" + im.group(1)
        if rhs.startswith("phi "):
            pm = re.match(r"phi (double|float|i\d+)", rhs)
            if pm:
                return pm.group(1)
        am = re.match(r"(?:zext|sext|trunc) i\d+ .*? to (i\d+|double|float)",
                      ln.strip()[len(tok) + 3:])
        if am:
            return am.group(1)
    for ln in instrs:
        # load x, T* %tok  / getelementptr ... T* %tok
        m = re.search(r"(double|i32|i64|i16|i8|float)\* " + re.escape(tok) + r"\b", ln)
        if m:
            return m.group(1) + "*"
        # 结构体指针参数（如 wl_ph_c* x）：签名里的类型必须保留，否则
        # lower 会把它当成标量、GEP/load 全都解析不出 spad 地址。
        m = re.search(r"(%struct\.[\w.$]+)\* " + re.escape(tok) + r"\b", ln)
        if m:
            return m.group(1) + "*"
        m = re.search(r"select i1 " + re.escape(tok) + r"\b", ln)
        if m:
            return "i1"
        m = re.search(r"icmp \w+ i(\d+) " + re.escape(tok) + r"\b", ln)
        if m:
            return "i" + m.group(1)
        m = re.search(r"(?:add|sub|mul|shl|lshr|ashr) (?:nuw |nsw )*i(\d+) "
                      + re.escape(tok) + r"\b", ln)
        if m:
            return "i" + m.group(1)
        m = re.search(r"fcmp \w+ (double|float) " + re.escape(tok) + r"\b", ln)
        if m:
            return m.group(1)
        m = re.search(r"(?:fmul|fadd|fsub|fdiv) (double|float) " + re.escape(tok)
                      + r"\b", ln)
        if m:
            return m.group(1)
        m = re.search(r"llvm\.fmuladd\.f64\(double " + re.escape(tok) + r"\b", ln)
        if m:
            return "double"
    return "i32"


def _rewrite_exit_br(term: str, self_label: str, loop_label: str,
                     old_exit: str, new_exit: str) -> str:
    """自环目标改成新循环块名，退出目标改成新退出块名。"""
    s = term.replace("label %" + self_label, "label %" + loop_label)
    return re.sub(r"label %" + re.escape(old_exit) + r"\b",
                  "label %" + new_exit, s)


def _rewrite_phi_labels(ln: str, ind: str, entry_label: str, loop_label: str) -> str:
    """改写归纳变量 phi 的两个 label：入口前驱 → sub_entry，回边 → sub_loop。

    只对归纳变量那条 phi 动手；其它 phi 若引用循环块标签，同样把回边改成
    sub_loop（它们本就是循环携带值，outline 后仍在循环内）。
    """
    pm = re.match(r"(%[\w.]+) = phi (.*)$", ln)
    if not pm:
        return ln
    pairs = re.findall(r"\[ ([^,]+), %([-\w.$]+) \]", pm.group(2))
    if not pairs:
        return ln
    newpairs = []
    for val, lb in pairs:
        # 第一条（入口前驱）改 sub_entry，其余（回边）改 sub_loop
        newlb = entry_label if not newpairs else loop_label
        newpairs.append("[ %s, %%%s ]" % (val.strip(), newlb))
    return "%s = phi %s %s" % (pm.group(1),
                               re.sub(r"\[ .*", "", pm.group(2)).strip(),
                               ", ".join(newpairs))


def _verify_sub(sub_func: str, sub_name: str, ranges=None,
                types: dict | None = None, globals_: dict | None = None,
                max_unroll: int = 64, inwords=None) -> tuple[bool, str, dict]:
    """可降低性预检：用与真实编译相同的严格 lower 判定 sub 能否下沉。

    返回 (可下沉, 失败原因, 收益指标)。失败即回滚——sub 在源码里没有定义，
    若不成 kernel 又生成了桩，链接期会出现未定义符号；因此判定标准必须与
    真实编译一致。指标：算术密度（浮点/整数运算 vs 访存）、写地址分散度
    （数据并行度）、节点规模——供收益选段排序。
    """
    from collections import Counter

    from .llvm import extract_function, lower_function

    try:
        sig, body = extract_function(sub_func, sub_name)
        lang = lower_function(sig, body, sub_name, ranges=ranges,
                              types=types, globals=globals_,
                              max_unroll=max_unroll, inwords=inwords)
    except Exception as e:                     # noqa: BLE001 —— 预检要接住一切失败
        return False, str(e)[:160], {}

    ops = Counter(n["op"] for n in lang.nodes)
    arith = sum(ops[o] for o in ("mul", "add", "sub", "shr", "and", "or",
                                 "xor", "div", "sel", "shl"))
    mem = ops.get("ld", 0) + ops.get("st", 0)
    density = round(arith / max(1, arith + mem), 2)
    stores = {n.get("imm") for n in lang.nodes if n["op"] == "st"}
    metrics = {"density": density, "nodes": len(lang.nodes),
               "stores": len(stores), "arith": arith, "mem": mem}
    # 几乎没有可执行节点 = 循环体没被展开（例如上界推成了不含实际迭代的值）。
    # 这种段提出来会把原函数的循环换成一次空调用，数值直接错——必须回滚，
    # 让原函数保留原循环（整函数另有下沉机会）。
    if len(lang.nodes) < 4 or arith == 0:
        return False, ("可下沉但几乎没有可执行节点（%d 节点/%d 算术，疑似循环未展开）"
                       % (len(lang.nodes), arith)), metrics
    return True, "", metrics


def derive_sub_ranges(sig: str, body: list[str], sub_sig: str,
                      base_ranges: dict | None = None) -> dict:
    """子内核 live-in 参数的区间推导（C-RANGE@1 的「子内核路径」）。

    子内核的标量参数来自原函数前导块的计算（如 `%58 = zext(sdiv(nsym,2))`、
    `%51 = zext(sdiv(qm,2))`），`--outline-bound` 只给原函数参数，子内核拿不到
    ——预检就报「循环上界/区间未知」。这里用原函数体的 SSA 定义把参数区间
    传播到这些派生值上（只用于布局/定标，保守取上界）。
    """
    defs: dict[str, str] = {}
    for ln in body:
        m = re.match(r"\s*(%[\w.]+) = (.+)$", ln)
        if m:
            defs.setdefault(m.group(1), m.group(2).strip())
    memo: dict[str, tuple[int, int] | None] = {}

    def bnd(tok: str, depth: int = 0):
        tok = tok.strip()
        if re.match(r"-?\d+$", tok):
            return int(tok), int(tok)
        if tok in memo:
            return memo[tok]
        if depth > 10:
            return None
        r = (base_ranges or {}).get(tok)
        if r is not None and not isinstance(r[0], (list, tuple)):
            v = (int(math.floor(r[0])), int(math.ceil(r[1])))
            memo[tok] = v
            return v
        e = defs.get(tok)
        if e is None:
            memo[tok] = None
            return None
        res = None
        pm = re.match(r"phi i\d+ \[ (-?\d+), %[-\w.$]+ \], "
                      r"\[ (%[\w.]+), %[-\w.$]+ \]$", e)
        if pm:
            nxt = pm.group(2)
            for ln2 in body:
                cm = re.search(r"icmp \w+ i\d+ ([^,]+), (.+?)(?:,\s*!|$)", ln2)
                if not cm:
                    continue
                lhs, rhs = cm.group(1).strip(), cm.group(2).strip()
                if nxt not in (lhs, rhs) and tok not in (lhs, rhs):
                    continue
                other = rhs if lhs in (nxt, tok) else lhs
                b = bnd(other, depth + 1)
                if b is not None:
                    # 标准计数循环 ind ∈ [ini, K-step]；旧值比较 do-while
                    # （icmp 用的是 phi 本身）ind 会取到 K，上界 K+1。
                    if lhs == tok:
                        res = (int(pm.group(1)), max(0, b[1] + 1))
                    else:
                        res = (int(pm.group(1)), max(0, b[1] - 1))
                    break
        if res is None:
            am = re.match(r"(add|sub|mul|shl) (?:nuw |nsw )*i\d+ "
                          r"(%[\w.]+|-?\d+), (%[\w.]+|-?\d+)$", e)
            if am:
                a, b = bnd(am.group(2), depth + 1), bnd(am.group(3), depth + 1)
                if a is not None and b is not None:
                    op = am.group(1)
                    if op == "add":
                        res = (a[0] + b[0], a[1] + b[1])
                    elif op == "sub":
                        res = (a[0] - b[1], a[1] - b[0])
                    elif op == "mul":
                        c = (a[0] * b[0], a[0] * b[1], a[1] * b[0], a[1] * b[1])
                        res = (min(c), max(c))
                    elif 0 <= b[0] == b[1] < 32:
                        res = (a[0] << b[0], a[1] << b[0])
        if res is None:
            dm = re.match(r"(sdiv|udiv) (?:nuw |nsw |exact )*i\d+ "
                          r"(%[\w.]+|-?\d+), (%[\w.]+|-?\d+)$", e)
            if dm:
                a, b = bnd(dm.group(2), depth + 1), bnd(dm.group(3), depth + 1)
                if a is not None and b is not None and b[0] > 0:
                    res = (int(math.floor(a[0] / b[1])),
                           int(math.floor(max(a[1], a[0]) / b[0])))
                    if res[1] < res[0]:
                        res = (res[1], res[0])
        if res is None:
            sm = re.match(r"(?:zext|sext|trunc)(?: nneg)? i\d+ (%[\w.]+|-?\d+) "
                          r"to i\d+$", e)
            if sm:
                res = bnd(sm.group(1), depth + 1)
        if res is None:
            mm = re.match(r"call i\d+ @llvm\.(s|u)(max|min)\.i\d+\(i\d+ "
                          r"(%[\w.]+|-?\d+), i\d+ (%[\w.]+|-?\d+)\)$", e)
            if mm:
                a, b = bnd(mm.group(3), depth + 1), bnd(mm.group(4), depth + 1)
                if a is not None and b is not None:
                    if mm.group(2) == "max":
                        res = (max(a[0], b[0]), max(a[1], b[1]))
                    else:
                        res = (min(a[0], b[0]), min(a[1], b[1]))
        memo[tok] = res
        return res

    out = {}
    sub_name = re.search(r"@(\w+)\(", sub_sig).group(1)
    for _ty, idx in _params(sub_sig, sub_name):
        key = "%" + str(idx)
        b = bnd(key)
        if b is not None:
            out[key] = b
    return out


def _sub_ranges(ranges, func_ranges, origin: str):
    """子内核的区间供给：全局 `--outline-bound` ⊕ 原函数专属区间。

    子内核的标量参数就是原函数里那些 SSA 值（名字不变），因此按函数名
    圈定的区间对子内核同样适用；不合并会让 `--outline-bound FUNC:%P=..`
    在预检里失效（子内核只拿到全局区间，运行期标量仍是范围未知）。
    """
    if not func_ranges or origin not in func_ranges:
        return ranges
    return {**(ranges or {}), **func_ranges[origin]}


def outline_ir(text: str, ranges=None, types: dict | None = None,
               globals_: dict | None = None, max_unroll: int = 64,
               regions: list | None = None,
               cpu_split: bool = False,
               func_ranges: dict | None = None,
               func_inwords: dict | None = None) -> tuple[str, list[str], set[str], dict]:
    """整文件 IR → (outline 后的 IR, 新函数名列表, 被提取的原函数名集合, 预检报告)。

    对每个函数：
      1. 找可提取的自环（或用 regions 显式指定的段），生成 sub_* 函数；
      2. **预检**：用严格 lower 判定 sub 能否下沉；失败的段回滚——原函数保留
         原循环（沉不下来的不提取，保证链接不出现未定义符号）。通过的段附
         收益指标（算术密度/节点数/写地址分散度）供选段排序；
      3. 通过的：原函数循环块换成 call（CFG 修正），sub_* 追加到文件末尾。

    cpu_split=True 时**跳过 lower 预检**——只做切分、不要求能下沉 CGRA。
    用于「CPU 侧并行仿真」：把大函数切成可独立执行的段，每段编成独立
    裸机程序并行跑。此时循环不必展开（CPU 跑循环是正常的），因此运行时
    才知道的循环上界不再是障碍。

    预检报告：`{sub_name: ("kernel"|"reject", 原因, 指标)}`。
    """
    from .llvm import iter_functions

    counter = [0]
    additions: list[str] = []
    rewritten: dict[str, list[str]] = {}   # 函数名 → 改写后的 body
    report: dict[str, tuple[str, str]] = {}

    for sig, body, name in iter_functions(text):
        def _ranges_for_sub(sub_func, base):
            # 子内核的 live-in 区间：原函数区间 ⊕ 原函数体推导（C-RANGE@1）
            try:
                _ssig = sub_func.split("\n", 1)[0]
                return derive_sub_ranges(sig, body, _ssig, base)
            except Exception:      # noqa: BLE001 —— 推导失败就只用已知区间
                return {}

        def _iw_for_sub(sub_nm):
            # 输入区字数按「子内核名 / 原函数名」继承：预检与真实编译必须
            # 用同一份布局，否则预检时区太小会按越界回滚。
            iw = {}
            if func_inwords:
                iw.update(func_inwords.get(sub_nm) or {})
                _om2 = re.match(r"sub_(.+)_\d+$", sub_nm)
                if _om2:
                    iw.update(func_inwords.get(_om2.group(1)) or {})
            return iw or None

        if regions:
            candidates = []
            for (fname, entry, exit_label) in regions:
                if fname != name:
                    continue
                counter[0] += 1
                sub_name = "sub_%s_%d" % (name, counter[0])
                try:
                    sub_func, call, region = extract_region(
                        sig, body, name, entry, exit_label, sub_name,
                        types=types)
                except Exception as e:     # noqa: BLE001
                    report[sub_name] = ("reject",
                                        "region 提取失败: %s" % str(e)[:120], {})
                    continue
                candidates.append((region, call, sub_func, sub_name))
            repls = []
            for region, call, sub_func, sub_name in candidates:
                if cpu_split:
                    ok, why, metrics = True, "", {"cpu": 1}
                else:
                    _rs = _sub_ranges(ranges, func_ranges, name)
                    _rs = {**(_rs or {}), **_ranges_for_sub(sub_func, _rs)}
                    ok, why, metrics = _verify_sub(
                        sub_func, sub_name, _rs,
                        types, globals_, max_unroll,
                        inwords=_iw_for_sub(sub_name))
                if not ok:
                    report[sub_name] = ("reject", why, {})
                    continue
                report[sub_name] = ("kernel", "", metrics)
                additions.append(sub_func)
                repls.append((region[0], call, region[-1] if len(region) > 1
                              else None))
            if repls:
                rewritten[name] = _splice_regions(body, repls)
            continue

        funcs, repls = extract_loops(sig, body, name, counter)
        if not funcs:
            continue
        # 逐段预检：失败的 sub 丢弃，对应 call 也不应用（原函数保留该循环）
        kept = []
        for sub_func, (loop_label, call) in zip(funcs, repls):
            sub_name = re.search(r"@(\w+)\(", sub_func).group(1)
            if cpu_split:
                ok, why, metrics = True, "", {"cpu": 1}
            else:
                _rs = _sub_ranges(ranges, func_ranges, name)
                _rs = {**(_rs or {}), **_ranges_for_sub(sub_func, _rs)}
                ok, why, metrics = _verify_sub(
                    sub_func, sub_name, _rs,
                    types, globals_, max_unroll,
                    inwords=_iw_for_sub(sub_name))
            if not ok:
                report[sub_name] = ("reject", why, {})
                continue
            report[sub_name] = ("kernel", "", metrics)
            additions.append(sub_func)
            kept.append((loop_label, call))
        if kept:
            newbody = _splice_outlines(body, kept)
            rewritten[name] = newbody

    # 重建整文件：替换被改写的函数体，追加新函数
    lines = text.splitlines()
    out: list[str] = []
    i = 0
    while i < len(lines):
        ln = lines[i]
        m = re.match(r"define .*@([\w.$]+)\(", ln)
        if m and m.group(1) in rewritten:
            out.append(ln)
            i += 1
            while i < len(lines) and not lines[i].startswith("}"):
                i += 1
            out.extend("  " + x.strip() if not x.strip().endswith(":")
                       and not x.strip().startswith(";") else x.strip()
                       for x in rewritten[m.group(1)])
            if i < len(lines):
                out.append(lines[i])       # 闭合的 }
                i += 1
            continue
        out.append(ln)
        i += 1
    result = "\n".join(out).rstrip() + "\n\n" + "\n\n".join(additions) + "\n"
    names = [re.search(r"@(\w+)\(", f).group(1) for f in additions]
    return result, names, set(rewritten), report


def _splice_regions(body: list[str],
                    repls: list[tuple[str, str, str | None]]) -> list[str]:
    """把显式 region 的替换落到原函数体：region 首块 → call 块 → 出口块。

    repls 项 = (region 入口块, call 行, region 出口块)。删除 [entry, exit)
    之间的所有块，替换为 call 块。
    """
    out = list(body)
    for entry, call, exit_label in repls:
        call_label = entry + "_call"
        # 1. 所有 `br label %entry` → `br label %entry_call`
        out = [re.sub(r"br label %" + re.escape(entry) + r"\b",
                      "br label %" + call_label, ln) for ln in out]
        # 2. 删除 region 块（从 entry: 到 exit_label: 之前），换成 call 块
        idx = next((j for j, ln in enumerate(out)
                    if ln.strip() == entry + ":"), None)
        xidx = next((j for j, ln in enumerate(out)
                     if ln.strip() == exit_label + ":"), None) if exit_label else None
        if idx is None:
            continue
        end = xidx if xidx is not None and xidx > idx else idx + 1
        block_lines = [call_label + ":", call]
        if exit_label:
            block_lines.append("  br label %" + exit_label)
        out[idx:end] = block_lines
        # 3. 后继块 phi 里引用 region 块的项改 %call_label
        out = [re.sub(r"([\w%.\-]+), %" + re.escape(entry) + r" \]",
                      r"\1, %" + call_label + " ]", ln) for ln in out]
    return out


def _splice_outlines(body: list[str],
                     repls: list[tuple[str, str]]) -> list[str]:
    """把 outline 的替换落到原函数体：循环块 → call 块，修正 CFG。"""
    order, blocks = _blocks(body)
    out = list(body)
    for loop_label, call in repls:
        loop = _self_loop(loop_label, blocks[loop_label])
        if loop is None:
            continue
        exit_label = loop["exit"]
        call_label = loop_label + "_call"
        # 1. 所有 `br label %loop` → `br label %loop_call`
        out = [re.sub(r"br label %" + re.escape(loop_label) + r"\b",
                      "br label %" + call_label, ln) for ln in out]
        # 2. 插 call 块（放在原循环块位置）：call + br label %exit
        idx = next((j for j, ln in enumerate(out)
                    if ln.strip() == loop_label + ":"), None)
        if idx is None:
            continue
        block_lines = [call_label + ":", call, "  br label %" + exit_label]
        # 3. 删原循环块（从 loop_label: 到下个 label 前）
        j = idx + 1
        while j < len(out) and not re.match(r"^[\w.$]+:", out[j].strip()):
            j += 1
        out[idx:j] = block_lines
        # 4. 退出块 phi 里引用 %loop 的项改 %call_label
        out = [re.sub(r"([\w%.\-]+), %" + re.escape(loop_label) + r" \]",
                      r"\1, %" + call_label + " ]", ln) for ln in out]
    return out
