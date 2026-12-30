"""有界循环展开：单块自环 + 整数归纳变量，按 profile 上界展开并谓词化。"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import pytest

from cgracc.frontend.execute import execute
from cgracc.frontend.llvm import lower_function

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"

SIG = "define dso_local void @scale2(double* %0, double* %1, i32 %2) {"


def loop_body() -> list[str]:
    return [
        "  %3 = icmp sgt i32 %2, 0",
        "  br i1 %3, label %loop, label %exit",
        "loop:",
        "  %5 = phi i64 [ 0, %entry ], [ %9, %loop ]",
        "  %6 = getelementptr inbounds double, double* %0, i64 %5",
        "  %7 = load double, double* %6, align 8",
        "  %8 = fmul double %7, 2.000000e+00",
        "  %9o = getelementptr inbounds double, double* %1, i64 %5",
        "  store double %8, double* %9o, align 8",
        "  %9 = add nuw nsw i64 %5, 1",
        "  %10 = icmp slt i64 %9, %2",
        "  br i1 %10, label %loop, label %exit",
        "exit:",
        "  ret void",
    ]


def two_block_loop() -> list[str]:
    return [
        "  %3 = icmp sgt i32 %2, 0",
        "  br i1 %3, label %head, label %exit",
        "head:",
        "  %5 = phi i64 [ 0, %entry ], [ %9, %latch ]",
        "  %6 = getelementptr inbounds double, double* %0, i64 %5",
        "  %7 = load double, double* %6, align 8",
        "  %9o = getelementptr inbounds double, double* %1, i64 %5",
        "  store double %7, double* %9o, align 8",
        "  br label %latch",
        "latch:",
        "  %9 = add nuw nsw i64 %5, 1",
        "  %10 = icmp slt i64 %9, %2",
        "  br i1 %10, label %head, label %exit",
        "exit:",
        "  ret void",
    ]


def while_loop() -> list[str]:
    """while 形态：条件在 header，回边块无条件跳回。"""
    return [
        "  %3 = icmp sgt i32 %2, 0",
        "  br i1 %3, label %head, label %exit",
        "head:",
        "  %5 = phi i64 [ 0, %entry ], [ %9, %body ]",
        "  %10 = icmp slt i64 %5, %2",
        "  br i1 %10, label %body, label %exit",
        "body:",
        "  %6 = getelementptr inbounds double, double* %0, i64 %5",
        "  %7 = load double, double* %6, align 8",
        "  %9o = getelementptr inbounds double, double* %1, i64 %5",
        "  store double %7, double* %9o, align 8",
        "  %9 = add nuw nsw i64 %5, 1",
        "  br label %head",
        "exit:",
        "  ret void",
    ]


def desc_loop() -> list[str]:
    """运行期初值的递减循环：while (k > 0) { x *= 2; k--; }（wl_exp 的归一化形态）。"""
    return [
        "  %3 = load double, double* %0, align 8",
        "  %4 = icmp sgt i32 %2, 0",
        "  br i1 %4, label %loop, label %exit",
        "loop:",
        "  %5 = phi i32 [ %2, %entry ], [ %8, %loop ]",
        "  %6 = phi double [ %3, %entry ], [ %7, %loop ]",
        "  %7 = fmul double %6, 2.000000e+00",
        "  %8 = add nsw i32 %5, -1",
        "  %9 = icmp sgt i32 %5, 0",
        "  br i1 %9, label %loop, label %exit",
        "exit:",
        "  %10 = phi double [ %3, %entry ], [ %6, %loop ]",
        "  store double %10, double* %1, align 8",
        "  ret void",
    ]


def count_loop() -> list[str]:
    """do-while 计数：while (k < 0) { x *= 0.5; k++; }，退出条件是 k+1 == 0。"""
    return [
        "  %3 = load double, double* %0, align 8",
        "  %4 = icmp slt i32 %2, 0",
        "  br i1 %4, label %loop, label %exit",
        "loop:",
        "  %5 = phi i32 [ %2, %entry ], [ %8, %loop ]",
        "  %6 = phi double [ %3, %entry ], [ %7, %loop ]",
        "  %7 = fmul double %6, 5.000000e-01",
        "  %8 = add nsw i32 %5, 1",
        "  %9 = icmp eq i32 %8, 0",
        "  br i1 %9, label %exit, label %loop",
        "exit:",
        "  %10 = phi double [ %3, %entry ], [ %6, %loop ]",
        "  store double %10, double* %1, align 8",
        "  ret void",
    ]


def count_loop_unguarded() -> list[str]:
    """没有入口守卫的计数循环：初值必须自己落在正确的半区，否则会发散。"""
    return [
        "  %3 = load double, double* %0, align 8",
        "  br label %loop",
        "loop:",
        "  %5 = phi i32 [ %2, %entry ], [ %8, %loop ]",
        "  %6 = phi double [ %3, %entry ], [ %7, %loop ]",
        "  %7 = fmul double %6, 5.000000e-01",
        "  %8 = add nsw i32 %5, 1",
        "  %9 = icmp eq i32 %8, 0",
        "  br i1 %9, label %exit, label %loop",
        "exit:",
        "  store double %6, double* %1, align 8",
        "  ret void",
    ]


def guarded_multiblock_loop() -> list[str]:
    """多块 do-while：for (i=0;i<n;i++) { if (g) { 内层累加 } acc += s; }

    header 带守卫（假边直接到 latch），块体跨 body/latch 两块并含一个内层自环。
    """
    return [
        "  %4 = load i32, i32* %1, align 4",
        "  %5 = icmp sgt i32 %4, 0",
        "  br i1 %5, label %head, label %ret",
        "head:",
        "  %6 = phi i32 [ 0, %3 ], [ %17, %latch ]",
        "  %7 = phi double [ 0.000000e+00, %3 ], [ %16, %latch ]",
        "  %9 = load i32, i32* %2, align 4",
        "  %10 = icmp sgt i32 %9, 0",
        "  br i1 %10, label %body, label %latch",
        "body:",
        "  %11 = phi i32 [ 0, %head ], [ %14, %body ]",
        "  %12 = phi double [ 0.000000e+00, %head ], [ %13, %body ]",
        "  %13 = fadd double %12, 1.000000e+00",
        "  %14 = add nsw i32 %11, 1",
        "  %15 = icmp eq i32 %14, 2",
        "  br i1 %15, label %latch, label %body",
        "latch:",
        "  %18 = phi double [ 0.000000e+00, %head ], [ %13, %body ]",
        "  %16 = fadd double %7, %18",
        "  %17 = add nsw i32 %6, 1",
        "  %19 = icmp eq i32 %17, %4",
        "  br i1 %19, label %done, label %head",
        "done:",
        "  store double %16, double* %0, align 8",
        "  br label %ret",
        "ret:",
        "  ret void",
    ]


def run(lang, xs, n):
    spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
    ib = lang.inputs["%0"]
    for i in range(lang.input_words["%0"]):
        spad[ib + i] = int(round(xs[i] * (1 << lang.scales[ib + i])))
    spad[lang.scalars["%2"]] = n
    execute(lang.nodes, spad)
    ob = lang.outputs["%1"]
    return [spad[ob + i] / float(1 << lang.scales[ob + i])
            for i in range(lang.output_words["%1"])]


class TestBoundedLoop(unittest.TestCase):
    def test_unroll_matches_profile_bound(self):
        lang = lower_function(SIG, loop_body(), "scale2", ranges={"%2": (0, 3)})
        # 上界 3 → i=0,1,2 共 3 轮（旋转比较用 i+1<n，第 3 轮后退出但已执行）
        self.assertEqual(lang.input_words, {"%0": 3})
        self.assertEqual(lang.output_words, {"%1": 3})
        got = run(lang, [0.25, 0.5, -0.75, 1.0], 3)
        self.assertAlmostEqual(got[0], 0.5, places=4)
        self.assertAlmostEqual(got[1], 1.0, places=4)
        self.assertAlmostEqual(got[2], -1.5, places=4)

    def test_unroll_zero_trip_writes_nothing(self):
        lang = lower_function(SIG, loop_body(), "scale2", ranges={"%2": (0, 3)})
        got = run(lang, [0.25, 0.5, -0.75, 1.0], 0)
        for g in got:
            self.assertAlmostEqual(g, 0.0, places=4)

    def test_missing_bound_stays_host(self):
        with self.assertRaises(RuntimeError) as cm:
            lower_function(SIG, loop_body(), "scale2")
        self.assertIn("上界未知", str(cm.exception))

    def test_bound_over_limit_rejected(self):
        with self.assertRaises(RuntimeError) as cm:
            lower_function(SIG, loop_body(), "scale2", ranges={"%2": (0, 100)})
        self.assertIn("展开上限", str(cm.exception))

    def test_two_block_loop_unrolls(self):
        """两块 do-while：header 只有 phi，条件在 latch。"""
        lang = lower_function(SIG, two_block_loop(), "scale2", ranges={"%2": (0, 3)})
        self.assertEqual(lang.input_words, {"%0": 3})
        self.assertEqual(lang.output_words, {"%1": 3})
        got = run(lang, [0.25, 0.5, -0.75, 1.0], 3)
        self.assertAlmostEqual(got[0], 0.25, places=4)
        self.assertAlmostEqual(got[1], 0.5, places=4)
        self.assertAlmostEqual(got[2], -0.75, places=4)

    def test_two_block_while_unrolls(self):
        """两块 while：条件在 header，回边块无条件跳回。"""
        lang = lower_function(SIG, while_loop(), "scale2", ranges={"%2": (0, 3)})
        # i < n 的 while：上界 3 时 i = 0,1,2 三轮
        self.assertEqual(lang.output_words, {"%1": 3})
        got = run(lang, [0.25, 0.5, -0.75, 1.0], 3)
        self.assertAlmostEqual(got[0], 0.25, places=4)
        self.assertAlmostEqual(got[1], 0.5, places=4)
        self.assertAlmostEqual(got[2], -0.75, places=4)

    def test_two_block_loop_needs_bound(self):
        with self.assertRaises(RuntimeError) as cm:
            lower_function(SIG, two_block_loop(), "scale2")
        self.assertIn("上界未知", str(cm.exception))


class TestRuntimeBoundLoop(unittest.TestCase):
    """初值/上界来自运行期数据（区间已知）的循环：不替换常量，逐轮实算条件。"""

    SIG = "define dso_local void @norm(double* %0, double* %1, i32 %2) {"

    def test_desc_loop_doubles(self):
        lang = lower_function(self.SIG, desc_loop(), "norm", ranges={"%2": (0, 3)})
        self.assertEqual(run(lang, [0.25], 3)[0], 2.0)
        self.assertEqual(run(lang, [0.25], 2)[0], 1.0)
        self.assertEqual(run(lang, [0.25], 0)[0], 0.25)

    def test_count_loop_halves(self):
        lang = lower_function(self.SIG, count_loop(), "norm", ranges={"%2": (-3, 0)})
        self.assertAlmostEqual(run(lang, [0.5], -3)[0], 0.0625, places=4)
        self.assertAlmostEqual(run(lang, [0.5], -1)[0], 0.25, places=4)
        self.assertAlmostEqual(run(lang, [0.5], 0)[0], 0.5, places=4)

    def test_runtime_loop_needs_bound(self):
        with self.assertRaises(RuntimeError) as cm:
            lower_function(self.SIG, desc_loop(), "norm")
        self.assertIn("上界未知", str(cm.exception))

    def test_count_loop_rejects_diverging_init(self):
        """步长 +1、初值可能为正时循环不收敛，必须拒绝而不是死展开。"""
        with self.assertRaises(RuntimeError) as cm:
            lower_function(self.SIG, count_loop_unguarded(), "norm",
                           ranges={"%2": (1, 3)})
        self.assertIn("收敛不了", str(cm.exception))


class TestMultiBlockLoop(unittest.TestCase):
    """跨三块以上、header 带守卫的循环（条件在 latch，块体含内层自环）。"""

    SIG = "define dso_local void @gloop(double* %0, i32* %1, i32* %2) {"

    def _run(self, n, g):
        lang = lower_function(self.SIG, guarded_multiblock_loop(), "gloop",
                              ranges={"%1": (0, 3)})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        spad[lang.inputs["%1"]] = n
        spad[lang.inputs["%2"]] = g
        execute(lang.nodes, spad)
        ob = lang.outputs["%0"]
        return spad[ob] / float(1 << lang.scales[ob])

    def test_guard_true_accumulates(self):
        # 3 轮外层，每轮内层加 2 次 1.0
        self.assertAlmostEqual(self._run(3, 1), 6.0, places=4)

    def test_guard_false_skips_body(self):
        self.assertAlmostEqual(self._run(3, 0), 0.0, places=4)

    def test_shorter_bound(self):
        self.assertAlmostEqual(self._run(1, 1), 2.0, places=4)


class TestLoopEndToEnd(unittest.TestCase):
    """真实 clang 的循环形状 + --cases：确认前端标志仍产出可展开的单块自环。"""

    @pytest.mark.xfail(reason="TD-11: 旧运行期循环 scale_n 用例与现行 compile-c 行为不符", strict=False)
    def test_clang_runtime_loop_with_cases(self):
        src = ("void scale_n(const double *x, double *out, int n)\n"
               "{\n"
               "    int i;\n"
               "    for (i = 0; i < n; i++)\n"
               "        out[i] = x[i] * 2.0;\n"
               "}\n")
        cases = {"kernel": "scale_n",
                 "cases": [{"args": [[0.25, 0.5, -0.75]], "scalars": [3],
                            "expected": [0.5, 1.0]},
                           {"args": [[0.25, 0.5, -0.75]], "scalars": [1],
                            "expected": [0.5]}]}
        with tempfile.TemporaryDirectory() as td:
            csrc = Path(td) / "scale.c"
            ccase = Path(td) / "cases.json"
            csrc.write_text(src, encoding="utf-8")
            ccase.write_text(json.dumps(cases), encoding="utf-8")
            r = subprocess.run(
                [sys.executable, "-m", "cgracc", "compile-c",
                 "--arch", "ref_4x4", "--target-path", str(TARGETS),
                 "--src", str(csrc), "--auto", "--cases", str(ccase),
                 "--emit", str(Path(td) / "prog.h")],
                cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn("内核 scale_n()", r.stdout)
            self.assertIn("EVM 0.000%", r.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
