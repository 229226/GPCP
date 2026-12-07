"""结构化控制流与整数/转换算子：if/else+phi、指针 select、整数比较、fptosi/sitofp。"""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from cgracc.frontend.execute import execute
from cgracc.frontend.llvm import compile_c_scan, lower_function

ROOT = Path(__file__).resolve().parents[1]
CFIX = ROOT / "tests" / "fixtures" / "c"


def lower_all():
    with tempfile.TemporaryDirectory() as td:
        ll = str(Path(td) / "control.ll")
        kernels, hosts, meta = compile_c_scan(
            str(CFIX / "src" / "control.c"), ll, [str(CFIX / "include")])
    return kernels, hosts, meta


def spad_of(lang, arrays, scalars):
    """按每个地址自己的 Q 装输入；scalars 是 Q0 原始整数。"""
    spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
    bases = dict(lang.inputs)
    bases.update(lang.outputs)
    for name, arr in arrays.items():
        base = bases[name]
        for i, v in enumerate(arr):
            spad[base + i] = int(round(v * (1 << lang.scales.get(base + i, 0))))
    for name, v in scalars.items():
        spad[lang.scalars[name]] = int(v)
    return spad


def read_out(lang, name, n, spad):
    base = lang.outputs[name]
    return [spad[base + i] / float(1 << lang.scales[base + i]) for i in range(n)]


