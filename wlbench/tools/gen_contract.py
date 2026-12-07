#!/usr/bin/env python3
"""从 C 头文件生成 Python 结果字契约与 Markdown 契约表。

唯一权威：include/wlbench.h 与 include/wl_heavy.h 中的 enum、#define 常量
以及行尾的 ``@unit / @cat / @sign`` 元数据注释。

用法::

    python3 tools/gen_contract.py            # 写生成物
    python3 tools/gen_contract.py --check    # 重新生成并逐字节比对（CI 门禁）

生成物 ``testbench/contract.gen.py`` 与 ``docs/result-contract.md`` 禁止手改。
"""
from __future__ import annotations

import argparse
import difflib
import os
import re
import sys
from typing import Dict, List, Optional, Tuple

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WB_HEADER = os.path.join(ROOT, "include", "wlbench.h")
HV_HEADER = os.path.join(ROOT, "include", "wl_heavy.h")
# 容量常量（PRB/FFT/CB/LDPC 尺寸）单一来源，供 Python 侧断言使用，
# 避免在 testbench/eval 里硬编码 273 / 3276 / 4096 / 15760 等数字。
LDPC_HEADER = os.path.join(ROOT, "include", "wl_ldpc.h")
PHY_HEADER = os.path.join(ROOT, "include", "wl_phy.h")
PY_OUT = os.path.join(ROOT, "testbench", "contract.gen.py")
MD_OUT = os.path.join(ROOT, "docs", "result-contract.md")

IDENT = r"[A-Za-z_][A-Za-z0-9_]*"
DEFINE_RE = re.compile(r"^\s*#define\s+(%s)\s+(.+?)\s*$" % IDENT, re.M)
ENUM_RE = re.compile(r"\benum\s*\{(.*?)\}\s*;", re.S)
ENTRY_RE = re.compile(
    r"^\s*(%s)\s*(?:=\s*([^/]+?))?\s*(?:/\*\s*(.*?)\s*\*/)?\s*$" % IDENT, re.S)
META_RE = re.compile(r"@(unit|cat|sign)\s*:\s*([A-Za-z0-9_]+)")

# 恢复规则表：单位后缀 -> 人类可读的还原方式。
RESTORE = {
    "count": "整数计数",
    "raw": "原始 32 位字",
    "bits": "lo | (hi << 32)",
    "ppm": "value / 1e6",
    "ppm_signed": "(int32_t)value / 1e6",
    "mdb": "(int32_t)value / 1000",
    "milli": "value / 1000",
    "mslot": "value / 1000",
    "ue_bits": "lo | (hi << 32)",
    "ue_queue": "整数计数",
    "ue_count": "整数计数",
    "ue_mdb": "(int32_t)value / 1000",
    "perf_work": "工作量计数（Spec-F 不判定，Spec-P 归一化输入）",
}

UNIT_OF_CAT = {
    "ppm_signed": "ppm",
    "mdb": "dB",
    "milli": "ratio",
    "mslot": "ms",
    "ue_mdb": "dB",
}


def _eval_expr(expr: str, scope: Dict[str, int]) -> int:
    """在受限命名空间内求值 C 整型常量表达式。"""
    if not expr:
        raise ValueError("empty constant expression")
    text = expr.strip().rstrip(",")
    text = re.sub(r"\b(?:[uUlL]+)\b", "", text)
    text = re.sub(r"(0[xX][0-9a-fA-F]+|[0-9]+)[uUlL]+\b", r"\1", text)
    text = text.replace("<<", " << ").replace(">>", " >> ")
    return int(eval(text, {"__builtins__": {}}, scope))  # noqa: S307 - 本地受控输入


def _metadata(comment: str) -> Tuple[str, str, str]:
    found = dict(META_RE.findall(comment or ""))
    return found.get("unit", "raw"), found.get("cat", "exact"), found.get("sign", "u")


class Layout:
    """从头文件解析出的布局数据。"""

    def __init__(self) -> None:
        self.constants: Dict[str, int] = {}
        self.fields: List[dict] = []
        self.ue_fields: List[dict] = []
        self.heavy_fields: List[dict] = []

    def const(self, name: str) -> int:
        if name not in self.constants:
            raise KeyError("missing constant %s" % name)
        return self.constants[name]


