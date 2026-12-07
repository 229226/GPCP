"""LLVM IR 函数体扫描：签名/调用点/内联/阻塞特性预检（从 llvm.py 机械搬出）。

供 --auto 整文件划分（compile_c_scan）与 scalar 内联（inline_calls）使用；
对 irtype 只依赖 `_split_fields`。
"""
from __future__ import annotations

import re

from .irtype import _split_fields


def extract_function(text: str, name: str) -> tuple[str, list[str]]:
    lines = text.splitlines()
    for i, ln in enumerate(lines):
        if ln.startswith("define") and ("@" + name + "(") in ln:
            body = []
            for ln2 in lines[i + 1:]:
                if ln2.startswith("}"):
                    break
                body.append(ln2)
            return ln, body
    raise RuntimeError("IR 里找不到函数 %s" % name)


def _params(sig: str, name: str) -> list[tuple[str, int]]:
    m = re.search(r"@" + re.escape(name) + r"\((.*?)\)", sig)
    if not m:
        raise RuntimeError("无法解析函数签名")
    out = []
    for part in m.group(1).split(","):
        p = re.search(r"(%struct\.[\w.$]+\*|%[A-Za-z_][\w.$]*\*|double\*?|float\*?|i\d+\*?|ptr)"
                      r"\s+(?:nocapture\s+|noundef\s+|readonly\s+|writeonly\s+)*%(\d+)", part)
        if p:
            out.append((p.group(1), int(p.group(2))))
    return out


def iter_functions(text: str):
    """遍历 IR 里所有**有定义**的函数（declare 不算），产出 (签名, 函数体, 函数名)。"""
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        ln = lines[i]
        if ln.startswith("define "):
            m = re.search(r"@([\w.$]+)\(", ln)
            body = []
            j = i + 1
            while j < len(lines) and not lines[j].startswith("}"):
                body.append(lines[j])
                j += 1
            if m:
                yield ln, body, m.group(1)
            i = j + 1
        else:
            i += 1


def calls_in(body: list[str]) -> list[str]:
    """函数体里调用了哪些同文件函数（主机→内核边界）。"""
    out = []
    for ln in body:
        m = re.search(r"\bcall\b.*?@([\w.$]+)\(", ln)
        if m and not m.group(1).startswith("llvm.") and m.group(1) not in out:
            out.append(m.group(1))
    return out


MAX_INLINE_LINES = 20000     # 内联后的函数体行数上限，防止规模爆炸


def _call_site(ln: str):
    """调用行 → (结果名|None, 返回类型, 被调名, [实参 token])；不是调用返回 None。"""
    m = re.match(r"\s*(%[\w.]+ = )?(?:tail |musttail |notail )?call "
                 r"[\w.$\s]*?([\w%.*]+) @([\w.$]+)\((.*)\)(?: #\d+)?(?:, !.*)?$", ln)
    if not m:
        return None
    dst = m.group(1)[:-3].strip() if m.group(1) else None
    args = []
    raw = m.group(4).strip()
    if raw:
        for part in _split_fields(raw):
            toks = part.split()
            if toks:
                args.append(toks[-1])
    return dst, m.group(2), m.group(3), args


def _splice_call(cbody, cname, csig, args, dst, rty, prefix, types):
    """一个内联点：调用行替换成「跳入口 + 展开体 + 续块（phi 取返回值）」。"""
    labels = set()
    for ln in cbody:
        lm = re.match(r"^([-\w.$]+):", ln.strip())
        if lm:
            labels.add(lm.group(1))
    refs = set()
    for ln in cbody:
        refs |= set(re.findall(r"label %([-\w.$]+)", ln))
        for pm in re.finditer(r"\[ .*?, %([-\w.$]+) \]", ln):
            refs.add(pm.group(1))
    entry_refs = refs - labels          # 未命名入口块被引用时用的编号
    c_entry = prefix + "entry"

    def ren(m):
        t = m.group(1)
        if t.startswith("struct.") or ("%" + t) in types:
            return m.group(0)           # 类型名不是 SSA 值，不能改名
        if t in entry_refs:
            return "%" + c_entry
        return "%" + prefix + t

    new = [c_entry + ":"]
    for ln in cbody:
        lm = re.match(r"^([-\w.$]+):(\s*;.*)?$", ln.strip())
        if lm:
            new.append(prefix + lm.group(1) + ":" + (lm.group(2) or ""))
            continue
        new.append(re.sub(r"%([-\w.$]+)", ren, ln))

    for (_ty, idx), arg in zip(_params(csig, cname), args):
        pat = re.compile(r"%" + re.escape(prefix + str(idx)) + r"(?![\w.$])")
        new = [pat.sub(arg, ln) for ln in new]

    cont = prefix + "cont"
    cur = c_entry
    body2, rets = [], []
    for ln in new:
        lm = re.match(r"^([-\w.$]+):", ln.strip())
        if lm:
            cur = lm.group(1)
        rm = re.match(r"ret ([\w%.*]+) (.+)$", ln.strip())
        if rm:
            if rm.group(1) != "void":
                rets.append((rm.group(2).strip(), cur))
            body2.append("  br label %" + cont)
            continue
        body2.append(ln)

    tail = []
    if dst:
        if not rets:
            raise RuntimeError("内联 %s() 时找不到返回点" % cname)
        if len(rets) == 1:
            tail.append("  %s = phi %s [ %s, %%%s ]"
                        % (dst, rty, rets[0][0], rets[0][1]))
        else:
            tail.append("  %s = phi %s %s" % (dst, rty, ", ".join(
                "[ %s, %%%s ]" % (tok, lb) for tok, lb in rets)))
    return ["  br label %" + c_entry] + body2 + [cont + ":"] + tail


