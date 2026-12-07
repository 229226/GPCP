"""M1：Python 源码的可静态化判定（只读分析，不生成任何代码）。

编译器从这里开始：输入是普通 Python 文件，输出是「哪些函数能被下沉到阵列、
哪些只能留在主机、缺什么信息」。判定只依赖语法与数据流，不需要目标架构假设。
"""
from __future__ import annotations

import ast
from dataclasses import dataclass, field

# 需要类型/算子降低，但结构上可以静态化
LOWERING = {
    "conjugate": "复共轭→实虚符号",
    "real": "复数取实部",
    "imag": "复数取虚部",
    "sqrt": "sqrt→定点算子库",
    "exp": "exp→多项式近似",
    "log": "log→多项式近似",
    "log10": "log10→多项式近似",
    "sin": "sin→多项式近似",
    "cos": "cos→多项式近似",
    "round": "round→定点量化",
    "int": "int→定点截断",
    "float": "float→定点",
    "complex": "complex→实虚两路",
}

# 只能在主机上执行
HOSTY = {
    "print": "标准输出",
    "open": "文件 I/O",
    "input": "标准输入",
    "eval": "动态求值",
    "exec": "动态执行",
    "argparse": "命令行解析",
    "json": "序列化",
    "random": "随机源",
    "gauss": "随机源",
    "choice": "随机源",
    "uniform": "随机源",
    "sample": "随机源",
    "shuffle": "随机源",
    "append": "动态容器增长",
    "extend": "动态容器增长",
    "pop": "动态容器增长",
    "sort": "原地排序",
    "keys": "字典遍历",
    "items": "字典遍历",
    "values": "字典遍历",
    "format": "字符串格式化",
    "write": "文件 I/O",
    "ArgumentParser": "命令行解析",
    "dump": "序列化",
    "dumps": "序列化",
    "load": "反序列化",
    "loads": "反序列化",
}

# 结构上允许，语义需要编译期可知
BUILTIN_OK = {"abs", "len", "min", "max", "range", "sum", "enumerate", "zip"}
FLOAT_OPS = {"Div": "除法→Newton 倒数", "Pow": "pow→乘/开方"}


@dataclass
class FnReport:
    name: str
    lineno: int
    verdict: str                       # static / static-lowered / host / unknown
    lowering: list[str] = field(default_factory=list)
    host: list[str] = field(default_factory=list)
    notes: list[str] = field(default_factory=list)
    shape: list[str] = field(default_factory=list)


@dataclass
class ModuleReport:
    path: str
    functions: list[FnReport] = field(default_factory=list)
    imports: list[str] = field(default_factory=list)
    boundary: list[str] = field(default_factory=list)


def _is_const_int(node) -> bool:
    return isinstance(node, ast.Constant) and isinstance(node.value, int)


def _shape_hints(fn: ast.FunctionDef, calls: dict) -> list[str]:
    """从解包、下标、调用点实参推断参数形状。"""
    out = []
    args = [a.arg for a in fn.args.args]
    arity: dict[str, int] = {}
    indexable: set[str] = set()

    for n in ast.walk(fn):
        if isinstance(n, ast.Assign):
            for t in n.targets:
                if isinstance(t, (ast.Tuple, ast.List)) and isinstance(n.value, ast.Name):
                    arity[n.value.id] = len(t.elts)
        elif isinstance(n, ast.Subscript) and isinstance(n.value, ast.Name):
            indexable.add(n.value.id)

    for a in args:
        if a in arity:
            out.append("%s=%d 元组" % (a, arity[a]))
        elif a in indexable:
            out.append("%s=可索引" % a)
        elif a in calls:
            out.append("%s=%s" % (a, calls[a]))
        else:
            out.append("%s=标量" % a)
    return out