class TestControlFlowLowering(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        kernels, hosts, meta = lower_all()
        cls.kernels = dict(kernels)
        cls.hosts = hosts
        cls.meta = meta

    def test_all_three_functions_are_kernels(self):
        self.assertEqual(sorted(self.kernels),
                         ["branch_pick", "isel4", "pick4", "quantize4"])
        self.assertEqual(self.hosts, [])
        for name in self.kernels:
            self.assertEqual(self.meta[name]["blockers"], [], name)

    def test_if_else_phi(self):
        lang = self.kernels["branch_pick"]
        # 裸编译没有 profile，输入区间按 ±1 估计；测试值必须落在这个约定内
        a, b = [0.25, 0.5, -0.75, 1.0], [0.5, -0.5, 0.25, -1.0]
        for sel, want in ((1, [0.5, 1.0, -1.5, 2.0]),
                          (0, [1.5, 0.5, 1.25, 0.0])):
            spad = spad_of(lang, {"%0": a, "%1": b}, {"%3": sel})
            execute(lang.nodes, spad)
            got = read_out(lang, "%2", 4, spad)
            for g, w in zip(got, want):
                self.assertAlmostEqual(g, w, places=4)

    def test_pointer_select(self):
        lang = self.kernels["pick4"]
        a, b = [0.25, -0.5, 0.75, -1.0], [0.5, 0.25, -0.25, 1.0]
        for sel, want in ((1, a), (0, b)):
            spad = spad_of(lang, {"%0": a, "%1": b}, {"%3": sel})
            execute(lang.nodes, spad)
            got = read_out(lang, "%2", 4, spad)
            for g, w in zip(got, want):
                self.assertAlmostEqual(g, w, places=4)

    def test_fptosi_truncates_toward_zero(self):
        lang = self.kernels["quantize4"]
        x = [0.3, -0.7, 0.25, -0.4]
        spad = spad_of(lang, {"%0": x}, {})
        execute(lang.nodes, spad)
        got = read_out(lang, "%1", 4, spad)
        # (int)(x*4) 向零截断：1, -2, 1, -1；再 +0.5
        for g, w in zip(got, [1.5, -1.5, 1.5, -0.5]):
            self.assertAlmostEqual(g, w, places=3)

    def test_loop_still_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "loop.c"
            src.write_text("void f(double *x, int n){ int i; for(i=0;i<n;i++) x[i]=x[i]+1.0; }\n",
                           encoding="utf-8")
            ll = str(Path(td) / "loop.ll")
            kernels, hosts, _ = compile_c_scan(str(src), ll)
            self.assertEqual(kernels, [])
            self.assertIn("循环", hosts[0][1])


class TestSelectAndRanges(unittest.TestCase):
    def test_int_select_with_immediate(self):
        """select i1 %c, i32 %v, i32 100：立即数分支也要能解析成 Q0 整数。"""
        lang = TestControlFlowLowering.kernels["isel4"]
        for limit, want in ((0, [5, 100, 100, 3]), (10, [100, 100, 100, 100])):
            spad = spad_of(lang, {"%0": [5, -2, 0, 3]}, {"%2": limit})
            execute(lang.nodes, spad)
            got = [int(round(v)) for v in read_out(lang, "%1", 4, spad)]
            self.assertEqual(got, want)

    def test_clamp_select_folds_when_arm_unreachable(self):
        """x 的区间是 ±1 时，`x > 700 ? 700 : x` 这类钳位分支恒假，应当直接折叠。"""
        sig = "define dso_local void @clamp(double* %0, double* %1) {"
        body = [
            "  %2 = load double, double* %0, align 8",
            "  %3 = fcmp ogt double %2, 7.000000e+02",
            "  %4 = select i1 %3, double 7.000000e+02, double %2",
            "  %5 = fcmp olt double %4, -7.000000e+02",
            "  %6 = select i1 %5, double -7.000000e+02, double %4",
            "  store double %6, double* %1, align 8",
            "  ret void",
        ]
        lang = lower_function(sig, body, "clamp")
        # 两条 select 都被折叠：写回直接取载入值，不再有掩码选择链
        self.assertEqual(lang.nodes[-1]["op"], "st")
        self.assertEqual(lang.nodes[-1]["inputs"], [lang.nodes[0]["id"]])
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        ib, ob = lang.inputs["%0"], lang.outputs["%1"]
        for x in (0.25, -0.75, 1.0):
            spad[ib] = int(round(x * (1 << lang.scales[ib])))
            execute(lang.nodes, spad)
            self.assertAlmostEqual(spad[ob] / float(1 << lang.scales[ob]), x, places=4)


class TestThreePredPhi(unittest.TestCase):
    """if / else-if / else 链：汇合块有 3 个前驱，嵌套层逐级 select 组合。"""

    SIG = "define dso_local void @pick3(double* %0, double* %1, i32 %2) {"
    BODY = [
        "  %4 = load double, double* %0, align 8",
        "  %5 = icmp sgt i32 %2, 0",
        "  br i1 %5, label %pos, label %nonpos",
        "pos:",
        "  %6 = fmul double %4, 2.000000e+00",
        "  br label %merge",
        "nonpos:",
        "  %7 = icmp slt i32 %2, 0",
        "  br i1 %7, label %neg, label %merge",
        "neg:",
        "  %8 = fmul double %4, 3.000000e+00",
        "  br label %merge",
        "merge:",
        "  %9 = phi double [ %6, %pos ], [ %4, %nonpos ], [ %8, %neg ]",
        "  store double %9, double* %1, align 8",
        "  ret void",
    ]

    def test_three_way_select(self):
        lang = lower_function(self.SIG, self.BODY, "pick3")
        for sel, want in ((1, 1.0), (0, 0.5), (-1, 1.5)):
            spad = spad_of(lang, {"%0": [0.5]}, {"%2": sel})
            execute(lang.nodes, spad)
            got = read_out(lang, "%1", 1, spad)
            self.assertAlmostEqual(got[0], want, places=4)


class TestConstantDivision(unittest.TestCase):
    """常量除数直接折成精确倒数：倒数初值公式只覆盖 [0.0625, 2]。"""

    SIG = "define dso_local void @divc(double* %0, double* %1) {"

    def _run(self, divisor: float, x: float) -> float:
        body = [
            "  %2 = load double, double* %0, align 8",
            "  %3 = fdiv double %2, " + repr(divisor),
            "  store double %3, double* %1, align 8",
            "  ret void",
        ]
        lang = lower_function(self.SIG, body, "divc")
        spad = spad_of(lang, {"%0": [x]}, {})
        execute(lang.nodes, spad)
        return read_out(lang, "%1", 1, spad)[0]

    def test_divisor_above_two(self):
        for divisor, x in ((3.0, 0.25), (18.0, 0.25), (1.5, 0.25), (0.5, 0.25)):
            self.assertAlmostEqual(self._run(divisor, x), x / divisor, places=4)


if __name__ == "__main__":
    unittest.main(verbosity=2)