def _parse_constants(text: str, scope: Dict[str, int]) -> List[Tuple[str, str]]:
    """解析可求值的 #define，返回仍无法求值的项供下一阶段重试。"""
    text = text.replace("\\\n", " ")
    pending: List[Tuple[str, str]] = []
    for name, expr in DEFINE_RE.findall(text):
        if name.endswith("_H") or "_H_" in name:
            continue
        expr = re.sub(r"/\*.*?\*/", "", expr, flags=re.S).strip()
        pending.append((name, expr))
    while pending:
        progress = False
        rest: List[Tuple[str, str]] = []
        for name, expr in pending:
            try:
                scope[name] = _eval_expr(expr, scope)
                progress = True
            except (NameError, ValueError, ZeroDivisionError):
                rest.append((name, expr))
        if not progress:
            return rest
        pending = rest
    return []


def _parse_enums(text: str, scope: Dict[str, int], after_block=None) -> List[List[dict]]:
    blocks: List[List[dict]] = []
    for body in ENUM_RE.findall(text):
        entries: List[dict] = []
        next_value = 0
        for raw in body.split(","):
            stripped = raw.strip()
            if not stripped:
                continue
            leading = ""
            while stripped.startswith("/*"):
                end = stripped.find("*/")
                if end < 0:
                    break
                leading += stripped[:end + 2]
                stripped = stripped[end + 2:].strip()
            # C 侧元数据注释写在条目之后，因此本块开头的注释属于上一个条目。
            if leading and entries:
                lu, lc, ls = _metadata(leading)
                entries[-1].update({"unit": lu, "cat": lc, "sign": ls})
            match = ENTRY_RE.match(stripped)
            if not match:
                continue
            name, expr, comment = match.groups()
            meta = comment or ""
            if expr:
                value = _eval_expr(expr, scope)
            else:
                value = next_value
            next_value = value + 1
            scope[name] = value
            unit, cat, sign = _metadata(meta)
            entries.append({"name": name, "index": value,
                            "unit": unit, "cat": cat, "sign": sign})
        blocks.append(entries)
        if after_block is not None:
            after_block()
    return blocks


def _load_capacity(scope: Dict[str, int]) -> None:
    """解析 wl_ldpc.h + wl_phy.h 的容量常量到同一命名空间（按依赖顺序）。"""
    for path in (LDPC_HEADER, PHY_HEADER):
        with open(path, encoding="utf-8") as handle:
            text = handle.read()
        pending = _parse_constants(text, scope)
        if pending:
            pending = _parse_constants(
                "\n".join("#define %s %s" % item for item in pending), scope)
        if pending:
            raise ValueError("cannot resolve capacity constants in %s: %r"
                             % (os.path.basename(path),
                                [n for n, _ in pending]))


