"""alloca 局部数组：映射到 spad 暂存区，常量下标，写后读前递。"""
from __future__ import annotations

import unittest

from cgracc.frontend.execute import execute
from cgracc.frontend.llvm import lower_function

SIG = "define dso_local void @scratch4(double* %0, double* %1) {"


def scratch_body(read_first: bool = False) -> list[str]:
    """tmp[4] = x[4]*2；out[4] = tmp[4]+1。

    read_first=True 时在写入之前先读一遍 tmp，用来验证"写后读前递"只在
    写入之后生效（先读到的应该是 spad 里的原值 0）。
    """
    L = ["  %tmp = alloca [4 x double], align 16"]
    for i in range(4):
        L.append("  %%p%d = getelementptr inbounds [4 x double], "
                 "[4 x double]* %%tmp, i64 0, i64 %d" % (i, i))
    if read_first:
        for i in range(4):
            L.append("  %%r%d = load double, double* %%p%d, align 8" % (i, i))
    for i in range(4):
        base = "%0" if i == 0 else "%%i%d" % i
        if i:
            L.append("  %%i%d = getelementptr inbounds double, double* %%0, i64 %d"
                     % (i, i))
        L.append("  %%v%d = load double, double* %s, align 8" % (i, base))
        L.append("  %%w%d = fmul double %%v%d, 2.000000e+00" % (i, i))
        L.append("  store double %%w%d, double* %%p%d, align 8" % (i, i))
    for i in range(4):
        obase = "%1" if i == 0 else "%%o%d" % i
        if i:
            L.append("  %%o%d = getelementptr inbounds double, double* %%1, i64 %d"
                     % (i, i))
        if read_first:
            L.append("  %%s%d = fadd double %%r%d, 1.000000e+00" % (i, i))
        else:
            L.append("  %%r%d = load double, double* %%p%d, align 8" % (i, i))
            L.append("  %%s%d = fadd double %%r%d, 1.000000e+00" % (i, i))
        L.append("  store double %%s%d, double* %s, align 8" % (i, obase))
    L.append("  ret void")
    return L


def run(lang, xs):
    spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
    for i, v in enumerate(xs):
        spad[i] = int(round(v * (1 << lang.scales[i])))
    execute(lang.nodes, spad)
    base = lang.outputs["%1"]
    return [spad[base + i] / float(1 << lang.scales[base + i]) for i in range(4)]


