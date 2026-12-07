"""M2 第一步：Python AST → 类型化表达式 IR。

只处理直线代码（M1 已判定可下沉的函数）：赋值、元组解包、常量下标、返回。
类型只有 real / complex；形状（元组长度、数组长度）从函数体自动推断，
不接受任何源码里的标注或手写 kernel。
"""
from __future__ import annotations

import ast
from dataclasses import dataclass, field


class LoweringError(Exception):
    pass


LOOP_CTRL_ADDR = 0x7C          # REG_LOOP_CTRL：start[8:0] | end[8:0] | count[13:0]
_LOOP_CTRL_START_MAX = (1 << 9) - 1
_LOOP_CTRL_COUNT_MAX = (1 << 14) - 1


def loop_ctrl_word(loop_ctrl: dict | None) -> int | None:
    """把 `{start, end, count}` 打包成 REG_LOOP_CTRL 写值。

    返回 None 表示该产物没有硬件循环（缺省或 count == 0），调用方不输出 0x7C 写。
    """
    if not loop_ctrl:
        return None
    try:
        start = int(loop_ctrl["start"])
        end = int(loop_ctrl["end"])
        count = int(loop_ctrl["count"])
    except KeyError as e:
        raise LoweringError("loop_ctrl 缺少键 %s（需要 start/end/count）" % e) from None
    except (TypeError, ValueError):
        raise LoweringError("loop_ctrl 的 start/end/count 必须是整数") from None
    for name, val, hi in (("start", start, _LOOP_CTRL_START_MAX),
                          ("end", end, _LOOP_CTRL_START_MAX),
                          ("count", count, _LOOP_CTRL_COUNT_MAX)):
        if not 0 <= val <= hi:
            raise LoweringError("loop_ctrl.%s=%d 超出范围 0..%d" % (name, val, hi))
    if count == 0:
        return None
    return ((count & _LOOP_CTRL_COUNT_MAX) << 18) | ((end & _LOOP_CTRL_START_MAX) << 9) | start


@dataclass(frozen=True)
class Expr:
    op: str                       # const / param / index / add / sub / mul / div / neg / abs2 / conj / real / imag
    ty: str = "real"              # real / complex
    args: tuple = ()
    name: str = ""
    val: float | None = None


@dataclass
class Signature:
    """参数形态：scalar / tuple(n) / array(n)，元素类型 real / complex。"""
    params: dict[str, tuple[str, int, str]] = field(default_factory=dict)
    ret_len: int = 1


@dataclass
class FunctionIR:
    name: str
    sig: Signature
    ret: list[Expr]
    loop_ctrl: dict | None = None     # 可选硬件循环体 {start, end, count}；None = 不循环

    def loop_ctrl_write(self) -> tuple[int, int] | None:
        """返回 (地址, 写值) 的 REG_LOOP_CTRL 写；无硬件循环时返回 None。"""
        word = loop_ctrl_word(self.loop_ctrl)
        return None if word is None else (LOOP_CTRL_ADDR, word)


def _complex_names(fn: ast.FunctionDef) -> set[str]:
    """被 .conjugate() / abs() 用到的名字，以及和它们相乘的下标表达式。"""
    names: set[str] = set()
    for n in ast.walk(fn):
        if isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute) \
                and n.func.attr == "conjugate" and isinstance(n.func.value, ast.Name):
            names.add(n.func.value.id)
        elif isinstance(n, ast.Call) and isinstance(n.func, ast.Name) \
                and n.func.id == "abs" and n.args and isinstance(n.args[0], ast.Name):
            names.add(n.args[0].id)

    def is_complex(n: ast.AST) -> bool:
        if isinstance(n, ast.Name):
            return n.id in names
        if isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute):
            v = n.func.value
            return isinstance(v, ast.Name) and v.id in names
        if isinstance(n, ast.Subscript):
            return _sub_name(n) in names
        return False

    # 与已知复数相乘的下标也是复数（迭代到稳定，处理链式乘法）
    for _ in range(3):
        for n in ast.walk(fn):
            if isinstance(n, ast.BinOp) and isinstance(n.op, (ast.Mult, ast.Add, ast.Sub)):
                for a, b in ((n.left, n.right), (n.right, n.left)):
                    if is_complex(a) and isinstance(b, ast.Subscript):
                        names.add(_sub_name(b))
    return names