def parse() -> Layout:
    """解析头文件并返回布局。"""
    with open(WB_HEADER, encoding="utf-8") as handle:
        wb_text = handle.read()
    with open(HV_HEADER, encoding="utf-8") as handle:
        hv_text = handle.read()

    layout = Layout()
    _load_capacity(layout.constants)
    wb_scope: Dict[str, int] = dict(layout.constants)
    pending_wb = _parse_constants(wb_text, wb_scope)

    def resolve_wb() -> None:
        nonlocal pending_wb
        if pending_wb:
            pending_wb = _parse_constants(
                "\n".join("#define %s %s" % item for item in pending_wb), wb_scope)

    blocks = _parse_enums(wb_text, wb_scope, after_block=resolve_wb)
    if len(blocks) < 3:
        raise ValueError("expected at least three enums in wlbench.h")
    resolve_wb()
    if pending_wb:
        raise ValueError("cannot resolve constants: %r" % [n for n, _ in pending_wb])
    head_kpi, ue_block, phy_block = blocks[0], blocks[1], blocks[2]
    if len(blocks) < 7:
        raise ValueError("expected seven enums (head+kpi, ue, phy, class, cc, cell, layer)")
    class_block, cc_block, cell_block, layer_block = (blocks[3], blocks[4],
                                                      blocks[5], blocks[6])

    hv_scope: Dict[str, int] = {}
    pending_hv = _parse_constants(hv_text, hv_scope)
    heavy_block = _parse_enums(hv_text, hv_scope)[0]
    if pending_hv:
        pending_hv = _parse_constants("\n".join("#define %s %s" % item
                                                for item in pending_hv), hv_scope)
    if pending_hv:
        raise ValueError("cannot resolve heavy constants: %r"
                         % [n for n, _ in pending_hv])

    layout.constants.update(wb_scope)
    for key, value in hv_scope.items():
        layout.constants[key if key.startswith("WL_HEAVY_") else "WL_HEAVY_" + key] = value
    head_words = wb_scope["WL_R_HEAD_WORDS"]
    kpi_end = wb_scope["WL_R_KPI_END"]
    ue_stride = wb_scope["WL_UE_STRIDE"]
    max_ue = wb_scope["WL_MAX_UE"]
    ue_end = wb_scope["WL_UE_END"]
    phy_off = head_words + (kpi_end - head_words) + max_ue * ue_stride
    phy_end = wb_scope["WL_R_PHY_END"]

    def short_name(name: str) -> str:
        for prefix in ("WL_R_", "WL_UE_", "WL_H_"):
            if name.startswith(prefix):
                return name[len(prefix):].lower()
        return name.lower()

    for entry in head_kpi:
        idx = entry["index"]
        name = short_name(entry["name"])
        if entry["name"] == "WL_R_KPI_END":
            layout.constants["WL_R_KPI_END"] = idx
            continue
        section = "head" if idx < head_words else "kpi"
        layout.fields.append({"name": name, "index": idx, "section": section,
                              "unit": entry["unit"], "cat": entry["cat"],
                              "sign": entry["sign"]})

    for entry in ue_block:
        if entry["name"] == "WL_UE_END":
            layout.constants["WL_UE_END"] = entry["index"]
            continue
        layout.ue_fields.append({"name": short_name(entry["name"]),
                                 "offset": entry["index"],
                                 "unit": entry["unit"], "cat": entry["cat"],
                                 "sign": entry["sign"]})

    for entry in phy_block:
        if entry["name"] == "WL_R_PHY_END":
            layout.constants["WL_R_PHY_END"] = entry["index"]
            continue
        layout.fields.append({"name": short_name(entry["name"]),
                              "index": entry["index"], "section": "phy",
                              "unit": entry["unit"], "cat": entry["cat"],
                              "sign": entry["sign"]})

    for entry in heavy_block:
        if entry["name"] == "WL_H_END":
            layout.constants["WL_H_END"] = entry["index"]
            continue
        layout.heavy_fields.append({"name": short_name(entry["name"]),
                                    "index": entry["index"],
                                    "unit": entry["unit"], "cat": entry["cat"],
                                    "sign": entry["sign"]})

    # v5：CLASS/CC/CELL/LAYER 四个追加段（段内枚举从 0 开始，转成绝对下标）。
    def add_section(block: List[dict], sect: str, end_name: str,
                    off_key: str) -> None:
        off = wb_scope[off_key]
        for entry in block:
            if entry["name"] == end_name:
                layout.constants[end_name] = entry["index"]
                continue
            layout.fields.append({"name": short_name(entry["name"]),
                                  "index": off + entry["index"], "section": sect,
                                  "unit": entry["unit"], "cat": entry["cat"],
                                  "sign": entry["sign"]})

    add_section(class_block, "class", "WL_R_CLASS_END", "WL_R_CLASS_OFFSET")
    add_section(cc_block, "cc", "WL_R_CC_END", "WL_R_CC_OFFSET")
    add_section(cell_block, "cell", "WL_R_CELL_END", "WL_R_CELL_OFFSET")
    add_section(layer_block, "layer", "WL_R_LAYER_END", "WL_R_LAYER_OFFSET")

    derived = {
        "WL_R_KPI_WORDS": kpi_end - head_words,
        "WL_R_UE_WORDS": max_ue * ue_stride,
        "WL_R_UE_OFF": head_words + (kpi_end - head_words),
        "WL_R_PHY_WORDS": phy_end - phy_off,
        "WL_R_CLASS_OFF": wb_scope["WL_R_CLASS_OFFSET"],
        "WL_R_CLASS_WORDS": wb_scope["WL_R_CLASS_WORDS_COUNT"],
        "WL_R_CC_OFF": wb_scope["WL_R_CC_OFFSET"],
        "WL_R_CC_WORDS": wb_scope["WL_R_CC_WORDS_COUNT"],
        "WL_R_CELL_OFF": wb_scope["WL_R_CELL_OFFSET"],
        "WL_R_CELL_WORDS": wb_scope["WL_R_CELL_WORDS_COUNT"],
        "WL_R_LAYER_OFF": wb_scope["WL_R_LAYER_OFFSET"],
        "WL_R_LAYER_WORDS": wb_scope["WL_R_LAYER_WORDS_COUNT"],
        "WL_R_FIELD_COUNT": wb_scope["WL_RESULT_WORDS"] - head_words,
        "WL_RESULT_WORDS": wb_scope["WL_RESULT_WORDS"],
        "WL_R_SECTION_COUNT": wb_scope["WL_R_SECTIONS"],
        "WL_HEAVY_FIELD_COUNT": layout.constants["WL_H_END"],
        "WL_HEAVY_RESULT_WORDS": layout.constants["WL_HEAVY_RESULT_WORDS"],
        "WL_HEAVY_MAGIC": layout.constants["WL_HEAVY_MAGIC"],
        "WL_HEAVY_VERSION": layout.constants["WL_HEAVY_VERSION"],
        "WL_RESULT_MAGIC": wb_scope["WL_RESULT_MAGIC"],
        "WL_RESULT_VERSION": wb_scope["WL_RESULT_VERSION"],
        "WL_MAX_UE": max_ue,
        "WL_UE_STRIDE": ue_stride,
        "WL_R_HEAD_WORDS": head_words,
        "WL_R_PHY_OFF": phy_off,
        "WL_UE_END": ue_end,
    }
    layout.constants.update(derived)

    expected = {
        "WL_R_KPI_WORDS": 52, "WL_R_UE_WORDS": 160,
        "WL_R_PHY_WORDS": 16, "WL_R_CLASS_WORDS": 18,
        "WL_R_CC_WORDS": 18, "WL_R_CELL_WORDS": 5,
        "WL_R_LAYER_WORDS": 16, "WL_R_FIELD_COUNT": 285,
        "WL_RESULT_WORDS": 309,
    }
    for name, value in expected.items():
        if layout.constants.get(name) != value:
            raise ValueError("%s mismatch: got %s expected %s"
                             % (name, layout.constants.get(name), value))
    if ue_end != ue_stride:
        raise ValueError("WL_UE_END must equal WL_UE_STRIDE")
    return layout


