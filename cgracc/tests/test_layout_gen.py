"""P4.74 C2：布局感知 kernel 变体生成单测（cgracc.layout）。"""
from __future__ import annotations

import re

import pytest

from cgracc.layout import make_bank1_variant, make_variant, parse_map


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


# ---- C3：多区间全布局重映射（stage1 spair 布局） ----

STAGE1_MAP = "0-7:+8,8-15:+64,16-23:-16,24-31:+40"


def test_parse_map_multi_range():
    assert parse_map(STAGE1_MAP) == [(0, 7, 8), (8, 15, 64),
                                     (16, 23, -16), (24, 31, 40)]


def test_multi_range_variant_all_regions():
    v = make_variant(SAMPLE, "wl_tslice_fft8_tw", "x_b1", parse_map(STAGE1_MAP))
    # in re 16..23 → 0..7 ; in im 24..31 → 64..71
    assert "data[0 + (k)]" in v and "data[64 + (k)]" in v
    # out re 0..7 → 8..15 ; out im 8..15 → 72..79
    assert "ur = data[8]" in v and "ui = data[72]" in v
    assert "data[15 + 8]" not in v  # 15 → 79（无双重映射）


def test_multi_range_output_regions_distinct():
    v = make_variant(SAMPLE, "wl_tslice_fft8_tw", "x_b1", parse_map(STAGE1_MAP))
    # 每个 data 下标最多命中一个区间（互不重叠）
    assert "data[79]" in v  # data[15] → 79
    # 16..23 的读移到 0..7
    assert "int32_t wr_ = data[0 + (k)];" in v
    assert "int32_t wi_ = data[64 + (k)];" in v


CMUL_SAMPLE = """
void wl_tslice_cmul16x8(int32_t *data)
{
    int i;
    for (i = 0; i < 8; i++) {
        int32_t zr = data[i], zi = data[8 + i];
        int32_t wr = data[16 + i], wi = data[24 + i];
        data[i]     = (zr * wr - zi * wi + 16384) >> 15;
        data[8 + i] = (zr * wi + zi * wr + 16384) >> 15;
    }
}
"""


def test_cmul_loop_indices_remapped():
    v = make_variant(CMUL_SAMPLE, "wl_tslice_cmul16x8", "wl_tslice_cmul16x8_b1",
                     parse_map("0-7:+8,8-15:+64"))
    assert "zr = data[8 + i], zi = data[72 + i]" in v
    assert "wr = data[16 + i], wi = data[24 + i]" in v
    assert "data[8 + i]     = (zr * wr" in v
    assert "data[72 + i] = (zr * wi" in v


def test_non_affine_point_map_unrolls_loops():
    """H-06：非仿射逐点映射（npm 配对 / stage1 交错输出）触发小循环展开。"""
    m = ("0=8,1=10,2=12,3=14,4=9,5=11,6=13,7=15,8=72,9=74,10=76,11=78,"
         "12=73,13=75,14=77,15=79,16-23:-16,24-31:+40")
    src = """
void wl_tslice_cmul16x8(int32_t *data)
{
    int i;
    for (i = 0; i < 8; i++) {
        int32_t zr = data[i], zi = data[8 + i];
        int32_t wr = data[16 + i], wi = data[24 + i];
        data[i]     = (zr * wr - zi * wi + 16384) >> 15;
        data[8 + i] = (zr * wi + zi * wr + 16384) >> 15;
    }
}
"""
    v = make_variant(src, "wl_tslice_cmul16x8", "wl_tslice_cmul16x8_b2", parse_map(m))
    assert "for (i = 0" not in v
    assert "zr = data[10], zi = data[74]" in v      # i=1: 交错映射生效
    assert "wr = data[0], wi = data[64]" in v
    assert "data[8]     = (zr * wr" in v


def test_viterbi_b2_npm_pair_layout():
    """H-06：npm data[11..14] → bank0/1 配对 word 6/70/7/71（展开后常量下标）。"""
    m = ("0=0,1=64,2=1,3=65,4=2,5=66,6=3,7=67,8=4,9=68,10=5,"
         "11=6,12=70,13=7,14=71,15=69")
    src = """
void wl_tslice_viterbi_acs(int32_t *data)
{
    int k;
    for (k = 0; k < 4; k++) {
        int32_t pm0 = data[2 * k + 0];
        data[11 + k] = pm0;
    }
    data[15] = 0;
}
"""
    v = make_variant(src, "wl_tslice_viterbi_acs", "wl_tslice_viterbi_acs_b2", parse_map(m))
    assert "for (k = 0" not in v
    assert "data[6] = pm0" in v and "data[70] = pm0" in v
    assert "data[7] = pm0" in v and "data[71] = pm0" in v
    assert "data[69] = 0" in v
