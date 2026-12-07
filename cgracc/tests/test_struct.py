"""结构体参数：类型布局按 spad 字计算，字段 GEP 解析成固定偏移。"""
from __future__ import annotations

import unittest

from cgracc.frontend.execute import execute
from cgracc.frontend.llvm import (extract_function, gep_words, lower_function,
                                  parse_types, type_words)

IR = """
%struct.pair = type { double, double, [2 x double] }
%struct.nest = type { i32, %struct.pair, [2 x i32] }

define dso_local void @struct_kernel(%struct.pair* nocapture readonly %0, double* nocapture writeonly %1) {
  %3 = getelementptr inbounds %struct.pair, %struct.pair* %0, i64 0, i32 0
  %4 = load double, double* %3, align 8
  %5 = getelementptr inbounds %struct.pair, %struct.pair* %0, i64 0, i32 2, i64 1
  %6 = load double, double* %5, align 8
  %7 = fadd double %4, %6
  store double %7, double* %1, align 8
  ret void
}
"""


class TestStructLayout(unittest.TestCase):
    def setUp(self):
        self.types = parse_types(IR)

    def test_word_layout(self):
        self.assertEqual(type_words(self.types["%struct.pair"], self.types), 4)
        # i32(1) + pair(4) + [2 x i32](2) = 7
        self.assertEqual(type_words(self.types["%struct.nest"], self.types), 7)

    def test_field_offsets(self):
        pair = self.types["%struct.pair"]
        self.assertEqual(gep_words(pair, [0], self.types), 0)
        self.assertEqual(gep_words(pair, [1], self.types), 1)
        self.assertEqual(gep_words(pair, [2, 1], self.types), 3)
        nest = self.types["%struct.nest"]
        self.assertEqual(gep_words(nest, [1, 1], self.types), 2)
        self.assertEqual(gep_words(nest, [2, 1], self.types), 6)

    def test_struct_kernel_lowering(self):
        sig, body = extract_function(IR, "struct_kernel")
        lang = lower_function(sig, body, "struct_kernel", types=self.types)
        self.assertEqual(lang.input_words, {"%0": 4})
        self.assertEqual(lang.output_words, {"%1": 1})

        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        vals = [0.25, -0.5, 0.75, -1.0]
        base = lang.inputs["%0"]
        for i, v in enumerate(vals):
            a = base + i
            if a in lang.scales:            # 只有被读到的字段有定标
                spad[a] = int(round(v * (1 << lang.scales[a])))
        execute(lang.nodes, spad)
        out = lang.outputs["%1"]
        got = spad[out] / float(1 << lang.scales[out])
        self.assertAlmostEqual(got, 0.25 - 1.0, places=4)

    def test_dynamic_index_into_scalar_rejected(self):
        body = [
            "  %3 = getelementptr inbounds %struct.pair, %struct.pair* %0, i64 0, "
            "i32 0, i64 %2",
            "  %4 = load double, double* %3, align 8",
            "  store double %4, double* %1, align 8",
            "  ret void",
        ]
        sig = ("define dso_local void @k(%struct.pair* %0, double* %1, i64 %2) {")
        with self.assertRaises(RuntimeError) as cm:
            lower_function(sig, body, "k", ranges={"%2": (0, 3)}, types=self.types)
        self.assertIn("动态下标", str(cm.exception))

    def test_struct_array_dynamic_read(self):
        """结构体里的数组字段按运行期下标读：把字段偏移 + 索引变成选择链。"""
        body = [
            "  %3 = getelementptr inbounds %struct.pair, %struct.pair* %0, i64 0, "
            "i32 2, i64 %2",
            "  %4 = load double, double* %3, align 8",
            "  store double %4, double* %1, align 8",
            "  ret void",
        ]
        sig = "define dso_local void @k(%struct.pair* %0, double* %1, i64 %2) {"
        lang = lower_function(sig, body, "k", ranges={"%2": (0, 1)},
                              types=self.types)
        self.assertEqual(lang.input_words, {"%0": 4})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        base = lang.inputs["%0"]
        vals = [0.25, -0.5, 0.75, -1.0]
        for i, v in enumerate(vals):
            a = base + i
            if a in lang.scales:            # 只有被读到的字段有定标
                spad[a] = int(round(v * (1 << lang.scales[a])))
        spad[lang.scalars["%2"]] = 1
        execute(lang.nodes, spad)
        out = lang.outputs["%1"]
        self.assertAlmostEqual(spad[out] / float(1 << lang.scales[out]), -1.0, places=4)


    def test_multi_dynamic_index(self):
        """a[i][j]：两个运行期下标按各维权重合成线性偏移。"""
        types = {"%struct.grid": ("struct", [
            ("scalar", "double"),
            ("array", 2, ("array", 3, ("scalar", "double"))),
        ])}
        sig = ("define dso_local void @g(%struct.grid* %0, double* %1, "
               "i64 %2, i64 %3) {")
        body = [
            "  %4 = getelementptr inbounds %struct.grid, %struct.grid* %0, "
            "i64 0, i32 1, i64 %2, i64 %3",
            "  %5 = load double, double* %4, align 8",
            "  store double %5, double* %1, align 8",
            "  ret void",
        ]
        lang = lower_function(sig, body, "g",
                              ranges={"%2": (0, 1), "%3": (0, 2)}, types=types)
        self.assertEqual(lang.input_words, {"%0": 7})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        base = lang.inputs["%0"]
        for k in range(1, 7):              # 字段 0 不参与访问，没有定标
            spad[base + k] = int(round(k * (1 << lang.scales[base + k])))
        spad[lang.scalars["%2"]] = 1
        spad[lang.scalars["%3"]] = 2
        execute(lang.nodes, spad)
        out = lang.outputs["%1"]
        # 线性下标 = 1*3 + 2 = 5，落在字段 1 的第 6 个字（数值 6）
        self.assertAlmostEqual(spad[out] / float(1 << lang.scales[out]), 6.0, places=4)


