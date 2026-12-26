"""C 前端（M2'）：clang -O1 的 LLVM IR → DFG。

真正的编译器前端分工：clang 负责词法/语法/内联/SSA，本模块只消费优化后的
标量 IR，并做浮点→定点与算子降低。源码里没有任何 GPCP 信息。
"""
from __future__ import annotations

import os
import math
import re

from .lower import (Emitter, Lang, V, _q_value, MUL_MAX, INT32_MAX,
                    DEFAULT_SPAD_WORDS, RUNTIME_TRIPS)

# 机械拆出的三个子模块；这里显式 re-export（不能用 import *：下划线前缀
# 名会被跳过），保证 `from .frontend.llvm import X` 的既有引用不变。
from .clangfe import _to_wsl, _inc_flags, gen_ll, _ir_text
from .irtype import (_split_fields, _gep_parts, _parse_type, parse_types,
                     _const_double, parse_globals, type_words, _deref_type,
                     type_bytes, type_align, struct_fields, gep_words)
from .irscan import (extract_function, _params, iter_functions, calls_in,
                     MAX_INLINE_LINES, _call_site, _splice_call, inline_calls,
                     _FEATURES, _FCMP_OK, _sig_return, _scan_body)

# spad 地址一律用**字索引**（与硬件 ld/st 的 imm、模型层的 bank/word 一致）
BASE_IN = 0
BASE_OUT = 256
BASE_CONST = 128
WORD_BYTES = 4                 # spad 字宽：32 位
MAX_MEMSET_WORDS = 1024        # memset 超过这个字数就不值得展开，直接留给主机
MAX_SCATTER_WORDS = 64         # scatter 写回展开成谓词化写的地址数上限

# 嵌套循环展开的「跨轮内存值」栈：外层 cross 展开把每轮写回 select 合并后的
# 最新值放进这里，内层（k 自环、body 链）的 load 前递时叠加——否则 len 的
# 第 j+1 轮读 x 会读到 spad 原值而不是第 j 轮的结果。栈层越深优先级越低。
KNOWN_STACK: list[dict] = []
DEFAULT_MAX_UNROLL = 64        # 单函数循环展开轮数上限（可由 --max-unroll 覆盖）
# 运行期全局表在 spad 里预留的字数窗口（见 §5 / _dyn_global_read）。s_tw 这类
# 表声明了几千字，整个排进 spad 会超出 10 位 imm 寻址；内核实际只读一段。
# 64 字对 s_tw（2 字/元素）够 32 个旋转因子，同时给路由中转/段间传递区留量。
RT_WINDOW_WORDS = 64


_OPERAND = r"%[\w.]+|[-+]?\d+\.\d+(?:e[-+]\d+)?|0x[0-9A-Fa-f]+"


_LITERAL_SENTINEL = 1e11   # 超过这个量级的字面量只可能是 C 里的哨兵（1e12/1e30）


def _sat_literal(x: float) -> float:
    """哨兵常量饱和：CGRA 的 spad 字是 Q 定点（int32），1e12/1e30 没有编码。

    demap 用 `best0 = 1e30` 当"无穷大"初值，这类值只需要"比任何真实值都
    大"的比较语义；饱和到 sx16 上限（32767）后语义不变，还能让它参与乘法
    （乘法操作数必须是有符号 16 位）。1e11 以下的值原样保留，避免误伤真实
    大常量（那些本来就该走回滚）。
    """
    if x != x:                                  # NaN
        return 0.0
    if x in (float("inf"), float("-inf")) or abs(x) > _LITERAL_SENTINEL:
        if x == 0:
            return 0.0
        return 4.0 if x > 0 else -4.0
    return x


def _val(token: str, vals: dict, em: Emitter) -> V:
    token = token.strip()
    if token.startswith("%"):
        if token not in vals:
            raise RuntimeError("未定义的值 %s" % token)
        v = vals[token]
        if isinstance(v, tuple):
            raise RuntimeError("结构体值 %s 不能直接参与标量运算（先 extractvalue）" % token)
        return v
    if token.startswith("0x"):                 # LLVM 的 double 位模式
        import struct
        raw = struct.unpack("<d", struct.pack("<Q", int(token, 16)))[0]
    else:
        raw = float(token)
    sx = _sat_literal(raw)
    v = em.const(sx)
    if sx != raw:
        # 饱和值给单点区间 + kconst：_mul_operand 的哨兵分支据此放行
        v = V(v.node, v.q, sx, sx, v.site, kconst=True)
    return v


def _wide_mul_const(a: V, b: V, em: Emitter):
    """i64 乘法里的超大常量操作数改写：c = c' << j（c' 落进 sx16）。

    `wl_q16_mul` 的内联形态是 `(int64_t)x * C >> 16`，C 可能是 Q16 定标因子
    49152（0.75），本身超出 sx16 的 32767 上限。把常量按二进制尾零拆成
    `x * c'` 再左移 j 位；只有中间值与移位结果都保证落在 32 位机器字内时
    才改写，语义逐位等价、两个乘法操作数都回到 sx16 范围。

    返回改写后的 V；不可安全改写时返回 None，调用方维持原有报错路径。
    """
    for const, other in ((a, b), (b, a)):
        if const.q != 0 or const.lo != const.hi or not math.isfinite(const.lo):
            continue
        c = int(const.lo)
        if abs(c) <= MUL_MAX:
            continue
        j = (abs(c) & -abs(c)).bit_length() - 1     # 常量最低为 1 的位
        if not 1 <= j < 31:
            continue
        c2 = c >> j
        if abs(c2) > MUL_MAX or other.q != 0:
            continue
        if not (math.isfinite(other.lo) and math.isfinite(other.hi)):
            continue
        peak = max(abs(other.lo), abs(other.hi))
        if peak > MUL_MAX or peak * abs(c2) * (1 << j) > INT32_MAX:
            continue
        return em.shl_bits(em.mul(other, em._iconst(c2)), j)
    return None