def _bits_pairs(fields: List[dict], offset_key: str) -> List[Tuple[str, int, int]]:
    pairs: List[Tuple[str, int, int]] = []
    by_name = {f["name"]: f for f in fields}
    for field in fields:
        if not field["name"].endswith("_lo"):
            continue
        base = field["name"][:-3]
        hi = by_name.get(base + "_hi")
        if hi is None:
            continue
        pairs.append((base, field[offset_key], hi[offset_key]))
    return pairs


def _index_expr(field: dict, c: Dict[str, int]) -> str:
    """生成相对分区偏移的表达式，避免传播旧的绝对下标字面量。"""
    idx = field["index"]
    section = field.get("section", "head")
    if section == "kpi":
        return "KPI_OFF + %d" % (idx - c["WL_R_KPI_OFFSET"])
    if section == "phy":
        return "PHY_OFF + %d" % (idx - c["WL_R_PHY_OFFSET"])
    if section == "class":
        return "CLASS_OFF + %d" % (idx - c["WL_R_CLASS_OFF"])
    if section == "cc":
        return "CC_OFF + %d" % (idx - c["WL_R_CC_OFF"])
    if section == "cell":
        return "CELL_OFF + %d" % (idx - c["WL_R_CELL_OFF"])
    if section == "layer":
        return "LAYER_OFF + %d" % (idx - c["WL_R_LAYER_OFF"])
    return str(idx)