class TestAlloca(unittest.TestCase):
    def test_scratch_array_roundtrip(self):
        lang = lower_function(SIG, scratch_body(), "scratch4")
        self.assertEqual(lang.input_words, {"%0": 4})
        self.assertEqual(lang.output_words, {"%1": 4})
        got = run(lang, [0.25, -0.5, 0.75, -1.0])
        for g, w in zip(got, [1.5, 0.0, 2.5, -1.0]):
            self.assertAlmostEqual(g, w, places=4)

    def test_load_before_store_reads_spad(self):
        lang = lower_function(SIG, scratch_body(read_first=True), "scratch4")
        got = run(lang, [0.25, -0.5, 0.75, -1.0])
        # 先读后写：暂存区初始为 0，结果只剩 +1
        for g in got:
            self.assertAlmostEqual(g, 1.0, places=4)

    def test_dynamic_alloca_rejected(self):
        body = ["  %n = load double, double* %0, align 8",
                "  %a = alloca double, i64 4",
                "  store double %n, double* %a, align 8",
                "  ret void"]
        with self.assertRaises(RuntimeError) as cm:
            lower_function(SIG, body, "scratch4")
        self.assertIn("alloca", str(cm.exception))

    def test_runtime_index_store_is_predicated(self):
        """局部数组的运行时下标写回：对每个候选地址写 select(idx==k, v, old)。"""
        sig = "define dso_local void @scatter4(i64 %0, double* %1) {"
        body = [
            "  %a = alloca [4 x double], align 16",
            "  %p = getelementptr inbounds [4 x double], [4 x double]* %a, "
            "i64 0, i64 %0",
            "  store double 9.000000e+00, double* %p, align 8",
        ]
        for i in range(4):
            body += [
                "  %%q%d = getelementptr inbounds [4 x double], "
                "[4 x double]* %%a, i64 0, i64 %d" % (i, i),
                "  %%v%d = load double, double* %%q%d, align 8" % (i, i),
                "  %%o%d = getelementptr inbounds double, double* %%1, i64 %d" % (i, i),
                "  store double %%v%d, double* %%o%d, align 8" % (i, i),
            ]
        body.append("  ret void")
        lang = lower_function(sig, body, "scatter4")
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        spad[lang.scalars["%0"]] = 2
        execute(lang.nodes, spad)
        out = lang.outputs["%1"]
        got = [spad[out + i] / float(1 << lang.scales[out + i]) for i in range(4)]
        self.assertEqual([round(g, 4) for g in got], [0.0, 0.0, 9.0, 0.0])

    def test_runtime_index_read_from_scratch(self):
        """局部数组的运行期下标读：大小已知，不需要 profile。"""
        sig = "define dso_local void @pick4(double* %0, i64 %1, double* %2) {"
        body = ["  %a = alloca [4 x double], align 16"]
        for i, val in enumerate((1.0, 2.0, 3.0, 4.0)):
            body += [
                "  %%i%d = getelementptr inbounds [4 x double], "
                "[4 x double]* %%a, i64 0, i64 %d" % (i, i),
                "  store double %d.000000e+00, double* %%i%d, align 8" % (val, i),
            ]
        body += [
            "  %p = getelementptr inbounds [4 x double], [4 x double]* %a, "
            "i64 0, i64 %1",
            "  %v = load double, double* %p, align 8",
            "  store double %v, double* %2, align 8",
            "  call void @llvm.lifetime.end.p0i8(i64 32, i8* nonnull %a) #12",
            "  ret void",
        ]
        lang = lower_function(sig, body, "pick4")
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        spad[lang.scalars["%1"]] = 2
        execute(lang.nodes, spad)
        out = lang.outputs["%2"]
        self.assertAlmostEqual(spad[out] / float(1 << lang.scales[out]), 3.0, places=4)

    def test_runtime_index_read_from_scratch_i32(self):
        """i32 局部数组：下标读按 Q0 原始整数。"""
        sig = "define dso_local void @picki(i32* %0, i64 %1, i32* %2) {"
        body = ["  %a = alloca [4 x i32], align 16"]
        for i, val in enumerate((10, 20, 30, 40)):
            body += [
                "  %%i%d = getelementptr inbounds [4 x i32], "
                "[4 x i32]* %%a, i64 0, i64 %d" % (i, i),
                "  store i32 %d, i32* %%i%d, align 4" % (val, i),
            ]
        body += [
            "  %p = getelementptr inbounds [4 x i32], [4 x i32]* %a, i64 0, i64 %1",
            "  %v = load i32, i32* %p, align 4",
            "  store i32 %v, i32* %2, align 4",
            "  ret void",
        ]
        lang = lower_function(sig, body, "picki")
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        spad[lang.scalars["%1"]] = 3
        execute(lang.nodes, spad)
        self.assertEqual(spad[lang.outputs["%2"]], 40)


class TestMemset(unittest.TestCase):
    """llvm.memset 的 bitcast/i8 GEP 链 → 按 spad 字写 0。"""

    SIG = "define dso_local void @zero8(double* %0) {"

    def test_memset_zeroes_words(self):
        body = [
            "  %2 = bitcast double* %0 to i8*",
            "  tail call void @llvm.memset.p0i8.i64("
            "i8* noundef nonnull align 8 dereferenceable(32) %2, i8 0, i64 32, i1 false)",
            "  %3 = getelementptr inbounds double, double* %0, i64 2",
            "  store double 1.000000e+00, double* %3, align 8",
            "  ret void",
        ]
        lang = lower_function(self.SIG, body, "zero8")
        self.assertEqual(lang.output_words, {"%0": 8})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        base = lang.outputs["%0"]
        for k in range(8):
            spad[base + k] = -12345          # 模拟 spad 里的旧数据
        execute(lang.nodes, spad)
        got = [spad[base + k] / float(1 << lang.scales[base + k]) for k in range(8)]
        self.assertEqual([round(g, 6) for g in got],
                         [0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0])

    def test_byte_offset_memset(self):
        """memset 从字节 8 开始：字 2..5 清零，字 0..1 保持原值。"""
        body = [
            "  %2 = bitcast double* %0 to i8*",
            "  %3 = getelementptr inbounds i8, i8* %2, i64 8",
            "  tail call void @llvm.memset.p0i8.i64("
            "i8* align 8 dereferenceable(16) %3, i8 0, i64 16, i1 false)",
            "  ret void",
        ]
        lang = lower_function(self.SIG, body, "zero8")
        self.assertEqual(lang.output_words, {"%0": 6})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        base = lang.outputs["%0"]
        for k in range(6):
            spad[base + k] = 777
        execute(lang.nodes, spad)
        self.assertEqual([spad[base + k] for k in range(6)], [777, 777, 0, 0, 0, 0])


if __name__ == "__main__":
    unittest.main(verbosity=2)
