"""LLVM IR 类型/全局变量/结构体布局（从 llvm.py 机械搬出）。

纯 re 解析层，无后端依赖：%struct.X = type {...} 的类型树、全局常量表
（@name = global [N x %struct.X] [...]）、spad 字布局与 C 字节布局、
GEP 索引折算。供 llvm.py（降低）与 hostgen.py（主机搬运）共用。
"""
from __future__ import annotations

import re


def _split_fields(text: str) -> list[str]:
    """按顶层逗号切分结构体字段（忽略 { [ ( 内部的逗号）。"""
    out, depth, cur = [], 0, []
    for ch in text:
        if ch in "{[(":
            depth += 1
        elif ch in "}])":
            depth -= 1
        if ch == "," and depth == 0:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    if "".join(cur).strip():
        out.append("".join(cur).strip())
    return out


def _gep_parts(text: str):
    """解析 getelementptr：→ (类型文本, 基址 token, 索引列表 | None)。

    索引里出现运行期值（%x）时返回 None，由调用方决定是否支持。
    """
    k = text.find("getelementptr inbounds ")
    if k < 0:
        return None
    rest = text[k + len("getelementptr inbounds "):]
    if rest.startswith("("):
        depth, body = 0, None
        for i, ch in enumerate(rest):
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
                if depth == 0:
                    body = rest[1:i]
                    break
        if body is None:
            return None
    else:
        body = rest.split(", align")[0]
    parts = _split_fields(body)
    if len(parts) < 2:
        return None
    bm = re.match(r".*?\* (@[\w.$]+|%[\w.]+)$", parts[1])
    if bm is None:
        return None
    idxs = []
    for p in parts[2:]:
        im = re.match(r"i\d+ (-?\d+)$", p.strip())
        if im is None:
            return parts[0], bm.group(1), None
        idxs.append(int(im.group(1)))
    return parts[0], bm.group(1), idxs


def _parse_type(text: str):
    s = text.strip()
    if s.startswith("{") and s.endswith("}"):
        return ("struct", [_parse_type(x) for x in _split_fields(s[1:-1])])
    m = re.match(r"\[(\d+) x (.+)\]$", s)
    if m:
        return ("array", int(m.group(1)), _parse_type(m.group(2)))
    return ("scalar", s)


def parse_types(text: str) -> dict:
    """收集 IR 里的命名结构体定义：%struct.X = type { ... } → 类型树。"""
    out = {}
    for m in re.finditer(r"^(%[\w.$]+) = type (\{.*\})\s*$", text, re.M):
        try:
            out[m.group(1)] = _parse_type(m.group(2))
        except Exception:
            continue
    return out


def _const_double(tok: str) -> float:
    import struct
    if tok.startswith("0x"):
        return struct.unpack("<d", struct.pack("<Q", int(tok, 16)))[0]
    return float(tok)