def generate_python(layout: Layout) -> str:
    """生成 testbench/contract.gen.py 内容。"""
    c = layout.constants
    data_fields = [f for f in layout.fields if f["section"] != "head"]
    head_fields = [f for f in layout.fields if f["section"] == "head"]
    pairs = _bits_pairs(data_fields, "index")
    ue_pairs = _bits_pairs(layout.ue_fields, "offset")
    cat_of: Dict[str, str] = {}
    unit_of: Dict[str, str] = {}
    sign_of: Dict[str, str] = {}
    index_names: Dict[int, str] = {}
    for field in head_fields + data_fields:
        cat_of[field["name"]] = field["cat"]
        unit_of[field["name"]] = field["unit"]
        sign_of[field["name"]] = field["sign"]
        index_names[field["index"]] = field["name"]
    for field in layout.ue_fields:
        cat_of[field["name"]] = field["cat"]
        unit_of[field["name"]] = field["unit"]
        sign_of[field["name"]] = field["sign"]
    for base, _lo, _hi in pairs:
        src = base + "_lo"
        cat_of[base] = cat_of[src]
        unit_of[base] = unit_of[src]
        sign_of[base] = sign_of[src]

    lines: List[str] = [
        '"""AUTO-GENERATED by tools/gen_contract.py — DO NOT EDIT.',
        "",
        "唯一权威来源：include/wlbench.h 与 include/wl_heavy.h 的 enum + 元数据注释。",
        '"""',
        "",
        "SCHEMA = %d" % c["WL_RESULT_VERSION"],
        "MAGIC = 0x%08X" % c["WL_RESULT_MAGIC"],
        "RESULT_WORDS = %d" % c["WL_RESULT_WORDS"],
        "HEAD_WORDS = %d" % c["WL_R_HEAD_WORDS"],
        "KPI_WORDS = %d" % c["WL_R_KPI_WORDS"],
        "UE_WORDS = %d" % c["WL_R_UE_WORDS"],
        "PHY_WORDS = %d" % c["WL_R_PHY_WORDS"],
        "CLASS_WORDS = %d" % c["WL_R_CLASS_WORDS"],
        "CC_WORDS = %d" % c["WL_R_CC_WORDS"],
        "CELL_WORDS = %d" % c["WL_R_CELL_WORDS"],
        "LAYER_WORDS = %d" % c["WL_R_LAYER_WORDS"],
        "KPI_OFF = HEAD_WORDS",
        "UE_OFF = %d" % c["WL_R_UE_OFF"],
        "PHY_OFF = %d" % c["WL_R_PHY_OFF"],
        "CLASS_OFF = %d" % c["WL_R_CLASS_OFF"],
        "CC_OFF = %d" % c["WL_R_CC_OFF"],
        "CELL_OFF = %d" % c["WL_R_CELL_OFF"],
        "LAYER_OFF = %d" % c["WL_R_LAYER_OFF"],
        "FIELD_COUNT = %d" % c["WL_R_FIELD_COUNT"],
        "SECTION_COUNT = %d" % c["WL_R_SECTION_COUNT"],
        "MAX_UE = %d" % c["WL_MAX_UE"],
        "UE_STRIDE = %d" % c["WL_UE_STRIDE"],
        "MAX_CARRIER = %d" % c["WL_MAX_CARRIER"],
        "MAX_LAYER = %d" % c["WL_MAX_LAYER"],
        "",
        "# ---- 容量上限（来自 include/wl_ldpc.h + include/wl_phy.h） ----",
        "PHY_MAX_PRB = %d" % c["WL_PHY_MAX_PRB"],
        "PHY_MAX_SC = %d" % c["WL_PHY_MAX_SC"],
        "PHY_MAX_FFT = %d" % c["WL_PHY_MAX_FFT"],
        "PHY_MAX_CODED = %d" % c["WL_PHY_MAX_CODED"],
        "PHY_MAX_INFO = %d" % c["WL_PHY_MAX_INFO"],
        "MAX_CB = %d" % c["WL_MAX_CB"],
        "TB_INFO_MAX = %d" % c["WL_LDPC_TB_INFO_MAX"],
        "MAX_RB = %d" % c["WL_MAX_RB"],
        "MAX_RBG = %d" % c["WL_MAX_RBG"],
        "LDPC_Z_HOST = %d" % c["WL_LDPC_Z_HOST"],
        "LDPC_Z_HEAVY = %d" % c["WL_LDPC_Z_HEAVY"],
        "LDPC_K_HOST = %d" % c["WL_LDPC_K_HOST"],
        "LDPC_N_HOST = %d" % c["WL_LDPC_N_HOST"],
        "LDPC_E_HOST = %d" % c["WL_LDPC_E_HOST"],
        "LDPC_CB_INFO_MAX = %d" % c["WL_LDPC_CB_INFO_MAX"],
        "",
        "HEAVY_MAGIC = 0x%08X" % c["WL_HEAVY_MAGIC"],
        "HEAVY_VERSION = %d" % c["WL_HEAVY_VERSION"],
        "HEAVY_RESULT_WORDS = %d" % c["WL_HEAVY_RESULT_WORDS"],
        "HEAVY_FIELD_COUNT = %d" % c["WL_HEAVY_FIELD_COUNT"],
        "",
        "LAYOUT = {",
    ]
    for field in layout.fields:
        lines.append("    %-28s %s,  # %s" %
                     ('"%s":' % field["name"], _index_expr(field, c),
                      field["section"]))
    lines.extend(["}", "", "HEAVY_LAYOUT = {"])
    for field in layout.heavy_fields:
        lines.append("    %-28s %d," % ('"%s":' % field["name"], field["index"]))
    lines.extend(["}", "", "FIELDS = ["])
    def field_literal(field: dict) -> str:
        return ("    dict(name=%r, index=%s, unit=%r, cat=%r, sign=%r),"
                % (field["name"], _index_expr(field, c), field["unit"],
                   field["cat"], field["sign"]))

    for field in data_fields:
        lines.append(field_literal(field))
    lines.extend(["]", "", "HEADER_FIELDS = ["])
    for field in head_fields:
        lines.append(field_literal(field))
    lines.extend(["]", "", "UE_FIELDS = ["])
    for field in layout.ue_fields:
        lines.append("    (%d, %-26r, %-14r, %-12r, %r)," %
                     (field["offset"], field["name"], field["cat"],
                      field["unit"], field["sign"]))
    lines.extend(["]", "", "BITS_FIELDS = ["])
    for base, lo, hi in pairs:
        lines.append("    (%r, %d, %d)," % (base, lo, hi))
    lines.extend(["]", "", "UE_BITS_FIELDS = ["])
    for base, lo, hi in ue_pairs:
        lines.append("    (%r, %d, %d)," % (base, lo, hi))
    lines.extend(["]", "", "UNIT_OF = {"])
    for name in sorted(unit_of):
        lines.append("    %-28s %r," % ('"%s":' % name, unit_of[name]))
    lines.extend(["}", "", "CAT_OF = {"])
    for name in sorted(cat_of):
        lines.append("    %-28s %r," % ('"%s":' % name, cat_of[name]))
    lines.extend(["}", "", "SIGN_OF = {"])
    for name in sorted(sign_of):
        lines.append("    %-28s %r," % ('"%s":' % name, sign_of[name]))
    lines.extend(["}", "", "INDEX_NAMES = {"])
    for idx in sorted(index_names):
        field = next(f for f in layout.fields if f["index"] == idx)
        lines.append("    %s: %r," % (_index_expr(field, c), index_names[idx]))
    lines.extend(["}", "", ""])
    return "\n".join(lines)


