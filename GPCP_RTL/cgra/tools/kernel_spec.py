#!/usr/bin/env python3
"""kernel_spec: 读 YAML kernel 配置 → 校验 → 构造 rule_map.DFG（只构图，不调度）。

设计（见 docs/compiler/README.md）：
- 既有 BN/CN 用 `kind: bn` / `kind: cn` 直连 rule_map 里已验证的调度器
  （schedule_bn_split / schedule_cn），保证与仓库现有产物逐字节一致；
- 全新 kernel 用 `kind: dfg`，由 build_dfg() 构造 rule_map.DFG，
  再交给 rule_map.schedule() 通用调度（bank/路由的硬编码留给 L2 消除）。

铁律：只复用 cgra.enc / OPS / SRC / spad_idx，禁止第二套编码表（开发计划书 §3）。
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
from cgra import OPS, NPES, enc, spad_idx   # noqa: E402
import rule_map as rm                         # noqa: E402
import target as hw                           # noqa: E402  逻辑地址 -> flat 的换算层

try:
    import yaml
except ImportError:
    yaml = None


def load_spec(path):
    if yaml is None:
        raise SystemExit("需要 PyYAML：pip install pyyaml")
    with open(path) as f:
        return yaml.safe_load(f)


# ---------------------------------------------------------------- bank 写法展开
def _expand_range(expr):
    """bank/地址的三种写法 → int 列表：
       int          -> [int]
       "lo..hi"     -> list(range(lo, hi+1))
       "lo..hi:step"-> list(range(lo, hi+1, step))   （flat 地址常用步长 2）
       [a, b, ..]   -> 递归展开
    """
    if isinstance(expr, int):
        return [expr]
    if isinstance(expr, list):
        out = []
        for v in expr:
            out.extend(_expand_range(v))
        return out
    if isinstance(expr, str):
        if ".." in expr:
            rng, _, step = expr.partition(":")
            lo, hi = rng.split("..")
            return list(range(int(lo), int(hi) + 1, int(step) if step else 1))
        return [int(expr)]
    raise ValueError(f"非法 bank 写法: {expr!r}")


def _expand_keys(expr):
    """key 的两种写法 → 名字列表：
       "m0"       -> ["m0"]
       "m0..m22"  -> ["m0".."m22"]（前缀 + 数字范围）
    """
    if not isinstance(expr, str):
        raise ValueError(f"非法名字：{expr!r}")
    if ".." in expr:
        left, right = expr.split("..", 1)
        ml = re.match(r"^(.*?)(\d+)$", left)
        mr = re.match(r"^(.*?)(\d+)$", right)
        if not ml or not mr:
            raise ValueError(f"范围 key 必须形如 name0..name9：{expr!r}")
        prefix = ml.group(1)
        if mr.group(1) != prefix:
            raise ValueError(f"范围 key 两端前缀不一致：{expr!r}")
        start, end = int(ml.group(2)), int(mr.group(2))
        step = 1 if end >= start else -1
        return [f"{prefix}{i}" for i in range(start, end + step, step)]
    return [expr]


def expand_mapping(mapping):
    """{key: {bank: X}} → {name: bank(int|None)}，key 与 bank 并行展开且长度一致。

    bank 缺省（写法 `{}` 或不写）时值为 None，表示「交给 bank_alloc 自动分配」（L2-A）。
    bank 可以写 target 的命名区域（OUT / MIN1 / ...）或含 k 的表达式
    （"IN + k"）—— 物理 bank 号只存在于 cgra/target.yaml。
    """
    out = {}
    for k, v in mapping.items():
        bank_expr = v.get("bank") if isinstance(v, dict) else v
        names = _expand_keys(k)
        if bank_expr is None:
            for name in names:
                if name in out:
                    raise ValueError(f"名字重复：{name!r}")
                out[name] = None
            continue
        if isinstance(bank_expr, str) and any(c.isalpha() for c in bank_expr):
            # 符号表达式：按名字序号 k 逐项求值（YAML 里不再出现物理 bank 号）
            for i, name in enumerate(names):
                if name in out:
                    raise ValueError(f"名字重复：{name!r}")
                out[name] = int(hw.load().region(bank_expr, k=i))
            continue
        banks = _expand_range(bank_expr)
        if len(names) != len(banks):
            raise ValueError(
                f"key {k!r} 展开 {len(names)} 个名字，但 bank 展开 {len(banks)} 个，长度不一致")
        for name, bank in zip(names, banks):
            if name in out:
                raise ValueError(f"名字重复：{name!r}")
            out[name] = bank
    return out


def expand_addr_mapping(mapping, offset=0, shift=0):
    """{key: {at: {...}}} → {name: (base, stride)}；兼容旧的显式 addr。

    新写法 `at` 是逻辑地址：{region: 命名区域, slot: 逻辑字位,
    pe_per_bank: 一个 bank 容纳几个 PE 的数据块}。换算由 cgra/tools/target.py
    按 cgra/target.yaml 的几何完成，YAML 侧不含物理坐标。
    `shift` 供 variants 平移字位（Zc=20 的 word_base=16），按 SHIFT 注入表达式。

    寻址公式：spad 平坦地址 = base + stride*instance（instance = PE 号）。
    - `stride: 0` 表示所有 PE 共享同一个字（广播系数，如 FIR 抽头 / 导频）；
    - `stride: 2` 表示每个 PE 往后挪 2 个字（PRACH 的实虚交错 y 窗口）；
    - base 支持单值 / "lo..hi" / "lo..hi:step" / 列表，与名字并行展开。
    带 addr 的叶子/汇不参与 bank 分配（地址是显式平坦地址）。
    """
    out = {}
    extra = {"SHIFT": int(shift)}
    for k, v in mapping.items():
        if not isinstance(v, dict):
            continue
        if "at" in v:
            names = _expand_keys(k)
            for i, name in enumerate(names):
                if name in out:
                    raise ValueError(f"名字重复：{name!r}")
                out[name] = hw.load().lower(v["at"], k=i, extra=extra)
            continue
        if "addr" not in v:
            continue
        a = v["addr"]
        bases = _expand_range(a.get("base", 0))
        stride = int(a.get("stride", 1))
        names = _expand_keys(k)
        if len(names) != len(bases):
            raise ValueError(
                f"key {k!r} 展开 {len(names)} 个名字，但 addr.base 展开 {len(bases)} 个，长度不一致")
        for name, base in zip(names, bases):
            if name in out:
                raise ValueError(f"名字重复：{name!r}")
            out[name] = (int(base) + offset + int(shift), stride)
    return out


def pack_private(addrs, tiles, words_per_tile):
    """把一组 (base, stride) 压进私有 SPAD 的每 tile 空间。

    私有 SPAD 里一个 PE 只能访问自己 tile 的 ``words_per_tile`` 字，
    所以布局必须是 ``offset + words_per_tile * instance``：对本组所有数组
    依次分配 tile 内偏移，stride 统一改成 words_per_tile。

    返回值 ``(new_addrs, plan)``；``plan`` 是 [(name, offset, words, src_base,
    src_stride)]，供主机生成搬运（stride=0 的广播项 words=1，需要复制到每个 tile）。
    与 cgracc.sched.spad_private.pack_private 是同一算法。
    """
    tiles = int(tiles)
    wpt = int(words_per_tile)
    if tiles <= 1 or wpt <= 0:
        return dict(addrs), []
    cursor = 0
    out, plan = {}, []
    for name in sorted(addrs):
        base, stride = addrs[name]
        stride = int(stride)
        if stride < 0:
            raise ValueError(f"{name}: stride 不能为负（{stride}）")
        words = max(1, stride)
        if cursor + words > wpt:
            raise ValueError(
                f"私有 SPAD 放不下：{name} 需要 {words} 字/tile，"
                f"已用 {cursor}/{wpt}")
        out[name] = (cursor, wpt)
        plan.append((name, cursor, words, int(base), stride))
        cursor += words
    return out, plan


# ---------------------------------------------------------------- 校验
IMM_OPS = {"shr", "shl", "ld", "st"}


# ---------------------------------------------------- 机器可读数值契约
INT32_MAX = (1 << 31) - 1
INT16_MAX = (1 << 15) - 1

# 硬件不会替你检查的两件事（RTL 见 rtl/cgra/cgra_pe.sv）：
#   OP_MUL 用 sx16(val_a) * sx16(val_b)，输入超过 16 位会被静默截断；
#   OP_ADD/SUB 直接 32 位回绕，没有 overflow 标志，也不饱和。
# 因此「不溢出」必须由算法设计期保证。下面把这份保证写成 spec 字段，
# 由编译器沿 DFG 做一次静态范围传播，编译期就拒绝不安全的组合。
#
# YAML 顶层可选 contract:
#   q_format: Q15                 叶子定点格式（文档性）
#   leaf_max_abs: 20000           所有叶子 |值| 上界；也可写 {叶子名: 上界}
#   max_intermediate: int32       中间值允许的 |max|，默认 int32
#   sink_max_abs: 1600000000      汇的 |值| 上界，编译器校验推导值不超过它


def check_contract(spec, info=None):
    """从声明的叶子上界出发做静态范围传播，返回错误列表（空 = 契约成立）。

    传 info（dict）时回填推导结果，供生成器导出成头文件宏：
      leaf_max_abs / q_format / sink_max_abs / sink_values
    """
    c = spec.get("contract")
    if c is None:
        return []                      # 可选字段，向后兼容全部既有 spec
    if not isinstance(c, dict):
        return ["contract 必须是映射"]
    if spec.get("kind", "dfg") != "dfg":
        return ["contract 目前只支持 kind: dfg"]
    errs = []
    leaves = set(expand_mapping(spec.get("leaves", {})).keys())
    lm = c.get("leaf_max_abs")
    if lm is None:
        return ["contract 缺 leaf_max_abs（叶子 |值| 上界）"]
    if isinstance(lm, dict):
        extra = set(lm) - leaves
        if extra:
            errs.append("contract.leaf_max_abs 含未知叶子 %s" % sorted(extra))
        missing = leaves - set(lm)
        if missing:
            errs.append("contract.leaf_max_abs 缺叶子 %s" % sorted(missing))
        rng = {k: int(lm.get(k, 0)) for k in leaves}
    else:
        rng = {k: int(lm) for k in leaves}
    if any(v < 0 for v in rng.values()):
        errs.append("contract.leaf_max_abs 不能为负")

    if info is not None:
        info["q_format"] = c.get("q_format")
        info["leaf_max_abs"] = max(rng.values()) if rng else 0

    w = c.get("max_intermediate", "int32")
    limit = INT32_MAX if w in ("int32", 32, "32") else int(w)

    try:
        dfg = build_dfg(spec)
    except Exception as e:                                # noqa: BLE001
        return errs + ["contract 无法构图：%s" % e]

    vals = dict(rng)
    for n in dfg.topo():
        preds = dfg.preds(n)
        if not preds:                                  # 叶子：用契约上界
            continue
        srcs = [vals.get(s) for s, _ in sorted(preds, key=lambda t: t[1])]
        if any(v is None for v in srcs):
            errs.append("节点 %r 的输入范围未知（契约不完整）" % n)
            continue
        a = srcs[0]
        b = srcs[1] if len(srcs) > 1 else 0
        op = dfg.opcode[n]
        imm = int(dfg.imm.get(n, 0))
        if op in ("mov", "neg", "ld"):
            v = a
        elif op in ("add", "sub"):
            v = a + b
        elif op == "mul":
            if max(a, b) > INT16_MAX:
                errs.append("op %r(mul) 输入 |max|=%s > 32767，硬件 sx16 会静默截断高位"
                            % (n, format(max(a, b), ",")))
            v = a * b
        elif op == "shr":
            v = (a >> imm) + 1 if imm else a          # +1: 算术右移的保守上界
        elif op == "shl":
            v = a << imm
        elif op in ("max", "min"):
            v = max(a, b)
        elif op in ("and", "xor"):
            v = min(limit, max(a, b) * 2)             # 位运算保守上界
        else:
            v = limit                                 # 未知算子：不再推导
        if v > limit:
            errs.append("op %r(%s) 推导 |max|=%s > %s，会静默回绕"
                        % (n, op, format(v, ","), format(limit, ",")))
        vals[n] = min(v, limit)

    sinks = set(expand_mapping(spec.get("sinks", {})).keys())
    if info is not None:
        derived = [vals.get(n) for n in sinks if vals.get(n) is not None]
        info["sink_values"] = {n: vals.get(n) for n in sorted(sinks)}
        info["sink_max_abs"] = max(derived) if derived else 0

    sm = c.get("sink_max_abs")
    if sm is not None:
        for name in sorted(sinks):
            got = vals.get(name)
            if got is None:
                continue
            cap = sm.get(name) if isinstance(sm, dict) else sm
            if cap is not None and got > int(cap):
                errs.append("汇 %r 推导 |max|=%s > 契约声明 %s"
                            % (name, format(got, ","), format(int(cap), ",")))
    return errs


def validate(spec):
    """返回错误字符串列表，空表示合法。"""
    errs = []
    if not isinstance(spec, dict):
        return ["spec 顶层必须是映射"]
    shift = int(spec.get("shift", spec.get("base_offset", 0)))
    kind = spec.get("kind", "dfg")
    if kind not in ("bn", "cn", "cn_wb", "bn_rot", "dfg"):
        errs.append(f"未知 kind: {kind!r}（应为 bn/cn/cn_wb/bn_rot/dfg）")
    if kind == "dfg" and "ops" not in spec:
        errs.append("dfg 类型必须含 ops")

    op_names = set()
    for i, op in enumerate(spec.get("ops", [])):
        if not isinstance(op, dict) or "name" not in op or "op" not in op:
            errs.append(f"ops[{i}] 必须有 name 与 op")
            continue
        n, o = op["name"], op["op"]
        op_names.add(n)
        if o not in OPS and o != "neg":     # neg = 伪算子，降为 sub a=zero b=x
            errs.append(f"op {n!r} 用了非法算子 {o!r}（合法：{sorted(OPS)} + neg）")
        if o not in IMM_OPS and op.get("imm", 0):
            errs.append(f"op {n!r}({o}) 不允许非零 imm（仅 shr/shl/ld/st 允许）")

    for field in ("leaves", "sinks"):
        m = spec.get(field, {})
        if not isinstance(m, dict):
            errs.append(f"{field} 必须是映射")
            continue
        try:
            expanded = expand_mapping(m)
        except ValueError as e:
            errs.append(f"{field}: {e}")
            continue
        for name, bank in expanded.items():
            if bank is not None and not (0 <= bank < hw.load().banks):
                errs.append(f"{field} {name} 的 bank {bank} 越界（见 target.spad.banks）")
        try:
            addrs = expand_addr_mapping(m, shift=shift)
        except ValueError as e:
            errs.append(f"{field}: {e}")
            continue
        T = hw.load()
        par = spec.get("parallelism", spec.get("instances", "full"))
        inst = T.npes if par in (None, "full", "all") else int(par)
        for name, (base, stride) in addrs.items():
            if expanded.get(name) is not None:
                errs.append(f"{field} {name} 同时写了 bank 与地址（只能二选一）")
            if base < 0 or stride < 0:
                errs.append(f"{field} {name} 的地址 base/stride 不能为负")
            elif base + stride * (inst - 1) > T.flat_max:
                errs.append(f"{field} {name} 的地址越界："
                            f"{base}+{stride}*{inst - 1} > {T.flat_max}（imm 位宽见 target）")

    if kind == "dfg":
        leaves = set(expand_mapping(spec.get("leaves", {})).keys())
        allnames = op_names | leaves
        referenced = set()
        for op in spec.get("ops", []):
            for ref in (op.get("a"), op.get("b")):
                if ref is None:
                    continue
                referenced.add(ref)
                if ref not in allnames:
                    errs.append(f"op {op['name']!r} 引用了未声明的名字 {ref!r}")
            if op.get("name") in leaves:
                errs.append(f"op 名字 {op['name']!r} 与叶子名冲突")
        # sinks 里声明的名字必须真的是「没有后继的算子」，否则地址会静默落到分配器
        actual_sinks = op_names - referenced
        declared = set(expand_mapping(spec.get("sinks", {})).keys())
        for name in sorted(declared - actual_sinks):
            errs.append(f"sinks 里的 {name!r} 不是 DFG 的汇（它还有后继 / 不是算子名）")
    errs.extend(check_contract(spec))
    return errs


# ---------------------------------------------------------------- 构造 DFG
def build_dfg(spec):
    """spec → rule_map.DFG，只构图不调度（dfg 路径用；bn/cn 不走这里）。"""
    d = rm.DFG()
    leaves = expand_mapping(spec.get("leaves", {}))
    for name in leaves:
        # 叶子无前驱；给占位 opcode，schedule 会跳过无前驱节点、只当 LD 源
        d.node(name, "add")
    # flat 地址（base + stride*instance）：长数组/广播系数走这里，不用 bank
    d.addr.update(expand_addr_mapping(
        spec.get("leaves", {}), shift=int(spec.get("shift", spec.get("base_offset", 0)))))
    for op in spec.get("ops", []):
        n = op["name"]
        # imm 仅 shr/shl 使用（Q15 缩放）；op.get("imm", 0) 缺省即 0
        d.node(n, op["op"], imm=op.get("imm", 0))
        a = op.get("a")
        b = op.get("b")
        if a is not None:
            d.edge(a, n, 0)
        if b is not None:
            d.edge(b, n, 1)
    return d


def resolve_out(spec, path, root):
    """输出路径：spec.out > <root>/sw/soc/gen > <脚本目录>/sw/soc/gen > 脚本目录。

    后两级是为了让本脚本在「扁平 checkout」（kernel/*.yaml 与 tools 同目录、
    没有 cgra/ 与 sw/ 的镜像仓库）里也能直接跑——见 docs/compiler/README.md 备注。
    """
    out = spec.get("out")
    if out:
        if os.path.isabs(out):
            return out
        canonical_out = os.path.join(root, out)
        if os.path.isdir(os.path.dirname(canonical_out)):
            return canonical_out
        local_out = os.path.join(HERE, out)
        if os.path.isdir(os.path.dirname(local_out)):
            return local_out
        return canonical_out
    name = spec.get("name", os.path.splitext(os.path.basename(path))[0])
    fname = f"{name}_prog.h"
    canonical = os.path.join(root, "sw", "soc", "gen")
    if os.path.isdir(canonical):
        return os.path.join(canonical, fname)
    local = os.path.join(HERE, "sw", "soc", "gen")
    if os.path.isdir(local):
        return os.path.join(local, fname)
    return os.path.join(HERE, fname)