class TestStructValuePhi(unittest.TestCase):
    """{ double, double } 聚合值：insertvalue / extractvalue + phi → 逐元素 select。"""

    SIG = "define dso_local void @cplx(double %0, double %1, double* %2) {"

    def _run(self, body, x, y):
        lang = lower_function(self.SIG, body, "cplx",
                              ranges={"%0": (-4.0, 4.0), "%1": (-4.0, 4.0)})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        for key, val in (("%0", x), ("%1", y)):
            a = lang.scalars[key]
            spad[a] = int(round(val * (1 << lang.scales[a])))
        execute(lang.nodes, spad)
        out = lang.outputs["%2"]
        return spad[out] / float(1 << lang.scales[out])

    def test_if_else_struct_phi(self):
        body = [
            "  %c = fcmp ogt double %0, 0.000000e+00",
            "  br i1 %c, label %a, label %b",
            "a:",
            "  %v0 = fadd double %0, 1.000000e+00",
            "  %ia = insertvalue { double, double } poison, double %v0, 0",
            "  %ia2 = insertvalue { double, double } %ia, double %1, 1",
            "  br label %merge",
            "b:",
            "  %ib = insertvalue { double, double } poison, double %0, 0",
            "  %ib2 = insertvalue { double, double } %ib, double %1, 1",
            "  br label %merge",
            "merge:",
            "  %p = phi { double, double } [ %ia2, %a ], [ %ib2, %b ]",
            "  %re = extractvalue { double, double } %p, 0",
            "  %im = extractvalue { double, double } %p, 1",
            "  %s = fadd double %re, %im",
            "  store double %s, double* %2, align 8",
            "  ret void",
        ]
        self.assertAlmostEqual(self._run(body, 2.0, 1.0), 4.0, places=3)
        self.assertAlmostEqual(self._run(body, -2.0, 1.0), -1.0, places=3)

    def test_zeroinitializer_struct_phi(self):
        body = [
            "  %c = fcmp ogt double %0, 0.000000e+00",
            "  br i1 %c, label %a, label %merge",
            "a:",
            "  %ia = insertvalue { double, double } poison, double %0, 0",
            "  %ia2 = insertvalue { double, double } %ia, double %1, 1",
            "  br label %merge",
            "merge:",
            "  %p = phi { double, double } [ zeroinitializer, %entry ], [ %ia2, %a ]",
            "  %re = extractvalue { double, double } %p, 0",
            "  %im = extractvalue { double, double } %p, 1",
            "  %s = fadd double %re, %im",
            "  store double %s, double* %2, align 8",
            "  ret void",
        ]
        self.assertAlmostEqual(self._run(body, 2.0, 1.0), 3.0, places=3)
        self.assertAlmostEqual(self._run(body, -2.0, 1.0), 0.0, places=3)


