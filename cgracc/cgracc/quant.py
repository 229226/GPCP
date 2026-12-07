"""M6：按地址的 Q 格式定标辅助（从 cli.py 机械搬出）。

测试向量的输入区间统计、spad 填充/读回、语义节点实值 profile——
`_lower_with_cases` 的三遍定标（区间 → profile → 收紧）依赖这里。
"""
from __future__ import annotations


def _quant(v: float, qq: int) -> int:
    return int(round(v * (1 << qq)))


def _dequant(x: int, qq: int) -> float:
    return x / float(1 << qq)


def _qof(lang, addr: int, default: int = 15) -> int:
    return lang.scales.get(addr, default)


def _iter_case_inputs(case):
    """案例 → [(指针参数序号, 展平后的输入数组)]；兼容 mmse 的 h/y 复数格式。"""
    if "args" in case:
        return list(enumerate(case["args"]))
    return [(0, [x for p in case["h"] for x in p]),
            (1, [x for p in case["y"] for x in p])]


def _case_ranges(data, lang) -> dict:
    """用测试向量统计每个输入元素/标量的实值区间（profile 引导的自动定标）。"""
    keys = list(lang.inputs)
    scal_keys = list(lang.scalars)
    seen: dict[str, dict[int, tuple[float, float]]] = {}
    sseen: dict[str, tuple[float, float]] = {}
    smin = smax = None
    for case in data["cases"]:
        for ai, arr in _iter_case_inputs(case):
            if ai >= len(keys):
                continue
            dd = seen.setdefault(keys[ai], {})
            for i, v in enumerate(arr):
                lo, hi = dd.get(i, (v, v))
                dd[i] = (min(lo, v), max(hi, v))
        for si, v in enumerate(case.get("scalars", [])):     # 运行期标量（如动态下标）
            if si < len(scal_keys):
                lo, hi = sseen.get(scal_keys[si], (v, v))
                sseen[scal_keys[si]] = (min(lo, v), max(hi, v))
        s = data.get("sigma2")
        if s is not None:
            smin = s if smin is None else min(smin, s)
            smax = s if smax is None else max(smax, s)
    out = {k: [dd[i] for i in sorted(dd)] for k, dd in seen.items()}
    out.update(sseen)
    if smin is not None and lang.scalars and not sseen:
        out[scal_keys[0]] = (smin, smax)
    return out


def _fill_case(lang, keys, saddr, data, case, spad) -> list[complex]:
    """按用例往 spad 填输入（各自 Q），返回期望输出（复数）。"""
    def fill_scalars(default):
        if case.get("scalars") is not None:
            for addr, v in zip(lang.scalars.values(), case["scalars"]):
                spad[addr] = _quant(v, _qof(lang, addr))
        elif saddr >= 0:
            spad[saddr] = _quant(default, _qof(lang, saddr))

    if "args" in case:
        for ai, arr in enumerate(case["args"]):
            base = lang.inputs[keys[ai]]
            for i, v in enumerate(arr):
                a = base + i
                spad[a] = _quant(v, _qof(lang, a))
        fill_scalars(data.get("sigma2", 0.0))
        return [complex(v, 0.0) for v in case["expected"]]
    for ai, src in ((0, "h"), (1, "y")):
        flat = [x for pair in case[src] for x in pair]
        base = lang.inputs[keys[ai]]
        for i, v in enumerate(flat):
            a = base + i
            spad[a] = _quant(v, _qof(lang, a))
    fill_scalars(data.get("sigma2", 0.1))
    return [complex(v[0], v[1]) for v in case["expected"]]


def _read_case_out(lang, keys, case, spad) -> list[complex]:
    """从 spad 读出结果，按每个地址自己的 Q 还原。

    纯标量内核（无数组参数）走 ret_addr：返回值是 Q0 整数字（位模式），
    直接按整数读回，不做 Q 还原。"""
    if not lang.outputs:
        if lang.ret_addr is None:
            return []
        return [complex(spad[lang.ret_addr], 0.0)]
    base = lang.outputs[keys[0]]
    if "args" in case:
        return [complex(_dequant(spad[base + i], _qof(lang, base + i)), 0.0)
                for i in range(len(case["expected"]))]
    return [complex(_dequant(spad[base], _qof(lang, base)),
                    _dequant(spad[base + 1], _qof(lang, base + 1))),
            complex(_dequant(spad[base + 2], _qof(lang, base + 2)),
                    _dequant(spad[base + 3], _qof(lang, base + 3)))]


def _profile_sites(lang, data, limit) -> dict:
    """跑一遍测试向量，统计每个语义节点的实值区间（M6 第二遍定标用）。"""
    from .frontend.execute import execute
    keys = list(lang.inputs)
    saddr = list(lang.scalars.values())[0] if lang.scalars else -1
    span: dict[int, tuple[float, float]] = {}
    for case in data["cases"][:limit]:
        spad = {a: _quant(v, _qof(lang, a)) for a, v in lang.consts.items()}
        _fill_case(lang, keys, saddr, data, case, spad)
        trace: dict[str, int] = {}
        execute(lang.nodes, spad, trace)
        for nid, site in lang.node_site.items():
            x = trace.get(nid)
            if x is None:
                continue
            val = _dequant(x, lang.node_q[nid])
            if site in span:
                lo, hi = span[site]
                span[site] = (min(lo, val), max(hi, val))
            else:
                span[site] = (val, val)
    # 留 2% 余量，避免第二轮舍入把观测区间顶出去
    return {site: (lo - 0.02 * max(abs(lo), abs(hi)) - 1e-9,
                   hi + 0.02 * max(abs(lo), abs(hi)) + 1e-9)
            for site, (lo, hi) in span.items()}
