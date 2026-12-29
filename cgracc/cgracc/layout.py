"""布局感知 kernel 变体生成（编译器优先 C2）。

从一个 tslice kernel 的 C 源码自动生成「布局变体」：把 im 分量从
bank0 的字 8..15 重定位到 bank1 的 SPAD 逻辑字 64..71（同 word 0..7），
使 AGU 的 64-bit（8B）成对搬运（spair/tburst：低字→bank0、高字→bank1 同字）
可以直接写进 SPAD，kernel 运算文本保持不变（仅索引重映射，逐位等价）。

支持两类索引写法（当前 wl_tslice.c 的两种写法都覆盖）：
- 字面量：``data[9]`` → ``data[65]``；
- 宏内带符号偏移：``data[8 + (k)]`` → ``data[64 + (k)]``（``k`` 为 0..7，
  变量 W 区 ``data[16 + (k)]`` / ``data[24 + (k)]`` 不在映射区间，保持不变）。

用法（生成物进仓库，勿手改；改了源 kernel 用本工具重生成）::

    python3 -m cgracc.layout --src wlbench_cgra/core/wl_tslice.c \
        --func wl_tslice_fft8_tw --name wl_tslice_fft8_tw_b1 \
        --out wlbench_cgra/core/wl_tslice_gen.inc
"""
from __future__ import annotations

import argparse
import re
from typing import List, Tuple

IM_LO, IM_HI = 8, 15       # bank0 中的 im 字区间
BANK1_SHIFT = 56           # 重定位到逻辑字 64..71（bank1 word 0..7）

_HEADER = """/* 生成物：cgracc.layout 从 `{src}` 的 `{func}` 自动生成布局变体
 * （im 字 {im_lo}..{im_hi} → SPAD 逻辑字 {dst_lo}..{dst_hi}，即 bank1 word 0..7）。
 * 勿手改；重生成：
 *   python3 -m cgracc.layout --src {src} --func {func} --name {name} --out <此文件>
 */
"""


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


def _remap_body(body: str, im_lo: int, im_hi: int, shift: int) -> str:
    """把 im 索引（字面量或 `base + (k)` 形式）重定位 +shift。"""
    def remap_idx(idx: int) -> int:
        return idx + shift if im_lo <= idx <= im_hi else idx

    # data[<base> + (k)] / data[(k)] 等带变量的表达式
    def repl_expr(m: re.Match) -> str:
        base = int(m.group(1))
        return f"data[{remap_idx(base)} + (k)]"

    out = re.sub(r"data\[\s*(\d+)\s*\+\s*\(k\)\s*\]", repl_expr, body)

    # 纯字面量：data[<idx>]
    def repl_lit(m: re.Match) -> str:
        idx = int(m.group(1))
        return f"data[{remap_idx(idx)}]"

    out = re.sub(r"data\[\s*(\d+)\s*\]", repl_lit, out)
    return out


def make_bank1_variant(src: str, func: str, new_name: str,
                       im_lo: int = IM_LO, im_hi: int = IM_HI,
                       shift: int = BANK1_SHIFT) -> str:
    """从 `src` 中的 `func` 生成 bank1 布局变体函数文本。"""
    s, e = _find_function(src, func)
    fn = src[s:e]
    head, _, rest = fn.partition("{")
    new_head = re.sub(r"\b" + re.escape(func) + r"\b", new_name, head, count=1)
    body = "{" + rest
    return new_head + _remap_body(body, im_lo, im_hi, shift)


def generate_file(src_path: str, func: str, name: str, out_path: str,
                  header_src: str | None = None) -> int:
    src = open(src_path, encoding="utf-8").read()
    variant = make_bank1_variant(src, func, name)
    hdr = _HEADER.format(src=header_src or src_path, func=func, name=name,
                         im_lo=IM_LO, im_hi=IM_HI,
                         dst_lo=IM_LO + BANK1_SHIFT, dst_hi=IM_HI + BANK1_SHIFT)
    text = hdr + variant + "\n"
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(variant.splitlines())


def main(argv: List[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--src", required=True)
    ap.add_argument("--func", required=True)
    ap.add_argument("--name", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--header-src", default=None,
                    help="写入生成物注释里的源路径（默认取 --src）")
    a = ap.parse_args(argv)
    n = generate_file(a.src, a.func, a.name, a.out, a.header_src)
    print(f"[cgracc.layout] {a.func} → {a.name} ({n} 行) → {a.out}")
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
