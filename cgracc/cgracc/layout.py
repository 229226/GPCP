"""布局感知 kernel 变体生成（编译器优先 C2/C3）。

从一个 tslice kernel 的 C 源码自动生成「布局变体」：按一张**区间重映射表**
把 `data[...]` 的 SPAD 逻辑字下标整体搬到新的布局位置，kernel 运算文本保持
不变（仅索引重映射，逐位等价）。

两种用法：
- 默认（C2）/ `--map im`：把 im 字 8..15 重定位到 bank1 逻辑字 64..71，
  用于 `wl_tslice_fft8_tw` → `wl_tslice_fft8_tw_b1`；
- C3 多区间：`--map "0-7:+8,8-15:+64,16-23:-16,24-31:+40"`，用于
  `wl_tslice_fft4x2` / `wl_tslice_cmul16x8` 的 stage1 全 spair 布局
  （re/im 分别落到 bank0/bank1，输入/输出/W 三区互不重叠）。

支持两类索引写法（当前 wl_tslice.c 的两种写法都覆盖）：
- 字面量：``data[9]`` → ``data[65]``；
- 宏内带符号偏移：``data[8 + (k)]`` → ``data[64 + (k)]``（``k`` 为 0..7）。

用法（生成物进仓库，勿手改；改了源 kernel 用本工具重生成）::

    python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c \
        --func wl_tslice_fft8_tw --name wl_tslice_fft8_tw_b1 \
        --out wlbench_cgra/core/wl_tslice_gen.inc
    python3 -m cgracc.layout ... --func wl_tslice_fft4x2 --name wl_tslice_fft4x2_b1 \
        --map "0-7:+8,8-15:+64,16-23:-16,24-31:+40" --append
"""
from __future__ import annotations

import argparse
import re
from typing import List, Tuple

# 默认映射（C2 fft8_tw）：im 字 8..15 → bank1 word 0..7（逻辑 64..71）
DEFAULT_MAP = "8-15:+56"

Range = Tuple[int, int, int]  # (lo, hi, delta)


def parse_map(spec: str) -> List[Range]:
    """解析布局映射表 → [(lo, hi, delta), ...]。

    两种条目可混用（逗号分隔）：
    - 区间增量：``lo-hi:delta``（``data[i]`` → ``data[i+delta]``）；
    - 逐点目标：``idx=target``（``data[idx]`` → ``data[target]``，内部表示为
      ``(idx, idx, target-idx)``；用于偶/奇交错等非均匀映射，如 Viterbi b1）。

    区间之间不得重叠；逐点条目与其它条目重叠不检查（由生成物验证）。
    """
    ranges: List[Range] = []
    for part in spec.split(","):
        part = part.strip()
        if not part:
            continue
        if "=" in part:
            idx, target = part.split("=")
            idx, target = int(idx), int(target)
            ranges.append((idx, idx, target - idx))
            continue
        rng, delta = part.split(":")
        lo, hi = rng.split("-")
        ranges.append((int(lo), int(hi), int(delta)))
    if not ranges:
        raise ValueError("empty layout map")
    return ranges


def _find_function(src: str, name: str) -> Tuple[int, int]:
    """返回函数定义 `[start, end)` 的字符区间（含函数头与配对花括号）。"""
    m = re.search(r"\bvoid\s+" + re.escape(name) + r"\s*\(\s*int32_t\s*\*\s*data\s*\)\s*\{", src)
    if not m:
        raise ValueError(f"function not found: void {name}(int32_t *data)")
    i = m.end() - 1
    depth = 0
    for j in range(i, len(src)):
        c = src[j]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return m.start(), j + 1
    raise ValueError(f"unbalanced braces in {name}")


def _remap_index(idx: int, ranges: List[Range]) -> int:
    for lo, hi, delta in ranges:
        if lo <= idx <= hi:
            return idx + delta
    return idx


def _loop_k_bound(body: str, default: int = 8, var: str = "k") -> int:
    """从 body 里推断循环变量 ``var`` 的上界（``for (var = 0; var < N; var++)``）。"""
    m = re.search(
        r"for\s*\(\s*" + re.escape(var) + r"\s*=\s*0\s*;\s*"
        + re.escape(var) + r"\s*<\s*(\d+)\s*;\s*"
        + re.escape(var) + r"\s*\+\+\s*\)", body)
    return int(m.group(1)) if m else default


