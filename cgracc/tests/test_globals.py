"""全局常量表：@tab = global [N x %struct.X] [...] → spad 常量区 + 常量下标读。"""
from __future__ import annotations

import unittest

from cgracc.frontend.execute import execute
from cgracc.frontend.llvm import (extract_function, lower_function,
                                  parse_globals, parse_types)

IR = """
%struct.t = type { i32, double }

@g_tab = internal unnamed_addr global [2 x %struct.t] [%struct.t { i32 3, double 1.500000e+00 }, %struct.t { i32 7, double 2.500000e+00 }], align 8

define dso_local void @pick(i32 %0, double* %1) {
  %3 = getelementptr inbounds [2 x %struct.t], [2 x %struct.t]* @g_tab, i64 0, i64 1, i32 1
  %4 = load double, double* %3, align 8
  %5 = getelementptr inbounds [2 x %struct.t], [2 x %struct.t]* @g_tab, i64 0, i64 0, i32 0
  %6 = load i32, i32* %5, align 4
  %7 = sitofp i32 %6 to double
  %8 = fadd double %4, %7
  store double %8, double* %1, align 8
  ret void
}
"""

INLINE_IR = """
%struct.t = type { i32, double }

@g_tab = internal unnamed_addr global [2 x %struct.t] [%struct.t { i32 3, double 1.500000e+00 }, %struct.t { i32 7, double 2.500000e+00 }], align 8

define dso_local void @pick(i32 %0, double* %1) {
  %3 = load double, double* getelementptr inbounds ([2 x %struct.t], [2 x %struct.t]* @g_tab, i64 0, i64 1, i32 1), align 8
  store double %3, double* %1, align 8
  ret void
}
"""


class TestGlobalTable(unittest.TestCase):
    def test_parse_global_struct_array(self):
        types = parse_types(IR)
        g = parse_globals(IR, types)
        self.assertIn("g_tab", g)
        self.assertEqual(g["g_tab"]["n"], 2)
        self.assertEqual(g["g_tab"]["elem_words"], 2)
        self.assertEqual(g["g_tab"]["fields"],
                         [(0, 0, "i32"), (1, 8, "f64")])
        self.assertEqual(g["g_tab"]["values"][1], [("i32", 7), ("f64", 2.5)])

    def test_constant_index_read(self):
        types = parse_types(IR)
        sig, body = extract_function(IR, "pick")
        lang = lower_function(sig, body, "pick", types=types,
                              globals=parse_globals(IR, types))
        # 表项全部进常量区，主机上传
        self.assertEqual(len(lang.consts), 4)
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        execute(lang.nodes, spad)
        out = lang.outputs["%1"]
        self.assertAlmostEqual(spad[out] / float(1 << lang.scales[out]), 5.5, places=4)

    def test_inline_gep_read(self):
        types = parse_types(INLINE_IR)
        sig, body = extract_function(INLINE_IR, "pick")
        lang = lower_function(sig, body, "pick", types=types,
                              globals=parse_globals(INLINE_IR, types))
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        execute(lang.nodes, spad)
        out = lang.outputs["%1"]
        self.assertAlmostEqual(spad[out] / float(1 << lang.scales[out]), 2.5, places=4)


SWITCH_IR = """
@swtab = private unnamed_addr constant [5 x i64] [i64 0, i64 3, i64 1, i64 3, i64 2], align 8

define dso_local void @rank(double* %0, double* %1, i32* %2) {
  %4 = load i32, i32* %2, align 4
  %5 = add i32 %4, -2
  %6 = icmp ult i32 %5, 5
  br i1 %6, label %7, label %11

7:
  %8 = sext i32 %5 to i64
  %9 = getelementptr inbounds [5 x i64], [5 x i64]* @swtab, i64 0, i64 %8
  %10 = load i64, i64* %9, align 8
  br label %11

11:
  %12 = phi i64 [ %10, %7 ], [ 3, %3 ]
  %13 = getelementptr inbounds double, double* %0, i64 %12
  %14 = load double, double* %13, align 8
  store double %14, double* %1, align 8
  ret void
}
"""


DOUBLE_TAB_IR = """
@s_norm = internal unnamed_addr constant [4 x double] [double 0.0, double 1.5, double 2.5, double 3.5], align 16

define dso_local void @pick(i32 %0, double* %1) {
  %3 = sext i32 %0 to i64
  %4 = getelementptr inbounds [4 x double], [4 x double]* @s_norm, i64 0, i64 %3
  %5 = load double, double* %4, align 8
  store double %5, double* %1, align 8
  ret void
}
"""

STRUCT_DYN_IR = """
%struct.p = type { i32, double }

@tab = internal unnamed_addr constant [3 x %struct.p] [%struct.p { i32 10, double 1.5 }, %struct.p { i32 20, double 2.5 }, %struct.p { i32 30, double 3.5 }], align 8

define dso_local void @pick(i32 %0, double* %1) {
  %3 = getelementptr inbounds [3 x %struct.p], [3 x %struct.p]* @tab, i64 0, i64 %0, i32 1
  %4 = load double, double* %3, align 8
  store double %4, double* %1, align 8
  ret void
}
"""