def _md_table(header: List[str], rows: List[List[str]]) -> List[str]:
    out = ["| " + " | ".join(header) + " |",
           "|" + "|".join(["---"] * len(header)) + "|"]
    for row in rows:
        out.append("| " + " | ".join(str(x) for x in row) + " |")
    return out


def generate_markdown(layout: Layout) -> str:
    """生成 docs/result-contract.md 内容。"""
    c = layout.constants
    lines: List[str] = [
        "# 结果字契约（自动生成）",
        "",
        "> 本文件由 `tools/gen_contract.py` 生成，禁止手改。",
        "> 唯一权威来源：`include/wlbench.h` / `include/wl_heavy.h` 的 enum 与元数据注释。",
        "",
        "## 总览",
        "",
        "| 项 | 值 |",
        "|---|---|",
        "| magic | `0x%08X` |" % c["WL_RESULT_MAGIC"],
        "| schema version | %d |" % c["WL_RESULT_VERSION"],
        "| 总字数 | %d |" % c["WL_RESULT_WORDS"],
        "| 头部字数 | %d |" % c["WL_R_HEAD_WORDS"],
        "| 数据字段数 | %d |" % c["WL_R_FIELD_COUNT"],
        "| KPI 分区 | offset %d / %d 字 |" % (c["WL_R_HEAD_WORDS"], c["WL_R_KPI_WORDS"]),
        "| UE 分区 | offset %d / %d 字 |" % (c["WL_R_UE_OFF"], c["WL_R_UE_WORDS"]),
        "| PHY 分区 | offset %d / %d 字 |" % (c["WL_R_PHY_OFF"], c["WL_R_PHY_WORDS"]),
        "| CLASS 分区 | offset %d / %d 字 |" % (c["WL_R_CLASS_OFF"], c["WL_R_CLASS_WORDS"]),
        "| CC 分区 | offset %d / %d 字 |" % (c["WL_R_CC_OFF"], c["WL_R_CC_WORDS"]),
        "| CELL 分区 | offset %d / %d 字 |" % (c["WL_R_CELL_OFF"], c["WL_R_CELL_WORDS"]),
        "| LAYER 分区 | offset %d / %d 字 |" % (c["WL_R_LAYER_OFF"], c["WL_R_LAYER_WORDS"]),
        "",
        "单位还原：`ppm` → value/1e6；`mdb` → (int32)value/1000；"
        "`milli` / `mslot` → value/1000；`_lo/_hi` → lo | (hi << 32)。",
        "",
        "## 头部字段",
        "",
    ]
    head = [f for f in layout.fields if f["section"] == "head"]
    lines.extend(_md_table(
        ["下标", "常量", "字段名", "单位", "类别", "符号"],
        [[f["index"], f["name"].upper(), f["name"], f["unit"], f["cat"], f["sign"]]
         for f in head]))
    lines.extend(["", "## KPI 数据区", ""])
    kpi = [f for f in layout.fields if f["section"] == "kpi"]
    lines.extend(_md_table(
        ["下标", "字段名", "单位", "类别", "符号", "还原"],
        [["KPI_OFF + %d" % (f["index"] - c["WL_R_KPI_OFFSET"]),
          f["name"], f["unit"], f["cat"], f["sign"],
          RESTORE.get(f["cat"], "整数")] for f in kpi]))
    lines.extend(["", "## UE 数据区", "",
                  "UE 分区每 UE 固定 %d 字，字段下标为分区内偏移。" % c["WL_UE_STRIDE"], ""])
    lines.extend(_md_table(
        ["偏移", "字段名", "单位", "类别", "符号", "还原"],
        [[f["offset"], f["name"], f["unit"], f["cat"], f["sign"],
          RESTORE.get(f["cat"], "整数")] for f in layout.ue_fields]))
    lines.extend(["", "## PHY 数据区", ""])
    phy = [f for f in layout.fields if f["section"] == "phy"]
    lines.extend(_md_table(
        ["下标", "字段名", "单位", "类别", "符号", "还原"],
        [["PHY_OFF + %d" % (f["index"] - c["WL_R_PHY_OFFSET"]),
          f["name"], f["unit"], f["cat"], f["sign"],
          RESTORE.get(f["cat"], "整数")] for f in phy]))
    for sec, label in (("class", "CLASS 数据区"), ("cc", "CC 数据区"),
                       ("cell", "CELL 数据区"), ("layer", "LAYER 数据区")):
        base = c["WL_R_%s_OFF" % sec.upper()]
        section = [f for f in layout.fields if f["section"] == sec]
        lines.extend(["", "## %s" % label, ""])
        lines.extend(_md_table(
            ["下标", "字段名", "单位", "类别", "符号", "还原"],
            [["%s_OFF + %d" % (sec.upper(), f["index"] - base),
              f["name"], f["unit"], f["cat"], f["sign"],
              RESTORE.get(f["cat"], "整数")] for f in section]))
    lines.extend([
        "", "## 容量上限（编译期常量）", "",
        "> 由 `include/wl_ldpc.h` / `include/wl_phy.h` / `include/wlbench.h` 导出；",
        "> Python 侧一律引用这些常量，禁止硬编码容量数字。", "",
        "| 项 | 值 |", "|---|---|",
        "| PHY 最大 PRB | %d |" % c["WL_PHY_MAX_PRB"],
        "| PHY 最大子载波 | %d |" % c["WL_PHY_MAX_SC"],
        "| PHY 最大 FFT | %d |" % c["WL_PHY_MAX_FFT"],
        "| PHY 最大编码比特 | %d |" % c["WL_PHY_MAX_CODED"],
        "| PHY 最大信息缓冲 | %d |" % c["WL_PHY_MAX_INFO"],
        "| 单 TB 最大码块数 WL_MAX_CB | %d |" % c["WL_MAX_CB"],
        "| 单 TB 信息上限（不含 CRC24A） | %d |" % c["WL_LDPC_TB_INFO_MAX"],
        "| NR 最大 RB / RBG | %d / %d |" % (c["WL_MAX_RB"], c["WL_MAX_RBG"]),
        "| LDPC 提升因子（主链路 / 重负载） | %d / %d |"
        % (c["WL_LDPC_Z_HOST"], c["WL_LDPC_Z_HEAVY"]),
        "| LDPC 主链路 K / N / E | %d / %d / %d |"
        % (c["WL_LDPC_K_HOST"], c["WL_LDPC_N_HOST"], c["WL_LDPC_E_HOST"]),
        "",
    ])
    lines.extend([
        "", "## 重负载结果字", "",
        "| 项 | 值 |", "|---|---|",
        "| magic | `0x%08X` |" % c["WL_HEAVY_MAGIC"],
        "| version | %d |" % c["WL_HEAVY_VERSION"],
        "| 总字数 | %d |" % c["WL_HEAVY_RESULT_WORDS"],
        "| 字段数 | %d |" % c["WL_HEAVY_FIELD_COUNT"],
        "",
    ])
    lines.extend(_md_table(
        ["下标", "字段名", "单位", "类别", "符号"],
        [[f["index"], f["name"], f["unit"], f["cat"], f["sign"]]
         for f in layout.heavy_fields]))
    lines.extend([
        "", "## 容差类别", "",
        "| 类别 | 容差档位 |", "|---|---|",
        "| exact | 逐值相等 |",
        "| count / bits | 相对比例 + 绝对下限 |",
        "| ppm / ppm_signed / mdb / milli / mslot | 绝对下限为主 |",
        "| ue_* | 每 UE 同类容差 |",
        "| perf_work | 不作数值判定（Spec-P 归一化输入，Spec-F 仅断言存在可解析） |",
        "",
        "具体数值见 `testbench/result_spec.py::PROFILES`；生成器只描述字段类别。",
        "",
    ])
    return "\n".join(lines)