def parse_globals(text: str, types: dict) -> dict:
    """收集 IR 里的全局常量表：@name = global [N x %struct.X] [ ... ]。

    只支持标量字段（i32/double/float）的结构体数组；其它表（含 i64/指针/
    嵌套聚合）忽略，相关函数仍留给主机。
    """
    out = {}
    for line in text.splitlines():
        s = line.strip()
        # 运行时全局数组（zeroinitializer）：值由主机在调用前填充，CGRA 侧按
        # spad 全局区动态读。记录布局但无 values，标记 runtime=True。
        zm = re.match(r"^@([\w.$]+) = .*?global "
                      r"\[(\d+) x (.+?)\] zeroinitializer, align \d+$", s)
        if zm:
            name, n, elem_txt = zm.group(1), int(zm.group(2)), zm.group(3)
            t = _deref_type(_parse_type(elem_txt), types)
            ew = type_words(t, types)
            fields = struct_fields(t, types) if t[0] == "struct" else [(0, 0, t[1])]
            out[name] = {"n": n, "elem_words": ew, "words": n * ew,
                         "fields": fields, "values": None, "runtime": True,
                         "flat": t[0] == "scalar",
                         # 多维零初始化表（如 s_ginv [5 x [16 x i8]]）：
                         # inner_len 是内层元素个数（=外层元素的字数），
                         # 用于把 [m][k] 合成线性下标 m*inner_len+k。
                         "inner_len": ew if t[0] == "array" else 1}
            continue
        # 标量全局变量（i1/i8/i32/double）：如 once 守卫 ready、运行期配置。
        # 值由主机/内核在 spad 全局区读写，CGRA 侧按 runtime 表处理。
        sm3 = re.match(r"^@([\w.$]+) = .*?global (i1|i8|i32|double) "
                       r"(true|false|[-\w.e+x0-9]+), align \d+$", s)
        if sm3:
            name, ty, init = sm3.groups()
            words = 1 if ty != "double" else 2
            out[name] = {"n": 1, "elem_words": words, "words": words,
                         "fields": [(0, 0, "i64" if ty != "double" else "f64")],
                         "values": None, "runtime": True, "flat": True,
                         "scalar_ty": ty,
                         "scalar_init": "true" if init == "true" else
                         "false" if init == "false" else init}
            continue
        m = re.match(r"^@([\w.$]+) = .*?(?:global|constant) "
                     r"(\[(\d+) x (.+?)\]|([\w%.]+)) \[(.*)\], align \d+$", s)
        if not m:
            continue
        name = m.group(1)
        if m.group(2).startswith("["):
            n, elem_txt = int(m.group(3)), m.group(4)
        else:
            n, elem_txt = 1, m.group(5)
        t = _deref_type(_parse_type(elem_txt), types)
        if t[0] == "scalar" and t[1] in ("i32", "i64", "double", "float"):
            # 标量常量数组（clang 把 switch 降成 @switch.table 值表）
            items = [im.groups() for im in
                     re.finditer(r"(i\d+|double|float) ([^,]+)", m.group(6))]
            if len(items) != n:
                continue
            rows, ok = [], True
            for ty_txt, v_txt in items:
                v_txt = v_txt.strip()
                if ty_txt in ("double", "float"):
                    rows.append([("f64", _const_double(v_txt))])
                elif ty_txt == "i32":
                    rows.append([("i32", int(v_txt))])
                elif ty_txt == "i64":
                    iv = int(v_txt)
                    if not (-(1 << 31) <= iv <= (1 << 31) - 1):
                        ok = False        # 高 32 位放不进 spad 单字
                        break
                    rows.append([("i64", iv)])
                else:
                    ok = False
                    break
            if not ok:
                continue
            out[name] = {"n": n, "elem_words": type_words(t, types),
                         "words": n * type_words(t, types),
                         "fields": [(0, 0, rows[0][0][0])],
                         "values": rows, "flat": True}
            continue
        if t[0] != "struct":
            continue
        try:
            fields = struct_fields(t, types)
        except RuntimeError:
            continue
        if not fields:
            continue
        vals, ok = [], True
        for e in re.findall(r"\{ ([^{}]*) \}", m.group(6)):
            row = []
            for item in e.split(", "):
                im = re.match(r"(i\d+|double|float) (.+)$", item.strip())
                if not im:
                    ok = False
                    break
                ty, v = im.group(1), im.group(2)
                if ty in ("double", "float"):
                    row.append(("f64", _const_double(v)))
                elif ty == "i32":
                    row.append(("i32", int(v)))
                else:
                    ok = False
                    break
            if not ok:
                break
            vals.append(row)
        if not ok or len(vals) != n or len(vals[0]) != len(fields):
            continue
        out[name] = {"n": n, "elem_words": type_words(t, types),
                     "words": n * type_words(t, types),
                     "fields": fields, "values": vals}
    return out