def _affine_remap(A: int, B: int, K: int, ranges: List[Range]) -> Tuple[int, int] | None:
    """把 ``data[A*k + B]``（k=0..K-1）按映射表重定位，要求结果仍为仿射。

    返回 (A', B')；任一下标未被映射表覆盖 → 返回 None（保持原样，与旧版
    「未覆盖区间不改」行为一致）；覆盖但结果非仿射 → 抛 ValueError。
    """
    mapped = []
    for k in range(K):
        idx = A * k + B
        if not any(lo <= idx <= hi for lo, hi, _d in ranges):
            return None
        mapped.append(_remap_index(idx, ranges))
    p = mapped[1] - mapped[0]
    for k in range(2, K):
        if mapped[k] - mapped[k - 1] != p:
            raise ValueError(
                f"affine data[{A}*k+{B}] (K={K}) 重映射后非仿射：{mapped}")
    return p, mapped[0]


def _unroll_simple_loops(body: str, ranges: List[Range] | None = None) -> str:
    """把非仿射映射时的 ``for (v = 0; v < K; v++) { ... }`` 小循环展开（K 小）。

    H-06 布局（如 npm 落 bank0/bank1 配对 word 6/70/7/71）对 ``data[B + k]`` 不是
    仿射映射；展开后每个 ``data[...]`` 下标成为常量，可逐点重映射（不改语义）。
    """
    out = body
    pat = re.compile(
        r"for\s*\(\s*(\w+)\s*=\s*0\s*;\s*\1\s*<\s*(\d+)\s*;\s*\1\s*\+\+\s*\)\s*\{")
    for _ in range(8):
        m = pat.search(out)
        if not m:
            return out
        var, K = m.group(1), int(m.group(2))
        i = out.index("{", m.start())
        depth, j = 0, i
        while j < len(out):
            if out[j] == "{":
                depth += 1
            elif out[j] == "}":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        inner = out[i + 1:j]
        pieces = []
        for c in range(K):
            def repl_data(mm: re.Match) -> str:
                ex = mm.group(1)
                if not re.fullmatch(r"[0-9A-Za-z_+\-*() ]+", ex):
                    return mm.group(0)
                try:
                    v = eval(ex, {"__builtins__": {}}, {var: c})
                except Exception:
                    return mm.group(0)
                if not isinstance(v, int):
                    return mm.group(0)
                return f"data[{v}]"   # 原始常量下标；调用方统一做一次逐点重映射
            t = re.sub(r"data\[\s*([^\]]+?)\s*\]", repl_data, inner)
            t = re.sub(r"\b" + re.escape(var) + r"\b", str(c), t)
            # 每次展开包一层块作用域，避免局部变量重复定义（C 语义与循环内同）
            pieces.append("{\n" + t + "\n}")
        out = out[:m.start()] + "\n".join(pieces) + out[j + 1:]
    return out


def _remap_body(body: str, ranges: List[Range]) -> str:
    """把 body 里的 data[...] 下标按映射表重定位。

    支持三类下标：字面量 ``data[N]``、仿射 ``data[A*k + B]``（含 ``data[N+k]`` /
    ``data[N+(k)]``；K 取自 ``for (k = 0; k < N; k++)`` 循环边界）、循环变量
    ``data[i]`` / ``data[<base> + i]``。若仿射式的重映射结果非仿射（H-06 的
    npm 配对布局等），先把该 ``for`` 小循环展开成常量下标再逐点重映射。
    """
    K = _loop_k_bound(body)

    # 三类仿射下标一次扫完（单趟替换，避免替换结果被后续模式二次重映射）：
    #   data[A*k[+B]] / data[N+(k)] / data[N+k]
    _affine_pat = re.compile(
        r"data\[\s*(\d+)\s*\*\s*k\s*(?:\+\s*(\d+)\s*)?\]"
        r"|data\[\s*(\d+)\s*\+\s*\(k\)\s*\]"
        r"|data\[\s*(\d+)\s*\+\s*k\s*\]")

    def repl_affine(m: re.Match) -> str:
        if m.group(1) is not None:
            A, B = int(m.group(1)), int(m.group(2) or 0)
        elif m.group(3) is not None:
            A, B = 1, int(m.group(3))
        else:
            A, B = 1, int(m.group(4))
        r = _affine_remap(A, B, K, ranges)
        if r is None:
            return m.group(0)          # 未覆盖：保持原样
        p, q = r
        if p == 1:
            return f"data[{q} + (k)]"
        return f"data[{q} + ({p} * k)]"

    def repl_lit(m: re.Match) -> str:
        idx = int(m.group(1))
        return f"data[{_remap_index(idx, ranges)}]"

    try:
        out = _affine_pat.sub(repl_affine, body)
    except ValueError:
        # 非仿射：展开 for 小循环 → 下标变常量 → 逐点重映射（H-06）
        out = _unroll_simple_loops(body, ranges)
        out = re.sub(r"data\[\s*(\d+)\s*\]", repl_lit, out)
        return out

    # for (i = 0; i < K; i++) 写法：data[i] / data[<base> + i]
    # （wl_tslice_cmul16x8）：映射仍须仿射（p=1 输出 data[q+i]）；非仿射则展开。
    Ki = _loop_k_bound(body, default=8, var="i")

    def _i_affine(base: int):
        mapped = [_remap_index(base + t, ranges) for t in range(Ki)]
        covered = any(any(lo <= base + t <= hi for lo, hi, _d in ranges)
                      for t in range(Ki))
        if not covered:
            return None
        p_ = mapped[1] - mapped[0] if Ki > 1 else 1
        if any(mapped[t] - mapped[t - 1] != p_ for t in range(2, Ki)):
            return "unroll"
        return p_, mapped[0]

    i_bases = [int(m.group(1)) for m in re.finditer(
        r"data\[\s*(\d+)\s*\+\s*i\s*\]", out)]
    i_bases += [0] * len(re.findall(r"data\[\s*i\s*\]", out))
    if any(_i_affine(b) == "unroll" for b in i_bases):
        out2 = _unroll_simple_loops(body, ranges)
        out2 = re.sub(r"data\[\s*(\d+)\s*\]", repl_lit, out2)
        return out2

    def repl_i_expr(m: re.Match) -> str:
        base = int(m.group(1))
        r = _i_affine(base)
        if r is None:
            return m.group(0)
        p_, q_ = r
        if p_ == 1:
            return f"data[{q_} + i]"
        return f"data[{q_} + ({p_} * i)]"

    out = re.sub(r"data\[\s*(\d+)\s*\+\s*i\s*\]", repl_i_expr, out)

    def repl_i0(_m: re.Match) -> str:
        r = _i_affine(0)
        if r is None:
            return "data[i]"
        p_, q_ = r
        return f"data[{q_} + i]" if p_ == 1 else f"data[{q_} + ({p_} * i)]"

    out = re.sub(r"data\[\s*i\s*\]", repl_i0, out)

    out = re.sub(r"data\[\s*(\d+)\s*\]", repl_lit, out)
    return out


