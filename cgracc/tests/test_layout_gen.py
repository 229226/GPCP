"""P4.74 C2：布局感知 kernel 变体生成单测（cgracc.layout）。"""
from __future__ import annotations

import re

import pytest

from cgracc.layout import make_bank1_variant


SAMPLE = """
/* data[8..15] = im; data[16..23] = W re; data[24..31] = W im */
void wl_tslice_fft8_tw(int32_t *data)
{
    ur = data[0]; ui = data[8]; vr = data[4]; vi = data[12];
    data[0] = (ur + vr) >> 1; data[8] = (ui + vi) >> 1;
    data[15] = (-(dr * 11585 + di * 11585)) >> 15;
#define TW8_STORE(k, xr, xi) do {                     \\
        int32_t wr_ = data[16 + (k)];                 \\
        int32_t wi_ = data[24 + (k)];                 \\
        data[(k)] = (xr);                             \\
        data[8 + (k)] = (xi);                         \\
    } while (0)
}
"""


def test_bank1_variant_renames_and_remaps():
    v = make_bank1_variant(SAMPLE, "wl_tslice_fft8_tw", "wl_tslice_fft8_tw_b1")
    assert "void wl_tslice_fft8_tw_b1(int32_t *data)" in v
    assert "void wl_tslice_fft8_tw(" not in v
    # im 字面量 8..15 → 64..71
    assert "ui = data[64]" in v and "vi = data[68]" in v
    assert "data[64] = (ui + vi) >> 1" in v
    assert "data[71]" in v
    # re 区 0..7 不动
    assert "ur = data[0]" in v and "vr = data[4]" in v
    # W 区 16..31 不动（16+ (k)、24+(k)）
    assert "data[16 + (k)]" in v and "data[24 + (k)]" in v
    # 宏里的 im 写 data[8 + (k)] → data[64 + (k)]；re 写 data[(k)] 不动
    assert "data[64 + (k)] = (xi)" in v
    assert "data[(k)] = (xr)" in v
    # 不应残留 8..15 的直接字面量写入
    assert not re.search(r"data\[(8|9|1[0-5])\]", v)


def test_bank1_variant_idempotent_structure():
    v = make_bank1_variant(SAMPLE, "wl_tslice_fft8_tw", "wl_tslice_fft8_tw_b1")
    # 运算式保持逐字不变（仅索引变化）
    assert "dr * 11585 + di * 11585" in v
    assert "int32_t wr_ = data[16 + (k)];" in v
    assert v.count("{") == v.count("}")


def test_missing_function_raises():
    with pytest.raises(ValueError):
        make_bank1_variant(SAMPLE, "no_such_kernel", "x")
