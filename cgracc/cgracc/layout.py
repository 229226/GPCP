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
    """解析 ``"0-7:+8,8-15:+64"`` → [(0,7,8),(8,15,64)]。区间互不重叠。"""
    ranges: List[Range] = []
    for part in spec.split(","):
        part = part.strip()
        if not part:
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


def _remap_body(body: str, ranges: List[Range]) -> str:
    """把 body 里的 data[...] 下标按区间表重定位。"""
    def repl_expr(m: re.Match) -> str:
        base = int(m.group(1))
        return f"data[{_remap_index(base, ranges)} + (k)]"

    out = re.sub(r"data\[\s*(\d+)\s*\+\s*\(k\)\s*\]", repl_expr, body)

    # for 循环写法：data[i] / data[<base> + i]（wl_tslice_cmul16x8）
    def repl_i_expr(m: re.Match) -> str:
        base = int(m.group(1))
        return f"data[{_remap_index(base, ranges)} + i]"

    out = re.sub(r"data\[\s*(\d+)\s*\+\s*i\s*\]", repl_i_expr, out)
    out = re.sub(r"data\[\s*i\s*\]",
                 lambda _m: f"data[{_remap_index(0, ranges)} + i]", out)

    def repl_lit(m: re.Match) -> str:
        idx = int(m.group(1))
        return f"data[{_remap_index(idx, ranges)}]"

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
    return ", ".join(f"{lo}..{hi} → {lo + d}..{hi + d}" for lo, hi, d in ranges)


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