class TestStructHostStub(unittest.TestCase):
    """纯 i32 结构体参数：主机桩按 spad 字整块搬运。"""

    def _lang(self, text: str, name: str):
        from cgracc.frontend.llvm import parse_types
        sig, body = extract_function(text, name)
        return lower_function(sig, body, name, types=parse_types(text))

    def test_i32_struct_is_copied_word_by_word(self):
        from cgracc.hostgen import render
        text = """
%struct.cfg = type { i32, i32, [2 x i32] }

define dso_local void @fill(%struct.cfg* %0) {
  %2 = getelementptr inbounds %struct.cfg, %struct.cfg* %0, i64 0, i32 0
  store i32 7, i32* %2, align 4
  %3 = getelementptr inbounds %struct.cfg, %struct.cfg* %0, i64 0, i32 2, i64 1
  store i32 9, i32* %3, align 4
  ret void
}
"""
        lang = self._lang(text, "fill")
        self.assertEqual(lang.struct_params, {"%0": 4})
        out = render([{"name": "fill", "lang": lang, "parts": []}], spad_words=64)
        self.assertIn("void fill(uint32_t * p0)", out)
        self.assertIn("p0[i] = cgracc_out_buf[", out)
        self.assertNotIn("q_dec(p0[i]", out)

    def test_mixed_struct_fields_are_marshalled(self):
        from cgracc.hostgen import render
        text = """
%struct.p = type { double, i32 }

define dso_local void @f(%struct.p* %0) {
  %2 = getelementptr inbounds %struct.p, %struct.p* %0, i64 0, i32 0
  store double 1.000000e+00, double* %2, align 8
  %3 = getelementptr inbounds %struct.p, %struct.p* %0, i64 0, i32 1
  store i32 3, i32* %3, align 4
  ret void
}
"""
        lang = self._lang(text, "f")
        self.assertEqual(lang.struct_params, {})
        self.assertEqual(lang.struct_fields["%0"], [(0, 0, "f64"), (1, 8, "i32")])
        out = render([{"name": "f", "lang": lang, "parts": []}], spad_words=64)
        self.assertIn("*(double *)((char *)p0 + 0) = q_dec(", out)
        self.assertIn("*(uint32_t *)((char *)p0 + 8) = cgracc_out_buf[", out)


class TestI64StructField(unittest.TestCase):
    """结构体里的 i64 字段占两个字：trunc 取低字、lshr 32 取高字。"""

    TEXT = """
%struct.s = type { i32, i64 }

define dso_local void @rd(%struct.s* %0, i32* %1) {
  %2 = getelementptr inbounds %struct.s, %struct.s* %0, i64 0, i32 1
  %3 = load i64, i64* %2, align 8
  %4 = trunc i64 %3 to i32
  store i32 %4, i32* %1, align 4
  %5 = lshr i64 %3, 32
  %6 = trunc i64 %5 to i32
  %7 = getelementptr inbounds i32, i32* %1, i64 1
  store i32 %6, i32* %7, align 4
  ret void
}
"""

    def test_i64_field_split_into_words(self):
        from cgracc.frontend.execute import execute
        types = parse_types(self.TEXT)
        sig, body = extract_function(self.TEXT, "rd")
        lang = lower_function(sig, body, "rd", types=types)
        self.assertEqual(lang.struct_fields["%0"], [(0, 0, "i32"), (1, 8, "i64")])
        self.assertEqual(lang.input_words["%0"], 3)
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        base, ob = lang.inputs["%0"], lang.outputs["%1"]
        spad[base + 1], spad[base + 2] = 0x12345678, 0x0BADF00D
        execute(lang.nodes, spad)
        self.assertEqual(spad[ob], 0x12345678)
        self.assertEqual(spad[ob + 1], 0x0BADF00D)

    def test_i64_field_marshalling(self):
        from cgracc.hostgen import render
        types = parse_types(self.TEXT)
        sig, body = extract_function(self.TEXT, "rd")
        lang = lower_function(sig, body, "rd", types=types)
        out = render([{"name": "rd", "lang": lang, "parts": []}], spad_words=64)
        self.assertIn("(const uint64_t *)((const char *)p0 + 8)", out)
        self.assertIn(">> 32", out)


if __name__ == "__main__":
    unittest.main(verbosity=2)