# ===== lower_function 主 lowering（58..~3180，单函数 + 闭包闭包集） =====
# 下面的 13 个分节是同一次机械重构的导航注释：闭包共享大量局部状态
# （nodes/lang/em/vals/loops），无法在不改逻辑的前提下拆成独立函数，
# 因此保留单函数形态，只按自然边界立横幅。
def lower_function(sig: str, body: list[str], name: str,
                   ranges: dict | None = None,
                   hints: dict | None = None,
                   lenient: bool = False,
                   types: dict | None = None,
                   globals: dict | None = None,
                   max_unroll: int = DEFAULT_MAX_UNROLL,
                   inwords: dict[str, int] | None = None,
                   runtime_sources: dict[str, str] | None = None,
                   hw_loop: bool = False,
                   indirect_spad: bool | None = None,
                   spad_words: int | None = None) -> Lang:
    # spad 间接 ld/st 的使能：调用方可显式注入（model.store['spad'].indirect），
    # 命令行路径用环境变量 CGRA_SPAD_IND=1 打开（CLI 尚未接模型字段）。
    if indirect_spad is None:
        indirect_spad = os.environ.get("CGRA_SPAD_IND", "").strip().lower() in (
            "1", "true", "on", "yes")
    if spad_words is None:
        try:
            spad_words = int(os.environ.get("CGRA_SPAD_WORDS", DEFAULT_SPAD_WORDS))
        except ValueError:
            spad_words = DEFAULT_SPAD_WORDS
    em = Emitter(hints, indirect_spad=indirect_spad, spad_words=spad_words)
    em._next_const = BASE_CONST
    params = _params(sig, name)
    ptr_params = [p for p in params if p[0].endswith("*")]
    scalar_params = [p for p in params if not p[0].endswith("*")]
    # 指针元素类型：i8/i16 数组按「1 元素 1 字」布局，默认区间按类型给，
    # 否则运行期下标读会被当成 [-1,1] 的浮点量（见 P2.G1a §2.2）。
    ptr_elem = {"%" + str(idx): ty[:-1] for ty, idx in ptr_params}

    # __builtin_assume 的区间（P2.G1a T5）：只认简单的 icmp + llvm.assume，
    # 支持 ult/ule/slt/sle/sgt/sge 与同一变量的多条约束交集。assume 行本身
    # 不生成硬件节点；只用于给动态下标/标量定范围。
    _cond = {}
    for _ln in body:
        _m = re.match(r"\s*(%\w+) = icmp (u|s)(lt|le|gt|ge) i\d+ (%\w+), (-?\d+)$", _ln)
        if _m:
            _cond[_m.group(1)] = (_m.group(2) + _m.group(3), _m.group(4), int(_m.group(5)))
    assume_ranges = {}
    for _ln in body:
        if "@llvm.assume" not in _ln:
            continue
        _cm = re.search(r"i1 (%\w+)", _ln)
        _c = _cond.get(_cm.group(1)) if _cm else None
        if not _c:
            continue
        _pred, _var, _k = _c
        _lo, _hi = assume_ranges.get(_var, (-10**18, 10**18))
        if _pred == "ult":
            _lo, _hi = max(_lo, 0), min(_hi, _k - 1)
        elif _pred == "ule":
            _lo, _hi = max(_lo, 0), min(_hi, _k)
        elif _pred == "slt":
            _hi = min(_hi, _k - 1)
        elif _pred == "sle":
            _hi = min(_hi, _k)
        elif _pred == "sgt":
            _lo = max(_lo, _k + 1)
        elif _pred == "sge":
            _lo = max(_lo, _k)
        assume_ranges[_var] = (_lo, _hi)
    # 去掉 assume 调用行，避免 lower 把 llvm.assume 当未知 IR
    body = [ln for ln in body if "@llvm.assume" not in ln]

    def elem_range(key: str):
        e = ptr_elem.get(key)
        if e == "i16":
            return -32768.0, 32767.0
        if e == "i8":
            return 0.0, 255.0
        return -1.0, 1.0

    def rng(key: str, k: int = 0):
        """参数 %N 第 k 个元素的实值区间；没有 profile 时按 assume/类型/±1。"""
        r = (ranges or {}).get(key)
        if r is None:
            if key in assume_ranges:
                lo, hi = assume_ranges[key]
                return float(lo), float(hi)
            return elem_range(key)
        if r and isinstance(r[0], (list, tuple)):
            return tuple(r[min(k, len(r) - 1)])
        return tuple(r)

    # ---- 基本块划分（入口块在 clang 的 IR 里通常没有标签）
    blocks: dict[str, list[str]] = {"__entry__": []}
    cur_label = "__entry__"
    for raw_ln in body:
        ln = raw_ln.strip()
        if not ln or ln.startswith(";") or ln.startswith("!"):
            continue
        lm = re.match(r"^([-\w.$]+):\s*(?:;.*)?$", ln)
        if lm:
            cur_label = lm.group(1)
            blocks[cur_label] = []
            continue
        blocks[cur_label].append(ln)

    # ----- §1 基本块划分与循环识别（_succ/_dist/_merge_of/_phi_pairs/
    #       _loop_info/_n_iter/_cross_loop_info） -----
    def _succ(label: str) -> list[str]:
        lst = blocks.get(label) or []
        if not lst:
            return []
        term = lst[-1]
        m = re.match(r"br label %([-\w.$]+)(?:,\s*!.*)?$", term)
        if m:
            return [m.group(1)]
        m = re.match(r"br i1 .*?, label %([-\w.$]+), label %([-\w.$]+)"
                     r"(?:,\s*!.*)?$", term)
        if m:
            return [m.group(1), m.group(2)]
        return []

    def _dist(start: str, avoid: str | None = None) -> dict[str, int]:
        d = {start: 0}
        q = [start]
        while q:
            x = q.pop(0)
            for s in _succ(x):
                if s != avoid and s not in d:
                    d[s] = d[x] + 1
                    q.append(s)
        return d

    def _merge_of(a: str, b: str, avoid: str | None = None) -> str:
        """if/else 的汇合块：两条分支最早共同到达的基本块。

        `avoid` 是分支块本身：循环里的分支不能沿回边走，否则会把已经执行过
        的块（如 then 分支入口）当成汇合点。
        """
        da, db = _dist(a, avoid), _dist(b, avoid)
        common = set(da) & set(db)
        if not common:
            raise RuntimeError("if/else 两条分支没有汇合点：控制流未结构化，只能留给主机")
        return min(common, key=lambda x: (da[x] + db[x], da[x]))

    def _norm_lb(lb: str) -> str:
        """未加标签的入口块在 IR 里按编号引用（%1/%2/…，编号取决于参数个数）。"""
        if lb not in blocks and "__entry__" in blocks:
            return "__entry__"
        return lb

    def _phi_pairs(ln: str):
        """phi → (目标名, 类型, [(操作数, 前驱块), ...])，前驱个数不限。"""
        m = re.match(r"(%[\w.]+) = phi ([\w%.*]+|\{[^}]*\}) (.+)$", ln)
        pairs = [pm.groups() for pm in
                 re.finditer(r"\[ (.+?), %([-\w.$]+) \]", m.group(3))] if m else []
        if not pairs:
            raise RuntimeError("无法解析 phi：%s" % ln[:60])
        return (m.group(1), m.group(2),
                [(op.strip(), _norm_lb(lb)) for op, lb in pairs])

    def _loop_info(block: str, instrs: list[str]):
        """解析「单块自环 + 整数归纳变量 + 上界」的规范计数循环。"""
        if not instrs:
            return None
        bm = re.match(r"br i1 (%[\w.]+), label %([-\w.$]+), label %([-\w.$]+)"
                      r"(?:,\s*!.*)?$", instrs[-1])
        if bm is None or block not in (bm.group(2), bm.group(3)):
            return None
        cond = bm.group(1)
        cmp_ln = next((ln for ln in instrs if ln.startswith(cond + " = icmp ")), None)
        if cmp_ln is None:
            return None
        cm = re.match(r"%s = icmp (\w+) i\d+ (.+?), (.+)$" % re.escape(cond), cmp_ln)
        if cm is None:
            return None
        pred, lhs, rhs = cm.group(1), cm.group(2).strip(), cm.group(3).strip()
        if pred not in ("slt", "ult", "sle", "ule", "eq", "ne",
                        "sgt", "ugt", "sge", "uge"):
            return None
        # 条件左边可能是归纳变量本身，也可能是它的自增结果（clang 的旋转形式）
        step, base = 1, lhs
        pre_cmp = False
        add_ln = next((ln for ln in instrs if ln.startswith(lhs + " = add ")), None)
        if add_ln is not None:
            am = re.match(re.escape(lhs) + r" = add (?:nuw |nsw )*i\d+ (%[\w.]+), (-?\d+)$",
                          add_ln)
            if am is None:
                return None
            base, step = am.group(1), int(am.group(2))
        if pred in ("eq", "ne"):
            # do-while 计数：第 j 轮执行 ⇔ j < 上界（入口另有 n > 0 的守卫）
            if step != 1:
                return None
            # 比较的是归纳变量**旧值**（lhs == base，即 icmp 用了 phi 而非自增
            # 结果）：语义是 do{...}while(k==K)，比标准计数多执行一轮。
            pre_cmp = (base == lhs)
            offset = 0
        else:
            offset = step if base != lhs else 0
        pairs = None
        for ph in instrs:
            if " = phi " not in ph:
                continue
            try:
                pname, _, pp = _phi_pairs(ph)
            except RuntimeError:
                return None
            if len(pp) != 2:                # 规范循环头只有 preheader 与回边
                return None
            if pname == base:
                pairs = pp
                break
        if pairs is None:
            return None
        nxt = next((op for op, lb in pairs if lb == block), None)
        ini = next((op for op, lb in pairs if lb != block), None)
        if nxt is None or ini is None:
            return None
        # 实际步长：回边值就是归纳变量加一个常量（递减循环这里是负数）
        dstep = None
        dm = re.match(r"add (?:nuw |nsw )*i\d+ %[\w.]+, (-?\d+)$", defs.get(nxt, ""))
        if dm is not None:
            dstep = int(dm.group(1))
        elif add_ln is not None:
            dstep = step
        return {"block": block, "instrs": instrs, "cond": cond, "pred": pred,
                "base": base, "nxt": nxt, "ini": ini, "offset": offset,
                "step": step, "pairs": pairs, "rhs": rhs,
                "dstep": dstep, "desc": pred in ("sgt", "ugt", "sge", "uge"),
                "pre_cmp": pre_cmp,
                "ini_const": bool(re.match(r"-?\d+$", ini))}

    def _n_iter(pred: str, init_i: int, offset: int, hi: float) -> int:
        """上界取 hi 时最多要展开几轮（上界是整数，profile 区间带的余量要先削掉）。"""
        hi = math.floor(hi)
        if pred in ("eq", "ne"):
            return max(0, int(hi) - init_i)
        avail = hi - init_i - offset
        return max(0, int(math.ceil(avail)) if pred in ("slt", "ult")
                   else int(math.floor(avail)) + 1)

    def _n_iter_rt(pred: str, start: V, offset: int, bv: V, dstep) -> int:
        """运行期初值时的最坏迭代次数（在初值区间里取最不利的一端）。

        递减循环（>、>=）与 do-while 计数（eq、ne）按实际步长算；步长不是 ±1
        的计数循环没法换算成「轮数」，直接交给主机。
        """
        if pred in ("eq", "ne"):
            if dstep not in (1, -1):
                raise RuntimeError("计数循环的自增步长不是 ±1，无法确定轮数")
            if dstep > 0:
                if start.hi > bv.lo:
                    raise RuntimeError("计数循环收敛不了：初值可能已经越过终点")
                return max(0, int(math.ceil(bv.lo - start.lo)))
            if start.lo < bv.hi:
                raise RuntimeError("计数循环收敛不了：初值可能已经越过终点")
            return max(0, int(math.ceil(start.hi - bv.hi)))
        if dstep is None or abs(int(dstep)) != 1:
            raise RuntimeError("循环的步长不是 ±1 的常量，无法确定轮数")
        # 旋转后的循环把条件放在块尾：条件不成立的那一轮也执行过块体，
        # 块内定义的值（可能被出口 phi 引用）必须算出来，所以多展开一轮
        # 并用恒假掩码把写回挡住。
        if int(dstep) < 0:
            avail = start.hi - bv.lo + offset
            return max(0, int(math.floor(avail)) + 1)
        avail = bv.hi - start.lo - offset
        return max(0, int(math.ceil(avail)) + 1)

    defs: dict[str, str] = {}
    for ln in body:
        dm = re.match(r"\s*(%[\w.]+) = (.+)$", ln)
        if dm:
            defs[dm.group(1)] = dm.group(2).strip()

    def _base_name(tok: str) -> str:
        """沿 zext/sext/trunc 链找到最底层的值名（循环上界常是 i32 扩成 i64）。"""
        for _ in range(8):
            m = re.match(r"(?:zext|sext|trunc) i\d+ (%[\w.]+) to i\d+$",
                         defs.get(tok, ""))
            if not m:
                return tok
            tok = m.group(1)
        return tok

    def _reaches(src: str, dst: str, avoid: str | None = None) -> bool:
        seen_ = set()
        stack = [src]
        while stack:
            x = stack.pop()
            if x == dst:
                return True
            if x in seen_ or x == avoid:
                continue
            seen_.add(x)
            stack.extend(_succ(x))
        return False

    def _cross_loop_info(header: str, step_vals: dict | None = None):
        """识别跨两块的规范计数循环。

        `step_vals` 是 lowering 的当前值环境：SSA 步长（i += len，len 是外层
        乘性归纳）只有外层展开后才是单点常量。early scan 没有它——此时识别
        失败，由 _loose_range 兜底给出保守范围。
        """
        """识别跨两块的规范计数循环。

        形态一（while）：header 带 phi 和条件 br，body 最后无条件跳回 header。
        形态二（do-while）：header 只有 phi + 无条件 br，条件 br 在 latch。
        归纳变量在 header 的 phi 里，比较在 header 或 latch。
        """
        hin = blocks.get(header) or []
        if not hin or " = phi " not in hin[0]:
            return None
        # 回边块必须从 header 可达（排除从 preheader 直接跳进 header 的边），
        # 且 header 支配它——嵌套循环的外层 header 会无条件 br 到内层 header，
        # 可达性区分不了，支配关系才能把「顺序进入」和「回边」分开。
        def _dominates(a: str, b: str) -> bool:
            if a == b:
                return True
            seen_: set[str] = set()
            stack_: list[str] = ["__entry__"]
            while stack_:
                x = stack_.pop()
                if x in seen_ or x == a:
                    continue
                seen_.add(x)
                if x == b:
                    return False
                stack_.extend(_succ(x))
            return True

        latches = [b for b in blocks
                   if b != header and header in _succ(b)
                   and _reaches(header, b) and _dominates(header, b)]
        if len(latches) != 1:
            return None
        latch = latches[0]
        lin = blocks.get(latch) or []
        if not lin:
            return None
        head_cond = None
        head_branch = None
        lm = re.match(r"br i1 (%[\w.]+), label %([-\w.$]+), label %([-\w.$]+)"
                      r"(?:,\s*!.*)?$", lin[-1])
        if lm and header in (lm.group(2), lm.group(3)):
            # do-while：条件在 latch。header 可以是单一后继，也可以带守卫
            #（假边直接到 latch、真边进块体）——clang 常把
            # `for (...) { if (g) { 内层循环 } ... }` 降成这种多块循环。
            cond = lm.group(1)
            exit_l = lm.group(3) if lm.group(2) == header else lm.group(2)
            hm = re.match(r"br label %([-\w.$]+)(?:,\s*!.*)?$", hin[-1])
            if hm is not None:
                body = hm.group(1)
            else:
                hb = re.match(r"br i1 (%[\w.]+), label %([-\w.$]+), label %([-\w.$]+)"
                              r"(?:,\s*!.*)?$", hin[-1])
                if hb is None:
                    return None
                a, b = hb.group(2), hb.group(3)
                if a == latch and b != latch:
                    body, head_cond = b, hb.group(1)
                elif b == latch and a != latch:
                    body, head_cond = a, hb.group(1)
                elif a != latch and b != latch:
                    # header 内部还有结构化分支：两臂汇合后再走到 latch
                    body = _merge_of(a, b, avoid=header)
                    head_branch = (hb.group(1), a, b)
                else:
                    return None
                if head_branch is None and not _reaches(body, latch, avoid=header):
                    return None
            mode, where = "do", latch
        else:
            hm = re.match(r"br i1 (%[\w.]+), label %([-\w.$]+), label %([-\w.$]+)"
                          r"(?:,\s*!.*)?$", hin[-1])
            if hm is None:
                return None
            cond = hm.group(1)
            a, b = hm.group(2), hm.group(3)
            if _reaches(a, latch, avoid=header) and not _reaches(b, latch, avoid=header):
                body, exit_l = a, b
            elif _reaches(b, latch, avoid=header) and not _reaches(a, latch, avoid=header):
                body, exit_l = b, a
            else:
                return None
            mode, where = "while", header
        cmp_ln = next((ln for ln in blocks.get(where, [])
                       if ln.startswith(cond + " = icmp ")), None)
        if cmp_ln is None:
            return None
        cm = re.match(r"%s = icmp (\w+) i\d+ (.+?), (.+)$" % re.escape(cond), cmp_ln)
        if cm is None:
            return None
        pred, lhs, rhs = cm.group(1), cm.group(2).strip(), cm.group(3).strip()
        if pred not in ("slt", "ult", "sle", "ule", "eq", "ne", "sgt", "sge"):
            return None
        # 归纳步长三种形态：
        #   add %i, <常量>        —— 常量加法步长
        #   add %i, %s            —— SSA 步长：外层循环展开后是单点常量（vals 查表）
        #   shl %i, k             —— 乘性归纳（len <<= 1，FFT 的 len 循环）
        step, base, kind, mul = 1, lhs, "add", 0
        am = re.match(r"add (?:nuw |nsw )*i\d+ (%[\w.]+), (-?\d+)$", defs.get(lhs, ""))
        if am is not None:
            base, step = am.group(1), int(am.group(2))
        else:
            am2 = re.match(r"add (?:nuw |nsw )*i\d+ (%[\w.]+), (%[\w.]+)$",
                           defs.get(lhs, ""))
            if am2 is not None:
                # 步长在前/在后两种顺序都试；只有 vals 里是单点常量才认
                for cand in (am2.group(2), am2.group(1)):
                    sv = (step_vals or {}).get(cand)
                    if (sv is not None and sv.lo == sv.hi
                            and math.isfinite(sv.lo)
                            and float(sv.lo).is_integer() and sv.lo != 0):
                        base, step = am2.group(1), int(sv.lo)
                        break
            if base == lhs:
                sm = re.match(r"shl (?:nuw |nsw )*i\d+ (%[\w.]+), (\d+)$",
                              defs.get(lhs, ""))
                if sm is not None and int(sm.group(2)) > 0:
                    base, kind = sm.group(1), "mul"
                    mul = 1 << int(sm.group(2))
        if pred in ("eq", "ne"):
            if step != 1:
                return None
            offset = 0
        else:
            offset = step if base != lhs else 0
        pairs = None
        for ph in hin:
            if " = phi " not in ph:
                break
            try:
                pname, _, pp = _phi_pairs(ph)
            except RuntimeError:
                return None
            if len(pp) != 2:                # 规范循环头只有 preheader 与回边
                return None
            if pname == base:
                pairs = pp
                break
        if pairs is None:
            return None
        nxt = next((op for op, lb in pairs if lb == latch), None)
        ini = next((op for op, lb in pairs if lb != latch), None)
        if nxt is None or ini is None or not re.match(r"-?\d+$", ini):
            return None
        # 旧值比较的 do-while：clang 把 `for (k = 0; k < 2; k++)` 降成
        # `latch: %n = k + 1; icmp eq %k, 0`——比较的是**进入本轮前**的归纳
        # 值（%k 而非 %n），比标准计数多执行一轮；展开期掩码恒真。
        # 不认它 demap 的 k 循环只跑 1 轮，llr 少写一半、地址区间也偏小。
        pre_cmp = (pred in ("eq", "ne") and base == lhs)
        header_body = [ln for ln in hin[:-1]
                       if " = phi " not in ln and not ln.startswith(cond + " = ")]
        latch_body = [ln for ln in lin[:-1]
                      if " = phi " not in ln
                      and not ln.startswith(cond + " = ")
                      and not ln.startswith(nxt + " = ")]
        return {"mode": mode, "header": header, "latch": latch, "body": body,
                "exit": exit_l, "cond": cond, "pred": pred, "base": base,
                "nxt": nxt, "ini": ini, "offset": offset, "step": step,
                "kind": kind, "mul": mul, "pre_cmp": pre_cmp,
                "rhs": rhs, "header_body": header_body, "latch_body": latch_body,
                "head_cond": head_cond, "head_branch": head_branch}

    # ----- §2 指针/GEP 扫描与 alloca 登记（第一遍） -----
    # 第一遍：找出每个指针参数的访问范围，以及它是输入还是输出
    max_idx: dict[str, int] = {}
    read: set[str] = set()
    write: set[str] = set()
    alloca_words: dict[str, int] = {}            # %a -> 字数（局部数组映射到 spad 暂存区）
    ptr_off: dict[str, tuple[str, int]] = {}     # %gep -> (基址名, 字偏移)
    # 动态访问：%p -> (基址名, ((索引值, 字权重), ...), 字段字偏移, 是否按整数解释)
    # 多维数组（a[i][j]）会有多个索引项，地址 = 基址 + 字段偏移 + Σ 索引×权重。
    dyn_ptr: dict[str, tuple[str, tuple[tuple[str, int], ...], int, bool]] = {}
    # 全局常量表的运行期下标读：%gep -> (全局名, 索引 token)
    # clang 把 switch 降成「边界检查 + 查表」，表本身是 [N x i64] 常量数组。
    dyn_glob: dict[str, tuple[str, str]] = {}
    # memset 的来源：%p = bitcast T* %q to i8* → %p 等价于 %q
    ptr_alias: dict[str, str] = {}
    # memset 目标的字节偏移：%p = gep i8, i8* %q, byte_off
    ptr_byte: dict[str, tuple[str, int]] = {}

    def _flat_ptr(tok: str) -> tuple[str, int]:
        """沿 bitcast / i8 GEP 链找到根基址与字节偏移。"""
        off = 0
        for _ in range(8):
            if tok in ptr_byte:
                tok, k = ptr_byte[tok]
                off += k
            elif tok in ptr_alias:
                tok = ptr_alias[tok]
            else:
                break
        return tok, off
    # 已知定长结构体的字数（复数 = re/im 两个 double）。这类 alloca 不是
    # "变长"，只是类型不是 double/i32；死变量/unused buffer 也要登记，
    # 否则 lower_instr 会把它们误判成变长 alloca 而拒绝整个函数。
    _struct_words = {"%struct.wl_ph_c": 2}
    for ln in body:
        am = re.match(r"\s*(%\w+) = alloca (?:\[(\d+) x (?:double|i32)\]|(?:double|i32))"
                      r"(?:, align \d+)?$", ln)
        if am:
            alloca_words[am.group(1)] = int(am.group(2) or 1)
            continue
        sm = re.match(r"\s*(%\w+) = alloca (%struct\.[\w.]+)(?:, align \d+)?$", ln)
        if sm and sm.group(2) in _struct_words:
            alloca_words[sm.group(1)] = _struct_words[sm.group(2)]
            continue
        bm = re.match(r"\s*(%\w+) = bitcast [\w.*%]+ (%\w+) to i8\*$", ln)
        if bm:
            ptr_alias[bm.group(1)] = bm.group(2)
            continue
        bg = re.match(r"\s*(%\w+) = getelementptr inbounds i8, i8\* (%\w+), "
                      r"i(?:32|64) (-?\d+)$", ln)
        if bg:
            base, k = bg.group(2), int(bg.group(3))
            ptr_byte[bg.group(1)] = (base, k)
            # 参数本身就是 i8* 数组时，一个 byte 元素占一个 SPAD 字：
            # 同时登记为 word GEP，供 load/store 解析（P2.G1a T1）。
            if ptr_elem.get(base) == "i8":
                ptr_off[bg.group(1)] = (base, k)
                max_idx[base] = max(max_idx.get(base, 0), k)
            continue
        mm = re.match(r"\s*(?:tail\s+)?call void @llvm\.memset\.p0i8\.i(?:32|64)\("
                      r"i8\* [^,]*?(%\w+)[^,]*, i8 (-?\d+), i(?:32|64) (\d+), i1 \w+\)", ln)
        if mm:
            val, size = int(mm.group(2)), int(mm.group(3))
            base, boff = _flat_ptr(mm.group(1))
            # 只支持按字整对齐的清零；其它形式留给 lowering 报错（函数留给主机）
            if (val == 0 and size > 0 and boff % WORD_BYTES == 0
                    and size % WORD_BYTES == 0
                    and size // WORD_BYTES <= MAX_MEMSET_WORDS):
                write.add(base)
                max_idx[base] = max(max_idx.get(base, 0),
                                    (boff + size) // WORD_BYTES - 1)
            continue
        ag = re.match(r"\s*(%\w+) = getelementptr inbounds \[(\d+) x (double|i32)\], "
                      r"\[\d+ x (?:double|i32)\]\* %(\w+), i64 0, i64 (\d+)$", ln)
        if ag:
            ptr_off[ag.group(1)] = ("%" + ag.group(4), int(ag.group(5)))
            continue
        adg = re.match(r"\s*(%\w+) = getelementptr inbounds \[(\d+) x (double|i32)\], "
                       r"\[\d+ x (?:double|i32)\]\* %(\w+), i64 0, i64 (%\w+)", ln)
        if adg:
            # 局部数组的运行时下标：大小编译期已知，等价于固定地址读 + 选择链
            dyn_ptr[adg.group(1)] = ("%" + adg.group(4),
                                     ((adg.group(5), 1),), 0,
                                     adg.group(3) == "i32")
            continue
        if " = getelementptr inbounds " in ln:
            gp = _gep_parts(ln)
            if gp is not None and gp[1].startswith("@"):
                t_txt, bt, idxs = gp
                dst = ln.split(" = ", 1)[0].strip()
                if idxs is None:
                    # 全局常量表的运行期下标：支持 [N x 标量] 与 [N x struct]
                    # 两种。结构体的字段序号决定元素内的字偏移。
                    g = (globals or {}).get(bt[1:])
                    toks = re.findall(r"i\d+ (%[\w.]+|-?\d+)",
                                      ln.split(bt, 1)[1])
                    if (g is not None and toks and toks[0] == "0"
                            and len(toks) in (2, 3, 4)):
                        # toks = [外层 0, 下标, (字段/内层下标), ...]
                        # 多动态下标（如 i8 二维表 s_ginv[m][k]）：按元素
                        # 内层大小算权重，合成线性下标 Σtok*weight。
                        dyn_toks = [t for t in toks[1:] if t.startswith("%")]
                        if not dyn_toks:
                            raise RuntimeError(
                                "全局常量表索引不是动态值：%s" % ln[:60])
                        woff = 0
                        if len(toks) == 3 and toks[2].isdigit() \
                                and g.get("fields"):
                            fi = int(toks[2])
                            if fi < len(g["fields"]):
                                woff = g["fields"][fi][0]
                        if len(dyn_toks) == 1:
                            dyn_glob[dst] = (bt, toks[1], woff)
                        else:
                            # 权重：首维按内层元素数（n_inner）。i8 二维表
                            # [5 x [16 x i8]] 的 n=5、内层 16 字。
                            inner = g.get("inner_len") or 1
                            terms = [(toks[1], inner), (toks[2], 1)]
                            dyn_glob[dst] = (bt, terms, woff)
                        continue
                    raise RuntimeError(
                        "全局常量表的动态下标暂不支持：%s" % ln[:60])
                # struct* 的 GEP 交给下面的 sg 分支统一处理（它要对第一个索引
                # 按结构体数组算权重；这里 idxs[1:] 会错误丢掉数组索引）。
                if not t_txt.strip().startswith("%struct."):
                    ptr_off[dst] = (bt, gep_words(_parse_type(t_txt), idxs[1:],
                                                  types or {}))
                    continue
        sg = re.match(r"\s*(%[\w.]+) = getelementptr inbounds (%struct\.[\w.$]+), "
                      r"%struct\.[\w.$]+\* %(\w+), i64 (-?\d+|%[\w.]+)(.*)$", ln)
        if sg:
            first = sg.group(4)
            rest = ", i64 " + first + sg.group(5)
            dst, tname, base = (sg.group(1), sg.group(2),
                                "%" + sg.group(3))
            st = (types or {}).get(tname)
            if st is None:
                raise RuntimeError("IR 里没有结构体定义 %s" % tname)
            toks = re.findall(r"i(?:32|64) (%[\w.]+|-?\d+)", rest)
            cur, off = st, 0
            terms: list[tuple[str, int]] = []
            tail, is_int = 0, False
            for ti, t in enumerate(toks):
                cur = _deref_type(cur, types or {})
                if ti == 0 and cur[0] == "struct":
                    # struct* 的第一个索引永远是「第几个结构体」（数组索引），
                    # 无论常量（循环展开后 i64 0/1/2）还是运行期值（i64 %i）。
                    # 权重是整个结构体的字数；常量索引累加到 off，动态的进 terms。
                    sw = type_words(cur, types or {})
                    if t.startswith("%"):
                        terms.append((t, sw))
                    else:
                        off += int(t) * sw
                    continue
                if t.startswith("%"):
                    if cur[0] == "struct":
                        terms.append((t, type_words(cur, types or {})))
                        continue
                    if cur[0] != "array":
                        raise RuntimeError("动态下标只能用于数组字段")
                    terms.append((t, type_words(cur[2], types or {})))
                    is_int = cur[2] == ("scalar", "i32")
                    cur = cur[2]
                    continue
                if cur[0] == "struct":
                    i = int(t)
                    if i < 0 or i >= len(cur[1]):
                        raise RuntimeError("结构体字段下标越界：%d" % i)
                    delta = sum(type_words(f, types or {}) for f in cur[1][:i])
                    cur = cur[1][i]
                elif cur[0] == "array":
                    delta = int(t) * type_words(cur[2], types or {})
                    cur = cur[2]
                else:
                    raise RuntimeError("结构体字段是主机指针或标量，无法再取下标")
                if not terms:
                    off += delta
                else:
                    tail += delta
            if not terms:
                ptr_off[dst] = (base, off)
                max_idx[base] = max(max_idx.get(base, 0), off)
            else:
                dyn_ptr[dst] = (base, tuple(terms), off + tail, is_int)
            continue
        g = re.match(r"\s*(%\w+) = getelementptr inbounds double, double\* %(\w+), i64 (\d+)", ln)
        if g:
            base, k = "%" + g.group(2), int(g.group(3))
            ptr_off[g.group(1)] = (base, k)
            max_idx[base] = max(max_idx.get(base, 0), k)
            continue
        dg = re.match(r"\s*(%\w+) = getelementptr inbounds double, double\* %(\w+), i64 (%\w+)", ln)
        if dg:
            dyn_ptr[dg.group(1)] = ("%" + dg.group(2), ((dg.group(3), 1),), 0, False)
            continue
        g32 = re.match(r"\s*(%\w+) = getelementptr inbounds i32, i32\* %(\w+), i64 (\d+)", ln)
        if g32:
            base, k = "%" + g32.group(2), int(g32.group(3))
            ptr_off[g32.group(1)] = (base, k)
            max_idx[base] = max(max_idx.get(base, 0), k)
            continue
        # i8/i16 常量 GEP：1 元素 1 字；必须先于动态 d8/d16 匹配，否则
        # `i64 1` 会被当成动态下标（P2.G1a T1）。
        for _ty in ("i8", "i16"):
            _gm = re.match(r"\s*(%\w+) = getelementptr inbounds " + _ty +
                           r", " + _ty + r"\* %(\w+), i64 (\d+)", ln)
            if _gm:
                base, k = "%" + _gm.group(2), int(_gm.group(3))
                ptr_off[_gm.group(1)] = (base, k)
                max_idx[base] = max(max_idx.get(base, 0), k)
                break
        else:
            _gm = None
        if _gm is not None:
            continue
        d32 = re.match(r"\s*(%\w+) = getelementptr inbounds i32, i32\* %(\w+), i64 (%\w+)", ln)
        if d32:
            dyn_ptr[d32.group(1)] = ("%" + d32.group(2), ((d32.group(3), 1),), 0, True)
            continue
        d8 = re.match(r"\s*(%\w+) = getelementptr inbounds i8, i8\* %(\w+), i64 (%\w+)", ln)
        if d8:
            # i8 参数数组按「1 字节占 1 个 spad 字」布局（浪费 3/4 空间换正确性）
            dyn_ptr[d8.group(1)] = ("%" + d8.group(2), ((d8.group(3), 1),), 0, True)
            continue
        d16 = re.match(r"\s*(%\w+) = getelementptr inbounds i16, i16\* %(\w+), i64 (%\w+)", ln)
        if d16:
            # i16 输出数组（demap 的 llr）：1 元素 1 字
            dyn_ptr[d16.group(1)] = ("%" + d16.group(2),
                                     ((d16.group(3), 1),), 0, True)
            continue
        ld = re.search(r"load (?:double|i32|i16|i8|i1), "
                       r"(?:double|i32|i16|i8|i1)\* %(\w+)", ln)
        if ld:
            read.add("%" + ld.group(1))
        st = re.search(r"store (?:double|i32|i16|i8|i1) "
                       r"(?:%[\w.]+|true|false|[-+]?\d+\.\d+(?:e[-+]\d+)?|0x[0-9A-Fa-f]+|-?\d+), "
                       r"(?:double|i32|i16|i8|i1)\* %(\w+)", ln)
        if st:
            write.add("%" + st.group(1))


    # ----- §3 循环次数与下标边界（_loop_n_iter/_tok_bound） -----
    def _loop_n_iter(info: dict, hi: float) -> int:
        """循环展开轮数（编译期初值）：early scan 与两个展开器共用同一公式。

        旋转 do-while 第 0 轮恒执行（preheader 进入），latch 用归纳后的值判定
        下一轮，因此轮数 = 1 + #{j>=1: cont(ind_j)}，且 cont(ind_0) 为假时 0 轮。
        eq/ne 计数循环保留既有公式；乘性（shl）归纳 ind_j = ini*mul^j。
        """
        pred = info["pred"]
        ini = int(info["ini"])
        if pred in ("eq", "ne"):
            if info.get("pre_cmp"):
                # 旧值比较的 do-while（`do {...} while (k == K)` 语义）：
                # 第 0 轮恒执行；只有 ini == K 时 latch 才再多来一轮。
                # demap 的 `for (k = 0; k < 2; k++)` 就是 ini==K==0 → 2 轮。
                return 2 if ini == int(round(hi)) else 1
            off_eff = 0 if info.get("head_cond") else info.get("offset", 0)
            return _n_iter(pred, ini, off_eff, hi)
        if info.get("kind") == "mul":
            mul_k = info.get("mul", 2)

            def ind(j: int) -> int:
                return ini * (mul_k ** j)
        else:
            st_ = info.get("step", 1)

            def ind(j: int) -> int:
                return ini + j * st_

        def cont(v: int) -> bool:
            if pred in ("slt", "ult", "sge"):
                return v < hi
            if pred in ("sle", "ule", "sgt"):
                return v <= hi
            return v != hi

        if not cont(ind(0)):
            return 0
        n = 1
        j = 1
        while cont(ind(j)):
            n += 1
            j += 1
            if n > DEFAULT_MAX_UNROLL:
                break
        return n

    def _tok_bound(tok: str, depth: int = 0):
        tok = tok.strip()
        if re.match(r"-?\d+$", tok):
            return int(tok), int(tok)
        if not tok.startswith("%") or depth > 6:
            return None
        r0 = (ranges or {}).get(tok)
        if r0 is not None and not isinstance(r0[0], (list, tuple)):
            # 显式区间（--cases / --outline-bound，含子内核继承的区间）优先：
            # 它是调用方对运行期标量的真实取值约定，比静态推导更可靠。
            return (int(math.floor(r0[0])), int(math.ceil(r0[1])))
        if tok in idx_bound:
            return idx_bound[tok]
        expr = defs.get(tok)
        if not expr:
            return None
        em2 = re.match(r"(?:sext|zext|trunc) i\d+ (%[\w.]+) to i\d+$", expr)
        if em2:
            b = _tok_bound(em2.group(1), depth + 1)
            if b is not None:
                idx_bound[tok] = b
            return b
        am3 = re.match(r"(add|sub|mul) (?:nuw |nsw |exact )*i\d+ (%[\w.]+|-?\d+), "
                       r"(%[\w.]+|-?\d+)$", expr)
        if am3:
            # 下标运算的边界传播：两项相加/相减/相乘（循环展开后归纳变量是
            # 常量，嵌套循环的地址计算 i*k+j 依赖这条链把布局撑到足够大）
            ba = _tok_bound(am3.group(2), depth + 1)
            bb = _tok_bound(am3.group(3), depth + 1)
            if ba is None or bb is None:
                return None
            op = am3.group(1)
            if op == "add":
                b = (ba[0] + bb[0], ba[1] + bb[1])
            elif op == "sub":
                b = (ba[0] - bb[1], ba[1] - bb[0])
            else:
                cand = (ba[0] * bb[0], ba[0] * bb[1],
                        ba[1] * bb[0], ba[1] * bb[1])
                b = (min(cand), max(cand))
            idx_bound[tok] = b
            return b
        dm2 = re.match(r"(sdiv|udiv) (?:nuw |nsw |exact )*i\d+ (%[\w.]+|-?\d+), "
                       r"(%[\w.]+|-?\d+)$", expr)
        if dm2 and dm2.group(1) == "sdiv":
            # 整数除法的边界传播（map 的 qm/2、nb/qm 链）；除数区间可能
            # 含 0 时放弃。保守按正数域处理（下标/配置都是非负）。
            ba = _tok_bound(dm2.group(2), depth + 1)
            bb = _tok_bound(dm2.group(3), depth + 1)
            if ba is None or bb is None or bb[0] <= 0:
                return None
            b = (int(math.floor(ba[0] / bb[1])),
                 int(math.floor(max(ba[1], ba[0]) / bb[0])))
            if b[1] < b[0]:
                b = (b[1], b[0])
            idx_bound[tok] = b
            return b
        am4 = re.match(r"(ashr|shl|lshr) (?:nuw |nsw |exact )*i\d+ "
                       r"(%[\w.]+|-?\d+), (\d+)$", expr)
        if am4:
            ba = _tok_bound(am4.group(2), depth + 1)
            if ba is None:
                return None
            k_ = int(am4.group(3))
            if am4.group(1) == "shl":
                b = (ba[0] << k_, ba[1] << k_)
            elif am4.group(1) == "lshr":
                b = ((ba[0] & 0xFFFFFFFF) >> k_, (ba[1] & 0xFFFFFFFF) >> k_)
            else:                                  # ashr：算术右移
                b = (ba[0] >> k_, ba[1] >> k_)
            idx_bound[tok] = b
            return b
        mm3 = re.match(r"call i\d+ @llvm\.(s|u)(max|min)\.i\d+\(i\d+ "
                       r"(%[\w.]+|-?\d+), i\d+ (%[\w.]+|-?\d+)\)$", expr)
        if mm3:
            # llvm.smax/smin/umax/umin：两项边界的逐端点合并（k 循环上界
            # half = smax(len>>1, 1) 这条链在 FFT 里挡住了布局推断）
            ba = _tok_bound(mm3.group(3), depth + 1)
            bb = _tok_bound(mm3.group(4), depth + 1)
            if ba is None or bb is None:
                return None
            kind = mm3.group(2)
            if kind == "max":
                b = (max(ba[0], bb[0]), max(ba[1], bb[1]))
            else:
                b = (min(ba[0], bb[0]), min(ba[1], bb[1]))
            idx_bound[tok] = b
            return b
        pm4 = re.match(r"phi i\d+ \[ (-?\d+), %[-\w.$]+ \], "
                       r"\[ (%[\w.]+), %[-\w.$]+ \]$", expr)
        if pm4:
            # 计数循环的归纳变量：上界就是循环条件里比较的另一侧。
            # ——它决定了动态下标（x[i+k]）的跨度，进而决定输入区字数；
            # 不认它，指向数组的指针参数只占 1 个元素，标量槽会落进数组里。
            nxt = pm4.group(2)
            for _ln2 in body:
                cm = re.search(r"icmp \w+ i\d+ ([^,]+), (.+?)(?:,\s*!|$)", _ln2)
                if not cm:
                    continue
                lhs_, rhs_ = cm.group(1).strip(), cm.group(2).strip()
                if nxt not in (lhs_, rhs_):
                    continue
                bo = _tok_bound(rhs_ if lhs_ == nxt else lhs_, depth + 1)
                if bo is not None:
                    return (int(pm4.group(1)), max(0, bo[1]))
            return None
        lm = re.match(r"load i64, i64\* (%[\w.]+)", expr)
        if lm:
            p = lm.group(1)
            if p in dyn_glob:
                g = (globals or {}).get(dyn_glob[p][0][1:])
                if g is None or g.get("values") is None:
                    return None                  # 运行时表：下标界由循环/区间给出
                vs = [v for row in g["values"] for (_k, v) in row]
                b = (min(vs), max(vs))
            elif p in ptr_off:
                bt, k = ptr_off[p]
                g = (globals or {}).get(bt[1:]) if bt.startswith("@") else None
                if not (g and g.get("flat")):
                    return None
                b = (g["values"][k // g["elem_words"]][0][1],) * 2
            else:
                return None
            idx_bound[tok] = b
            return b
        pm = re.match(r"phi i\d+ (.+)$", expr)
        if pm:
            bs = [_tok_bound(op, depth + 1) for op in
                  re.findall(r"\[ (.+?), %[-\w.$]+ \]", pm.group(1))]
            if not bs or any(b is None for b in bs):
                # 归纳 phi 的回边操作数自引用会让递归失败；early scan 已算出
                # 它的展开区间，直接用（这是动态 GEP 布局的主要来源）。
                b = ind_range.get(tok)
                if b is None:
                    return None
                idx_bound[tok] = b
                return b
            b = (min(x[0] for x in bs), max(x[1] for x in bs))
            idx_bound[tok] = b
            return b
        sm = re.match(r"select i1 %[\w.]+, i\d+ (%[\w.]+|-?\d+), "
                      r"i\d+ (%[\w.]+|-?\d+)", expr)
        if sm:
            a, c = _tok_bound(sm.group(1), depth + 1), _tok_bound(sm.group(2), depth + 1)
            if a is None or c is None:
                return None
            b = (min(a[0], c[0]), max(a[1], c[1]))
            idx_bound[tok] = b
            return b
        return None

    # 动态下标的上界：常量、switch 值表查询，以及它们的 phi/select/位宽扩展组合。
    # clang 的 switch 会先查值表、再用 phi 落回默认值，下标区间就藏在这条链里。
    idx_bound: dict[str, tuple[int, int]] = {}

    # 有界循环：归纳变量的取值范围（动态 GEP 的数组长度要按它留足）
    ind_range: dict[str, tuple[int, int]] = {}

    # ----- §4 动态下标上界/保守归纳/指针 select（_loose_range/_reach/arms/
    #       _term_bounds/index_bounds） -----
    def _loose_range(label: str):
        """非规范循环（SSA 步长等）的保守归纳范围：首 phi ini 到比较上界。

        步长按 >=1 估计，迭代最多 (hi-ini) 轮——布局按这个留数组空间，
        保守偏大比偏小（in/out 重叠）安全。
        """
        hin = blocks.get(label) or []
        if not hin or " = phi " not in hin[0]:
            return None
        pname = ini_v = None
        for ph in hin:
            if " = phi " not in ph:
                break
            try:
                pn, _pty, pp = _phi_pairs(ph)
            except RuntimeError:
                return None
            if len(pp) != 2:
                return None
            ini_ = next((o for o, lb in pp if lb != label), None)
            if ini_ is None or not re.match(r"-?\d+$", ini_):
                return None
            pname, ini_v = pn, int(ini_)
            break
        if pname is None:
            return None
        hi_v = None
        for ln2 in defs.values():
            cm2 = re.match(r"icmp (?:s|u)(?:lt|le) i\d+ (.+?), (.+)$", ln2)
            if not cm2:
                continue
            lhs2 = cm2.group(1).strip()      # group(1)=lhs、group(2)=rhs
            am_ = re.match(r"add (?:nuw |nsw )*i\d+ (%[\w.]+), ",
                           defs.get(lhs2, ""))
            cand = am_.group(1) if am_ else lhs2
            if cand == pname:
                r_ = (ranges or {}).get(_base_name(cm2.group(2)))
                if r_ and not isinstance(r_[0], (list, tuple)):
                    hi_v = r_[1]
        if hi_v is None:
            return None
        return pname, ini_v, float(hi_v)

    for label in blocks:
        info = _loop_info(label, blocks[label]) or _cross_loop_info(label)
        if info is None or not info.get("ini_const", True):
            loose = _loose_range(label)
            if loose:
                pname, ini_v, hi_v = loose
                ind_range[pname] = (ini_v, max(ini_v, int(hi_v) - 1))
            continue
        rhs = info["rhs"]
        if re.match(r"-?\d+$", rhs):
            hi: float = float(int(rhs))
        else:
            r = (ranges or {}).get(_base_name(rhs))
            if r and not isinstance(r[0], (list, tuple)):
                hi = r[1]
            else:
                # 上界不是参数（如 zext(smax(ashr(len,1),1))）：沿 defs 链
                # 推边界（len 的 ind_range 已在前面算好）
                b = _tok_bound(rhs)
                if b is None:
                    loose = _loose_range(label)
                    if loose:
                        ind_range[info["base"]] = (
                            int(info["ini"]), int(loose[2]) - 1)
                    continue
                hi = b[1]
        n = _loop_n_iter(info, hi)
        if n <= 0:
            continue
        ini_i = int(info["ini"])
        if info.get("kind") == "mul":
            # 乘性归纳的取值是 ini*mul^j（几何序列），不能按加法给区间
            last = ini_i * (info["mul"] ** (n - 1))
        else:
            last = ini_i + (n - 1) * info.get("step", 1)
        ind_range[info["base"]] = (ini_i, int(last))


    # 动态访问：数组至少要有「最大下标 × 权重 + 字段偏移 + 1」个字
    for _p, (base, terms, off, _is_int) in dyn_ptr.items():
        total, known = off, True
        for tok, w in terms:
            key = _base_name(tok)
            r = (ranges or {}).get(key)
            if r and not isinstance(r[0], (list, tuple)):
                hi = max(0, int(math.ceil(r[1])))
            elif key in ind_range:
                hi = max(0, ind_range[key][1])
            else:
                b = _tok_bound(key)
                if b is None:
                    known = False
                    break
                hi = max(0, b[1])
            total += hi * w
        if known:
            max_idx[base] = max(max_idx.get(base, 0), total)

    def resolve(p: str) -> str:
        seen = set()
        while p in ptr_off and p not in seen:
            seen.add(p)
            p = ptr_off[p][0]
        return p

    # 指针 select：clang 把 c ? a[i] : b[i] 降成「选指针再载入一次」，
    # 地址分析必须把两条候选都算进去，否则数组长度会被算成 1 个字。
    sel_ptr: dict[str, tuple[str, str]] = {}
    for ln in body:
        sm = re.match(r"\s*(%[\w.]+) = select i1 %[\w.]+, "
                      r"double\* (%[\w.]+), double\* (%[\w.]+)", ln)
        if sm:
            sel_ptr[sm.group(1)] = (sm.group(2), sm.group(3))

    def arms(p: str) -> list[tuple[str, int]]:
        """%p → [(参数, 元素偏移)]；指针 select 展开成多条候选。"""
        out: list[tuple[str, int]] = []

        def walk(name: str, off: int, depth: int) -> None:
            if depth > 8:
                raise RuntimeError("指针 select/算术链太深，无法解析 spad 地址")
            if name in ptr_off:
                walk(ptr_off[name][0], off + ptr_off[name][1], depth + 1)
            elif name in dyn_ptr:
                walk(dyn_ptr[name][0], off, depth + 1)
            elif name in sel_ptr:
                for a in sel_ptr[name]:
                    walk(a, off, depth + 1)
            else:
                out.append((name, off))

        walk(p, 0, 0)
        return out

    for p in read | write:
        if p in dyn_ptr:
            continue                    # 动态访问的跨度由 dyn_ptr 单独计算
        for b, k in arms(p):
            max_idx[b] = max(max_idx.get(b, 0), k)
    read = {b for p in read for b, _ in arms(p)}
    write = {b for p in write for b, _ in arms(p)}

    # ----- §5 第二遍：spad 地址布局（输入/输出/alloca/全局表/常量区） -----
    # 第二遍：按参数顺序分配地址（输入和输出都在同一片 spad，不能重叠）
    in_base: dict[str, int] = {}
    out_base: dict[str, int] = {}
    base_words: dict[str, int] = {}      # 参数区字数（动态写回越界检查用）
    struct_words: dict[str, int] = {}
    struct_types: dict[str, str] = {}
    for ty, idx in ptr_params:
        if ty.endswith("*") and ty[:-1] in (types or {}):
            struct_words["%" + str(idx)] = type_words((types or {})[ty[:-1]], types or {})
            struct_types["%" + str(idx)] = ty[:-1]
    # ---- 布局前预扫：常量下标 GEP 的跨度 ----
    # 主遍历要到布局之后才登记 max_idx，导致「只被常量下标写」的输出参数跨度算成 0 字，
    # 于是常量区/标量区被排在输出区上（in/out 分离内核必踩：out 与 const 同址）。
    # 这里在布局前先把参数上的常量 GEP 偏移扫一遍，保证 addr 正确前进。
    _prescan_hits = 0
    _param_keys = {"%" + str(_i) for _ty, _i in ptr_params}
    _gep_re = re.compile(r"getelementptr inbounds (?:double|i32), "
                         r"(?:double|i32)\* (%[\w.]+), i64 (\d+)")
    for _blk_lines in blocks.values():
        for _ln in _blk_lines:
            _m = _gep_re.search(_ln)
            if _m is None:
                continue
            _pk, _off = _m.group(1), int(_m.group(2))
            _root = resolve(_pk)          # 参数常被溢出到 alloca，GEP 用的是 load 值
            if _root in _param_keys:
                max_idx[_root] = max(max_idx.get(_root, 0), _off)
                _prescan_hits += 1

    addr = BASE_IN
    _regions: list[tuple[int, int]] = []
    for ty, idx in ptr_params:
        _base0 = addr
        key = "%" + str(idx)
        # 显式输入区大小（region 切分后动态 GEP 的跨度无法在布局前推断）：
        # 必须在 scalars/全局表分配之前生效，否则会与它们重叠。
        cnt = inwords.get(key, 0) if inwords else 0
        if cnt <= 0:
            cnt = max(max_idx.get(key, 0) + 1, struct_words.get(key, 0))
        if key in write and key not in read:
            out_base[key] = addr
        else:
            in_base[key] = addr
        base_words[key] = cnt
        addr += cnt
        # 记录参数区（st 的 ld 缓存按区失效用：不同参数区不可能别名，
        # 同区内的读写保守失效）
        _regions.append((_base0, addr))
    if __import__("os").environ.get("CGRA_DBG_LAYOUT"):
        print("[layout-early] prescan_hits=%d in_base=%s out_base=%s addr_after_params=%d param_keys=%s max_idx=%s"
              % (_prescan_hits, in_base, out_base, addr, sorted(_param_keys),
                 {k: v for k, v in max_idx.items() if k in _param_keys}), flush=True)
    saddr = addr
    addr += max(len(scalar_params), 1)
    # 局部数组（alloca）落到参数之后的 spad 暂存区，全局常量表再排后面
    alloca_base: dict[str, int] = {}
    scratch_start = addr
    for key, n in alloca_words.items():
        alloca_base[key] = addr
        addr += n
    scratch_end = addr
    # 只给本内核真正引用到的全局表分配地址：IR 是文件级的，@s_ginv/@s_o0/@s_nx
    # 这些别的函数用的表也在这里，一律排下去会让布局膨胀到 749 字（实际只用
    # s_tw 的 256 字），把路由中转区和段间传递区顶出 spad 的 1024 字寻址窗口
    # （指令 imm 只有 10 位），溢出后地址回绕，中转写会盖掉常量表。
    _body_txt = "\n".join(body)
    _g_used: list[tuple[str, dict]] = []
    _g_idle: list[tuple[str, dict]] = []
    for gname, g in (globals or {}).items():
        (_g_used if ("@" + gname) in _body_txt else _g_idle).append((gname, g))
    global_base: dict[str, int] = {}
    for gname, g in _g_used:
        global_base["@" + gname] = addr
        # 运行期全局表只占一个「访问窗口」：s_tw 是 2048 个复数 = 4096 字，
        # 整个排进 spad 会顶出 1024 字寻址窗口（ld 的 imm 只有 10 位），
        # 中转/段间传递区会盖掉常量表。内核实际只读 [0, hi] 一段，主机也
        # 只上传这一段（见 C-RTGLOB@1 / _dyn_global_read 的窗口检查）。
        addr += (min(g["words"], RT_WINDOW_WORDS) if g.get("runtime")
                 else g["words"])
    # 未引用的表不占空间，只给个占位地址（访问不到它们，仅避免 KeyError）
    _idle_at = addr
    for gname, _g in _g_idle:
        global_base["@" + gname] = _idle_at
    if __import__("os").environ.get("CGRA_DBG_LAYOUT"):
        print("[layout] in_base     =", in_base, flush=True)
        print("[layout] out_base    =", out_base, flush=True)
        print("[layout] alloca_base =", alloca_base, flush=True)
        print("[layout] global_base =", global_base, flush=True)
        print("[layout] scratch     =", scratch_start, scratch_end, flush=True)
        print("[layout] struct_words=", struct_words, flush=True)

    # 非 void 返回值：占一个固定字，函数把结果 st 到这里，主机读回
    ret_type = _sig_return(sig)
    ret_addr = None
    if ret_type != "void":
        ret_addr = addr
        addr += 1
    # 常量区必须放在所有参数之后：数组参数可能超过 32 个字（如 64 点内积占 256B），
    # 固定从 128 开始会和输入区重叠，且不会报错、只会静默算错。
    em._next_const = (addr + 3) & ~3

    # 全局常量表按字段写入 spad：int 用 Q0，double 按值选 Q
    for gname, g in _g_used:
        base = global_base["@" + gname]
        if g.get("values") is None:            # 运行时表：值由主机上传，不预置
            continue
        for ei, row in enumerate(g["values"]):
            for (woff, _boff, kind), (_ty, v) in zip(g["fields"], row):
                a = base + ei * g["elem_words"] + woff
                if kind == "i32":
                    em.lang.consts[a] = float(v)
                    em.lang.scales[a] = 0
                elif kind == "i64":
                    # 低 32 位落在首字（parse_globals 已保证值放得进 int32）
                    em.lang.consts[a] = float(v)
                    em.lang.scales[a] = 0
                else:
                    qq = _q_value(abs(v))
                    em.lang.consts[a] = v
                    em.lang.scales[a] = qq

    # ----- §6 第三遍生成：求值辅助（区间/_addr_of/phi/select/_narrow_ranges） -----
    # 第三遍：逐条生成
    vals: dict[str, V] = {}
    scalar_addr: dict[str, int] = {}
    for ty, idx in scalar_params:
        key = "%" + str(idx)
        addr = saddr + sum(1 for k in scalar_addr)
        scalar_addr[key] = addr
        if ty.startswith("i"):            # 整数标量：Q0 原始整数（只用于动态下标）
            r = (ranges or {}).get(key)
            if r and not isinstance(r[0], (list, tuple)):
                vals[key] = em.ld_int(addr, math.floor(r[0]), math.ceil(r[1]))
            elif key in assume_ranges:
                lo, hi = assume_ranges[key]
                vals[key] = em.ld_int(addr, lo, hi)
            else:
                vals[key] = em.ld_int(addr)
        else:
            vals[key] = em.ld(addr, *rng(key))
    stores: dict[int, V] = {}
    # %p -> (条件, 地址A, 地址B, 区间A, 区间B)：指针 select 的两个候选
    ptr_sel: dict[str, tuple[V, int, int, tuple, tuple]] = {}
    # i64 值 → (低 32 位, 高 32 位)：只由 load i64 / lshr 32 产生，
    # trunc 取低字、lshr 32 取高字，不能当普通标量参与浮点运算。
    i64_vals: dict[str, tuple[V, V]] = {}
    # 指针 select 树（含内联 GEP 候选）：%p -> ("sel", 条件, 左 token, 右 token)
    #                                 或 ("off", 基名, 字段字偏移)
    ptr_tree: dict[str, tuple] = {}
    # 条件值 -> (谓词, 左操作数 token, 右操作数 token)：select 折叠与分支区间收敛用
    cmp_ops: dict[str, tuple[str, str, str]] = {}

    def rng_all(key: str):
        """参数整体的区间（动态下标读到的可能是数组里任意一个元素）。"""
        r = (ranges or {}).get(key)
        if r is None:
            if key in assume_ranges:
                lo, hi = assume_ranges[key]
                return float(lo), float(hi)
            return elem_range(key)
        if r and isinstance(r[0], (list, tuple)):
            return min(x[0] for x in r), max(x[1] for x in r)
        return tuple(r)

    def _term_bounds(tok: str):
        """单个索引项的整数区间：测试向量/assume 区间，否则归纳变量展开区间。"""
        key = _base_name(tok)
        if key in assume_ranges:
            return assume_ranges[key]
        r = (ranges or {}).get(key)
        if r and not isinstance(r[0], (list, tuple)):
            return int(math.floor(r[0])), int(math.ceil(r[1]))
        if key in ind_range:
            return ind_range[key]
        return None

    def index_bounds(terms, base: str, who: str, off: int = 0,
                     idx_v: V | None = None) -> tuple[int, int]:
        """运行期下标的合成取值范围（多维数组把各项按权重相加）。"""
        # 单点索引值（循环展开/常量传播后）是最精确的界，直接采用——静态
        # 链（ind_range 等）给的是整个循环的跨度，对乘性归纳会严重虚大。
        if idx_v is not None and math.isfinite(idx_v.lo) \
                and idx_v.lo == idx_v.hi:
            k = int(math.floor(idx_v.lo))
            return k, k
        los = his = 0
        for tok, w in terms:
            b = _term_bounds(tok)
            if b is None:
                break
            los += min(b[0] * w, b[1] * w)
            his += max(b[0] * w, b[1] * w)
        else:
            return los, his
        # 索引值本身的区间（来自分支收敛或上界比较）就是硬上界
        if idx_v is not None and math.isfinite(idx_v.lo) and math.isfinite(idx_v.hi):
            return int(math.floor(idx_v.lo)), int(math.floor(idx_v.hi))
        # 回退：单下标时用数组长度推断上界；局部数组的大小编译期已知
        if len(terms) == 1:
            tok, w = terms[0]
            if base in alloca_base:
                hi_word = alloca_words.get(base, 0) - 1
            else:
                hi_word = max_idx.get(base, -1)
            if hi_word >= off:
                return 0, (hi_word - off) // w
        if lenient:
            if "动态下标范围未知" not in str(em.lang.notes):
                em.lang.notes.append("动态下标范围未知，第 1 遍暂按 [0,0] 编译（拿到测试向量后重编）")
            return 0, 0
        raise RuntimeError(
            "动态下标 %s 的取值范围未知：需要测试向量（--cases）给出取值，"
            "或同一数组上存在常量下标可推断上界" % who)

    def _index_val(terms, vals: dict) -> V:
        """多维运行期下标 → 合成线性偏移（Q0）。"""
        idx = None
        for tok, w in terms:
            if tok not in vals:
                raise RuntimeError(
                    "动态下标的索引 %s 不是标量参数（只支持直接传入的下标）" % tok)
            v = vals[tok]
            if v.q != 0:
                raise RuntimeError("动态下标必须是整数（Q0），%s 是 Q%d" % (tok, v.q))
            term = em.imul(v, w)
            idx = term if idx is None else em.add(idx, term)
        return idx

    def _note_runtime_global(lang, gl, gb, key) -> None:
        """记下内核访问了哪些「运行时全局表」（zeroinitializer + internal）。
        这些表的内容由主机在运行期填充，编译器生成不了——桩必须把它们
        列出来，否则调用方不知道要上传什么，内核会静默读到 0（FFT 的
        s_tw 就是这么退化成 u±0 的）。"""
        gname = key[1:] if key.startswith("@") else key
        g = (gl or {}).get(gname) or {}
        if not g.get("runtime"):
            return
        rt = getattr(lang, "runtime_globals", None)
        if rt is None:
            rt = {}
            lang.runtime_globals = rt
        rt[gname] = (gb[key], g.get("words", 0))

    def addr_of(p: str) -> int:
        base, k = ptr_off.get(p, (p, 0))
        # 常量偏移 GEP 可能分多级链式出现（如 %p = gep %0, 32; %q = gep %p, 0，
        # clang 在循环外先把块指针算好、循环里再取 0 号元素）。只取顶层 off
        # 会丢掉链中间各段的偏移，把不同位置的访问折叠到同一地址（T17 批量
        # FFT 转置核实测：16 个位置全落到 0，蝶形退化为 u-u=0）。逐级累加。
        _seen: set[str] = set()
        while base in ptr_off and base not in _seen:
            _seen.add(base)
            _b2, _k2 = ptr_off[base]
            k += _k2
            base = _b2
        base = resolve(base)
        if base in alloca_base:
            return alloca_base[base] + k
        if base in global_base:
            _note_runtime_global(em.lang, globals, global_base, base)
            return global_base[base] + k
        if base in out_base:
            return out_base[base] + k
        if base in in_base:
            return in_base[base] + k
        raise RuntimeError(
            "只支持直接指向参数数组的访问：%s 无法解析成 spad 地址"
            "（结构体字段/指针算术/全局变量都不支持）" % p)

    def _addr_of_tok(tok: str, off: int = 0) -> int:
        """指针 token（%名或内联 GEP）→ spad 地址。"""
        tok = tok.strip()
        if tok.startswith("%"):
            return addr_of(tok) + off
        gp = _gep_parts(tok)
        if gp is None:
            raise RuntimeError("无法解析指针操作数：%s" % tok[:60])
        t_txt, bt, idxs = gp
        if idxs is None:
            raise RuntimeError("内联 GEP 的动态下标暂不支持：%s" % tok[:60])
        k = gep_words(_parse_type(t_txt), idxs[1:], types or {})
        if bt.startswith("@"):
            return global_base[bt] + k + off
        return addr_of(bt) + k + off

    def _tree_load(tok: str, off: int, vals: dict, is_int: bool) -> V:
        """指针 select 树：每个候选地址读一次，再按条件逐层选择。"""
        tok = tok.strip()
        if tok.startswith("%") and tok in ptr_tree:
            node = ptr_tree[tok]
            if node[0] == "off":
                return _tree_load(node[1], off + node[2], vals, is_int)
            c = vals.get(node[1])
            if c is None:
                raise RuntimeError("select 条件 %s 未定义" % node[1])
            return em.select(em.mask_of(c),
                             _tree_load(node[2], off, vals, is_int),
                             _tree_load(node[3], off, vals, is_int))
        a = _addr_of_tok(tok, off)
        if a in em.lang.consts:
            return em.loaded_const(a)
        return em.ld_int(a, -1.0, 1.0) if is_int else em.ld(a, -1.0, 1.0)

    def _dyn_global_read(p: str, vals: dict, is_int: bool = False) -> V:
        """全局常量表的运行期下标读：按索引区间展开成固定读 + 选择链。

        `woff` 是结构体字段在元素内的字偏移（标量数组为 0）。表项值已在
        spad 常量区，用 loaded_const 读出；整数表项按 Q0，浮点按表自身 Q。
        """
        bt, itok, woff = dyn_glob[p]
        g = (globals or {})[bt[1:]]
        base = global_base[bt]
        if isinstance(itok, list):
            # 多维动态下标：Σ tok*weight 合成线性下标，step=1、
            # 上界为表总字数（runtime 表按 index_ld 选择链读）。
            parts = [_int_operand(tok, vals) for tok, w in itok]
            if any(not (math.isfinite(v.lo) and math.isfinite(v.hi))
                   for v in parts):
                raise RuntimeError("多维全局表 %s 的下标范围未知" % bt)
            idx = em.imul(parts[0], itok[0][1])
            for v, (_t, w) in zip(parts[1:], itok[1:]):
                idx = em.add(idx, em.imul(v, w))
            n_words = g["words"]
            step = 1
        else:
            idx = _int_operand(itok, vals)
            n_words = g["n"]
            step = g["elem_words"]
        if not (math.isfinite(idx.lo) and math.isfinite(idx.hi)):
            if not lenient:
                raise RuntimeError(
                    "全局表 %s 的动态下标范围未知：需要测试向量（--cases），"
                    "或一个能圈定范围的比较（如 switch 的边界检查）" % bt)
            idx_lo, idx_hi = 0, 0               # 探测遍：按首项过一遍，只为拿数组规模
        else:
            idx_lo, idx_hi = idx.lo, idx.hi
        lo = max(0, int(math.floor(idx_lo)))
        hi = min(n_words - 1, int(math.floor(idx_hi)))

        runtime = g.get("runtime", False)
        if runtime:
            # 运行时表（s_tw / s_ginv）：值由主机上传到 spad 全局区，用
            # index_ld 做动态读。浮点表区间 ±1；i8 整数表按 [0, 255]。
            # spad 只预留 RT_WINDOW_WORDS 字窗口（§5），下标从 0 起算，
            # 表头之后的部分不映射——越界就回滚，绝不静默读错。
            span = (hi + 1) * step
            if span > RT_WINDOW_WORDS:
                raise RuntimeError(
                    "全局表 %s 的动态下标 [0, %d] 需要 %d 字，超过 spad 运行期"
                    "窗口 %d 字：请用 --cases / --outline-bound 收紧取值区间"
                    % (bt, hi, span, RT_WINDOW_WORDS))
            _win = getattr(em.lang, "rt_window", None)
            if _win is None:
                _win = {}
                em.lang.rt_window = _win
            _prev = _win.get(bt)
            _win[bt] = (0, hi if _prev is None else max(_prev[1], hi))
            r_lo, r_hi = (0.0, 255.0) if is_int else (-1.0, 1.0)
            v = em.index_ld_indirect(base + woff, idx, lo, hi, step=step,
                                     r_lo=r_lo, r_hi=r_hi, int_values=is_int)
            if v is not None:
                return v
            return em.index_ld(base + woff, idx, lo, hi, r_lo, r_hi,
                               step=step, int_values=is_int)

        def term(k: int) -> V:
            a = base + k * step + woff
            return em.loaded_const(a)

        cur = term(lo)
        for k in range(lo + 1, hi + 1):
            m = em.cmp("eq", idx, em.const_at(k, idx.q))
            cur = em.select(m, term(k), cur)
        return cur

    def range_of(p: str):
        """按 GEP 解析出参数里的元素序号，再查区间。"""
        base, k = ptr_off.get(p, (p, 0))
        base = resolve(base)
        if base in alloca_base:                 # 局部数组没有输入区间，按 ±1 定标
            return -1.0, 1.0
        return rng(base, k)

    def _ptr_parts(p: str):
        """指针值 → (条件|None, 地址A, 地址B, 区间A, 区间B)。"""
        if p in ptr_sel:
            return ptr_sel[p]
        a = addr_of(p)
        r = range_of(p)
        return (None, a, a, r, r)

    def _parse_phi(ln: str) -> tuple[str, str, list[tuple[str, str]]]:
        m = re.match(r"(%[\w.]+) = phi ([\w%.*]+|\{[^}]*\}) (.+)$", ln)
        pairs = [(pm.group(1).strip(), _norm_lb(pm.group(2))) for pm in
                 re.finditer(r"\[ (.+?), %([-\w.$]+) \]", m.group(3))] if m else []
        if not pairs:
            raise RuntimeError("无法解析 phi：%s" % ln[:60])
        return m.group(1), m.group(2), pairs

    def _agg_n(pty: str) -> int:
        """结构体值类型 { double, double } → 元素个数。"""
        return pty.count(",") + 1

    def _agg_operand(tok: str, vs: dict, pty: str):
        """结构体值操作数 → V 元组；poison/zeroinitializer 全按 0 起步。"""
        tok = tok.strip()
        if tok in ("poison", "zeroinitializer"):
            return tuple(em.const(0.0) for _ in range(_agg_n(pty)))
        if tok.startswith("%"):
            v = vs.get(tok)
            if isinstance(v, tuple):
                return v
        raise RuntimeError("结构体值 %s 无法解析（只支持 phi/insertvalue 产生的聚合）"
                           % tok[:40])

    def _select_val(mask, va, vb):
        """条件选择：结构体值逐元素 select，标量直接 select。"""
        if isinstance(va, tuple) or isinstance(vb, tuple):
            if not (isinstance(va, tuple) and isinstance(vb, tuple)):
                raise RuntimeError("结构体值与标量值不能混用")
            if len(va) != len(vb):
                raise RuntimeError("结构体值的元素个数不一致")
            return tuple(em.select(mask, a, b) for a, b in zip(va, vb))
        return em.select(mask, va, vb)

    def _phi_operand(tok: str, vs: dict):
        if tok in ("poison", "zeroinitializer"):
            return None
        if tok.startswith("%"):
            return vs.get(tok)
        try:
            return _val(tok, vs, em)
        except Exception:
            return None

    def _resolve_phi(op: str, pty: str, vs: dict):
        """按 phi 的元素类型解析一个前驱操作数。"""
        if pty.startswith("{"):
            return _agg_operand(op, vs, pty)
        if pty.startswith("i"):
            return _int_operand(op, vs)
        return _val(op, vs, em)

    def _try_phi_operand(op: str, pty: str, vs: dict):
        try:
            return _resolve_phi(op, pty, vs)
        except Exception:
            return None

    def _int_operand(tok: str, vals: dict) -> V:
        tok = tok.strip()
        if tok.startswith("%"):
            if tok not in vals:
                if tok in i64_vals:
                    raise RuntimeError(
                        "i64 值 %s 尚未拆字（只支持 trunc 取低字 / lshr 32 取高字）" % tok)
                raise RuntimeError("未定义的值 %s" % tok)
            v = vals[tok]
            if isinstance(v, tuple):
                raise RuntimeError("结构体值 %s 不能当整数用（先 extractvalue）" % tok)
            return v
        if not re.match(r"-?\d+$", tok):
            raise RuntimeError("整数比较的操作数不是整数：%s" % tok[:40])
        return em._iconst(int(tok))          # 整数立即数是 Q0

    def _operand_v(tok: str, vals: dict):
        """比较操作数 → V；常量按实值解析（Q 不影响区间判定）。"""
        tok = tok.strip()
        if tok.startswith("%"):
            v = vals.get(tok)
            return None if isinstance(v, tuple) else v
        try:
            return _val(tok, vals, em)
        except Exception:
            return None

    def _cmp_scan(pred: str, va: V, vb: V):
        """按区间判断比较结果：True / False / None（无法确定）。"""
        p = pred[1:] if pred[:1] in ("o", "u", "s") else pred
        if p == "gt":
            if va.lo > vb.hi:
                return True
            if va.hi <= vb.lo:
                return False
        elif p == "ge":
            if va.lo >= vb.hi:
                return True
            if va.hi < vb.lo:
                return False
        elif p == "lt":
            if va.hi < vb.lo:
                return True
            if va.lo >= vb.hi:
                return False
        elif p == "le":
            if va.hi <= vb.lo:
                return True
            if va.lo > vb.hi:
                return False
        elif p in ("eq", "ne"):
            if va.lo == va.hi == vb.lo == vb.hi:
                r = va.lo == vb.lo
            elif va.hi < vb.lo or vb.hi < va.lo:
                r = False
            else:
                return None
            return r if p == "eq" else (not r)
        return None

    def _narrow_ranges(d: dict, info, truth: bool) -> None:
        """按分支条件的真假收紧两侧操作数的区间（只改静态区间，节点不变）。

        循环入口处常见 `if (k > 0)` 这样的守卫，收紧之后归纳变量的区间才够小，
        后面的运行期循环才能算出有限的展开次数。
        """
        pred, ta, tb = info
        p = pred[1:] if pred[:1] in ("o", "u", "s") else pred
        if p not in ("gt", "ge", "lt", "le", "eq"):
            return
        va, vb = _operand_v(ta, d), _operand_v(tb, d)
        if va is None or vb is None:
            return
        eff = p if truth else {"gt": "le", "ge": "lt", "lt": "ge", "le": "gt",
                               "eq": "eq"}[p]
        eff = {"le": "lt", "ge": "gt"}.get(eff, eff)

        def put(tok: str, v: V, lo: float, hi: float) -> None:
            if not tok.startswith("%") or isinstance(d.get(tok), tuple):
                return
            d[tok] = V(v.node, v.q, lo, hi, v.site)

        if eff == "lt":                       # a < b
            put(ta, va, va.lo, min(va.hi, vb.hi))
            put(tb, vb, max(vb.lo, va.lo), vb.hi)
        elif eff == "gt":                     # a > b
            put(ta, va, max(va.lo, vb.lo), va.hi)
            put(tb, vb, vb.lo, min(vb.hi, va.hi))
        else:                                 # a == b
            lo, hi = max(va.lo, vb.lo), min(va.hi, vb.hi)
            put(ta, va, lo, hi)
            put(tb, vb, lo, hi)

    # ----- §7 lower_instr：LLVM 指令逐条分发到 Emitter -----
    def lower_instr(ln: str, vals: dict, stores: dict) -> None:
        # alloca 的生命周期标记不产生数值，也不影响 spad 布局
        if "@llvm.lifetime.start" in ln or "@llvm.lifetime.end" in ln:
            return
        # memset 清零：bitcast 只为把结构体指针转成 i8*，等价于对整字写 0
        if "call void @llvm.memset.p0i8." in ln:
            mm = re.match(r"(?:tail\s+)?call void @llvm\.memset\.p0i8\.i(?:32|64)\("
                          r"i8\* [^,]*?(%\w+)[^,]*, i8 (-?\d+), i(?:32|64) (\d+), "
                          r"i1 \w+\)", ln)
            if mm is None or int(mm.group(2)) != 0:
                raise RuntimeError("只支持 memset 0：%s" % ln[:80])
            size = int(mm.group(3))
            base, boff = _flat_ptr(mm.group(1))
            if size <= 0 or boff % WORD_BYTES or size % WORD_BYTES:
                raise RuntimeError(
                    "memset 目标不是整字对齐（字节偏移 %d、长度 %d 字节）：只能留给主机"
                    % (boff, size))
            words = size // WORD_BYTES
            if words > MAX_MEMSET_WORDS:
                raise RuntimeError("memset 范围 %d 字超过展开上限 %d"
                                   % (words, MAX_MEMSET_WORDS))
            a = addr_of(base) + boff // WORD_BYTES
            zero = em.const(0.0)
            for k in range(words):
                stores[a + k] = zero
            return
        m = re.match(r"(%[\w.]+) = (.+)$", ln)
        if not m:
            st = re.match(r"store (double|i32|i8|i16|i1) "
                          r"(%[\w.]+|true|false|[-+]?\d+\.\d+(?:e[-+]\d+)?"
                          r"|0x[0-9A-Fa-f]+|-?\d+), "
                          r"(?:double|i32|i8|i16|i1)\* (%\w+|@[\w.$]+)", ln)
            if st:
                ty, vtok, pname = st.group(1), st.group(2), st.group(3)
                if pname in dyn_ptr:
                    # scatter → 谓词化写：对下标可能的每个地址写 select(idx==k, v, old)
                    base, terms, off, dint = dyn_ptr[pname]
                    idx = _index_val(terms, vals)
                    lo, hi = index_bounds(terms, base, pname, off, idx)
                    lo, hi = max(0, lo), hi
                    if hi - lo + 1 > MAX_SCATTER_WORDS:
                        raise RuntimeError(
                            "动态下标写回范围 [%d, %d] 超过谓词化写的上限 %d"
                            % (lo, hi, MAX_SCATTER_WORDS))
                    # 写回只能落在该参数自己的 spad 区里：区间推导不可靠时
                    # （嵌套循环的归纳值界偏大）会写到相邻的标量区/常量区，
                    # 静默算错还污染别的数据 —— 宁可回滚也不越界。
                    _cap = base_words.get(base)
                    if _cap is not None and off + hi >= _cap:
                        raise RuntimeError(
                            "动态写回 %s 的地址范围 [%d, %d] 超出参数区 %d 字"
                            "（下标区间推导不可靠）：%s"
                            % (pname, off + lo, off + hi, _cap, ln[:60]))
                    if ty == "i32":
                        if re.match(r"-?\d+$", vtok):
                            v = em.raw(int(vtok), 0)
                        else:
                            v = _int_operand(vtok, vals)
                            if v.q != 0:
                                raise RuntimeError("整数写回要求 Q0（%s）" % vtok)
                    else:
                        v = _val(vtok, vals, em)
                    b = addr_of(base) + off
                    for k in range(lo, hi + 1):
                        a = b + k
                        old = stores.get(a)
                        if old is None:
                            old = em.ld(a, v.lo, v.hi)
                        m = em.cmp("eq", idx, em.const_at(k, 0))
                        stores[a] = em.select(m, v, old)
                    return
                if pname.startswith("@"):
                    if pname not in global_base:
                        raise RuntimeError("store 到未登记的全局 %s" % pname)
                    a = global_base[pname]
                else:
                    a = addr_of(pname)
                # 常量地址写也必须落在该参数自己的区里：demap 的 llr 下标推导
                # 偏大时会把写地址推到标量区（静默污染），越界即回滚。
                for _b0, _k0 in arms(pname):
                    _cw = base_words.get(_b0)
                    if _cw is not None and _k0 >= _cw:
                        raise RuntimeError(
                            "常量地址写回 %s（%s + %d）超出参数区 %d 字：%s"
                            % (pname, _b0, _k0, _cw, ln[:60]))
                if ty in ("i32", "i1", "i8", "i16"):
                    if vtok == "true" or vtok == "false":
                        stores[a] = em.raw(1 if vtok == "true" else 0, 0)
                    elif re.match(r"-?\d+$", vtok):
                        stores[a] = em.raw(int(vtok), 0)
                    else:
                        v = _int_operand(vtok, vals)
                        if v.q != 0:
                            raise RuntimeError("整数写回要求 Q0（%s）" % vtok)
                        stores[a] = v
                else:
                    stores[a] = _val(vtok, vals, em)
                return
            raise RuntimeError("未支持的 IR 指令：%s" % ln[:80])
        dst, expr = m.group(1), m.group(2)

        if expr.startswith("alloca "):
            if dst not in alloca_words:         # 变长 alloca 没有固定 spad 预算
                raise RuntimeError("暂不支持变长 alloca：局部数组大小必须是编译期常量")
            return
        if expr.startswith("bitcast "):
            return              # 只为 memset 识别来源；本身不产生数值
        if expr.startswith("ptrtoint "):
            # 指针转整数只用于对齐判定（(uintptr_t)p & 7/3）。cgracc 的
            # i8/i16 数组是「1 元素 1 个 SPAD 字」的展开布局，不存在
            # 8/4 字节紧凑打包，因此恒返回 1（奇数）强制逐元素路径，
            # 避免 64-bit/32-bit 合并访问读到相邻元素。
            pm = re.match(r"ptrtoint (?:i8|i16|i32|double)\* (%[\w.]+) to i(32|64)$", expr)
            if pm:
                vals[dst] = em.const_at(1.0, 0)
                return
            raise RuntimeError("不支持的 ptrtoint：%s" % expr[:60])
        if expr.startswith("getelementptr"):
            # 常量偏移：select 指针只改候选地址；普通指针现场登记成固定地址
            # （循环展开把归纳变量替换成常量后，这里才会出现常量下标）
            gm = re.match(r"getelementptr inbounds (?:double|i32), "
                          r"(?:double|i32)\* (%[\w.]+), i64 (\d+)$", expr)
            if gm is not None:
                src, off = gm.group(1), int(gm.group(2))
                if src in ptr_sel:
                    c, aa, ab, ra, rb = ptr_sel[src]
                    ptr_sel[dst] = (c, aa + off, ab + off, ra, rb)
                elif src in ptr_tree:
                    ptr_tree[dst] = ("off", src, off)
                else:
                    ptr_off[dst] = (src, off)
                    dyn_ptr.pop(dst, None)      # 下标已被展开成常量
                    root = resolve(src)
                    if root in in_base or root in out_base:
                        max_idx[root] = max(max_idx.get(root, 0), off)
                return
            sm = re.match(r"getelementptr inbounds (%struct\.[\w.$]+), "
                          r"%struct\.[\w.$]+\* (%[\w.]+), i64 (-?\d+)(.*)$", expr)
            if sm is not None and not re.search(r"i(?:32|64) %", sm.group(4)):
                st = (types or {}).get(sm.group(1))
                if st is not None:
                    first = int(sm.group(3))
                    rest = [int(x) for x in re.findall(r"i(?:32|64) (\d+)",
                                                       sm.group(4))]
                    # struct* 的第一个索引是「第几个结构体」，权重为结构体字数。
                    # 展开后 i64 0/1/2 都要正确计入（不能像旧代码那样只认 0）。
                    off = first * type_words(st, types or {})
                    cur = st
                    for ix in rest:
                        cur = _deref_type(cur, types or {})
                        if cur[0] == "struct":
                            off += sum(type_words(f, types or {})
                                       for f in cur[1][:ix])
                            cur = cur[1][ix] if ix < len(cur[1]) else cur
                        elif cur[0] == "array":
                            off += ix * type_words(cur[2], types or {})
                            cur = cur[2]
                    if sm.group(2) in ptr_tree:
                        ptr_tree[dst] = ("off", sm.group(2), off)
                    else:
                        ptr_off[dst] = (sm.group(2), off)
                    dyn_ptr.pop(dst, None)
                    # struct* 常量 GEP：和上面的简单 GEP 一样要登记访问跨度，
                    # 否则 input_words/output_words 只按参数类型算（复数=2字），
                    # 数组参数被截成 1 个元素——子内核尤其明显（region 切出后
                    # 调用者已把整个数组放好，签名却只声明 1 个复数）。
                    _root = resolve(sm.group(2))
                    if _root in in_base or _root in out_base:
                        max_idx[_root] = max(max_idx.get(_root, 0), off)
            return
        if expr.startswith("load i64"):
            # i64：值表项保证高 32 位为 0；结构体字段拆成相邻两个字
            pm = re.search(r"i64\* (%[\w.]+)", expr)
            p = pm.group(1) if pm is not None else None
            if p is not None and p in dyn_glob:
                v = _dyn_global_read(p, vals)
                vals[dst] = v
                i64_vals[dst] = (v, em._iconst(0))
                return
            if p is not None and p in ptr_off:
                a = addr_of(p)
                if a in em.lang.consts:
                    v = em.loaded_const(a)
                    vals[dst] = v
                    i64_vals[dst] = (v, em._iconst(0))
                    return
                i64_vals[dst] = (em.ld_int(a), em.ld_int(a + 1))
                return
            raise RuntimeError("未支持的 IR 指令：%s" % expr[:60])
        if re.match(r"load i1, i1\* @[\w.$]*\.ready", expr):
            # once 建表守卫（@xxx.ready）：主机在调用内核前已建好表，按 true
            # 处理——否则建表块会被谓词化内联进内核（写全局表 + 污染数值）。
            # 必须是 kconst 单点：eval_block 只有对 kconst 守卫才走单臂
            # （否则会 merge 两臂、把建表块也谓词化内联进来）
            _rv = em.raw(1)
            vals[dst] = V(_rv.node, 0, 1.0, 1.0, kconst=True)
            return
        if expr.startswith(("load double", "load i32", "load i16", "load i8", "load i1")):
            is_int = expr.startswith(("load i32", "load i16", "load i8", "load i1"))
            gm0 = re.match(r"load (i1|i8|i16|i32|double), "
                           r"(?:i1|i8|i16|i32|double)\* (@[\w.$]+)(?:, align \d+)?"
                           r"(?:, ![\w.]+ ![^\s,]+)*$",
                           expr)
            if gm0 and gm0.group(2) in global_base:
                # 全局标量的直接读（无 GEP）：once 守卫、运行期配置。
                ga = global_base[gm0.group(2)]
                g = (globals or {})[gm0.group(2)[1:]]
                if gm0.group(1) == "double":
                    vals[dst] = em.ld(ga, -1.0, 1.0)
                elif gm0.group(1) == "i1" and \
                        g.get("scalar_init") == "false":
                    # once 建表守卫：约定主机在 CGRA 运行前已完成一次性建表
                    # （wl_phy_prepare），CGRA 侧守卫恒真，建表块不进入。
                    # 注意不能用 const_at（底层走 raw，区间是 ±inf，
                    # br 的常量短路靠区间判定）。
                    _cv = em.const(1.0)
                    vals[dst] = V(_cv.node, 0, 1.0, 1.0, kconst=True)
                elif gm0.group(2) == "@s_tw_n":
                    # twiddle 表长度缓存：ph_tw_init(n) 先比较 s_tw_n==n，
                    # 不等则重算 sin/cos 表。与 once 守卫同理，约定主机
                    # 在 CGRA 运行前已用同一个 n 建表，故令比较恒真，
                    # 惰性建表块不生成节点（否则控制流无汇合点）。
                    rn = (ranges or {}).get("%1")
                    if rn and rn[0] == rn[1]:
                        _nv = int(rn[0])
                        vals[dst] = V(em._iconst(_nv), _nv, _nv, 0, kconst=True)
                    else:
                        vals[dst] = em.ld_int(ga, 0, (1 << 31) - 1)
                else:
                    hi0 = 1 if gm0.group(1) == "i1" else \
                        (255 if gm0.group(1) == "i8" else
                         ((1 << 31) - 1))
                    vals[dst] = em.ld_int(ga, 0, hi0)
                return
            if "getelementptr inbounds" in expr:
                gp = _gep_parts(expr)
                if gp is None:
                    raise RuntimeError("无法解析内联 GEP：%s" % expr[:60])
                t_txt, bt, idxs = gp
                if idxs is None:
                    raise RuntimeError("内联 GEP 的动态下标暂不支持：%s" % expr[:60])
                if bt.startswith("@"):
                    _note_runtime_global(em.lang, globals, global_base, bt)
                a = (global_base[bt] if bt.startswith("@") else addr_of(bt)) \
                    + gep_words(_parse_type(t_txt), idxs[1:], types or {})
                if a in em.lang.consts:
                    vals[dst] = em.loaded_const(a)
                elif is_int:
                    vals[dst] = em.ld_int(a, *rng_all(bt))
                else:
                    vals[dst] = em.ld(a, *rng_all(bt))
                return
            pm = re.search(r"(?:double|i32|i16|i8|i1)\* %(\w+)", expr)
            if pm is None:
                raise RuntimeError("无法解析 load 的指针：%s" % expr[:60])
            p = "%" + pm.group(1)
            if p in dyn_glob:
                # 全局常量表的运行期下标读：load double/i32 与 load i64 同样
                # 要走 dyn_glob 的选择链（此前只有 load i64 分支处理了）。
                vals[dst] = _dyn_global_read(p, vals, is_int)
                return
            if p in ptr_sel:
                c, aa, ab, ra, rb = ptr_sel[p]
                va = em.ld(aa, *ra)
                vb = em.ld(ab, *rb)
                vals[dst] = em.select(em.mask_of(c), va, vb)
            elif p in ptr_tree:
                vals[dst] = _tree_load(p, 0, vals, is_int)
            elif p in dyn_ptr:
                # 动态读要看到同一块里此前写进该数组的值：st 是延迟发出的，
                # 先落地再读；尚未落地的值通过 known 直接前递（避免读到旧 Q）。
                known = dict(stores)
                for _kd in reversed(KNOWN_STACK):
                    for _k, _v in _kd.items():
                        known.setdefault(_k, _v)
                for sa, sv in known.items():
                    em.st(sa, sv)
                base, terms, off, dint = dyn_ptr[p]
                idx = _index_val(terms, vals)
                lo, hi = index_bounds(terms, base, p, off, idx)
                b = addr_of(base)
                v = em.index_ld_indirect(b + off, idx, max(0, lo), hi, 1,
                                         *rng_all(base),
                                         int_values=is_int or dint)
                vals[dst] = v if v is not None else em.index_ld(
                    b + off, idx, max(0, lo), hi, *rng_all(base),
                    int_values=is_int or dint, known=known)
            else:
                a = addr_of(p)
                # 同一路径上已经写过的地址直接前递：局部数组常常“先写后读”，
                # 而 st 是延迟到函数末尾才发的，直接读 spad 会读到旧值。
                if a in em.lang.consts:
                    vals[dst] = em.loaded_const(a)
                elif a in stores:
                    vals[dst] = stores[a]
                elif any(a in _kd for _kd in reversed(KNOWN_STACK)):
                    vals[dst] = next(_kd[a] for _kd in reversed(KNOWN_STACK)
                                     if a in _kd)
                elif is_int:
                    vals[dst] = em.ld_int(a, *range_of(p))
                else:
                    vals[dst] = em.ld(a, *range_of(p))
            return
        if expr.startswith(("add ", "sub ", "mul ")):
            # 整数算术：定点域里整数就是 Q0，直接用实数算子（mul 仍受 16 位限制）
            im = re.match(r"(add|sub|mul) (?:nuw |nsw )*i(\d+) "
                          r"(%[\w.]+|-?\d+), (%[\w.]+|-?\d+)$", expr)
            if not im:
                raise RuntimeError("无法解析整数算术：%s" % expr[:60])
            bits = int(im.group(2))
            a, b = _int_operand(im.group(3), vals), _int_operand(im.group(4), vals)
            wide = bits > 32
            if wide:
                # i64 只在其数值能用 32 位机器字表示时才有意义（下标/计数器）
                for v in (a, b):
                    if not (math.isfinite(v.lo) and math.isfinite(v.hi)):
                        raise RuntimeError("i%d 整数运算的操作数区间未知，暂不支持" % bits)
                    if v.lo < -(1 << 31) or v.hi > (1 << 31) - 1:
                        raise RuntimeError(
                            "i%d 整数运算超出 32 位机器字，暂不支持：%s"
                            % (bits, expr[:70]))
            if wide and im.group(1) == "mul":
                # i64 乘法里的超大常量（如 Q16 的 49152）先拆成 c'<<j，
                # 让硬件乘法两侧都落进 sx16；拆不动就退回原路径报错。
                wide_r = _wide_mul_const(a, b, em)
                if wide_r is not None:
                    vals[dst] = wide_r
                    return
            r = {"add": em.add, "sub": em.sub, "mul": em.mul}[im.group(1)](a, b)
            if wide and (r.lo < -(1 << 31) or r.hi > (1 << 31) - 1):
                raise RuntimeError("i%d 整数运算结果超出 32 位机器字：%s"
                                   % (bits, expr[:70]))
            vals[dst] = r
            return
        if expr.startswith(("sdiv ", "udiv ", "srem ", "urem ")):
            # 整数除法/取余：只支持 2 的幂常量除数（定点域里的整数是 Q0）。
            dm = re.match(r"(sdiv|udiv|srem|urem) (?:nuw |nsw )*i(\d+) "
                          r"(%[\w.]+|-?\d+), (%[\w.]+|-?\d+)$", expr)
            if not dm:
                raise RuntimeError("无法解析整数除法：%s" % expr[:60])
            op, bits = dm.group(1), int(dm.group(2))
            if bits > 32:
                raise RuntimeError("i%d 除法暂不支持（机器字是 32 位）" % bits)
            a = _int_operand(dm.group(3), vals)
            den_txt = dm.group(4).strip()
            if re.match(r"\d+$", den_txt):
                den = int(den_txt)
            elif den_txt.startswith("%"):
                # 配置参数（如 QAM 的 qm）：区间收敛到单点整数时按常量特化。
                # 这正是重构后 wlbench 的运行期配置——每帧内固定、跨配置才变。
                dv = _int_operand(den_txt, vals)
                if (not math.isfinite(dv.lo) or not math.isfinite(dv.hi)
                        or dv.lo != dv.hi or dv.lo != int(dv.lo)):
                    if lenient:
                        den = 1                 # 探测遍：按除 1 过一遍
                    else:
                        raise RuntimeError(
                            "运行期除数 %s 的取值不唯一（[%g, %g]），无法常量特化：%s"
                            % (den_txt, dv.lo, dv.hi, expr[:60]))
                else:
                    den = int(dv.lo)
            else:
                raise RuntimeError(
                    "运行期除数暂不支持（%s 的除数 %s 不是编译期常量）：%s"
                    % (op, den_txt, expr[:60]))
            if den == 0 or (den & (den - 1)) != 0:
                raise RuntimeError(
                    "除数 %d 不是 2 的幂：定点域只支持 2 的幂除法/取余" % den)
            k = den.bit_length() - 1
            rem = op in ("srem", "urem")
            vals[dst] = (em.srem_pow2(a, k) if rem else em.sdiv_pow2(a, k))
            return
        if expr.startswith(("and ", "or ", "xor ")):
            # 位运算：机器字是 32 位，按位语义不做定标（操作数必须是 Q0）
            bm = re.match(r"(and|or|xor) i(\d+) (%[\w.]+|-?\d+), (%[\w.]+|-?\d+)$", expr)
            if not bm:
                raise RuntimeError("无法解析位运算：%s" % expr[:60])
            bits = int(bm.group(2))
            if bits > 64:
                raise RuntimeError("i%d 位运算暂不支持（机器字是 32 位）" % bits)
            # i64 位运算只用于 ptrtoint 的对齐掩码（(uintptr_t)p & 7/3）：
            # 只取低 32 位即可，高位在上传/比较中恒 0。
            a, b = _int_operand(bm.group(3), vals), _int_operand(bm.group(4), vals)
            fn = {"and": em.bit_and, "or": em.bit_or, "xor": em.bit_xor}[bm.group(1)]
            vals[dst] = fn(a, b)
            return
        if expr.startswith("lshr i64 "):
            # 只用于把 i64 拆字：lshr 32 取高字（结果 i64，高字为 0）。
            # 必须先于通用移位分派，否则会被"i64 移位暂不支持"挡掉。
            sm = re.match(r"lshr i64 (%[\w.]+), (\d+)$", expr)
            if sm is None:
                raise RuntimeError("只支持对 load 出来的 i64 做常量右移：%s" % expr[:60])
            tok = sm.group(1)
            k = int(sm.group(2))
            if tok in i64_vals:
                if k < 32:
                    raise RuntimeError(
                        "只支持 lshr i64 的 32 位及以上位移：%s" % expr[:60])
                hi = i64_vals[tok][1]
                i64_vals[dst] = (hi if k == 32 else em._down(hi, k - 32),
                                 em._iconst(0))
                return
            if tok in vals and not isinstance(vals[tok], tuple):
                # 32 位机器字内的 i64 值（如 q16 乘法的 64 位积）右移：
                # 非负时逻辑右移就是算术右移，可直接用区间收缩的位算子。
                v = vals[tok]
                if v.q != 0 or not (math.isfinite(v.lo) and math.isfinite(v.hi)):
                    raise RuntimeError(
                        "i64 移位操作数区间未知：%s" % expr[:60])
                vals[dst] = (em.ashr_bits(v, k) if v.lo >= 0
                             else em.lshr_bits(v, k))
                return
            raise RuntimeError("只支持对 load 出来的 i64 做常量右移：%s" % expr[:60])
        if expr.startswith(("shl ", "lshr ", "ashr ")):
            # 移位：硬件 shl/shr 的位移量来自指令 imm，只支持编译期常量
            sm = re.match(r"(shl|lshr|ashr) (?:nuw |nsw |exact )*i(\d+) "
                          r"(.+?), (.+)$", expr)
            if not sm:
                raise RuntimeError("无法解析移位：%s" % expr[:60])
            op, bits = sm.group(1), int(sm.group(2))
            if bits > 32:
                raise RuntimeError("i%d 移位暂不支持（机器字是 32 位）" % bits)
            amount = sm.group(4).strip()
            if re.match(r"-?\d+$", amount):
                k = int(amount)
            elif amount.startswith("%"):
                # 位移量来自配置参数（如 QAM 的 m=qm/2）：区间收敛到单点时
                # 按常量特化。硬件 shr/shl 的位移量只能是 imm，真正随数据
                # 变化的位移量仍拒绝（见 test_bitwise 的运行期位移测试）。
                av = _int_operand(amount, vals)
                av_orig = av
                if (not math.isfinite(av.lo) or not math.isfinite(av.hi)
                        or av.lo != av.hi or av.lo != int(av.lo)):
                    if not (math.isfinite(av.lo) and math.isfinite(av.hi)
                            and 0 <= av.hi - av.lo <= 8):
                        # ISA v2：硬件有变量移位（shlv/shrv）时直接发节点。
                        # 只在旧路径会报错的分支生效，既有"≤9 值枚举 select"
                        # 的内核（如 demap）保持原样，回归不受扰动。
                        if getattr(em, "has_isa_v2", False) and op in ("shl", "ashr"):
                            a_v = _int_operand(sm.group(3).strip(), vals)
                            vals[dst] = (em.shlv(a_v, av_orig) if op == "shl"
                                         else em.shrv(a_v, av_orig))
                            return
                        if lenient:
                            k = 0               # 探测遍：按位移 0 过一遍
                        else:
                            raise RuntimeError(
                                "运行期位移量 %s 的取值不唯一（[%g, %g]），无法特化：%s"
                                % (amount, av.lo, av.hi, expr[:60]))
                        av = None
                    else:
                        # 位移量区间小（≤9 个取值）：枚举每个 k 生成常量移位
                        # 结果，再按位移值 select（硬件 imm 限制下唯一办法）。
                        # demap 的 1<<(m-1-j) 就是这种形态。
                        k_lo, k_hi = int(av.lo), int(av.hi)
                        a_tok_ = sm.group(3).strip()
                        if re.match(r"-?\d+$", a_tok_):
                            base_v = em.raw(int(a_tok_), 0)
                            base_n = int(a_tok_)
                        else:
                            base_v = _int_operand(a_tok_, vals)
                            if (not math.isfinite(base_v.lo)
                                    or base_v.lo != base_v.hi):
                                raise RuntimeError(
                                    "运行期位移量 %s 的操作数区间未知：%s"
                                    % (amount, expr[:60]))
                            base_n = int(base_v.lo)
                        cur_v = None
                        for kk in range(k_lo, k_hi + 1):
                            if op == "shl":
                                res = base_n << kk
                            elif op == "lshr":
                                res = (base_n & 0xFFFFFFFF) >> kk
                            else:
                                res = base_n >> kk
                            _rv = em.raw(res, 0)
                            one_k = V(_rv.node, 0, float(res), float(res),
                                      kconst=True)
                            if cur_v is None:
                                cur_v = one_k
                            else:
                                m_ = em.cmp("eq", av_orig, em.const_at(kk, 0))
                                cur_v = em.select(m_, one_k, cur_v)
                        vals[dst] = cur_v
                        return
                else:
                    k = int(av.lo)
            else:
                raise RuntimeError(
                    "运行期位移量暂不支持（%s 的位移量来自指令 imm）：%s"
                    % (op, expr[:60]))
            if not 0 <= k < 32:
                raise RuntimeError("位移量 %d 超出 0..31" % k)
            a_tok = sm.group(3).strip()
            if re.match(r"-?\d+$", a_tok):
                # 字面量操作数：raw 立即数的区间是 ±inf（位模式），但字面量
                # 的数值是编译期已知的——直接算出移位结果，避免区间传染
                # （如 map 的 shl i32 -1, 2 → -4）。
                av = int(a_tok)
                if op == "shl":
                    res = av << k
                elif op == "lshr":
                    res = (av & 0xFFFFFFFF) >> k
                else:
                    res = av >> k
                _rv = em.raw(res, 0)
                # raw 的区间是 ±inf（位模式），但字面量移位的结果是确定的
                vals[dst] = V(_rv.node, 0, float(res), float(res),
                              kconst=True)
                return
            a = _int_operand(a_tok, vals)
            res = {"shl": em.shl_bits, "lshr": em.lshr_bits,
                   "ashr": em.ashr_bits}[op](a, k)
            if getattr(res, "mask", None) is None \
                    and getattr(a, "mask", None) is not None:
                # 右移不会把新的高位变成 1（算术右移是符号位复制），掩码
                # 只会变窄——保守沿用原掩码，让下游 xor/or/sitofp 还能拿到
                # 位级上界（map 的 vi>>1 参与 Gray 码异或就是靠这一步）。
                res = V(res.node, res.q, res.lo, res.hi, mask=a.mask)
            vals[dst] = res
            return
        if expr.startswith("fmul "):
            a, b = re.findall(_OPERAND, expr)
            vals[dst] = em.mul(_val(a, vals, em), _val(b, vals, em))
            return
        if expr.startswith("fadd "):
            a, b = re.findall(_OPERAND, expr)
            vals[dst] = em.add(_val(a, vals, em), _val(b, vals, em))
            return
        if expr.startswith("fsub "):
            a, b = re.findall(_OPERAND, expr)
            vals[dst] = em.sub(_val(a, vals, em), _val(b, vals, em))
            return
        if expr.startswith("fneg "):
            a = re.findall(r"%[\w.]+|[-+]?\d+\.\d+e[-+]\d+", expr)[0]
            vals[dst] = em.neg(_val(a, vals, em))
            return
        if expr.startswith("fdiv "):
            a, b = re.findall(_OPERAND, expr)
            vals[dst] = em.div(_val(a, vals, em), _val(b, vals, em))
            return
        if "@llvm.fmuladd.f64" in expr:
            # ftab 常量替换会把操作数换成裸整数（如 -3）；先剥掉 # 属性
            fma_txt = expr.split("#")[0]
            # 从参数列表开始匹配，避开函数名里 f64 的数字
            fma_txt = fma_txt.split("@llvm.fmuladd.f64(", 1)[-1]
            a, b, c = re.findall(_OPERAND + r"|-?\d+", fma_txt)[:3]
            vals[dst] = em.add(em.mul(_val(a, vals, em), _val(b, vals, em)),
                               _val(c, vals, em))
            return
        # ---- ISA v2 intrinsics（G1b）：只有目标声明了对应 op 才降低 ----
        if getattr(em, "has_isa_v2", False):
            im2 = re.search(r"@llvm\.abs\.i32\(i32 (.+?), i1 (?:true|false)\)", expr)
            if im2:
                vals[dst] = em.abs(_int_operand(im2.group(1).strip(), vals))
                return
            im2 = re.search(r"@llvm\.ctpop\.i32\(i32 (.+?)\)", expr)
            if im2:
                vals[dst] = em.popc(_int_operand(im2.group(1).strip(), vals))
                return
            im2 = re.search(r"@llvm\.ctlz\.i32\(i32 (.+?), i1 (?:true|false)\)", expr)
            if im2:
                vals[dst] = em.clz(_int_operand(im2.group(1).strip(), vals))
                return
            im2 = re.search(r"@llvm\.bswap\.i32\(i32 (.+?)\)", expr)
            if im2:
                vals[dst] = em.bswap(_int_operand(im2.group(1).strip(), vals))
                return
        mm = re.search(r"call i\d+ @llvm\.(s|u)(max|min)\.i\d+"
                       r"\(i\d+ (.+?), i\d+ (.+)\)(?:\s*#\d+)?$", expr)
        if mm:
            # llvm.smax/smin/umax/umin → select 比较。整数在定点域是 Q0。
            signed, kind = mm.group(1) == "s", mm.group(2)
            a = _int_operand(mm.group(3).strip(), vals)
            b = _int_operand(mm.group(4).strip(), vals)
            pred = ("s" if signed else "u") + ("gt" if kind == "max" else "lt")
            mask = em.ucmp(pred, a, b) if not signed else em.cmp(pred, a, b)
            vals[dst] = em.select(mask, a, b)
            return
        if expr.startswith("fcmp "):
            # 条件 → 0/1（定点）：比较出全宽掩码，再取 1.0/0.0
            pred = re.search(r"fcmp (\w+)", expr).group(1)
            ops = re.findall(_OPERAND, expr)
            if len(ops) < 2:
                raise RuntimeError("无法解析 fcmp：%s" % expr[:60])
            va, vb = _val(ops[0], vals, em), _val(ops[1], vals, em)
            if pred not in _FCMP_OK:
                raise RuntimeError(
                    "只支持 fcmp 的 o*/u* 比较（没有 NaN，u* 等价于 o*），遇到 %s" % pred)
            vals[dst] = em.bool_val(em.cmp(pred, va, vb))
            cmp_ops[dst] = (pred, ops[0], ops[1])
            return
        if expr.startswith("icmp "):
            # 指针空判断：切片核的数组参数由 host 保证非空，`p != NULL`
            # 恒真、`p == NULL` 恒假。host 侧 bitops/rate-match 一类内核
            # 都带这种防御性检查，按常量折叠即可（否则整个函数在前端被拒）。
            pm = re.match(r"icmp (eq|ne) (?:[^ ]+\*|ptr) (.+?), null$", expr)
            if pm:
                vals[dst] = em.const_at(1.0 if pm.group(1) == "ne" else 0.0,
                                        0)
                return
            # 整数比较：定点域里整数就是 Q0 的值，复用掩码比较
            im = re.match(r"icmp (\w+) i(\d+) (.+?), (.+)$", expr)
            if not im:
                raise RuntimeError("无法解析 icmp：%s" % expr[:60])
            pred, bits = im.group(1), int(im.group(2))
            a, b = _int_operand(im.group(3), vals), _int_operand(im.group(4), vals)
            if bits > 32:
                # i64 比较：操作数能装进 32 位机器字时等价于 i32 比较
                for v in (a, b):
                    if not (math.isfinite(v.lo) and math.isfinite(v.hi)):
                        raise RuntimeError("icmp i%d 的操作数区间未知，暂不支持" % bits)
                    if v.lo < -(1 << 31) or v.hi > (1 << 31) - 1:
                        raise RuntimeError("icmp i%d 超出 32 位机器字，暂不支持" % bits)
            if pred.startswith("u") and pred[1:] not in ("eq", "ne") \
                    and (a.lo < 0 or b.lo < 0):
                # 区间可能为负时不能直接当有符号比较：走按符号位分流的无符号比较
                vals[dst] = em.bool_val(em.ucmp(pred, a, b), 0)
                return                                  # 翻转后不能再按原区间折叠 select
            vals[dst] = em.bool_val(em.cmp(pred, a, b), 0)
            cmp_ops[dst] = (pred, im.group(3).strip(), im.group(4).strip())
            return
        if expr.startswith("fptosi "):
            fm = re.match(r"fptosi (double|float) (%[\w.]+) to i(\d+)$", expr)
            if not fm:
                raise RuntimeError("无法解析 fptosi：%s" % expr[:60])
            if fm.group(1) != "double":
                raise RuntimeError("fptosi 只支持 double（遇到 %s）" % fm.group(1))
            bits = int(fm.group(3))
            v = em.fptosi(_val(fm.group(2), vals, em))
            if bits > 32:
                # clang 常把 (int)x 降成 fptosi i64 + trunc i32。i64 的字面目标
                # 照常算出 Q0 值，登记成低字（高字 0）；只要值域装得进 int32，
                # 后续 trunc 取低字就是正确结果。
                if not (math.isfinite(v.lo) and math.isfinite(v.hi)) \
                        or v.lo < -(1 << 31) or v.hi > (1 << 31) - 1:
                    if not lenient:
                        raise RuntimeError("fptosi i64 的结果超出 32 位，暂不支持")
                    v = V(v.node, 0, 0.0, 0.0)
                i64_vals[dst] = (v, em._iconst(0))
            vals[dst] = v
            return
        if expr.startswith(("sitofp ", "uitofp ")):
            fm = re.match(r"\w+ i(\d+) (%[\w.]+|-?\d+) to (double|float)$", expr)
            if not fm:
                raise RuntimeError("无法解析类型转换：%s" % expr[:60])
            if int(fm.group(1)) > 32:
                raise RuntimeError("整数宽于 32 位，暂不支持")
            _st = fm.group(2)
            # clang 展开后会出现 `sitofp i32 0 to double`（字面量操作数）
            v = (em.const(float(int(_st))) if re.match(r"-?\d+$", _st)
                 else _val(_st, vals, em))
            if expr.startswith("uitofp") and v.lo < 0:
                raise RuntimeError("uitofp 的操作数区间可能为负")
            if not (math.isfinite(v.lo) and math.isfinite(v.hi)):
                # 位运算链（and/or/xor/shr）的数值区间常常是 ±inf，但它的
                # 「可能为 1 的位」是有限的（vi 的 m 位累加、Gray 码异或后
                # 仍是 m 位）：据此给上界，否则 sitofp→乘法一路 ±inf 无法
                # 定标（map 的 ph_axis_amp 参数就是 Gray 码）。
                _mk = getattr(v, "mask", None)
                # 只有最高位不可能为 1 时才敢按 [0, mask] 收紧：否则值可能
                # 是负数，强行当非负会低估区间、把 Q 选大后截断出错。
                if _mk is not None and not (_mk & 0x80000000):
                    v = V(v.node, v.q, 0.0, float(_mk & 0x7FFFFFFF))
            vals[dst] = V(v.node, v.q, v.lo, v.hi)     # 定点域里整数就是 Q0 的值
            return
        if expr.startswith(("zext ", "sext ")):
            zm = re.match(r"(zext|sext) i(\d+) (%[\w.]+|-?\d+) to i(\d+)$", expr)
            if not zm:
                raise RuntimeError("无法解析位宽扩展：%s" % expr[:60])
            op, sb, tok, db = zm.group(1), int(zm.group(2)), zm.group(3), int(zm.group(4))
            if db > 64:
                raise RuntimeError("%s 到 i%d 超出可用位宽" % (op, db))
            v = _int_operand(tok, vals)
            if sb == 1:
                vals[dst] = em.mask_of(v) if op == "sext" else v
            elif sb == db or op == "sext" or (sb <= 32 and db <= 64):
                # 32 位机器字内的加宽：数值不变（有符号/非负零扩展都等价）。
                # 零扩展按非负解释：负值真实扩展后 ≥2^31，已超出机器字，
                # 前端无法表示；把下界夹到 0 才能让下游（如 q16 乘法的
                # zext i32→i64）拿到有限的非负区间。
                if op == "zext" and v.lo < 0:
                    v = V(v.node, v.q, 0.0, max(0.0, v.hi))
                vals[dst] = v
            elif v.lo >= 0 or lenient:
                vals[dst] = v
            else:
                raise RuntimeError(
                    "zext i%d → i%d 的操作数可能为负，无法用 32 位表示" % (sb, db))
            return
        if expr.startswith("trunc "):
            tm = re.match(r"trunc i(\d+) (%[\w.]+|-?\d+) to i(\d+)$", expr)
            if not tm:
                raise RuntimeError("无法解析 trunc：%s" % expr[:60])
            dst_bits = int(tm.group(3))
            if tm.group(1) != tm.group(3) and dst_bits < 32:
                if dst_bits not in (8, 16):
                    raise RuntimeError("trunc i%s → i%s 需要掩码，暂不支持"
                                       % (tm.group(1), tm.group(3)))
                # i16 截断：低 16 位符号扩展回 32 位（一个 spad 字存一个
                # i16，浪费一半空间换语义正确——demap 的 llr 输出就是
                # trunc i64 → i16）。i8 按 uint8 约定：低 8 位零扩展。
                _tv = _int_operand(tm.group(2), vals)
                hi_ = int(tm.group(1))
                if hi_ > 32:
                    _tv = _int_operand(tm.group(2), vals)  # i64 低字即 Q0
                if dst_bits == 16:
                    _low = em.bit_and(_tv, em.raw(0xFFFF, 0))
                    vals[dst] = em.ashr_bits(em.shl_bits(_low, 16), 16)
                else:
                    vals[dst] = em.bit_and(_tv, em.raw(0xFF, 0))
                return
            if tm.group(2).startswith("%") and tm.group(2) in i64_vals:
                vals[dst] = i64_vals[tm.group(2)][0]     # 低 32 位
                return
            if tm.group(2).startswith("%"):
                vals[dst] = _val(tm.group(2), vals, em)
            else:
                # 字面量截断：Q0 整数直接取低 32 位。raw 的区间是 ±inf，
                # 必须显式给真实区间（demap 的 %43 = trunc i64 %40 依赖它）
                _n = int(tm.group(2)) & 0xFFFFFFFF
                _rv = em.raw(_n, 0)
                vals[dst] = V(_rv.node, 0, float(_n), float(_n),
                              kconst=True)
            return
        if expr.startswith("select "):
            # 指针 select（clang 把 c ? a[i] : b[i] 降成选指针再载入一次）
            pm = re.match(r"select i1 (%[\w.]+), ([\w%.*]+) %([\w.]+), "
                          r"([\w%.*]+) %([\w.]+)$", expr)
            if pm and (pm.group(2).endswith("*") or pm.group(4).endswith("*")):
                c = vals.get(pm.group(1))
                if c is None:
                    raise RuntimeError("select 条件 %s 未定义" % pm.group(1))
                ca, aa, ab, ra, rb = _ptr_parts("%" + pm.group(3))
                cb, ba, bb, rba, rbb = _ptr_parts("%" + pm.group(5))
                if ca is not None or cb is not None:
                    raise RuntimeError("嵌套的指针 select 暂不支持")
                ptr_sel[dst] = (c, aa, ba, ra, rba)
                return
            if re.match(r"select i1 %[\w.]+, [\w%.*]+\* ", expr):
                # 指针 select 树（clang 会用它从常量表里挑一行）：叶子是地址，
                # 载入时每个候选各读一次、按条件选择。树里的内联 GEP 也支持。
                hm = re.match(r"select i1 (%[\w.]+), (.+)$", expr)
                ops = _split_fields(hm.group(2)) if hm else []
                if len(ops) == 2:
                    parts = [op.strip().split(" ", 1) for op in ops]
                    if all(len(p_) == 2 for p_ in parts) \
                            and parts[0][0].endswith("*") and parts[1][0].endswith("*"):
                        ptr_tree[dst] = ("sel", hm.group(1),
                                         parts[0][1].strip(), parts[1][1].strip())
                        return
                return
            # c ? a : b：c 是 0/1 的定点值，先转成全宽掩码
            sm = re.match(r"select i1 (%[\w.]+), ([\w%.*]+) (.+?), "
                          r"([\w%.*]+) (.+)$", expr)
            if sm is None:
                # 字面量条件（如 select i1 0, double %a, double %b）：
                # clang 把常量折叠后的条件留成 i1 0/1，直接选边，不建 select 节点。
                sl = re.match(r"select i1 ([01]), ([\w%.*]+) (.+?), "
                              r"([\w%.*]+) (.+)$", expr)
                if sl:
                    ty_a, tok_a, ty_b, tok_b = sl.group(2), sl.group(3), sl.group(4), sl.group(5)
                    is_int_l = ty_a.startswith("i") and ty_a != "i1"

                    def pick_l(t: str) -> V:
                        t = t.strip()
                        if is_int_l and re.match(r"-?\d+$", t):
                            return em._iconst(int(t))
                        return _int_operand(t, vals) if is_int_l else _val(t, vals, em)
                    vals[dst] = pick_l(tok_a if sl.group(1) == "1" else tok_b)
                    return
                raise RuntimeError("无法解析 select：%s" % expr[:60])
            cname = sm.group(1)
            ta, tb = sm.group(2), sm.group(4)
            tok_a, tok_b = sm.group(3).strip(), sm.group(5).strip()
            is_int = ta.startswith("i") and ta != "i1"

            def pick(t: str) -> V:
                t = t.strip()
                if is_int and re.match(r"-?\d+$", t):
                    return em._iconst(int(t))   # 整数立即数按 Q0 落 spad
                return _int_operand(t, vals) if is_int else _val(t, vals, em)
            # 条件在区间上已经能判定真假时直接选边：省一条 select，也避免
            # `x > 700 ? 700 : x` 这类钳位把区间撑成 [-700, 700]。
            info = cmp_ops.get(cname)
            # profile（cases/二次定标）区间只是若干样本的 min/max，不是
            # 保证界：pa[22] 与 pa[23] 的 4 条样本区间若不相交，就会把
            # `pa[22]+x > pa[23]+y ? ...` 折成单边，换一组输入就错
            # （实测 acs_ab 64 个 max 折丢 6 个，pb[43/49/51] 反相）。
            # 只有无 profile 的推导区间才允许按区间判定比较结果。
            if info is not None and not hints and not getattr(em, "fp32", False):
                va, vb = _operand_v(info[1], vals), _operand_v(info[2], vals)
                truth = None if va is None or vb is None else _cmp_scan(info[0], va, vb)
                if truth is not None:
                    vals[dst] = pick(tok_a if truth else tok_b)
                    return
            # max/min 模式：select(icmp sgt a, b ? a : b) 直接用硬件 OP_MAX。
            # 通用 and/xor/sub 惯用法每处要 6~8 个节点外加 2 个常量负载——
            # 64 状态 ACS 每步 64 个 max，实测多出 ~330 个节点、128 个 ld，
            # 路由槽 753 直接撑爆 spad 窗口。
            # 符号差模式：clang 在同一基本块里已有 g = sub(a,b) 时，会把
            # 「a>b ? a : b」改写成 select(icmp slt g, 0, b, a)——icmp 操作数
            # 与 select 值不再相同，上面的模式接不住。这里识别 g 的定义节点
            # 是 sub(a,b)（或 sub(b,a)），还原成 max/min。
            if info is not None and is_int and info[0] in ("slt", "sgt") \
                    and (info[1] in ("0", "-0") or info[2] in ("0", "-0")):
                _gt_tok = info[1] if info[2] in ("0", "-0") else info[2]
                _gv = vals.get(_gt_tok)
                _gn = getattr(_gv, "node", None) if _gv is not None else None
                _gdef = None
                if _gn is not None:
                    for _x in reversed(em.lang.nodes):
                        if _x["id"] == _gn:
                            _gdef = _x
                            break
                if _gdef is not None and _gdef["op"] == "sub" \
                        and len(_gdef["inputs"]) == 2:
                    _va = pick(tok_a)
                    _vb = pick(tok_b)
                    _na = getattr(_va, "node", None)
                    _nb = getattr(_vb, "node", None)
                    _ia, _ib = _gdef["inputs"]
                    if _ia == _na and _ib == _nb:
                        # g = a-b < 0 → a<b → 选中的 b 是较大者 → max
                        vals[dst] = em.max(_va, _vb)
                        return
                    if _ia == _nb and _ib == _na:
                        vals[dst] = em.min(_va, _vb)
                        return
            if info is not None and (is_int or getattr(em, "has_minmax", False)):
                pred, xa, xb = info
                xa, xb = xa.strip(), xb.strip()
                ta_, tb_ = tok_a, tok_b
                if pred in ("sgt", "sge", "ugt", "uge", "ogt", "oge"):
                    if xa == ta_ and xb == tb_:
                        vals[dst] = em.max(pick(ta_), pick(tb_))
                        return
                    if xa == tb_ and xb == ta_:
                        vals[dst] = em.min(pick(ta_), pick(tb_))
                        return
                elif pred in ("slt", "sle", "ult", "ule", "olt", "ole"):
                    if xb == ta_ and xa == tb_:
                        vals[dst] = em.max(pick(ta_), pick(tb_))
                        return
                    if xb == tb_ and xa == ta_:
                        vals[dst] = em.min(pick(ta_), pick(tb_))
                        return
            vc = vals.get(cname)
            if vc is None:
                raise RuntimeError("select 条件 %s 未定义" % cname)
            # select(c, (1<<k), 0) → c << k：c 是 0/1 的比较结果。
            # 判决位打包（Viterbi）就长这样——clang 把 (gt>>31)&1<<k 优化成
            # 常量 select，通用 and/xor 惯用法每处 ~5 个节点还带 2 个常量负载。
            _va0 = pick(tok_a)
            _vb0 = pick(tok_b)
            _na0 = getattr(_va0, "node", None)
            _nb0 = getattr(_vb0, "node", None)

            def _cval(nid):
                if nid is None:
                    return None
                for _x in reversed(em.lang.nodes):
                    if _x["id"] == nid and _x["op"] == "ld":
                        return em.lang.consts.get(_x.get("imm"))
                return None

            _ca = _cval(_na0)
            _cb = _cval(_nb0)
            # consts 表存的是 float，位运算前转成整数（非整数值不匹配）
            _ca = int(_ca) if _ca is not None and float(_ca).is_integer() else None
            _cb = int(_cb) if _cb is not None and float(_cb).is_integer() else None
            if _cb == 0 and _ca is not None and _ca >= 1 and (_ca & (_ca - 1)) == 0:
                vals[dst] = em.shl_bits(vc, _ca.bit_length() - 1)
                return
            if _ca == 0 and _cb is not None and _cb >= 1 and (_cb & (_cb - 1)) == 0:
                vals[dst] = em.shl_bits(em.sub(em._iconst(1), vc),
                                   _cb.bit_length() - 1)
                return
            vals[dst] = em.select(em.mask_of(vc), _va0, _vb0)
            return
        if expr.startswith("insertvalue "):
            im = re.match(r"insertvalue (\{[^}]*\}) "
                          r"(%[\w.]+|poison|zeroinitializer), [\w.]+\s+([^,]+), "
                          r"(?:i32 )?(\d+)$", expr)
            if not im:
                raise RuntimeError("无法解析 insertvalue：%s" % expr[:60])
            agg = _agg_operand(im.group(2), vals, im.group(1))
            i = int(im.group(4))
            vals[dst] = agg[:i] + (_val(im.group(3), vals, em),) + agg[i + 1:]
            return
        if expr.startswith("extractvalue "):
            xm = re.match(r"extractvalue (\{[^}]*\}) (%[\w.]+), (?:i32 )?(\d+)$", expr)
            if not xm:
                raise RuntimeError("无法解析 extractvalue：%s" % expr[:60])
            agg = vals.get(xm.group(2))
            if not isinstance(agg, tuple):
                raise RuntimeError("extractvalue 的来源 %s 不是结构体值" % xm.group(2))
            vals[dst] = agg[int(xm.group(3))]
            return
        if expr.startswith("phi ") or expr.startswith("br "):
            raise RuntimeError("phi/br 必须由结构化控制流处理：%s" % expr[:60])
        raise RuntimeError("未支持的 IR 指令：%s" % expr[:80])

    # ----- §8 常量折叠（_fold_consts/_fold_seeds/_fold_sub/_fold_body） -----
    def _fold_consts(instrs: list[str], seeds: dict[str, str]) -> dict[str, str]:
        """展开替换表：种子 = 归纳变量本轮值 + vals 里的 Q0 单点值。

        只放种子、不放推导值：dst 行保留、由 lower 的常量运算自然传播单点值
        （sext/add/mul 对常量操作数生成单点 V，GEP/全局表读的动态下标随之
        变成单点区间）。这样 dyn_glob/dyn_ptr 登记的名字链仍然有效。
        """
        return dict(seeds)

    def _fold_seeds(vals: dict) -> dict[str, str]:
        """vals 里 Q0 单点整数值也当折叠种子（外层展开留下的常量）。"""
        out = {}
        for k, v in vals.items():
            if (v.q == 0 and v.lo == v.hi and math.isfinite(v.lo)
                    and float(v.lo).is_integer() and abs(v.lo) < (1 << 31)):
                out[k] = str(int(v.lo))
        return out

    def _fold_sub(ln: str, table: dict[str, str]) -> str:
        for k, v in table.items():
            ln = re.sub(r"%s(?![\w.])" % re.escape(k), v, ln)
        return ln

    def _fold_body(lines: list[str], table: dict[str, str]) -> list[str]:
        """应用替换表：只换操作数引用，dst 不在表里所以定义行保持有效。"""
        return [_fold_sub(ln, table) for ln in lines]

    # ----- §9 循环展开（unroll_self_loop / unroll_rt_loop / unroll_cross_loop） -----
    def _mask_const(truth: bool) -> V:
        """常量全宽掩码（0 或 -1，区间单点）：select 可据此直接取一支。"""
        rawv = em.raw(-1 if truth else 0)
        val = -1.0 if truth else 0.0
        v = V(rawv.node, 0, val, val, kconst=True)
        v.m01 = True
        return v

    def _loop_mask_int(pred: str, x: int, bv: V):
        """循环条件掩码：上界是编译期单点时直接给常量掩码。

        展开期的 `select(mask, new, prev)` 在 prev==0 时会被 lower 折成
        `bit_and(new, mask)`；若 mask 的区间未知（±inf），结果区间也变成
        ±inf——map 的 vi/vq 位累加正是这样把后面的乘法逼到"区间未知"。
        常量掩码还能让 select 直接取一支，省掉整条比较/选择链。
        上界不是单点（区间供给）时返回 None，调用方退回 em.cmp。
        """
        if not (math.isfinite(bv.lo) and bv.lo == bv.hi):
            return None
        k = int(round(bv.lo))
        p = pred[1:] if pred[:1] in ("s", "u") else pred
        truth = {
            "lt": x < k, "le": x <= k, "gt": x > k, "ge": x >= k,
            "eq": x == k, "ne": x != k,
        }.get(p)
        if truth is None:
            return None
        return _mask_const(truth)

    # ----- §9b 硬件循环 lowering（--hw-loop）：只 lowering 一轮，ld/st 按轮平移 -----
    hw_addrs: set[int] = set()      # 第 0 轮里需要按迭代号平移的 spad 地址
    hw_trip = [0]                   # 单轮图对应的一次 run 迭代次数
    hw_trip_expr: list[str | None] = [None]   # 迭代次数来自运行期标量实参时的 host 表达式
    # 运行期 trip 的保守上界：spad 逻辑窗口只有 11 位（2048 字），任何一组
    # 按轮平移的地址都不会越出它；用它做跨轮依赖检查的最坏情况。
    RUNTIME_TRIP_CAP = 2048
    scalar_ints = {"%" + str(idx) for ty, idx in scalar_params
                   if re.match(r"i\d+$", ty)}

    def _host_trip_expr(tok: str, depth: int = 0) -> str | None:
        """把循环上界 SSA 追溯成只含标量实参的 host C 表达式。

        运行期 trip 的意义就在这儿：上界（如 `nbits / qm`）不必在编译期
        定值，主机每次调用按实参算出来写 REG_LOOP_CTRL.count 即可。无法
        用 C 整数运算表达（浮点、调用、内存读）时返回 None，交回原展开路径。
        """
        tok = tok.strip()
        if depth > 8:
            return None
        if re.match(r"-?\d+$", tok):
            return str(int(tok))
        if tok.startswith("%"):
            if tok in scalar_ints:
                return tok
            expr = defs.get(tok, "")
            m = re.match(r"(?:zext|sext|trunc) i\d+ (.+) to i\d+$", expr)
            if m:
                return _host_trip_expr(m.group(1), depth + 1)
            m = re.match(r"(add|sub|mul|sdiv|udiv|srem|urem) "
                         r"(?:nuw |nsw |exact )*i\d+ (.+?), (.+)$", expr)
            if m is None:
                return None
            a = _host_trip_expr(m.group(2), depth + 1)
            b = _host_trip_expr(m.group(3), depth + 1)
            if a is None or b is None:
                return None
            op = m.group(1)
            if op in ("udiv", "urem"):
                return "((unsigned)(%s) %s (unsigned)(%s))" % (
                    a, "/" if op == "udiv" else "%", b)
            return "(%s %s %s)" % (a, {"add": "+", "sub": "-", "mul": "*",
                                       "sdiv": "/", "srem": "%"}[op], b)
        return None

    def _hw_loop_once(info: dict, exit_l: str, vals: dict, stores: dict) -> bool:
        """把规范计数循环降低成单轮图（硬件循环），成功返回 True。

        只接受最保守的形态：编译期初值、步长 1 的递增自环、无跨迭代 carried
        phi、归纳变量只出现在 GEP 的 i64 下标位、循环前只有标量参数 ld、循环
        后不再访存。任一条件不满足返回 False，调用方静默回退到完全展开路径。

        成功时把「第 0 轮地址」记进 hw_addrs（发射器据此按轮平移），并把
        trip_count 记进 hw_trip。
        """
        if info["desc"] or not info["ini_const"] or info["dstep"] != 1:
            return False
        if stores:
            return False
        # 循环外前导节点只容许固定地址的 ld（标量参数、数组/指针参数基址、
        # 常量区）：它们在循环段里每轮重读同一个地址，语义不变；算术、写和
        # 可变访存前导都会破坏「整段即循环体」。这些 ld 的地址稍后与按轮平移
        # 的写地址对账——被某轮写覆盖的前导 ld 不能并入单轮循环体。
        pre_ld_addrs: set[int] = set()
        for _n in em.lang.nodes:
            if _n.get("op") == "st":
                return False
            if _n.get("op") != "ld":
                # 循环外的纯算术/比较（如入口的 `if (n > 0)` 守卫）每轮重算
                # 结果相同，可以并入单轮循环体。
                continue
            if _n.get("imm") is None:
                return False
            pre_ld_addrs.add(int(_n["imm"]))
        base, nxt = info["base"], info["nxt"]
        for ph in info["instrs"]:
            if " = phi " in ph and _phi_pairs(ph)[0] != base:
                return False                    # 跨迭代 carried phi
        rhs_base = _base_name(info["rhs"])
        if re.match(r"-?\d+$", info["rhs"]):
            bv = em.const(float(int(info["rhs"])))
        elif rhs_base in vals:
            bv = vals[rhs_base]
        else:
            return False
        finite = math.isfinite(bv.hi)
        static_n = _loop_n_iter(info, bv.hi) if finite else None
        # 运行期 trip：上界可追溯为标量实参表达式，且没有有限上界/超过展开上限
        # 时，微码只放一轮、trip 由主机按实参算。有限且可展开的循环保持原
        # 编译期常量路径，既有硬件循环内核生成结果不变。
        rt = _host_trip_expr(info["rhs"])
        runtime = (rt is not None and "%" in rt
                   and info["pred"] in ("slt", "ult", "sle", "ule", "eq", "ne")
                   and info["dstep"] in (1, -1))
        if runtime and (not finite or static_n > max_unroll or static_n <= 1):
            n_iter = RUNTIME_TRIP_CAP
            rt_trip = rt
        elif finite:
            n_iter = static_n
            rt_trip = None
        else:
            return False
        if n_iter <= 1:
            return False
        init_i = int(info["ini"])
        body = [ln for ln in info["instrs"][:-1]
                if " = phi " not in ln
                and not ln.startswith(info["cond"] + " = ")
                and not ln.startswith(nxt + " = ")]
        ind_re = re.compile(r"%s(?![\w.])" % re.escape(base))
        ind_ptrs: set[str] = set()               # 由归纳变量决定地址的指针
        for ln in body:
            if not ind_re.search(ln):
                continue
            gm = re.match(r"(%[\w.]+) = getelementptr inbounds "
                          r"(?:double|i32), (?:double|i32)\* %[\w.]+, "
                          r"i64 %([\w.]+)$", ln)
            if gm is None:
                return False
            # 归纳变量可能出现在指针位（续算成指针的循环）或下标位（普通的
            # `p[i]`）；两种形态都接受，base 必须恰好是 GEP 的索引。
            if ("%" + gm.group(2) != base
                    and "%" + gm.group(3) != base):
                return False        # 归纳变量有非地址用途，或下标不是单位步长
            ind_ptrs.add(gm.group(1))
        for _ in range(4):          # 常量偏移链：%p2 = gep %p1, 常数
            _more = set()
            for ln in body:
                gm = re.match(r"(%[\w.]+) = getelementptr inbounds "
                              r"(?:double|i32), (?:double|i32)\* (%[\w.]+), "
                              r"i64 -?\d+$", ln)
                if gm is not None and gm.group(2) in ind_ptrs:
                    _more.add(gm.group(1))
            if _more <= ind_ptrs:
                break
            ind_ptrs |= _more
        body_defs = {mm.group(1) for mm in
                     (re.match(r"\s*(%[\w.]+) = ", ln) for ln in body) if mm}
        seeds = {k: v for k, v in _fold_seeds(vals).items()
                 if k not in body_defs}
        seeds[base] = str(init_i)   # base 最后覆盖：vals 里可能残留上一轮值
        sub_body = [ind_re.sub(str(init_i), ln) for ln in _fold_body(body, seeds)]


        pred_addr: dict[str, int] = {}
        read_addrs: set[int] = set()     # 按轮平移的读地址（第 0 轮）
        write_addrs: set[int] = set()    # 按轮平移的写地址（第 0 轮）
        fixed_addrs: set[int] = set()    # 循环内固定地址读写（每轮同一个地址）

        def _pred(tok: str) -> int:
            if tok in pred_addr:
                return pred_addr[tok]
            return addr_of(tok)

        try:
            for ln in sub_body:
                gm = re.match(r"(%[\w.]+) = getelementptr inbounds "
                              r"(?:double|i32), (?:double|i32)\* (%[\w.]+), "
                              r"i64 (-?\d+)$", ln)
                if gm is not None:
                    pred_addr[gm.group(1)] = _pred(gm.group(2)) + int(gm.group(3))
                    continue
                if ln.startswith("store "):
                    sm = re.match(r"store (?:double|i32|i8|i16|i1) .+, "
                                  r"(?:double|i32|i8|i16|i1)\* (%[\w.]+)(?:,|\s*$)",
                                  ln)
                    if sm is None or sm.group(1) not in ind_ptrs:
                        return False    # 固定地址写：每轮互相覆盖，不能单轮化
                    if sm.group(1) in dyn_ptr and sm.group(1) not in pred_addr:
                        return False    # 下标没有静态化，地址不可预知
                    write_addrs.add(_pred(sm.group(1)))
                    continue
                lm = re.match(r"(%[\w.]+) = load (i64|double|i32|i8|i1), "
                              r"(?:i64|double|i32|i8|i1)\* (%[\w.]+)", ln)
                if lm is None:
                    # 内联 GEP 的读（固定地址）：只记地址，不进按轮平移的集合
                    ig = re.search(r"getelementptr inbounds .+", ln)
                    if ig is not None and "load " in ln:
                        fixed_addrs.add(_addr_of_tok(ig.group(0)))
                    continue
                if lm.group(3) in dyn_glob:
                    return False
                # 静态登记阶段的 dyn_ptr 在这里已随常量下标 GEP 静态化（地址在
                # pred_addr 里），只有真正残留的动态下标才回退。
                if lm.group(3) in dyn_ptr and lm.group(3) not in pred_addr:
                    return False
                a = _pred(lm.group(3))
                _as = (a, a + 1) if lm.group(2) == "i64" else (a,)
                if lm.group(3) in ind_ptrs:
                    read_addrs.update(_as)
                else:
                    fixed_addrs.update(_as)
        except RuntimeError:
            return False
        if not write_addrs:
            return False

        # 跨轮存储依赖：同区里按轮平移的读地址必须与写地址逐个相同（原地读写），
        # 否则第 j 轮可能读到上一轮的写，单轮图表达不了。
        def _hw_region(a: int):
            for _i, (_lo, _hi) in enumerate(_regions):
                if _lo <= a < _hi:
                    return ("p", _i)
            for _r, _b in alloca_base.items():
                if _b <= a < _b + alloca_words.get(_r, 0):
                    return ("a", _r)
            for _r, _b in global_base.items():
                _g = (globals or {}).get(_r.lstrip("@")) or {}
                if _b <= a < _b + int(_g.get("words", 0) or 0):
                    return ("g", _r)
            return ("x", a)

        # 跨轮 RAW 依赖：第 i 轮的读地址不能等于其它轮（地址按轮 +1 平移）的写地址。
        # 不同基址的并行读写没有依赖，同一轮同一地址（原地读写）也安全；只有
        # 同区内距离落在轮距内且不是同一地址时才回退。
        for _r in read_addrs:
            for _w in write_addrs:
                if _hw_region(_r) != _hw_region(_w):
                    continue
                if _r != _w and abs(_r - _w) <= n_iter - 1:
                    return False
        # 循环内固定地址读与前导 ld：地址若被某轮的平移写扫过，每轮读到的值
        # 就不同，单轮图表达不了（第 0 轮写覆盖也要回退：ld 会被缓存复用）。
        for _a in fixed_addrs | pre_ld_addrs:
            for _w in write_addrs:
                if _hw_region(_a) != _hw_region(_w):
                    continue
                if _w - 1 < _a < _w + n_iter:
                    return False
        # 循环后还要访存：这些访问会在每轮重复执行（读到的是第 0 轮地址），
        # 只有纯标量的收尾计算才能安全地留在同一个循环段里。
        _pend = [exit_l]
        _seen: set[str] = set()
        while _pend:
            _b = _pend.pop()
            if _b in _seen or _b not in blocks:
                continue
            _seen.add(_b)
            for _ln in blocks[_b]:
                if (_ln.startswith("store ") or " = load " in _ln
                        or " call " in _ln or "memset" in _ln):
                    return False
            _pend.extend(_succ(_b))

        vals[base] = em._iconst(init_i)
        # 循环前的 pre_ld 缓存的是第 0 轮地址的值；循环体复用同一缓存会
        # 漏掉 loop_idx 标记（该读在后续轮次仍读第 0 轮地址）。清空让循环体
        # 的每次访存都生成独立节点并随轮平移。
        em._ld_cache.clear()
        local: dict[int, V] = dict(stores)
        for ln in sub_body:
            lower_instr(ln, vals, local)
        stores.clear()
        stores.update(local)
        hw_addrs.update(read_addrs)
        hw_addrs.update(write_addrs)
        hw_trip[0] = n_iter
        if rt_trip:
            init_i = int(info["ini"])
            off = int(info.get("offset", 0) or 0)
            if info["pred"] in ("eq", "ne"):
                hw_trip_expr[0] = ("(%s - %d)" % (rt_trip, init_i)
                                   if info["dstep"] > 0
                                   else "(%d - %s)" % (init_i, rt_trip))
            elif info["pred"] in ("slt", "ult"):
                hw_trip_expr[0] = "(%s - %d - %d)" % (rt_trip, init_i, off)
            else:                                   # sle/ule
                hw_trip_expr[0] = "(%s - %d - %d + 1)" % (rt_trip, init_i, off)
        else:
            hw_trip_expr[0] = None
        return True

    def unroll_self_loop(block: str, instrs: list[str], cond: str, exit_l: str,
                         vals: dict, stores: dict) -> None:
        """单块自环：按上界展开 + 谓词化。

        每轮迭代把归纳变量替换成常量，GEP/下标随之变成固定地址；写回和
        跨迭代的 phi 用 `select(mask, new, old)` 合并，mask 就是循环条件。
        上界来自测试向量（`--cases` 的实测区间）或常量；没有上界就留给主机。
        """
        info = _loop_info(block, instrs)
        if info is None:
            raise RuntimeError(
                "循环不是可展开的规范计数形式（需要单块自环 + 整数归纳变量 + < 上界）")
        if info["desc"] or not info["ini_const"]:
            # 初值/上界来自运行期数据（区间已知）：不做常量替换，逐轮实算条件
            unroll_rt_loop(info, vals, stores)
            return
        pred, rhs = info["pred"], info["rhs"]
        base, nxt, ini = info["base"], info["nxt"], info["ini"]
        offset, cond = info["offset"], info["cond"]

        # 上界：常量或带区间估计的标量参数（可能被 zext 包了一层）
        rhs_base = _base_name(rhs)
        if re.match(r"-?\d+$", rhs):
            bv = em.const(float(int(rhs)))
        elif rhs_base in vals:
            bv = vals[rhs_base]
        else:
            raise RuntimeError("循环上界 %s 不是标量参数或常量" % rhs)
        init_i = int(ini)
        if not math.isfinite(bv.hi):
            if not lenient:
                raise RuntimeError(
                    "循环次数的上界未知：需要测试向量（--cases）给出取值范围，"
                    "或把循环改成编译期常量次数")
            n_iter = 0                      # 探测遍：没有区间，先按 0 轮过一遍
        else:
            n_iter = _loop_n_iter(info, bv.hi)
        if n_iter > max_unroll:
            raise RuntimeError("循环上界 %d 超过展开上限 %d" % (n_iter, max_unroll))

        # 第 j 轮的归纳值：单块自环的步长按 1 计，与下文 seeds/ind_re.sub 同口径
        def ind_val(j: int) -> int:
            return init_i + j

        # 迭代体：去掉 phi、循环条件、自增那一条和终结 br
        body = [ln for ln in instrs[:-1]
                if " = phi " not in ln
                and not ln.startswith(cond + " = ")
                and not ln.startswith(nxt + " = ")]

        # 其它跨迭代 phi：先取前驱初值
        carried: dict[str, V] = {}
        nxt_of: dict[str, str] = {}
        for ph in instrs:
            if " = phi " not in ph:
                continue
            pname, pty, ppairs = _phi_pairs(ph)
            if pname == base:
                continue
            ini_op = next(op for op, lb in ppairs if lb != block)
            pnxt = next(op for op, lb in ppairs if lb == block)
            if pty.startswith("{"):
                carried[pname] = _agg_operand(ini_op, vals, pty)
            elif pty.startswith("i"):
                carried[pname] = _int_operand(ini_op, vals)
            else:
                carried[pname] = _val(ini_op, vals, em)
            nxt_of[pname] = pnxt

        ind_re = re.compile(r"%s(?![\w.])" % re.escape(base))
        if n_iter == 0:
            # 零轮：块体不会执行，但出口 phi 可能引用块内定义的值（那一路不可达）。
            # 按初值算一遍拿到定义，写回全部丢弃。
            for pname, v in carried.items():
                vals[pname] = v
            tmp: dict[int, V] = {}
            for ln in body:
                lower_instr(ind_re.sub(str(init_i), ln), vals, tmp)
            for pname, v in carried.items():
                vals[pname] = v
        for j in range(n_iter):
            # 归纳变量的当轮值必须进 vals：`%p = gep ..., i64 %i` 走 dyn_ptr/dyn_glob
            # 时用的是 vals[%i]（文本替换只覆盖静态 GEP），不设就会沿用上一轮的
            # 索引（mini3 的 yv[k] 两轮都读成 k=0 就是这个原因）。
            vals[base] = em._iconst(ind_val(j))
            for pname, v in carried.items():
                vals[pname] = v
            local: dict[int, V] = dict(stores)  # 继承循环外已写值（yv 等局部数组先写后读）
            body_defs = set()
            for src_ in body:
                m_ = re.match(r"\s*(%[\w.]+) = ", src_)
                if m_:
                    body_defs.add(m_.group(1))
            seeds = {k: v for k, v in _fold_seeds(vals).items()
                     if k not in body_defs}
            seeds[base] = str(init_i + j)     # base 最后覆盖：vals 里可能残留上一轮值
            ftab = seeds
            for ln in _fold_body(body, ftab):
                lower_instr(ind_re.sub(str(init_i + j), ln), vals, local)
            if pred in ("eq", "ne"):
                # 计数循环：既有公式（第 j 轮有效 iff 归纳值 < 上界）。
                # 旧值比较 do-while（pre_cmp）每一轮都执行，掩码恒真。
                if info.get("pre_cmp") and pred == "eq":
                    mask = _mask_const(True)
                else:
                    mask = _loop_mask_int("lt", init_i + j + offset, bv) or \
                        em.cmp("lt", em.const_at(init_i + j + offset, 0), bv)
            else:
                # 不等式谓词：第 j 轮执行 iff cont(ind_j)（与 cross-loop 统一，
                # 修复旧公式 cont(ind_{j+1}) 丢最后一轮的 off-by-one）。
                cont_mp = ("lt" if pred in ("slt", "ult", "sge") else "le")
                mask = _loop_mask_int(cont_mp, init_i + j, bv) or \
                    em.cmp(cont_mp, em.const_at(init_i + j, 0), bv)
            for a, v in local.items():
                old = stores.get(a)
                if old is None:
                    old = em.ld(a, v.lo, v.hi)      # 循环之前 spad 里的值
                stores[a] = em.select(mask, v, old)
            for pname, prev in list(carried.items()):
                tok = nxt_of[pname]
                new = vals.get(tok) if tok.startswith("%") else None
                if new is None:
                    raise RuntimeError("循环里没有定义跨迭代值 %s" % tok)
                carried[pname] = _select_val(mask, new, prev)
        for pname, v in carried.items():
            vals[pname] = v

    def unroll_rt_loop(info: dict, vals: dict, stores: dict) -> None:
        """初值/上界来自运行期数据的单块循环：逐轮实算条件 + 谓词化。

        与常量版不同，这里不把归纳变量替换成常量（它的起点是数据），
        而是按最坏轮数展开，每轮用当前值算出「是否继续」的掩码：
        `while (k > 0) { x *= 2; k--; }` 这种由数据决定轮数的循环因此也能
        变成直线代码，代价是每轮多几条 select。
        """
        pred, rhs = info["pred"], info["rhs"]
        base, nxt, cond = info["base"], info["nxt"], info["cond"]
        offset, dstep = info["offset"], info["dstep"]
        start = vals.get(base)
        if start is None:
            raise RuntimeError("循环归纳变量 %s 没有初值" % base)
        rhs_base = _base_name(rhs)
        if re.match(r"-?\d+$", rhs):
            bv = em.const(float(int(rhs)))
        elif rhs_base in vals:
            bv = vals[rhs_base]
        else:
            raise RuntimeError("循环上界 %s 不是标量参数或常量" % rhs)
        finite = (math.isfinite(start.lo) and math.isfinite(start.hi)
                  and math.isfinite(bv.lo) and math.isfinite(bv.hi))
        if not finite:
            if not lenient:
                raise RuntimeError(
                    "循环次数的上界未知：需要测试向量（--cases）给出取值范围，"
                    "或把循环改成编译期常量次数")
            n_iter = 0                      # 探测遍：没有区间，先按 0 轮过一遍
        else:
            n_iter = _n_iter_rt(pred, start, offset, bv, dstep)
        if n_iter > max_unroll:
            raise RuntimeError("循环上界 %d 超过展开上限 %d" % (n_iter, max_unroll))

        body = [ln for ln in info["instrs"][:-1]
                if " = phi " not in ln
                and not ln.startswith(cond + " = ")
                and not ln.startswith(nxt + " = ")]
        cond_ln = next(ln for ln in info["instrs"] if ln.startswith(cond + " = "))
        nxt_ln = next((ln for ln in info["instrs"] if ln.startswith(nxt + " = ")), None)

        # 其它跨迭代 phi：先取前驱初值
        carried: dict[str, V] = {}
        nxt_of: dict[str, str] = {}
        for ph in info["instrs"]:
            if " = phi " not in ph:
                continue
            pname, pty, ppairs = _phi_pairs(ph)
            if pname == base:
                continue
            ini_op = next(op for op, lb in ppairs if lb != info["block"])
            pnxt = next(op for op, lb in ppairs if lb == info["block"])
            if pty.startswith("{"):
                carried[pname] = _agg_operand(ini_op, vals, pty)
            elif pty.startswith("i"):
                carried[pname] = _int_operand(ini_op, vals)
            else:
                carried[pname] = _val(ini_op, vals, em)
            nxt_of[pname] = pnxt

        cur = start
        if n_iter == 0:
            # 零轮：块体不执行，但出口 phi 可能引用块内定义的值（那一路不可达）。
            # 按初值算一遍拿到定义，写回丢弃。
            vals[base] = start
            for pname, v in carried.items():
                vals[pname] = v
            tmp: dict[int, V] = {}
            for ln in body:
                lower_instr(ln, vals, tmp)
            if nxt_ln is not None:
                lower_instr(nxt_ln, vals, tmp)
            return
        for _ in range(n_iter):
            vals[base] = cur
            for pname, v in carried.items():
                vals[pname] = v
            local: dict[int, V] = dict(stores)  # 继承循环外已写值（yv 等局部数组先写后读）
            for ln in body:
                lower_instr(ln, vals, local)
            if nxt_ln is not None:              # 归纳变量的下一轮取值
                lower_instr(nxt_ln, vals, local)
            if pred in ("eq", "ne"):
                # do-while 计数等同于「当前值还没到终点」
                mask = em.cmp("lt" if int(dstep) > 0 else "gt", cur, bv)
            else:
                lower_instr(cond_ln, vals, local)
                mask = em.mask_of(vals[cond])
            for a, v in local.items():
                old = stores.get(a)
                if old is None:
                    old = em.ld(a, v.lo, v.hi)      # 循环之前 spad 里的值
                stores[a] = em.select(mask, v, old)
            for pname, prev in list(carried.items()):
                tok = nxt_of[pname]
                new = vals.get(tok) if tok.startswith("%") else None
                if new is None:
                    raise RuntimeError("循环里没有定义跨迭代值 %s" % tok)
                carried[pname] = _select_val(mask, new, prev)
            nb = vals.get(nxt) if nxt.startswith("%") else None
            if nb is None:
                raise RuntimeError("循环里没有定义归纳变量 %s 的下一个值" % base)
            cur = _select_val(mask, nb, cur)
            # 无符号循环的归纳变量：掩码一旦为假 cur 不再变化，真实执行中不会为负；
            # 选择链的区间并集会把 lo 拉到 -1，这里收紧，后面的无符号比较才能降。
            if pred.startswith("u") and start.lo >= 0 and cur.lo < 0:
                cur = V(cur.node, cur.q, 0.0, cur.hi)
        vals[base] = cur
        for pname, v in carried.items():
            vals[pname] = v

    def unroll_cross_loop(info: dict, vals: dict, stores: dict) -> str:
        """跨两块循环：展开策略与单块自环一致（常量替换 + 谓词化写回）。

        归纳值序列：加法步长 ind_j = ini + j*step；乘性（shl）ind_j = ini*mul^j。
        旋转 do-while 的 latch 用 ind_{j+1} 判定继续，因此第 j 轮（j>=1）执行
        iff cont(ind_j)，第 0 轮由 preheader 进入——轮数 = 1 + #{j>=1: cont(ind_j)}，
        写回谓词 mask_j = cont(ind_j)。带 head_cond 守卫的形态与此一致（守卫
        另用 gmask 相与）；eq/ne 计数循环保持既有公式。
        """
        pred, rhs = info["pred"], info["rhs"]
        base, nxt, ini = info["base"], info["nxt"], info["ini"]
        offset = info["offset"]
        kind, mul_k = info.get("kind", "add"), info.get("mul", 0)
        step_k = info.get("step", 1)
        rhs_base = _base_name(rhs)
        if re.match(r"-?\d+$", rhs):
            bv = em.const(float(int(rhs)))
        elif rhs_base in vals:
            bv = vals[rhs_base]
        else:
            raise RuntimeError("循环上界 %s 不是标量参数或常量" % rhs)
        init_i = int(ini)
        head_cond = info.get("head_cond")
        if kind == "mul":
            def ind_val(j: int) -> int:
                return init_i * (mul_k ** j)
        else:
            def ind_val(j: int) -> int:
                return init_i + j * step_k

        if not math.isfinite(bv.hi):
            if not lenient:
                raise RuntimeError(
                    "循环次数的上界未知：需要测试向量（--cases）给出取值范围，"
                    "或把循环改成编译期常量次数")
            n_iter = 0                      # 探测遍：没有区间，先按 0 轮过一遍
        else:
            n_iter = _loop_n_iter(info, bv.hi)
        if n_iter > max_unroll:
            raise RuntimeError("循环上界 %d 超过展开上限 %d" % (n_iter, max_unroll))

        carried: dict[str, V] = {}
        nxt_of: dict[str, str] = {}
        for ph in blocks[info["header"]]:
            if " = phi " not in ph:
                break
            pname, pty, pp = _phi_pairs(ph)
            if pname == base:
                continue
            ini_op = next(op for op, lb in pp if lb != info["latch"])
            pnxt = next(op for op, lb in pp if lb == info["latch"])
            if pty.startswith("{"):
                carried[pname] = _agg_operand(ini_op, vals, pty)
            elif pty.startswith("i"):
                carried[pname] = _int_operand(ini_op, vals)
            else:
                carried[pname] = _val(ini_op, vals, em)
            nxt_of[pname] = pnxt

        ind_re = re.compile(r"%s(?![\w.])" % re.escape(base))
        sticky: dict[str, V] = {}

        def _stick(lines_: list[str]) -> None:
            """循环内定义、循环外会用的值：只保留最后一次有效迭代的结果。"""
            for ln_ in lines_:
                if " = " not in ln_:
                    continue
                tok = ln_.split(" = ", 1)[0].strip()
                if not tok.startswith("%"):
                    continue
                new = vals.get(tok)
                if new is None:
                    continue
                old = sticky.get(tok)
                sticky[tok] = new if old is None else _select_val(mask, new, old)

        def _guard_mask():
            c = vals.get(head_cond) if head_cond else None
            if head_cond and c is None:
                raise RuntimeError("循环守卫 %s 未定义" % head_cond)
            return em.mask_of(c) if head_cond else None

        if n_iter == 0:
            # 探测遍：块体按第 0 轮算一遍拿定义（写回丢弃），站点编号保持稳定
            for pname, v in carried.items():
                vals[pname] = v
            local: dict[int, V] = dict(stores)  # 继承循环外已写值（yv 等局部数组先写后读）
            for ln in info["header_body"]:
                lower_instr(ind_re.sub(str(ind_val(0)), ln), vals, local)
            eval_block(info["body"], vals, local, set(), info["latch"],
                       stop_phi=True)
            return info["exit"]
        # body 链：从 body 出发、避开 header/exit 可达的所有块（嵌套循环体）。
        # 每轮展开把本轮常量重写进这些块的文本，嵌套的内层循环/下标计算随之
        # 逐层常量化（如 len 展开后 i 循环的步长 %117 变成常量）。
        chain: list[str] = []
        seen_c: set[str] = set()
        stack_c = [info["body"]]
        while stack_c:
            b_ = stack_c.pop()
            if b_ in seen_c or b_ == info["header"] or b_ == info["exit"]:
                continue
            seen_c.add(b_)
            chain.append(b_)
            stack_c.extend(_succ(b_))
        chain_saved = {b_: blocks[b_] for b_ in chain if b_ in blocks}
        # 跨轮内存值：第 j 轮写回 select 合并后的最新值，供第 j+1 轮的 load
        # known 前递（x[i+k] 在 len 的下一轮要读到上一轮的结果）。
        mem: dict[int, V] = {}
        KNOWN_STACK.append(mem)
        # 本 region 内定义的名字不进替换表：它们每轮由 lower 重算（文本替换
        # 会把 dst 也换掉产生非法行），跨轮不变的只有外层 carried 与参数。
        inner_defs = set()
        for src_ in (info["header_body"] + info["latch_body"]
                     + [ln for b_ in chain for ln in chain_saved.get(b_, [])]):
            m_ = re.match(r"\s*(%[\w.]+) = ", src_)
            if m_:
                inner_defs.add(m_.group(1))
        for j in range(n_iter):
            _pend4 = None             # body 为分支结构时 eval_block 汇合 phi 的值
            # 归纳变量当轮值进 vals（同 unroll_self_loop 的说明）
            vals[base] = em._iconst(ind_val(j))
            for pname, v in carried.items():
                vals[pname] = v
            local: dict[int, V] = dict(stores)  # 继承循环外已写值（yv 等局部数组先写后读）
            seeds = {k: v for k, v in _fold_seeds(vals).items()
                     if k not in inner_defs}
            seeds[base] = str(ind_val(j))     # base 最后覆盖（同上）
            ftab = seeds
            for b_ in chain:                  # 临时重写嵌套块文本
                blocks[b_] = [_fold_sub(ln, ftab) for ln in chain_saved[b_]]
            for ln in _fold_body(info["header_body"], ftab):
                lower_instr(ind_re.sub(str(ind_val(j)), ln), vals, local)
            gmask = _guard_mask()
            hb = info.get("head_branch")
            if hb is not None:
                # header 内部还有结构化分支：先按条件求值两臂到汇合块
                merge, local, pend = merge_branch(info["header"], hb[0], hb[1], hb[2],
                                                  vals, local, set())
                if merge is None:
                    raise RuntimeError("循环体提前返回：暂不支持")
                if merge == info["latch"]:
                    for pdst, v in (pend or {}).items():
                        vals[pdst] = v
                else:
                    eval_block(merge, vals, local, set(), info["latch"],
                               stop_phi=True, pending=pend)
            else:
                # stop_merge 的 other 前驱（header 路径）值必须在 body 臂 lower
                # 之前快照：否则 vals 里的 header phi 值已被 body 路径的写入
                # 污染，old 会取到 body 的结果（guard=false 时错误累加）。
                other_snap = {}
                if gmask is not None:
                    for ph_ in blocks.get(info["latch"], []):
                        if " = phi " not in ph_:
                            break
                        pn_, pt_, pp_ = _phi_pairs(ph_)
                        op2_ = next((o for o, lb in pp_
                                     if lb == info["header"]), None)
                        if op2_ is not None:
                            _v2 = _try_phi_operand(op2_, pt_, vals)
                            if _v2 is not None:
                                other_snap[pn_] = _v2
                _tb, vals, local, _pend4 = eval_block(
                    info["body"], vals, local, set(), info["latch"],
                    stop_phi=True,
                    stop_merge=(gmask, info["header"], other_snap)
                    if gmask is not None else None)
            # latch 块首的 phi：多路径汇合的中间值（如 map 的 vi/vq 收集结果），
            # body 链后面的 latch_body 会用到。前驱剪枝：header（preheader 的
            # 值由 carried 接管）与被常量守卫排除的路径。
            for ph in blocks.get(info["latch"], []):
                if " = phi " not in ph:
                    break
                try:
                    pname, pty, pp = _phi_pairs(ph)
                except RuntimeError:
                    break
                if len(pp) < 2:
                    continue
                # body 是带 if/else 的分支结构时，eval_block 的 stop_phi 已经用
                # 分支掩码把 latch phi 选好了（demap 的 best0/best1，前驱 4 个）。
                # 再走下面的"边条件剪枝"会拿不到分支块内定义的条件（%99/%102
                # 只存在于分支臂的局部值环境），退化成取旧值 → 结果恒为初值。
                if pname in vals and not any(lb == info["header"]
                                             for _o, lb in pp):
                    # body 是 if/else 时 latch phi 的前驱全是分支臂（无 header），
                    # 值已由 merge_branch/stop_phi 按分支掩码选好；再走下面的
                    # 边条件剪枝会拿不到分支块内定义的条件（%99/%102 只在臂的
                    # 局部值环境里），退化成取旧值 → best 恒为初值。
                    continue
                has_header = any(lb == info["header"] for _o, lb in pp)
                if pname in vals and len(pp) == 2 and has_header:
                    # 2 前驱 + header 是 stop_merge 的标准形态，值已按守卫
                    # 选中——覆盖会取回 body 路径的污染值。3+ 前驱（map 的
                    # vi/vq 汇合）stop_merge 处理不了，由下面剪枝求值。
                    continue
                arms = []                           # (边条件 mask|None, 值)
                for op, lb in pp:
                    if lb == info["header"]:
                        continue                    # preheader：carried 接管
                    edge_cond = None
                    lm_ = re.match(r"br i1 (%[\w.]+), label %([-\w.$]+), "
                                   r"label %([-\w.$]+)(?:,\s*!.*)?$",
                                   (blocks.get(lb) or [""])[-1])
                    if lm_:
                        cv2 = vals.get(lm_.group(1))
                        if (cv2 is not None and math.isfinite(cv2.lo)
                                and cv2.lo == cv2.hi):
                            taken = lm_.group(2) if cv2.lo != 0 else lm_.group(3)
                            if taken != info["latch"]:
                                continue            # 常量守卫排除该路径
                        elif cv2 is not None:
                            # 运行期条件：边到 latch 为真边取 mask，假边取反
                            m_ = em.mask_of(cv2)
                            edge_cond = (m_ if lm_.group(2) == info["latch"]
                                         else em.bit_xor(m_, em.raw(-1, 0)))
                    try:
                        v2 = (_int_operand(op, vals) if pty.startswith("i")
                              else _val(op, vals, em))
                    except RuntimeError:
                        arms = None
                        break
                    arms.append((edge_cond, v2))
                if not arms:
                    continue
                # 从最后一臂往回 select：cur = select(cond_i, v_i, cur)
                cur = arms[-1][1]
                for cond_i, v_i in reversed(arms[:-1]):
                    if v_i.node == cur.node:
                        continue
                    cur = em.select(cond_i, v_i, cur) if cond_i is not None \
                        else cur
                vals[pname] = cur
            for ln in _fold_body(info["latch_body"], ftab):
                lower_instr(ind_re.sub(str(ind_val(j)), ln), vals, local)
            if pred in ("eq", "ne"):
                # 计数循环：既有公式（第 j 轮有效 iff 归纳值 < 上界）。
                # 旧值比较的 do-while（pre_cmp）在最后一轮之后才退出，
                # 展开期每一轮都执行，掩码恒真。
                off_eff = 0 if head_cond else offset
                mp = "lt"
                if info.get("pre_cmp") and pred == "eq":
                    mask = _mask_const(True)
                else:
                    mask = _loop_mask_int(mp, init_i + j + off_eff, bv) or \
                        em.cmp(mp, em.const_at(init_i + j + off_eff, 0), bv)
            else:
                # 不等式谓词：第 j 轮执行 iff cont(ind_j)（第 0 轮由 preheader
                # 进入；旋转 do-while 的 latch 用 ind_{j+1} 判定下一轮）。
                cont_mp = ("lt" if pred in ("slt", "ult", "sge") else "le")
                mask = _loop_mask_int(cont_mp, ind_val(j), bv) or \
                    em.cmp(cont_mp, em.const_at(ind_val(j), 0), bv)
            if gmask is not None:
                # 守卫为假时块体不执行：写回和跨迭代值都保持原值
                mask = em.select(gmask, mask, em.const(0.0))
            _stick(info["header_body"])
            _stick(info["latch_body"])
            for a, v in local.items():
                old = mem.get(a)
                if old is None:
                    old = stores.get(a)
                if old is None:
                    old = em.ld(a, v.lo, v.hi)      # 循环之前 spad 里的值
                sel = em.select(mask, v, old)
                stores[a] = sel
                mem[a] = sel
            for pname, prev in list(carried.items()):
                tok = nxt_of[pname]
                new = vals.get(tok) if tok.startswith("%") else None
                if new is None:
                    raise RuntimeError("循环里没有定义跨迭代值 %s" % tok)
                carried[pname] = _select_val(mask, new, prev)
        KNOWN_STACK.pop()
        for b_, saved_ln in chain_saved.items():   # 恢复嵌套块原文
            blocks[b_] = saved_ln
        for pname, v in carried.items():
            vals[pname] = v
        vals.update(sticky)
        return info["exit"]

    # ----- §10 分支合并（merge_branch） -----
    def merge_branch(brk: str, c_tok: str, then_l: str, else_l: str,
                     vals: dict, stores: dict, seen: set):
        """求值 if/else 两臂并按条件合并；返回 (汇合块, 合并后的写回, pending)。

        汇合块为 None 表示两侧都返回了。pending 是汇合块 phi 在本分支上的值。
        """
        c = vals.get(c_tok)
        if c is None:
            raise RuntimeError("分支条件 %s 未定义" % c_tok)
        merge = _merge_of(then_l, else_l, avoid=brk)
        # 分支条件本身还能收紧两侧操作数的区间（循环入口的守卫常见）
        tvals0, evals0 = dict(vals), dict(vals)
        cinfo = cmp_ops.get(c_tok)
        if cinfo is not None:
            _narrow_ranges(tvals0, cinfo, True)
            _narrow_ranges(evals0, cinfo, False)
        tend, tvals, tstores, tpend = eval_block(then_l, tvals0, dict(stores), seen, merge)
        eend, evals, estores, epend = eval_block(else_l, evals0, dict(stores), seen, merge)
        if tend is None or eend is None:
            if tend is None and eend is None:
                return None, stores, None
            raise RuntimeError("if/else 只有一侧返回（提前返回）：暂不支持")
        pending = {}
        mask = em.mask_of(c)
        for ph in blocks.get(merge, []):
            if " = phi " not in ph:
                break
            pdst, pty, pairs = _parse_phi(ph)

            def _arm(pend, vs, other, entry):
                """一条分支在汇合块处对 pdst 的取值。

                嵌套的 if/else 已经把它那层的 select 放进 pending；
                否则是直接边，按实际前驱块（分支块本身或臂入口）取操作数。
                """
                v = (pend or {}).get(pdst)
                if v is not None:
                    return v
                pred = brk if entry == merge else entry
                op = next((o for o, lb in pairs if lb == pred), None)
                if op is None:
                    op = next((o for o, lb in pairs
                               if _reaches(entry, lb, avoid=merge)), None)
                if op is None:
                    return None
                v = _try_phi_operand(op, pty, vs)
                return v if v is not None else _try_phi_operand(op, pty, other)

            va = _arm(tpend, tvals, evals, then_l)
            vb = _arm(epend, evals, tvals, else_l)
            if va is None or vb is None:
                raise RuntimeError("phi 的操作数无法解析：%s" % ph[:60])
            pending[pdst] = _select_val(mask, va, vb)
        # 分支内的写回：按条件 select 合并；另一侧没写就取 spad 原值
        # （主机缓冲是清零的，等价于"这一侧不动它"）。
        # 分支臂内定义、之后（latch phi 剪枝）还要用的值：合并回 vals。
        # demap 的 `%99 = fcmp olt d, best` 只在 then 臂里，latch phi 的边条件
        # 剪枝取不到它，就退化成"取旧值"→ best 恒为初值、LLR 全 0。
        for _k, _v in list(tvals.items()):
            if _k not in evals and _k not in vals:
                vals[_k] = _v
        for _k, _v in list(evals.items()):
            if _k not in tvals and _k not in vals:
                vals[_k] = _v
        merged = {}
        for a in set(tstores) | set(estores):
            vt = tstores.get(a)
            ve = estores.get(a)
            if vt is None:
                vt = em.ld(a, ve.lo, ve.hi)
            if ve is None:
                ve = em.ld(a, vt.lo, vt.hi)
            merged[a] = em.select(mask, vt, ve)
        return merge, merged, pending

    # ----- §11 块求值（eval_block） -----
    def eval_block(label: str, vals: dict, stores: dict, seen: set, stop,
                   stop_phi: bool = False, stop_merge=None, pending=None):
        """求值一个基本块（含嵌套 if/else）。

        返回 (终点块, vals, stores, pending)：pending 是终点块（通常是 if/else
        的汇合块）处各 phi 在本路径上的取值，供上层分支按条件合并。ret 时
        终点块为 None。`stop_merge=(mask, other)` 用于循环体带守卫的情形：
        终点块的 phi 取 `select(mask, 本路径值, other 前驱的值)`。
        """
        cur = label
        prev = None
        while cur != stop:
            if cur in seen:
                raise RuntimeError(
                    "检测到循环或非结构化控制流（基本块 %s 被重复访问）："
                    "循环次数必须是编译期常量，或在源码里加 #pragma unroll" % cur)
            seen.add(cur)
            instrs = blocks.get(cur)
            if instrs is None:
                raise RuntimeError("IR 引用了不存在的基本块 %s" % cur)
            i = 0
            while i < len(instrs) and " = phi " in instrs[i]:
                pdst = instrs[i].split(" = phi ")[0]
                if pending is not None and pdst in pending:
                    vals[pdst] = pending[pdst]
                else:
                    # 首次进入（循环头 / 汇合块）：取实际前驱对应的操作数
                    _, pty, ppairs = _phi_pairs(instrs[i])
                    ini_op = None
                    if prev is not None:
                        ini_op = next((op for op, lb in ppairs if lb == prev), None)
                    if ini_op is None:
                        ini_op = next(op for op, lb in ppairs if lb != cur)
                    _iv = _try_phi_operand(ini_op, pty, vals)
                    if _iv is not None:
                        vals[pdst] = _iv
                    # 回边值在 latch 定义、此刻尚未 lower（如 demap 的
                    # %40 = phi [%90,%75]）——跳过，由 carried 机制补。
                i += 1
            pending = None
            rest = instrs[i:]
            if not rest:
                raise RuntimeError("基本块 %s 缺少终结指令" % cur)
            term = rest[-1]
            prev = cur
            # 单块自环（旋转后的计数循环）：整块交给展开器，不逐条降低
            lm = re.match(r"br i1 (%[\w.]+), label %([-\w.$]+), label %([-\w.$]+)"
                          r"(?:,\s*!.*)?$", term)
            if lm and cur in (lm.group(2), lm.group(3)):
                exit_l = lm.group(3) if lm.group(2) == cur else lm.group(2)
                if hw_loop:
                    _hi = _loop_info(cur, instrs)
                    if _hi is not None and _hw_loop_once(_hi, exit_l, vals, stores):
                        cur = exit_l
                        continue
                unroll_self_loop(cur, instrs, lm.group(1), exit_l, vals, stores)
                cur = exit_l
                continue
            # 跨两块计数循环：header 的 phi/条件 + latch 的回边
            cross = _cross_loop_info(cur, vals)
            if cross is not None:
                cur = unroll_cross_loop(cross, vals, stores)
                continue
            for ln in rest[:-1]:
                lower_instr(ln, vals, stores)
            if term.startswith("ret "):
                if ret_addr is not None:
                    rm = re.match(r"ret (double|float|i32|i64) (.+)$", term)
                    if rm is None:
                        raise RuntimeError("无法解析返回值：%s" % term[:60])
                    rty, rv = rm.group(1), rm.group(2).strip()
                    if rty in ("i32", "i64"):
                        stores[ret_addr] = _int_operand(rv, vals)
                    else:
                        stores[ret_addr] = _val(rv, vals, em)
                return None, vals, stores, None
            if term.startswith("unreachable"):
                return None, vals, stores, None
            bm = re.match(r"br label %([-\w.$]+)(?:,\s*!.*)?$", term)
            if bm:
                cur = bm.group(1)
                continue
            bm = re.match(r"br i1 (%[\w.]+), label %([-\w.$]+), label %([-\w.$]+)"
                          r"(?:,\s*!.*)?$", term)
            cv_ = vals.get(bm.group(1)) if bm else None
            if cv_ is not None and cv_.kconst:
                # 编译期常量守卫（once 建表守卫按主机已预建表编译成 true）：
                # 只走对应臂，另一臂（惰性建表块）不生成任何节点。运行期
                # 单点区间（cases 特化）不是常量——硬件微码没有分支，仍要
                # 两臂谓词化。
                cur = bm.group(2) if cv_.lo != 0 else bm.group(3)
                continue
            if bm:
                merge, merged, pending = merge_branch(cur, bm.group(1), bm.group(2),
                                                      bm.group(3), vals, stores, seen)
                if merge is None:
                    return None, vals, stores, None
                stores.clear()
                stores.update(merged)
                cur = merge
                continue
            raise RuntimeError("未支持的控制流指令：%s" % term[:80])
        # 循环展开：到达 latch 时按实际前驱解析 latch 的 phi（其余路径由 pending 管）
        if stop_phi and prev is not None:
            instrs = blocks.get(cur) or []
            i = 0
            while i < len(instrs) and " = phi " in instrs[i]:
                pdst, pty, ppairs = _phi_pairs(instrs[i])
                if pending is not None and pdst in pending:
                    vals[pdst] = pending[pdst]
                    i += 1
                    continue
                op = next((o for o, lb in ppairs if lb == prev), None)
                v = _resolve_phi(op, pty, vals) if op is not None else None
                if stop_merge is not None:
                    mask, other, *snap = stop_merge   # 兼容旧的 2 元组调用
                    v2 = None
                    if snap and pdst in snap[0]:
                        v2 = snap[0][pdst]            # 快照：body lower 前的值
                    else:
                        op2 = next((o for o, lb in ppairs if lb == other), None)
                        v2 = _resolve_phi(op2, pty, vals) if op2 is not None else None
                    if v is not None and v2 is not None:
                        v = _select_val(mask, v, v2)
                if v is not None:
                    vals[pdst] = v
                i += 1
        # 到达 stop：补全 stop 处 phi 在本路径上的取值（直接前驱是 prev），
        # 上层分支只做 select 合并，3 个及以上前驱由嵌套层逐级组合。
        if prev is not None:
            for ph in blocks.get(cur, []):
                if " = phi " not in ph:
                    break
                pdst, pty, ppairs = _phi_pairs(ph)
                if pending is not None and pdst in pending:
                    continue
                op = next((o for o, lb in ppairs if lb == prev), None)
                if op is None:
                    continue
                if pending is None:
                    pending = {}
                pending[pdst] = _resolve_phi(op, pty, vals)
        return cur, vals, stores, pending

    # 单块自环与两块计数循环由展开器处理；其余回边会在 eval_block 里被拒绝
    eval_block("__entry__", vals, stores, set(), None)

    for addr_, v in sorted(stores.items()):
        em.st(addr_, v)

    lang = em.lang
    if hw_addrs:                        # 单轮图：标记按轮平移的 ld/st 与迭代次数
        for _n in lang.nodes:
            if _n.get("op") in ("ld", "st") and _n.get("imm") in hw_addrs:
                _n["loop_idx"] = True
        lang.trip_count = hw_trip[0]
        # 硬循环的 ld/st 用第 0 轮地址 + loop_idx 寻址，但定标表只记了第 0 轮
        # 地址的 Q。hostgen 按地址逐个 q_enc/q_dec，若 (base+j) 缺表就落到默认
        # Q，与微码里该指令的 Q 不一致（多头 FFT 批量实测 Q14/Q15 错配 → 数值
        # 错）。这里把第 0 轮 Q 复制到整段平移地址，保证编码/解码一致。
        if hw_trip_expr[0] is None:
            _trip = int(hw_trip[0])
            for _a in sorted(hw_addrs):
                _q = lang.scales.get(int(_a))
                if _q is None:
                    continue
                for _j in range(1, _trip):
                    _b = int(_a) + _j
                    if _b < DEFAULT_SPAD_WORDS and _b not in lang.scales:
                        lang.scales[_b] = _q
    lang.trip_expr = hw_trip_expr[0] if hw_addrs else None
    if lang.trip_expr:
        # 运行期 trip 的微码就是单轮：不把（未知的）迭代数传给调度器，
        # 否则它会按 2048 轮展开成多段/超上限。trip_count 保持 1，发射器
        # 从 RUNTIME_TRIPS 识别循环并置 imm[14]。
        lang.trip_count = 1
        RUNTIME_TRIPS[name] = lang.trip_expr
    else:
        RUNTIME_TRIPS.pop(name, None)
    qs = [v for a, v in lang.scales.items() if a in in_base.values()]
    qout = [v for a, v in lang.scales.items() if a in out_base.values()]
    lang.notes.append(
        "clang -O1 的 SSA IR → 定点（M6 按区间定标，输入 Q%s，输出 Q%s）；"
        "fdiv 展开为 Newton 倒数"
        % ("/".join("%d" % x for x in sorted(set(qs))) or "-",
           "/".join("%d" % x for x in sorted(set(qout))) or "-"))
    for key, b in in_base.items():
        lang.inputs[key] = b
        _iw = inwords.get(key, 0) if inwords else 0
        lang.input_words[key] = _iw if _iw > 0 else max(max_idx.get(key, 0) + 1, struct_words.get(key, 0))
    for key, b in out_base.items():
        lang.outputs[key] = b
        lang.output_words[key] = max(
            max_idx.get(key, 0) + 1, struct_words.get(key, 0),
            (inwords or {}).get(key, 0))
    lang.scalars.update(scalar_addr)

    # 纯 i32 字段的结构体：C 布局与 spad 字一一对应，主机可以按字整块搬运
    # ----- §12 主遍历 / i32 结构体 / hub 复制（_i32_only/_clone_chain/_emit） -----
    def _i32_only(t, depth: int = 0) -> bool:
        t = _deref_type(t, types or {})
        if depth > 8:
            return False
        if t[0] == "struct":
            return all(_i32_only(f, depth + 1) for f in t[1])
        if t[0] == "array":
            return _i32_only(t[2], depth + 1)
        return t == ("scalar", "i32")

    for key, tname in struct_types.items():
        if _i32_only((types or {})[tname]):
            lang.struct_params[key] = struct_words[key]
        try:
            lang.struct_fields[key] = struct_fields((types or {})[tname], types or {})
        except RuntimeError:
            pass                # 含 i64/指针等字段：主机搬运不支持，留给主机

    lang.sig = sig
    lang.ret_addr = ret_addr
    lang.ret_type = ret_type
    lang.scratch = (scratch_start, scratch_end) if scratch_end > scratch_start else None
    # hub 复制：fan-out 大的廉价标量节点（如 ACS 的 4 个分支度量，
    # fan-out 128）会被 coarse_map 的「跟随输入」聚成一团——128 个消费者
    # 全挤在 hub 的 4 邻域里（实测 PE0-6 满、PE8-15 只有 8 个节点），
    # 寄存器必爆。把 hub 连同输入子图按消费者均匀克隆成多份，映射天然摊开；
    # 原始节点失去全部消费者后被下面的 DCE 清掉。
    em.lang.mem_regions = _regions + [
        (scratch_start, max(scratch_end, scratch_start + 1))]
    # hub 复制（按消费者分组协同克隆）：fan-out 大的廉价标量节点（如 ACS 的
    # 4 个分支度量，fan-out 128）会被 coarse_map 的「跟随输入」聚成一团——
    # 消费者全挤在 hub 的 4 邻域里，寄存器必爆。
    # 把 hub 的消费者按拓扑顺序分成 K 组（每组 ~8 个），每组把用到的每个
    # hub 克隆一份（连输入子图），并给克隆打上组号 node["grp"]——
    # coarse_map 见到组号就把同组节点锚定到同一个 PE。于是「一条状态链」
    # 的度量、加法、max、store 全部本地化；原始节点失去消费者后被 DCE 清掉。
    _HUB_MIN, _HUB_BUDGET = 8, 6
    _CHEAP = {"add", "sub", "and", "xor", "shr", "shl", "mov", "max", "min"}
    _fan: dict[str, int] = {}
    for _n in lang.nodes:
        for _s in _n["inputs"]:
            _fan[_s] = _fan.get(_s, 0) + 1
    _by0 = {n["id"]: n for n in lang.nodes}
    _hubs = [n for n in lang.nodes
             if n["op"] in _CHEAP and _fan.get(n["id"], 0) >= _HUB_MIN]

    if _hubs:
        _hset = {_n["id"] for _n in _hubs}
        # 消费者按拓扑顺序分块（同一状态的多个 hub 消费者相邻，天然同组）
        _cons_all = [c for c in lang.nodes
                     if any(s_ in _hset for s_ in c["inputs"])]
        _GSIZE = 4   # 每组 2 个状态：度量 clone 共享减节点，pa ld 已按组私有
        _K = max(2, -(-len(_cons_all) // _GSIZE))
        _grp_of: dict[str, int] = {}
        for _i, _c in enumerate(_cons_all):
            _grp_of[_c["id"]] = min(_i // _GSIZE, _K - 1)

        def _clone_chain(root: str, out: list, budget: int, tag: int, grp: int):
            memo: dict[str, str] = {}

            def rec(x: str):
                nonlocal budget
                if x in memo:
                    return memo[x]
                n0 = _by0.get(x)
                if n0 is None or (n0["op"] not in _CHEAP and n0["op"] != "ld"):
                    return None
                if budget <= 0:
                    return None
                new_ins: list[str] = []
                for s_ in n0["inputs"]:
                    if s_ in _by0:
                        c = rec(s_)
                        if c is None:
                            return None
                        new_ins.append(c)
                    else:
                        new_ins.append(s_)
                budget -= 1
                nid2 = "%s_h%d" % (x, tag)
                d2 = {"id": nid2, "op": n0["op"], "inputs": new_ins, "grp": grp}
                if "imm" in n0:
                    d2["imm"] = n0["imm"]
                out.append(d2)
                memo[x] = nid2
                return nid2

            return rec(root)

        # 跨组共享的 ld 也按组克隆：pa[k] 被状态 j（组 g1）与 j+32（组 g2）
        # 共用时，ld 落在其中一个组的 PE 上，另一组要么跨 PE 中转、要么把
        # 值在寄存器里横跨两组的调度跨度。按组各克隆一份后每条链完全私有。
        _consumers: dict[str, list[str]] = {}
        for _n in lang.nodes:
            for _s in _n["inputs"]:
                _consumers.setdefault(_s, []).append(_n["id"])
        _ld_split: dict[str, dict[int, str]] = {}
        for _x, _cs in _consumers.items():
            if _by0.get(_x, {}).get("op") != "ld":
                continue
            _gs = {_grp_of[c] for c in _cs if c in _grp_of}
            if len(_gs) > 1:
                _ld_split[_x] = _gs

        _extra: list = []
        _made: dict = {}
        for _g in range(_K):
            for _hi, _h in enumerate(_hubs):
                _cid = _clone_chain(_h["id"], _extra, _HUB_BUDGET,
                                    _g * 100 + _hi, _g)
                if _cid is not None:
                    _made[(_h["id"], _g)] = _cid
        for _x, _gs in _ld_split.items():
            for _g in _gs:
                _cid = _clone_chain(_x, _extra, _HUB_BUDGET,
                                    _g * 1000 + 900, _g)
                if _cid is not None:
                    _made[(_x, _g)] = _cid
        # 重接线：消费者的 hub 输入换成它所在组的克隆；
        # 该组没克隆成功（子图不可克隆/超预算）就保留原 hub，回落到跨 PE 中转
        for _c in lang.nodes:
            _g = _grp_of.get(_c["id"])
            if _g is None:
                continue
            # 消费者也打组号：coarse_map 的组锚定靠它把整条链收拢到一个 PE
            _c["grp"] = _g
            for _i, _s in enumerate(_c["inputs"]):
                if _s in _hset and (_s, _g) in _made:
                    _c["inputs"][_i] = _made[(_s, _g)]
                elif _s in _ld_split and _g in _ld_split[_s] \
                        and (_s, _g) in _made:
                    _c["inputs"][_i] = _made[(_s, _g)]
        # 组传播：hub 克隆只覆盖「度量的**直接**消费者」。状态链的后半段
        # （gt = sub(m0,m1) → shr → and → shl → w_j）没人打组号，由 coarse_map
        # 自由摆放，于是每条边都变成一次跨 PE 中转——64 状态判决内核的末段
        # 实测 869 个节点里 512 个是路由中转（每边 st+ld），拍数被撑到 380
        # （关键路径只有 8 拍）。
        # 这里把「所有输入都属于同一组」的节点继承该组号，一条状态链就整体
        # 锚定到一个 PE。扇入跨多组的（OR 归约树）不继承，仍按负载自由摆。
        _grp_of2: dict[str, int] = {n["id"]: n["grp"] for n in lang.nodes
                                    if "grp" in n}
        _changed = bool(_grp_of2) and not __import__("os").environ.get(
            "CGRA_NO_GRP_PROP")
        while _changed:
            _changed = False
            for _n in lang.nodes:
                if _n["id"] in _grp_of2 or not _n["inputs"]:
                    continue
                _gs = {_grp_of2[s_] for s_ in _n["inputs"] if s_ in _grp_of2}
                # 只用「全部输入都已归属」的节点继承：ld 输入是否放行要慎重
                # ——放行 ld 后状态链会一路并到大归约树上，实测末段 394 → 449
                # 拍（relay 552 → 484），比不放行更差。
                if len(_gs) == 1 and all(s_ in _grp_of2 for s_ in _n["inputs"]):
                    _grp_of2[_n["id"]] = _gs.pop()
                    _n["grp"] = _grp_of2[_n["id"]]
                    _changed = True
        lang.nodes = lang.nodes + _extra
        # 克隆追加在尾部，而 execute 等按列表顺序求值 —— 按依赖重排一次
        _by_all = {n["id"]: n for n in lang.nodes}
        _done: set = set()
        _ordered: list = []

        def _emit(x: str):
            if x in _done:
                return
            _done.add(x)
            n0 = _by_all.get(x)
            if n0 is None:
                return
            for s_ in n0["inputs"]:
                _emit(s_)
            _ordered.append(n0)

        for _n in lang.nodes:
            _emit(_n["id"])
        lang.nodes = _ordered

    # ----- §13 DCE 与运行时全局表收尾 -----
    # 死代码消除：select 惯用法改成 OP_MAX 后，会留下不再被消费的
    # sign/mask 链（sub/shr/and 和它们的常量负载）。64 状态 ACS 每步
    # 64 组 × 3 节点 + 64 个 ld，纯浪费还占路由槽。st 是副作用，保留。
    while True:
        _used: set[str] = set()
        for _n in lang.nodes:
            _used.update(_n["inputs"])
        _keep = [n for n in lang.nodes
                 if n["op"] == "st" or n["id"] in _used]
        if len(_keep) == len(lang.nodes):
            break
        lang.nodes = _keep

    # 写回地址合法性兜底：in-place/输出写必须落在某个参数区、局部数组区或
    # 全局表窗口里。下标推导不可靠（demap 的嵌套 i/k/j 索引）时地址会被推到
    # 标量/常量区，静默污染相邻数据——这里直接回滚，绝不输出错结果。
    _legal = list(in_base.items()) + list(out_base.items())
    _scratch = (scratch_start, scratch_end) if scratch_end > scratch_start else None

    def _addr_ok(a: int) -> bool:
        for k_, b_ in _legal:
            if b_ <= a < b_ + base_words.get(k_, 1):
                return True
        if _scratch and _scratch[0] <= a < _scratch[1]:
            return True
        # 全局表/常量区是只读的：往那里写一定是下标推导错了（demap 的 llr
        # 曾写到 s_ginv 表上），不能视为合法。
        if a in lang.consts:
            return True
        return False

    _st_addrs = {_n.get("imm") for _n in lang.nodes
                 if _n["op"] == "st" and isinstance(_n.get("imm"), int)}
    if ret_addr is not None:
        _st_addrs.discard(ret_addr)
    for _a in sorted(_st_addrs | set(getattr(lang, "inplace_writes", ()) or ())):
        if not _addr_ok(_a):
            raise RuntimeError(
                "写回地址 %d 不在任何参数区/局部数组区/全局表窗口内（下标区间"
                "推导不可靠，疑似多展开了循环）：拒绝生成会污染 spad 的微码" % _a)

    # 记录内核访问到的「运行时全局表」（zeroinitializer + internal）：
    # 这些表的内容由主机在运行期填充，编译器生成不了。桩必须把它们列出来
    # （并在每次调用前按 spad 布局上传），否则调用方不知道要上传什么，内核
    # 会静默读到 0 —— FFT 的 s_tw 就是这样退化成 u±0 的。
    # 登记项按 C-RTGLOB@1：name / words / q / source，另附 spad 布局
    # （base、元素区间 lo..hi、元素字数、字段表）供 hostgen 生成上传代码。
    _rt: dict[str, dict] = {}
    _rwin = getattr(lang, "rt_window", None) or {}
    for _gname, _g in _g_used:      # 只看真正分配了地址的表（未引用的地址是占位）
        if not _g.get("runtime") or _g.get("n", 0) <= 1:
            continue
        _gb = global_base.get("@" + _gname)
        if _gb is None:
            continue
        _reserved = min(_g.get("words", 0), RT_WINDOW_WORDS)
        _hits = [_n["imm"] for _n in lang.nodes
                 if isinstance(_n.get("imm"), int)
                 and _gb <= _n["imm"] < _gb + _reserved]
        _ind_q = (getattr(lang, "rt_q", None) or {}).get(_gb)
        if not _hits and ("@" + _gname not in _rwin or _ind_q is None):
            # 间接读（imm[13]）没有定址 imm 可查：靠 lowering 记录的表 Q 识别
            continue
        _lo, _hi = _rwin.get("@" + _gname, (0, 0))
        _ew = _g.get("elem_words", 1)
        _rt[_gname] = {
            "name": _gname,
            "words": (_hi - _lo + 1) * _ew,
            "q": lang.scales.get(min(_hits), _q_value(1.0)) if _hits else _ind_q,
            "source": (runtime_sources or {}).get(_gname, ""),
            "base": _gb,
            "lo": _lo,
            "hi": _hi,
            "elem_words": _ew,
            "fields": _g.get("fields") or [(0, 0, "f64")],
        }
    if _rt:
        lang.runtime_globals = _rt

    return lang


def cse_const_subgraphs(nodes: list[dict], consts: dict) -> list[dict]:
    """常量闭包子图的公共子表达式消除（详见 compile_c 内的调用注释）。

    「常量闭包」= 输入闭包里只有常量表 ld（imm ∈ consts）与纯算术节点，
    没有 st、没有数据/参数依赖。这类节点的值由图结构唯一决定，
    (op, imm, inputs) 相同者逐位等价，合并是纯共享、不改任何值。
    """
    is_const: dict[str, bool] = {}
    canon: dict[tuple, str] = {}
    replace: dict[str, str] = {}
    out: list[dict] = []
    for n in nodes:
        op = n["op"]
        ins = [replace.get(s, s) for s in n["inputs"]]
        if op == "ld":
            c = n.get("imm") in consts
        elif op == "st" or not ins:
            c = False
        else:
            c = all(is_const.get(s) for s in ins)
        is_const[n["id"]] = c
        if c:
            key = (op, n.get("imm"), tuple(ins))
            hit = canon.get(key)
            if hit is not None:
                replace[n["id"]] = hit
                continue                    # 丢弃重复节点
            canon[key] = n["id"]
        d = dict(n)
        d["inputs"] = ins
        out.append(d)
    return out


def compile_c(src: str, name: str, out_ll: str,
              ranges: dict | None = None,
              hints: dict | None = None,
              lenient: bool = False,
              includes=(),
              max_unroll: int = DEFAULT_MAX_UNROLL,
              hw_loop: bool = False) -> Lang:
    text = _ir_text(src, out_ll, includes)
    sig, body = extract_function(text, name)
    types = parse_types(text)
    funcs = {n: (s, b) for s, b, n in iter_functions(text)}
    body = inline_calls(body, funcs, types, {name})
    _globals = parse_globals(text, types)

    def _once(iw=None):
        return lower_function(sig, body, name, ranges, hints, lenient,
                              types=types, globals=_globals,
                              max_unroll=max_unroll, inwords=iw,
                              hw_loop=hw_loop)

    lang = _once()
    # 两遍布局：第一遍的 input_words 才是数组真实跨度（运行期下标在布局时
    # 无法从 max_idx 推出）。若输出区压进输入区，带 inwords 重新 lower，让
    # 布局一次算对——绝不做事后地址改写（会破坏 scales/测试的地址契约）。
    _in_end = max((b + lang.input_words.get(k, 0)
                   for k, b in lang.inputs.items()), default=0)
    if any(b < _in_end for b in lang.outputs.values()):
        iw = {k: v for k, v in lang.input_words.items() if v > 0}
        if iw:
            lang = _once(iw)
    return postprocess_lang(lang)


def postprocess_lang(lang: Lang) -> Lang:
    """lower 之后的通用图改写（compile_c / compile_c_scan 共用）。

    缺了这一步，扫描路径（--auto）拿到的图节点数会大 2~3 倍：常量子图 CSE
    能把循环展开复制出的定标常数去重，是切段能否通过的关键。
    """
    # 符号位打包类内核（wl_tslice_signpack*）：lshr_bits 的掩码节点与
    # 其后的 & 常数合并后，原掩码常量成为死常量；DCE 已删死节点，这里
    # 顺手把常量池/定标表里的死项清掉，避免挤占每 tile 128 字的 SPAD。
    if "wl_tslice_signpack" in getattr(lang, "sig", ""):
        _ref = {n.get("imm") for n in lang.nodes
                if n["op"] in ("ld", "st") and isinstance(n.get("imm"), int)}
        _ref |= set(lang.inputs.values()) | set(lang.outputs.values())
        _ref |= set(getattr(lang, "scalars", {}).values())
        _dead = [a for a in lang.consts if a not in _ref]
        for _a in _dead:
            lang.consts.pop(_a, None)
        lang.scales = {a: q for a, q in lang.scales.items() if a in _ref}
    # LLVM 的 reassociate 会把长 `or` 归约线性化成左深链（判决位内核的 64 位
    # 判决字就是 31 层串行三元组，实测是该段的关键路径）。`|` 可结合，
    # 这里把链重建成平衡树，只改依赖形状、不改语义。CGRA_NO_ORBAL=1 可关。
    if not os.environ.get("CGRA_NO_ORBAL"):
        from .assoc import rebalance_add_chains, rebalance_or_chains
        _before = len(lang.nodes)
        lang.nodes = rebalance_or_chains(lang.nodes)
        # 位不重叠的 or 已在 lower 里折成 add；LLVM 会把这类加法链拉成左深链，
        # 这里同样重建成平衡树（模 2^32 加法可结合，语义不变）。
        if not os.environ.get("CGRA_NO_ADDBAL"):
            lang.nodes = rebalance_add_chains(lang.nodes, lang.bitadd)
        if len(lang.nodes) != _before:
            lang.notes.append("or 链重平衡：%d → %d 节点" % (_before, len(lang.nodes)))
    # 常量闭包子图的公共子表达式消除：循环展开会把同一个定标常数
    # （常量表项 × 2^k 的 shl/shr）复制成几十份独立节点，每份都是一个
    # 独立的路由/跨段值——48 次迭代的 wl_sqrt 实测 236 个这样的节点，
    # 任何切点的跨段值都被顶过段间区容量（139 字），也把路由中转区
    # 撑到无法切段。按 (op, imm, 归一化 inputs) 去重即可：常量闭包的
    # 值只由结构决定，重复者语义逐位相同。CGRA_NO_CONSTCSE=1 可关。
    if not os.environ.get("CGRA_NO_CONSTCSE"):
        _before = len(lang.nodes)
        lang.nodes = cse_const_subgraphs(lang.nodes, lang.consts)
        if len(lang.nodes) != _before:
            lang.notes.append("常量子图 CSE：%d → %d 节点"
                              % (_before, len(lang.nodes)))
    return lang


def _runtime_sources(text: str) -> dict[str, str]:
    """运行期全局表 → 填充它的主机函数名（C-RTGLOB@1 的 source）。

    取「第一条写该表的指令所在函数」：wl_phy 里  `s_tw` 由 `ph_tw_init`
    在运行期按当前点数重算，桩的上传代码据此说明值从哪来。
    """
    out: dict[str, str] = {}
    for _sig, body, name in iter_functions(text):
        alias: dict[str, str] = {}
        for ln in body:
            gm = re.search(r"(%[\w.]+) = getelementptr inbounds .*?@([\w.$]+)", ln)
            if gm:
                alias.setdefault(gm.group(1), gm.group(2))
        for ln in body:
            sm = re.match(r"\s*store\b.*?, (?:[\w.*]+) (@[\w.$]+|%[\w.]+)", ln)
            if not sm:
                continue
            tok = sm.group(1)
            g = tok[1:] if tok.startswith("@") else alias.get(tok)
            if g and g not in out:
                out[g] = name
    return out


def compile_c_scan(src: str, out_ll: str = "", includes=(),
                   max_unroll: int = DEFAULT_MAX_UNROLL,
                   outline_origins: set | None = None,
                   outline: bool = False,
                   outline_ranges=None,
                   outline_regions: list | None = None,
                   func_ranges: dict | None = None,
                   func_inwords: dict[str, dict[str, int]] | None = None,
                   hw_loop: bool = False):
    """扫描整个 C 文件，返回 (kernels, hosts, meta)。

    与 `compile_c_all` 的区别是额外给出每个函数的 linkage、返回类型、
    阻塞特性，供“整文件混合编译”的划分清单使用。

    `outline_origins` 是做过子内核提取的原函数名：它们保留对 sub_* 的调用，
    必须留在主机（链接期由桩接管），既不内联也不下沉。

    `outline=True` 时先做子内核提取（自动找自环；`outline_regions` 可显式指定
    `(函数, 入口块, 出口块)`）。每个候选 sub 都经过**可降低性预检**（与真实编译
    相同的严格 lower，`outline_ranges` 提供循环上界区间）：沉不下来的段回滚，
    原函数保留原循环，保证链接不出现未定义符号。预检报告在
    `meta["__outline_report__"]`：`{sub_name: ("kernel"|"reject", 原因)}`。
    """
    text = _ir_text(src, out_ll, includes)
    outline_report: dict = {}
    if outline:
        from .outline import outline_ir
        types0 = parse_types(text)
        globs0 = parse_globals(text, types0)
        text, _sub_names, sub_origins, outline_report = outline_ir(
            text, ranges=outline_ranges, types=types0, globals_=globs0,
            max_unroll=max_unroll, regions=outline_regions,
            func_ranges=func_ranges, func_inwords=func_inwords)
        outline_origins = set(outline_origins or ()) | sub_origins
    outline_origins = outline_origins or set()
    # 运行期全局表由哪个主机函数填充（写该表的第一条指令所在函数）：
    # 记进 runtime_globals 的 source，hostgen 把它写进上传代码的注释里。
    _rt_src = _runtime_sources(text)

    kernels, hosts, meta = [], [], {}
    types = parse_types(text)
    globs = parse_globals(text, types)
    fns = list(iter_functions(text))
    funcs = {n: (s, b) for s, b, n in fns}
    for sig, body, name in fns:
        if name.startswith("llvm."):
            continue
        info = _scan_body(sig, body)
        if name in outline_origins:
            # 原函数留主机：不内联 sub_* 调用、不尝试下沉。
            hosts.append((name, "子内核已提取：保留主机控制流，调用下沉的 sub_*",
                          calls_in(body)))
            meta[name] = info
            continue
        # 纯 memset 初始化函数（如 wl_phy_init：清零整个 141KB ctx）：
        # 零算术、超大搬运、由主机启动时一次执行最合适。主动归主机，
        # 不走 lower（spad 2048 字也放不下），报告里标注为合理划分。
        body_txt = "\n".join(body)
        ms_m = re.search(r"@llvm\.memset\.p0i8\.i(?:32|64)\([^,]+, i8 "
                         r"(-?\d+), i(?:32|64) (\d+),", body_txt)
        core = [ln.strip() for ln in body
                if ln.strip() and not ln.strip().startswith(";")]
        only_memset = (ms_m is not None and int(ms_m.group(1)) == 0
                       and all(("memset" in ln or "bitcast" in ln
                                or ln.startswith("ret ") or ln.startswith("}")
                                or ln.startswith("define"))
                               for ln in core))
        if only_memset:
            words_ = int(ms_m.group(2)) // 4
            hosts.append((name,
                          "主机初始化：整块清零 %d 字（纯数据搬运，无算术；"
                          "CGRA spad 不适用，由主机启动时执行）" % words_,
                          calls_in(body)))
            meta[name] = info
            continue
        try:
            inl = inline_calls(body, funcs, types, {name})
            # 函数专属区间优先；无专属时用全局（outline 子内核的区间）。
            fn_ranges = outline_ranges
            if func_ranges and name in func_ranges:
                fn_ranges = func_ranges[name]
            elif func_ranges:
                # 子内核继承原函数的专属区间：live-in 沿用原 SSA 名，
                # --outline-bound FUNC:%P=LO:HI 的语义对 sub_* 同样成立
                # （预检与真实编译必须用同一套区间，否则预检过、编译回滚）。
                _om = re.match(r"sub_(.+)_\d+$", name)
                if _om and _om.group(1) in func_ranges:
                    fn_ranges = {**(outline_ranges or {}),
                                 **func_ranges[_om.group(1)]}
                if _om and _om.group(1) in funcs:
                    # 子内核 live-in 的区间由原函数体推导（C-RANGE@1）：
                    # 预检与真实编译必须用同一套，否则预检过、编译回滚。
                    from .outline import derive_sub_ranges
                    _osig, _obody = funcs[_om.group(1)]
                    try:
                        _dr = derive_sub_ranges(
                            _osig, _obody, sig,
                            {**(outline_ranges or {}),
                             **((func_ranges or {}).get(_om.group(1)) or {})})
                    except Exception:      # noqa: BLE001
                        _dr = {}
                    fn_ranges = {**(fn_ranges or {}), **_dr}
            # 显式输入区字数：region 切出的子内核有动态 GEP，无法在布局前
            # 推断数组跨度，由 CLI --outline-inwords 按函数/参数指定。
            fn_iw = (func_inwords or {}).get(name)
            _omw = re.match(r"sub_(.+)_\d+$", name)
            if _omw and _omw.group(1) in (func_inwords or {}):
                # 子内核继承原函数的输入区字数（同一批参数区布局）
                fn_iw = {**(fn_iw or {}), **func_inwords[_omw.group(1)]}
            kernels.append((name, postprocess_lang(
                lower_function(sig, inl, name, types=types,
                               globals=globs,
                               ranges=fn_ranges,
                               max_unroll=max_unroll,
                               inwords=fn_iw,
                               runtime_sources=_rt_src,
                               hw_loop=hw_loop))))
            # 已经能完整降低：粗筛列出的特性只是“用到了什么”，不再是阻塞项。
            info["blockers"] = []
        except Exception as e:                  # 单个函数失败不能中断整文件扫描
            hosts.append((name, str(e), calls_in(body)))
        meta[name] = info
    if outline:
        meta["__outline_report__"] = outline_report
    return kernels, hosts, meta


def compile_c_all(src: str, out_ll: str = "", includes=()):
    """兼容接口：只返回 (kernels, hosts)。"""
    kernels, hosts, _meta = compile_c_scan(src, out_ll, includes)
    return kernels, hosts