def _sub_name(n: ast.Subscript) -> str:
    if isinstance(n.value, ast.Name) and isinstance(n.slice, ast.Constant):
        return "%s[%d]" % (n.value.id, n.slice.value)
    return ""


def infer_signature(fn: ast.FunctionDef) -> Signature:
    sig = Signature()
    arity: dict[str, int] = {}
    unpacked: dict[str, set] = {}
    length: dict[str, int] = {}
    seen_index: dict[str, int] = {}
    complex_names = _complex_names(fn)

    for n in ast.walk(fn):
        if isinstance(n, ast.Assign):
            for t in n.targets:
                if isinstance(t, (ast.Tuple, ast.List)) and isinstance(n.value, ast.Name):
                    arity[n.value.id] = len(t.elts)
                    unpacked[n.value.id] = {e.id for e in t.elts if isinstance(e, ast.Name)}
        elif isinstance(n, ast.Subscript) and isinstance(n.value, ast.Name) \
                and isinstance(n.slice, ast.Constant) and isinstance(n.slice.value, int):
            k = n.slice.value
            seen_index[n.value.id] = max(seen_index.get(n.value.id, -1), k)
    for name, hi in seen_index.items():
        length[name] = hi + 1

    for a in fn.args.args:
        members = unpacked.get(a.arg, set())
        elem = "complex" if (any(m in complex_names for m in members) or
                             any(k.startswith(a.arg + "[") for k in complex_names)) else "real"
        if a.arg in arity:
            sig.params[a.arg] = ("tuple", arity[a.arg], elem)
        elif a.arg in length:
            sig.params[a.arg] = ("array", length[a.arg], elem)
        else:
            sig.params[a.arg] = ("scalar", 0, "real")

    if isinstance(fn.body[-1], ast.Return) and isinstance(fn.body[-1].value, ast.List):
        sig.ret_len = len(fn.body[-1].value.elts)
    return sig


def _describe(e: Expr) -> str:
    if e.op == "index" and e.args:
        base = e.args[0]
        return "%s[%s]" % (base.name, e.name)
    return e.name or e.op


