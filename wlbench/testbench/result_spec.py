"""结果字容差逻辑与还原规则（薄封装）。

下标、字段名、单位、类别、布局常量全部来自生成物 ``contract.gen.py``；
本文件只保留容差档位与 named_values() / tolerance() 的实现。
"""
from __future__ import annotations

import importlib.util
import os
from typing import Dict, List, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
_GEN_PATH = os.path.join(HERE, "contract.gen.py")
_spec = importlib.util.spec_from_file_location("contract_gen", _GEN_PATH)
if _spec is None or _spec.loader is None:
    raise RuntimeError("cannot load generated contract: %s" % _GEN_PATH)
C = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(C)

RESULT_WORDS: int = C.RESULT_WORDS
UE_BASE: int = C.UE_OFF
UE_STRIDE: int = C.UE_STRIDE

HEADER: Dict[int, Tuple[str, str]] = {
    item["index"]: (item["name"], item["cat"]) for item in C.HEADER_FIELDS
}

BITS: List[Tuple[int, str, str]] = [
    (lo, name, C.CAT_OF.get(name, "bits")) for name, lo, _hi in C.BITS_FIELDS
]

SCALARS: List[Tuple[int, str, str]] = []
for _item in C.FIELDS:
    if _item["name"].endswith("_lo") or _item["name"].endswith("_hi"):
        continue
    SCALARS.append((_item["index"], _item["name"], _item["cat"]))

UE_FIELDS: List[Tuple[int, str, str, int]] = []
for _off, _name, _cat, _unit, _sign in C.UE_FIELDS:
    _width = 64 if _name.endswith("_lo") or _name.endswith("_hi") else 32
    UE_FIELDS.append((_off, _name, _cat, _width))

INDEX_NAMES: Dict[int, str] = dict(C.INDEX_NAMES)
for _ue in range(C.MAX_UE):
    for _off, _name, _cat, _width in UE_FIELDS:
        _idx = UE_BASE + _ue * UE_STRIDE + _off
        INDEX_NAMES[_idx] = "ue%d_%s" % (_ue, _name)

# 工作量计数类字段：只作 Spec-P 归一化输入，Spec-F 不做数值判定。
NON_CONFORMANCE_CATS = frozenset({"perf_work"})

# 容差档位：每类字段给 (相对比例, 绝对下限)。
PROFILES = {
    "tight": {
        "count": (0.002, 0.0), "bits": (0.002, 0.0),
        "ppm": (0.0, 200.0), "ppm_signed": (0.0, 400.0),
        "mslot": (0.005, 0.0), "mdb": (0.0, 100.0), "milli": (0.0, 5.0),
        "ue_bits": (0.005, 0.0), "ue_count": (0.005, 0.0),
        "ue_queue": (0.01, 0.0), "ue_mdb": (0.0, 200.0),
    },
    "default": {
        "count": (0.01, 2.0), "bits": (0.01, 32.0),
        "ppm": (0.0, 2000.0), "ppm_signed": (0.0, 3000.0),
        "mslot": (0.02, 1.0), "mdb": (0.0, 500.0), "milli": (0.0, 20.0),
        "ue_bits": (0.02, 32.0), "ue_count": (0.02, 2.0),
        "ue_queue": (0.05, 32.0), "ue_mdb": (0.0, 1000.0),
    },
    "loose": {
        "count": (0.03, 8.0), "bits": (0.03, 64.0),
        "ppm": (0.0, 10000.0), "ppm_signed": (0.0, 15000.0),
        "mslot": (0.05, 2.0), "mdb": (0.0, 2000.0), "milli": (0.0, 100.0),
        "ue_bits": (0.05, 64.0), "ue_count": (0.05, 8.0),
        "ue_queue": (0.10, 128.0), "ue_mdb": (0.0, 3000.0),
    },
}

_SIGNED_CATS = {"ppm_signed", "mdb", "ue_mdb"}


def _u32(value: int) -> int:
    return int(value) & 0xFFFFFFFF


def _s32(value: int) -> int:
    value = _u32(value)
    return value - 0x100000000 if value & 0x80000000 else value


def named_values(words: Dict[int, int]) -> Dict[str, int]:
    """把 index->value 字数组展开为 name->value（含 64 位与有符号还原）。"""
    out: Dict[str, int] = {}
    for idx, (name, _cat) in HEADER.items():
        if idx in words:
            out[name] = _u32(words[idx])
    for idx, name, cat in SCALARS:
        if idx not in words:
            continue
        value = _u32(words[idx])
        out[name] = _s32(value) if cat in _SIGNED_CATS else value
    for lo, name, _cat in BITS:
        if lo in words and lo + 1 in words:
            out[name] = _u32(words[lo]) | (_u32(words[lo + 1]) << 32)
    for ue in range(C.MAX_UE):
        base = UE_BASE + ue * UE_STRIDE
        for off, name, cat, width in UE_FIELDS:
            idx = base + off
            if width == 64:
                if idx in words and idx + 1 in words:
                    out["ue%d_%s" % (ue, name)] = (
                        _u32(words[idx]) | (_u32(words[idx + 1]) << 32))
            elif idx in words:
                value = _u32(words[idx])
                out["ue%d_%s" % (ue, name)] = (
                    _s32(value) if cat in _SIGNED_CATS else value)
    return out


def tolerance(cat: str, golden: float, scale: float = 1.0,
              profile: str = "default") -> float:
    """返回字段允许的绝对误差；exact 返回 0。"""
    if cat == "exact":
        return 0.0
    table = PROFILES.get(profile) or PROFILES["default"]
    rel, floor = table.get(cat, (0.0, 0.0))
    return max(floor, abs(golden) * rel) * scale