def type_words(t, types: dict, depth: int = 0) -> int:
    """spad 字布局：标量 1 字（i64 两字），数组/结构体逐层相加。"""
    if depth > 16:
        raise RuntimeError("结构体嵌套过深，无法计算布局")
    if t[0] == "array":
        return t[1] * type_words(t[2], types, depth + 1)
    if t[0] == "struct":
        return sum(type_words(f, types, depth + 1) for f in t[1])
    name = t[1]
    if name in types:
        return type_words(types[name], types, depth + 1)
    return 2 if name == "i64" else 1


def _deref_type(t, types: dict):
    """把命名类型引用解析成实际类型（结构体可以按值嵌套）。"""
    while t[0] == "scalar" and t[1] in types:
        t = types[t[1]]
    return t


_BYTES = {"i8": 1, "i16": 2, "i32": 4, "i64": 8, "float": 4, "double": 8}


def type_bytes(t, types: dict, depth: int = 0) -> int:
    """LLVM 结构体布局的字节大小（用于主机侧字段搬运）。"""
    if depth > 16:
        raise RuntimeError("结构体嵌套过深，无法计算字节布局")
    t = _deref_type(t, types)
    if t[0] == "array":
        return t[1] * type_bytes(t[2], types, depth + 1)
    if t[0] == "struct":
        off, align = 0, 1
        for f in t[1]:
            a = type_align(f, types, depth + 1)
            off = (off + a - 1) // a * a
            off += type_bytes(f, types, depth + 1)
            align = max(align, a)
        return (off + align - 1) // align * align
    if t[1] not in _BYTES:
        raise RuntimeError("主机搬运不认识的字段类型 %s" % t[1])
    return _BYTES[t[1]]


def type_align(t, types: dict, depth: int = 0) -> int:
    t = _deref_type(t, types)
    if t[0] == "struct":
        return max([type_align(f, types, depth + 1) for f in t[1]] + [1])
    if t[0] == "array":
        return type_align(t[2], types, depth + 1)
    return _BYTES.get(t[1], 4)


def struct_fields(t, types: dict, byte_off: int = 0, word_off: int = 0,
                  depth: int = 0, out: list | None = None) -> list:
    """结构体 → [(spad 字偏移, C 字节偏移, 'f64'|'i32')]，数组逐元素展开。"""
    if out is None:
        out = []
    if depth > 16:
        raise RuntimeError("结构体嵌套过深，无法展开字段")
    t = _deref_type(t, types)
    if t[0] == "struct":
        b, w = byte_off, word_off
        for f in t[1]:
            a = type_align(f, types, depth + 1)
            b = (b + a - 1) // a * a
            struct_fields(f, types, b, w, depth + 1, out)
            b += type_bytes(f, types, depth + 1)
            w += type_words(f, types, depth + 1)
    elif t[0] == "array":
        esz = type_bytes(t[2], types, depth + 1)
        ew = type_words(t[2], types, depth + 1)
        for i in range(t[1]):
            struct_fields(t[2], types, byte_off + i * esz, word_off + i * ew,
                          depth + 1, out)
    else:
        name = t[1]
        if name in ("double", "float"):
            out.append((word_off, byte_off, "f64"))
        elif name in ("i32", "i16", "i8"):
            out.append((word_off, byte_off, "i32"))
        elif name == "i64":
            out.append((word_off, byte_off, "i64"))     # 占两个字：低字在前
        else:
            raise RuntimeError("主机搬运不支持的字段类型 %s" % name)
    return out


def gep_words(t, idxs, types: dict, depth: int = 0) -> int:
    """GEP 的字段/数组索引 → 字偏移。"""
    off = 0
    for i in idxs:
        t = _deref_type(t, types)
        if t[0] == "struct":
            if i < 0 or i >= len(t[1]):
                raise RuntimeError("结构体字段下标越界：%d" % i)
            off += sum(type_words(f, types, depth + 1) for f in t[1][:i])
            t = t[1][i]
        elif t[0] == "array":
            off += i * type_words(t[2], types, depth + 1)
            t = t[2]
        else:
            raise RuntimeError("标量类型不能再取下标")
    return off