def inline_calls(body: list[str], funcs: dict, types: dict, active: set,
                 counter: list | None = None,
                 limit: int = MAX_INLINE_LINES) -> list[str]:
    """把同模块函数的调用在 IR 层展开（SSA 重命名 + 块拼接 + ret → phi）。

    只内联本文件有定义的函数；递归、参数个数不符、返回类型不符或超过规模上限
    时保留调用，由降低阶段判主机。
    """
    out = list(body)
    counter = counter if counter is not None else [0]
    i = 0
    while i < len(out):
        site = _call_site(out[i])
        if site is None:
            i += 1
            continue
        dst, rty, cname, args = site
        if (cname.startswith("llvm.") or cname not in funcs or cname in active
                or len(out) > limit):
            i += 1
            continue
        csig, cbody = funcs[cname]
        if len(_params(csig, cname)) != len(args) or _sig_return(csig) != rty:
            i += 1
            continue
        counter[0] += 1
        callee = inline_calls(cbody, funcs, types, active | {cname}, counter, limit)
        block = _splice_call(callee, cname, csig, args, dst, rty,
                             "inl%d." % counter[0], types)
        out[i:i + 1] = block
        i += len(block)
    return out


_FEATURES = (
    ("control_flow", r"\b(?:br|phi)\b"),
    ("call", r"\bcall\b"),
    ("alloca", r"\balloca\b"),
    ("struct", r"%struct\.|bitcast[^\n]*%struct"),
    ("int_memory", r"\b(?:load|store) i(?:1|8|16|32|64)\b"),
    ("int_arith", r"\b(?:icmp|sdiv|srem|udiv|urem|fptosi|sitofp|zext|sext|trunc)\b"),
    ("bit_ops", r"\b(?:shl|lshr|ashr|and|or|xor)\b"),
    ("fcmp", r"\bfcmp\b"),
    ("ptr_arith", r"getelementptr inbounds (?!double\b)"),
)
_FCMP_OK = {"oeq", "one", "ogt", "olt", "oge", "ole",
            "ueq", "une", "ugt", "ult", "uge", "ule"}


def _sig_return(sig: str) -> str:
    m = re.match(r"define\s+(?:[\w.-]+\s+)*?([\w]+\*?)\s+@", sig)
    return m.group(1) if m else "void"


def _scan_body(sig: str, body: list[str]) -> dict:
    text = "\n".join(body)
    feats = [name for name, pat in _FEATURES if re.search(pat, text)]
    predicates = set(re.findall(r"fcmp\s+(\w+)", text))
    unsupported_fcmp = predicates - _FCMP_OK

    blockers = []
    if "control_flow" in feats:
        blockers.append("control_flow (br/phi 未结构化或循环未展开)")
    if "call" in feats:
        blockers.append("call (函数调用)")
    if "alloca" in feats:
        blockers.append("alloca (局部数组)")
    if "struct" in feats:
        blockers.append("struct (结构体字段/指针)")
    if "int_memory" in feats:
        blockers.append("int_memory (整数 load/store)")
    if "int_arith" in feats:
        blockers.append("int_arith (整数比较/转换/除法)")
    if unsupported_fcmp:
        blockers.append("fcmp(" + ",".join(sorted(unsupported_fcmp)) + ")")
    if "ptr_arith" in feats:
        blockers.append("ptr_arith (非 double 数组的 GEP)")
    ret = _sig_return(sig)
    if ret != "void":
        blockers.append("return_value (%s，主机桩目前只支持 void)" % ret)

    return {
        "linkage": "internal" if re.search(r"\bdefine\s+internal\b", sig) else "external",
        "return": ret,
        "features": feats,
        "blockers": blockers,
        "lines": len(body),
    }