def _call_hints(fn: ast.FunctionDef, module_funcs: set) -> tuple[list[str], list[str], list[str]]:
    """返回 (需降低, 只能在主机, 说明)。"""
    lower: list[str] = []
    host: list[str] = []
    notes: list[str] = []
    nested = {n.name for n in ast.walk(fn) if isinstance(n, ast.FunctionDef) and n is not fn}
    known = module_funcs | nested

    for n in ast.walk(fn):
        if isinstance(n, (ast.Import, ast.ImportFrom)):
            host.append("模块导入")
        elif isinstance(n, (ast.Try, ast.With, ast.Raise, ast.Yield, ast.Global,
                            ast.Nonlocal, ast.Lambda, ast.ClassDef)):
            host.append(type(n).__name__ + " 不支持")
        elif isinstance(n, ast.While):
            host.append("while 循环（边界不可静态推导）")
        elif isinstance(n, ast.For):
            if isinstance(n.iter, ast.Call) and isinstance(n.iter.func, ast.Name) \
                    and n.iter.func.id == "range" and n.iter.args \
                    and all(_is_const_int(a) for a in n.iter.args):
                notes.append("for/range(常量)→可展开")
            else:
                host.append("for 循环（边界非编译期常量）")
        elif isinstance(n, ast.Call):
            f = n.func
            if isinstance(f, ast.Name):
                if f.id in HOSTY:
                    host.append("%s()：%s" % (f.id, HOSTY[f.id]))
                elif f.id in LOWERING:
                    lower.append("%s()：%s" % (f.id, LOWERING[f.id]))
                elif f.id in module_funcs:
                    notes.append("调用同模块函数 %s()" % f.id)
                elif f.id in nested:
                    notes.append("调用嵌套函数 %s()" % f.id)
                elif f.id not in BUILTIN_OK and not f.id[:1].isupper():
                    host.append("未知函数 %s()（无法确定语义）" % f.id)
            elif isinstance(f, ast.Attribute):
                a = f.attr
                if a in LOWERING:
                    lower.append("%s：%s" % (a, LOWERING[a]))
                elif a in HOSTY:
                    host.append("%s：%s" % (a, HOSTY[a]))
                else:
                    host.append("方法调用 .%s()（无法确定语义）" % a)
        elif isinstance(n, ast.Attribute) and n.attr in ("real", "imag"):
            lower.append(".%s：%s" % (n.attr, LOWERING[n.attr]))
        elif isinstance(n, (ast.Dict, ast.Set)):
            host.append("字典/集合（动态布局）")
        elif isinstance(n, ast.BinOp) and type(n.op).__name__ in FLOAT_OPS:
            lower.append(FLOAT_OPS[type(n.op).__name__])
        elif isinstance(n, ast.JoinedStr):
            host.append("f-string")

    return _dedup(lower), _dedup(host), _dedup(notes)


def _dedup(xs: list[str]) -> list[str]:
    seen, out = set(), []
    for x in xs:
        if x not in seen:
            seen.add(x)
            out.append(x)
    return out


def analyze_file(path: str) -> ModuleReport:
    src = open(path, encoding="utf-8").read()
    tree = ast.parse(src, filename=path)
    rep = ModuleReport(path=path)

    for n in tree.body:
        if isinstance(n, ast.Import):
            rep.imports += [a.name for a in n.names]
        elif isinstance(n, ast.ImportFrom):
            rep.imports.append(n.module or "")

    funcs = [n for n in tree.body if isinstance(n, ast.FunctionDef)]
    names = {f.name for f in funcs}
    static_names: set[str] = set()

    for fn in funcs:
        lower, host, notes = _call_hints(fn, names)
        shape = _shape_hints(fn, {})
        verdict = "host" if host else ("static-lowered" if lower else "static")
        if verdict != "host":
            static_names.add(fn.name)
        rep.functions.append(FnReport(fn.name, fn.lineno, verdict, lower, host, notes, shape))

    # 主机函数 → 可下沉函数的调用边界（M2 的入口）
    for fn in funcs:
        if fn.name in static_names:
            continue
        for n in ast.walk(fn):
            if isinstance(n, ast.Call) and isinstance(n.func, ast.Name) \
                    and n.func.id in static_names:
                rep.boundary.append("%s (主机) → %s (下沉)" % (fn.name, n.func.id))
    rep.boundary = _dedup(rep.boundary)
    return rep


def format_report(rep: ModuleReport) -> str:
    out = ["文件 %s" % rep.path]
    if rep.imports:
        out.append("  导入 %s" % ", ".join(rep.imports))
    for f in rep.functions:
        out.append("  %-22s %-14s L%d" % (f.name + "()", f.verdict, f.lineno))
        if f.shape:
            out.append("      形状  " + "  ".join(f.shape))
        if f.lowering:
            out.append("      降低  " + " / ".join(f.lowering))
        if f.host:
            out.append("      主机  " + " / ".join(f.host))
        if f.notes:
            out.append("      说明  " + " / ".join(f.notes))
    n_static = sum(1 for f in rep.functions if f.verdict != "host")
    out.append("  汇总  可下沉 %d / 主机 %d" % (n_static, len(rep.functions) - n_static))
    if rep.boundary:
        out.append("  调用边界  " + "；".join(rep.boundary))
    return "\n".join(out)