class TestDynamicTableRead(unittest.TestCase):
    """动态下标读表：load double/i32 也须走 dyn_glob 选择链；结构体字段按字偏移读。"""

    def test_double_table_dynamic_index(self):
        types = parse_types(DOUBLE_TAB_IR)
        sig, body = extract_function(DOUBLE_TAB_IR, "pick")
        lang = lower_function(sig, body, "pick",
                              ranges={"%0": (0, 3)},
                              types=types, globals=parse_globals(DOUBLE_TAB_IR, types))
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        ob = lang.outputs["%1"]
        for k in range(4):
            spad[lang.scalars["%0"]] = k
            execute(lang.nodes, spad)
            self.assertAlmostEqual(spad[ob] / float(1 << lang.scales[ob]),
                                   [0.0, 1.5, 2.5, 3.5][k], places=4)

    def test_struct_table_dynamic_index_field(self):
        types = parse_types(STRUCT_DYN_IR)
        sig, body = extract_function(STRUCT_DYN_IR, "pick")
        lang = lower_function(sig, body, "pick",
                              ranges={"%0": (0, 2)},
                              types=types, globals=parse_globals(STRUCT_DYN_IR, types))
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        ob = lang.outputs["%1"]
        for k in range(3):
            spad[lang.scalars["%0"]] = k
            execute(lang.nodes, spad)
            self.assertAlmostEqual(spad[ob] / float(1 << lang.scales[ob]),
                                   [1.5, 2.5, 3.5][k], places=4)


class TestSwitchTable(unittest.TestCase):
    """clang 的 switch 降低：边界检查 + @switch.table 值表 + phi 合并默认值。"""

    def test_flat_i64_table(self):
        types = parse_types(SWITCH_IR)
        g = parse_globals(SWITCH_IR, types)
        self.assertIn("swtab", g)
        self.assertTrue(g["swtab"]["flat"])
        self.assertEqual(g["swtab"]["elem_words"], 2)
        self.assertEqual([r[0][1] for r in g["swtab"]["values"]], [0, 3, 1, 3, 2])

    def test_dynamic_index_reads_table(self):
        types = parse_types(SWITCH_IR)
        sig, body = extract_function(SWITCH_IR, "rank")
        lang = lower_function(sig, body, "rank", ranges={"%2": (2, 6)},
                              types=types, globals=parse_globals(SWITCH_IR, types))
        # 下标界来自值表（0..3）：%0 必须留足 4 个字
        self.assertEqual(lang.input_words["%0"], 4)
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        xs = [0.5, 0.25, 1.0, -0.75]
        ib, ob = lang.inputs["%0"], lang.outputs["%1"]
        for i, v in enumerate(xs):
            spad[ib + i] = int(round(v * (1 << lang.scales[ib + i])))
        kaddr = lang.inputs["%2"]
        table = [0, 3, 1, 3, 2]
        for k in range(2, 7):
            spad[kaddr] = k
            execute(lang.nodes, spad)
            self.assertAlmostEqual(spad[ob] / float(1 << lang.scales[ob]),
                                   xs[table[k - 2]], places=4)


if __name__ == "__main__":
    unittest.main(verbosity=2)


# 二维 i8 运行时表：s_ginv[m][k] 形态（demap 的星座反查表）
I8_2D_IR = """
@g_ginv = internal unnamed_addr global [3 x [4 x i8]] zeroinitializer, align 16

define dso_local void @pick(i32 %0, i32 %1, i32* %2) {
  %4 = getelementptr inbounds [3 x [4 x i8]], [3 x [4 x i8]]* @g_ginv, i64 0, i64 %0, i64 %1
  %5 = load i8, i8* %4, align 1
  %6 = zext i8 %5 to i32
  store i32 %6, i32* %2, align 4
  ret void
}
"""


class TestI8MultiDimTable(unittest.TestCase):
    """二维 i8 运行时表：[N x [M x i8]] 的双动态下标读。

    demap 的 s_ginv[m][lv] 就是这种形态；编译器侧必须能编译它，
    否则 demap 只能留主机（不能在 wlbench 源码层改写绕过）。
    """

    def test_parse_2d_runtime_table(self):
        types = parse_types(I8_2D_IR)
        g = parse_globals(I8_2D_IR, types)
        self.assertIn("g_ginv", g)
        self.assertEqual(g["g_ginv"]["n"], 3)
        self.assertEqual(g["g_ginv"]["words"], 12)
        self.assertEqual(g["g_ginv"]["inner_len"], 4)
        self.assertTrue(g["g_ginv"]["runtime"])

    def test_2d_dynamic_index_read(self):
        types = parse_types(I8_2D_IR)
        sig, body = extract_function(I8_2D_IR, "pick")
        lang = lower_function(sig, body, "pick",
                              ranges={"%0": (0, 2), "%1": (0, 3)},
                              types=types, globals=parse_globals(I8_2D_IR, types))
        # 运行时表紧跟标量区（布局约定：global_base = saddr + 标量数）
        base = max(lang.scalars.values()) + 1
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        vals = [[10, 20, 30, 40], [50, 60, 70, 80], [90, 100, 110, 120]]
        for m in range(3):
            for k in range(4):
                spad[base + m * 4 + k] = vals[m][k]
                spad[lang.scalars["%0"]] = m
                spad[lang.scalars["%1"]] = k
                execute(lang.nodes, spad)
                ob = lang.outputs["%2"]
                self.assertAlmostEqual(spad[ob] / float(1 << lang.scales[ob]),
                                       vals[m][k], places=4)