def make_variant(src: str, func: str, new_name: str, ranges: List[Range]) -> str:
    """从 `src` 中的 `func` 生成按区间表重定位的布局变体函数文本。"""
    s, e = _find_function(src, func)
    fn = src[s:e]
    head, _, rest = fn.partition("{")
    new_head = re.sub(r"\b" + re.escape(func) + r"\b", new_name, head, count=1)
    body = "{" + rest
    return new_head + _remap_body(body, ranges)


def make_bank1_variant(src: str, func: str, new_name: str,
                       im_lo: int = 8, im_hi: int = 15,
                       shift: int = 56) -> str:
    """兼容旧接口：单区间 im 重定位（C2 fft8_tw_b1）。"""
    return make_variant(src, func, new_name, [(im_lo, im_hi, shift)])


def _map_desc(ranges: List[Range]) -> str:
    def one(lo: int, hi: int, d: int) -> str:
        if lo == hi:
            return f"{lo} → {lo + d}"
        return f"{lo}..{hi} → {lo + d}..{hi + d}"
    return ", ".join(one(lo, hi, d) for lo, hi, d in ranges)


def generate_file(src_path: str, func: str, name: str, out_path: str,
                  header_src: str | None = None,
                  map_spec: str = DEFAULT_MAP, append: bool = False) -> int:
    src = open(src_path, encoding="utf-8").read()
    ranges = parse_map(map_spec)
    variant = make_variant(src, func, name, ranges)
    hdr = (f"/* 生成物：cgracc.layout 从 `{header_src or src_path}` 的 `{func}` 自动生成"
           f"布局变体（{_map_desc(ranges)}）。\n * 勿手改；重生成：\n"
           f" *   python3 -m cgracc.layout --src {header_src or src_path} --func {func}"
           f" --name {name} --map \"{map_spec}\" --out <此文件>\n */\n")
    mode = "a" if append else "w"
    with open(out_path, mode, encoding="utf-8", newline="\n") as f:
        f.write(hdr + variant + "\n")
    return len(variant.splitlines())


def main(argv: List[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--src", required=True)
    ap.add_argument("--func", required=True)
    ap.add_argument("--name", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--header-src", default=None,
                    help="写入生成物注释里的源路径（默认取 --src）")
    ap.add_argument("--map", dest="map_spec", default=DEFAULT_MAP,
                    help='区间映射，如 "8-15:+56" 或 "0-7:+8,8-15:+64,16-23:-16,24-31:+40"')
    ap.add_argument("--append", action="store_true", help="追加到输出文件（不覆盖）")
    a = ap.parse_args(argv)
    n = generate_file(a.src, a.func, a.name, a.out, a.header_src,
                      a.map_spec, a.append)
    print(f"[cgracc.layout] {a.func} → {a.name} ({n} 行) → {a.out}")
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
