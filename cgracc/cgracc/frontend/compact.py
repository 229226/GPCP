"""私有 SPAD 的地址压缩（replicate 编址语义配套）。

前端把常量/输入/输出分配到固定的区基址（const=0、in=256、out=512），所以
地址看起来很散——CRC 这类小内核可能只用到 6 个字，却出现 156 这样的地址。
私有 per-tile SPAD 每 tile 只有 words_per_tile 字，且 replicate 语义要求整幅
数据在每 tile 都有副本，这些稀疏地址就装不下了。

本模块把 kernel 用到的所有 spad 地址重排成 [0, N)，N = 不同地址个数。重排是
双射，语义不变；主机桩按新地址生成，与硬件一致。
"""
from __future__ import annotations

from dataclasses import replace


def _get(n, key, default=None):
    """lang.nodes 里既可能是 Node 数据类，也可能是 dict（不同前端路径）。"""
    return n.get(key, default) if isinstance(n, dict) else getattr(n, key, default)


def _set_imm(n, imm):
    if isinstance(n, dict):
        n = dict(n)
        n["imm"] = imm
        return n
    return replace(n, imm=imm)


def _spad_addrs(lang) -> set[int]:
    """kernel 用到的所有 spad 字地址。"""
    addrs: set[int] = set()
    for n in lang.nodes:
        if _get(n, "op") in ("ld", "st") and _get(n, "imm") is not None:
            addrs.add(int(_get(n, "imm")))
    addrs |= {int(a) for a in lang.consts}
    addrs |= {int(a) for a in lang.inputs.values()}
    addrs |= {int(a) for a in lang.outputs.values()}
    addrs |= {int(a) for a in lang.scalars.values()}
    addrs |= {int(a) for a in lang.scales}
    if getattr(lang, "ret_addr", None) is not None:
        addrs.add(int(lang.ret_addr))
    if getattr(lang, "scratch", None):
        addrs |= set(range(int(lang.scratch[0]), int(lang.scratch[1])))
    return addrs


def compact_spad(lang, space) -> int:
    """把 lang 里的 spad 地址密集重排；返回压缩后的字数。

    已经装得下（max < words_per_tile）时原样返回，不改任何字段。
    """
    wpt = int(space.words_per_tile)
    addrs = _spad_addrs(lang)
    if not addrs:
        return 0
    if max(addrs) < wpt:
        return len(addrs)

    if getattr(lang, "struct_params", None) or getattr(lang, "struct_fields", None):
        raise RuntimeError("结构体参数的 spad 布局尚不支持地址压缩")

    order = sorted(addrs)
    if len(order) > wpt:
        raise RuntimeError(
            f"spad 实际占用 {len(order)} 字，超过每 tile 的 {wpt} 字")
    m = {a: i for i, a in enumerate(order)}

    lang.nodes = [_set_imm(n, m[int(_get(n, "imm"))])
                  if (_get(n, "op") in ("ld", "st") and _get(n, "imm") is not None)
                  else n for n in lang.nodes]
    lang.consts = {m[int(a)]: v for a, v in lang.consts.items()}
    lang.inputs = {k: m[int(v)] for k, v in lang.inputs.items()}
    lang.outputs = {k: m[int(v)] for k, v in lang.outputs.items()}
    lang.scalars = {k: m[int(v)] for k, v in lang.scalars.items()}
    lang.scales = {m[int(a)]: v for a, v in lang.scales.items()}
    if getattr(lang, "ret_addr", None) is not None:
        lang.ret_addr = m[int(lang.ret_addr)]
    if getattr(lang, "scratch", None):
        lo, hi = int(lang.scratch[0]), int(lang.scratch[1])
        lang.scratch = (m[lo], m[hi - 1] + 1)
    return len(order)