def _report_diff(path: str, generated: str) -> None:
    with open(path, encoding="utf-8") as handle:
        current = handle.read()
    diff = difflib.unified_diff(
        current.splitlines(True), generated.splitlines(True),
        fromfile=os.path.relpath(path, ROOT) + " (on disk)",
        tofile=os.path.relpath(path, ROOT) + " (generated)")
    sys.stdout.writelines(diff)


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="只比对生成物，不写文件；不一致返回 1")
    args = parser.parse_args(argv)

    layout = parse()
    py_text = generate_python(layout)
    md_text = generate_markdown(layout)
    if args.check:
        ok = True
        for path, text in ((PY_OUT, py_text), (MD_OUT, md_text)):
            with open(path, encoding="utf-8") as handle:
                if handle.read() != text:
                    _report_diff(path, text)
                    ok = False
        if not ok:
            print("CONTRACT DRIFT: re-run python3 tools/gen_contract.py")
            return 1
        print("contract-check: PASS (%d result words, %d heavy fields)"
              % (layout.const("WL_RESULT_WORDS"), len(layout.heavy_fields)))
        return 0

    for path, text in ((PY_OUT, py_text), (MD_OUT, md_text)):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(text)
        print("generated %s" % os.path.relpath(path, ROOT))
    return 0


if __name__ == "__main__":
    sys.exit(main())
