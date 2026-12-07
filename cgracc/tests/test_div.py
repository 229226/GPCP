"""整数除法/取余：sdiv/srem/udiv/urem（手写 IR + Emitter 原语，不依赖 clang）。

硬件 shr 是算术右移（向 -∞ 取整），而 C/LLVM 的 sdiv 是向零取整。测试卡住：
  - 除数是 2 的幂（定点域里整数的唯一可负担除法）；
  - 负数除不尽时必须补 1（否则 -7/2 会算成 -4）；
  - srem 的余数符号跟随被除数；
  - 除数是单点标量参数（运行期配置 qm 固定值）时按常量特化。
"""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from cgracc.frontend.execute import execute                  # noqa: E402
from cgracc.frontend.llvm import lower_function              # noqa: E402


def s32(x: int) -> int:
    x &= 0xFFFFFFFF
    return x - (1 << 32) if x & 0x80000000 else x


SIG = ("define dso_local void @k(i32* nocapture readonly %0, "
       "i32* nocapture writeonly %1) {")


def lowered(body: str, ranges=None):
    return lower_function(SIG, body.strip().splitlines() + ["ret void"],
                          "k", ranges=ranges)


def run_one(lang, x: int) -> int:
    spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
    spad[lang.inputs["%0"]] = s32(x)
    execute(lang.nodes, spad)
    return spad[lang.outputs["%1"]]


XS = [0, 1, -1, 2, -2, 7, -7, 15, -15, 100, -100, 0x12345678, -0x12345678]


def c_div(a: int, b: int) -> int:
    """C 的整数除法：向零取整。"""
    q = abs(a) // abs(b)
    return -q if (a < 0) != (b < 0) else q


class TestDivPow2(unittest.TestCase):
    def test_sdiv_const_pow2(self):
        for k in (1, 2, 3, 8):
            den = 1 << k
            lang = lowered(f"%3 = load i32, i32* %0\n"
                           f"%4 = sdiv i32 %3, {den}\n"
                           "store i32 %4, i32* %1")
            for x in XS:
                with self.subTest(den=den, x=x):
                    self.assertEqual(s32(run_one(lang, x)), c_div(s32(x), den))

    def test_srem_const_pow2(self):
        for k in (1, 2, 3):
            den = 1 << k
            lang = lowered(f"%3 = load i32, i32* %0\n"
                           f"%4 = srem i32 %3, {den}\n"
                           "store i32 %4, i32* %1")
            for x in XS:
                with self.subTest(den=den, x=x):
                    want = s32(s32(x) - c_div(s32(x), den) * den)
                    self.assertEqual(s32(run_one(lang, x)), want)

    def test_sdiv_single_point_scalar(self):
        """配置参数 qm 收敛到单点时按常量特化。"""
        sig = ("define dso_local void @k(i32* nocapture readonly %0, "
               "i32* nocapture writeonly %1, i32 %2) {")
        from cgracc.frontend.llvm import lower_function
        lang = lower_function(
            sig,
            ["%3 = load i32, i32* %0",
             "%4 = sdiv i32 %3, %2",
             "store i32 %4, i32* %1", "ret void"],
            "k", ranges={"%2": (4, 4)})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        for x in XS:
            spad[lang.inputs["%0"]] = s32(x)
            spad[lang.scalars["%2"]] = 4
            execute(lang.nodes, spad)
            self.assertEqual(s32(spad[lang.outputs["%1"]]), c_div(s32(x), 4))

    def test_sdiv_variable_divisor_rejected(self):
        sig = ("define dso_local void @k(i32* nocapture readonly %0, "
               "i32* nocapture writeonly %1, i32 %2) {")
        from cgracc.frontend.llvm import lower_function
        with self.assertRaises(RuntimeError):
            lower_function(
                sig,
                ["%3 = load i32, i32* %0",
                 "%4 = sdiv i32 %3, %2",
                 "store i32 %4, i32* %1", "ret void"],
                "k", ranges={"%2": (2, 6)})

    def test_non_pow2_divisor_rejected(self):
        with self.assertRaises(RuntimeError):
            lowered("%3 = load i32, i32* %0\n"
                    "%4 = sdiv i32 %3, 3\n"
                    "store i32 %4, i32* %1")


SIG_D2I = "define dso_local void @k(double* %0, i32* %1) {"


class TestFptosiWide(unittest.TestCase):
    """clang 常把 (int)x 降成 fptosi to i64 + trunc to i32；低字取回即向零整数。"""

    def test_fptosi_i64_then_trunc(self):
        from cgracc.frontend.llvm import lower_function
        lang = lower_function(
            SIG_D2I,
            ["%3 = load double, double* %0",
             "%4 = fptosi double %3 to i64",
             "%5 = trunc i64 %4 to i32",
             "store i32 %5, i32* %1", "ret void"],
            "k")
        ia, oa = lang.inputs["%0"], lang.outputs["%1"]
        for x in (3.7, -3.7, 0.0, 127.9, -127.9):
            spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
            spad[ia] = int(round(x * (1 << lang.scales[ia])))
            execute(lang.nodes, spad)
            self.assertEqual(spad[oa] / float(1 << lang.scales[oa]), int(x))


if __name__ == "__main__":
    unittest.main(verbosity=2)
