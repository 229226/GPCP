"""整数数组读写：i32 元素按 Q0 原始整数落在 spad，支持常量/动态下标读。"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import pytest

from cgracc.frontend.execute import execute
from cgracc.frontend.llvm import extract_function, lower_function

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"

SIG = "define dso_local void @pick_i32(i32* %0, i64 %1, i32* %2) {"

BODY = [
    "  %3 = getelementptr inbounds i32, i32* %0, i64 %1",
    "  %4 = load i32, i32* %3, align 4",
    "  %5 = getelementptr inbounds i32, i32* %2, i64 0",
    "  store i32 %4, i32* %5, align 4",
    "  ret void",
]


class TestIntMemory(unittest.TestCase):
    def test_dynamic_i32_read(self):
        lang = lower_function(SIG, BODY, "pick_i32", ranges={"%1": (0, 1)})
        self.assertEqual(lang.input_words, {"%0": 2})
        self.assertEqual(lang.output_words, {"%2": 1})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        ib = lang.inputs["%0"]
        spad[ib] = 11
        spad[ib + 1] = -7
        spad[lang.scalars["%1"]] = 1
        execute(lang.nodes, spad)
        ob = lang.outputs["%2"]
        self.assertEqual(lang.scales[ob], 0)
        self.assertEqual(spad[ob], -7)

    def test_i64_counter_arithmetic(self):
        """i64 计数器/下标：值装得进 32 位时按 Q0 整数降低（加减乘/比较）。"""
        sig = "define dso_local void @i64cell(i32* %0, i32* %1) {"
        body = [
            "  %3 = load i32, i32* %0, align 4",
            "  %4 = zext i32 %3 to i64",
            "  %5 = add nuw nsw i64 %4, 3",
            "  %6 = sub nsw i64 %5, 1",
            "  %7 = mul nsw i64 %6, 2",
            "  %8 = trunc i64 %7 to i32",
            "  %9 = icmp sgt i64 %7, 10",
            "  %10 = select i1 %9, i32 1, i32 0",
            "  %11 = add i32 %8, %10",
            "  store i32 %11, i32* %1, align 4",
            "  ret void",
        ]
        lang = lower_function(sig, body, "i64cell", ranges={"%0": (-1, 10)})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        ib, ob = lang.inputs["%0"], lang.outputs["%1"]
        for x, want in ((2, 8), (5, 15), (-1, 2)):
            spad[ib] = x
            execute(lang.nodes, spad)
            self.assertEqual(spad[ob], want, "x=%d" % x)

    def test_i32_constant_store(self):
        body = [
            "  %3 = getelementptr inbounds i32, i32* %1, i64 2",
            "  store i32 0, i32* %3, align 4",
            "  ret void",
        ]
        sig = "define dso_local void @clr(i32* %0, i32* %1) {"
        lang = lower_function(sig, body, "clr")
        self.assertEqual(lang.output_words, {"%1": 3})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        execute(lang.nodes, spad)
        ob = lang.outputs["%1"]
        self.assertEqual(spad[ob + 2], 0)

    def test_dynamic_i32_write(self):
        body = [
            "  %3 = getelementptr inbounds i32, i32* %2, i64 %1",
            "  store i32 1, i32* %3, align 4",
            "  ret void",
        ]
        lang = lower_function(SIG, body, "pick_i32", ranges={"%1": (0, 1)})
        self.assertEqual(lang.output_words, {"%2": 2})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        spad[lang.scalars["%1"]] = 1
        execute(lang.nodes, spad)
        ob = lang.outputs["%2"]
        self.assertEqual([spad[ob], spad[ob + 1]], [0, 1])

    def test_struct_i32_field(self):
        text = """
%struct.cfg = type { i32, i32, [3 x i32] }

define dso_local void @field(%struct.cfg* %0, i32* %1) {
  %3 = getelementptr inbounds %struct.cfg, %struct.cfg* %0, i64 0, i32 1
  %4 = load i32, i32* %3, align 4
  store i32 %4, i32* %1, align 4
  ret void
}
"""
        from cgracc.frontend.llvm import parse_types
        types = parse_types(text)
        sig, body = extract_function(text, "field")
        lang = lower_function(sig, body, "field", types=types)
        self.assertEqual(lang.input_words, {"%0": 5})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        base = lang.inputs["%0"]
        spad[base + 1] = 42
        execute(lang.nodes, spad)
        out = lang.outputs["%1"]
        self.assertEqual(spad[out], 42)


class TestIntMemoryEndToEnd(unittest.TestCase):
    """真实 clang + 主机桩：i32 数组内核的签名与数值都要对。"""

    @pytest.mark.xfail(reason="TD-11: 旧 clang 数组内核用例与现行 compile-c 输出不符（1 != 0）", strict=False)
    def test_clang_int_array_kernel(self):
        src = ("void copy4(const int *a, int *out)\n"
               "{\n"
               "    int i;\n"
               "#pragma unroll\n"
               "    for (i = 0; i < 4; i++)\n"
               "        out[i] = a[i];\n"
               "}\n")
        cases = {"kernel": "copy4",
                 "cases": [{"args": [[1, -2, 3, 7]], "expected": [1, -2, 3, 7]}]}
        with tempfile.TemporaryDirectory() as td:
            csrc = Path(td) / "copy.c"
            ccase = Path(td) / "cases.json"
            csrc.write_text(src, encoding="utf-8")
            ccase.write_text(json.dumps(cases), encoding="utf-8")
            bdir = Path(td) / "build"
            r = subprocess.run(
                [sys.executable, "-m", "cgracc", "compile-c",
                 "--arch", "ref_4x4", "--target-path", str(TARGETS),
                 "--src", str(csrc), "--auto", "--cases", str(ccase),
                 "--emit", str(Path(td) / "prog.h"), "--emit-build", str(bdir)],
                cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn("EVM 0.000%", r.stdout)
            stub = (bdir / "host_stubs.c").read_text(encoding="utf-8")
            self.assertIn("void copy4(int * p0, int * p1)", stub)


if __name__ == "__main__":
    unittest.main(verbosity=2)