class _Builder:
    def __init__(self, fn: ast.FunctionDef, sig: Signature):
        self.fn = fn
        self.sig = sig
        self.env: dict[str, Expr] = {}

    def run(self) -> list[Expr]:
        for st in self.fn.body:
            if isinstance(st, ast.Expr) and isinstance(st.value, ast.Constant):
                continue                      # docstring
            if isinstance(st, ast.Assign):
                self._assign(st)
            elif isinstance(st, ast.AnnAssign):
                self.env[st.target.id] = self._expr(st.value)
            elif isinstance(st, ast.Return):
                if not isinstance(st.value, ast.List):
                    raise LoweringError("返回值必须是列表字面量")
                return [self._expr(e) for e in st.value.elts]
            else:
                raise LoweringError("%s 不支持：%s" % (self.fn.name, type(st).__name__))
        raise LoweringError("%s 没有返回语句" % self.fn.name)

    def _assign(self, st: ast.Assign) -> None:
        if len(st.targets) != 1:
            raise LoweringError("不支持链式赋值")
        t = st.targets[0]
        if isinstance(t, ast.Name):
            self.env[t.id] = self._expr(st.value)
        elif isinstance(t, (ast.Tuple, ast.List)):
            if isinstance(st.value, ast.Tuple):
                if len(t.elts) != len(st.value.elts):
                    raise LoweringError("解包两侧长度不一致")
                for e, v in zip(t.elts, st.value.elts):
                    if not isinstance(e, ast.Name):
                        raise LoweringError("解包目标必须是名字")
                    self.env[e.id] = self._expr(v)
                return
            src = self._expr(st.value)
            if src.op not in ("param", "index"):
                raise LoweringError("只能解包参数或下标结果")
            for i, e in enumerate(t.elts):
                if not isinstance(e, ast.Name):
                    raise LoweringError("解包目标必须是名字")
                self.env[e.id] = Expr("index", src.ty, (src,), name=str(i))
        else:
            raise LoweringError("不支持的赋值目标")

    def _expr(self, n: ast.AST) -> Expr:
        if isinstance(n, ast.Constant):
            if isinstance(n.value, (int, float)):
                return Expr("const", "real", val=float(n.value))
            raise LoweringError("只支持数值常量")
        if isinstance(n, ast.Name):
            if n.id not in self.env:
                raise LoweringError("未定义的变量 %s" % n.id)
            return self.env[n.id]
        if isinstance(n, ast.Subscript):
            base = self._expr(n.value)
            if not isinstance(n.slice, ast.Constant) or not isinstance(n.slice.value, int):
                raise LoweringError("下标必须是常量")
            return Expr("index", base.ty, (base,), name=str(n.slice.value))
        if isinstance(n, ast.BinOp):
            if isinstance(n.op, ast.Pow):
                if not (isinstance(n.right, ast.Constant) and n.right.value == 2):
                    raise LoweringError("只支持 x ** 2")
                inner = n.left
                if isinstance(inner, ast.Call) and isinstance(inner.func, ast.Name) \
                        and inner.func.id == "abs":
                    return Expr("abs2", "real", (self._expr(inner.args[0]),))
                x = self._expr(inner)
                return Expr("mul", x.ty, (x, x))
            a, b = self._expr(n.left), self._expr(n.right)
            op = {ast.Add: "add", ast.Sub: "sub", ast.Mult: "mul",
                  ast.Div: "div"}.get(type(n.op))
            if op is None:
                raise LoweringError("不支持的运算符 %s" % type(n.op).__name__)
            for x, y in ((a, b), (b, a)):
                if x.ty == "complex" and y.op == "index" and y.ty == "real":
                    raise LoweringError(
                        "元素类型推断不足：%s 参与复数运算但被当作实数；"
                        "需要完整的数据流类型传播（M2 未实现）" % _describe(y))
            ty = "complex" if (a.ty == "complex" or b.ty == "complex") else "real"
            if op == "div" and b.ty == "complex":
                raise LoweringError("暂不支持复数除法")
            return Expr(op, ty, (a, b))
        if isinstance(n, ast.UnaryOp) and isinstance(n.op, ast.USub):
            x = self._expr(n.operand)
            return Expr("neg", x.ty, (x,))
        if isinstance(n, ast.Call):
            f = n.func
            if isinstance(f, ast.Attribute) and f.attr == "conjugate":
                return Expr("conj", "complex", (self._expr(f.value),))
            if isinstance(f, ast.Attribute) and f.attr in ("real", "imag"):
                return Expr(f.attr, "real", (self._expr(f.value),))
            if isinstance(f, ast.Name) and f.id == "abs":
                raise LoweringError("单独 abs() 需要开方算子；只支持 abs() ** 2")
            raise LoweringError("不支持的调用 %s" % ast.dump(f))
        raise LoweringError("不支持的表达式 %s" % type(n).__name__)


def build_function(fn: ast.FunctionDef) -> FunctionIR:
    sig = infer_signature(fn)
    b = _Builder(fn, sig)
    params = {}
    for name, (kind, size, elem) in sig.params.items():
        if kind == "scalar":
            params[name] = Expr("param", elem, (), name=name)
        else:
            params[name] = Expr("param", elem, (), name=name)
    b.env.update(params)
    ret = b.run()
    return FunctionIR(fn.name, sig, ret)
