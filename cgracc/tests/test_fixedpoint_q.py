"""定点 Q 一致性：in-place 写回不能被 store 值的 Q 覆盖 load 的 scale。

真实场景（wl_phy_link 的 h[i] *= w）：同一地址先读后写。若 store 用一个更高的
Q 覆盖 lang.scales，主机桩会按新 Q 编码输入，而 DFG 里的 ld 仍按旧 Q 解读，
值被放大 2^(差) 倍；参与 mul 时被 sx16 截断后归零。

另外覆盖：`_common_q` 里精确零操作数（fneg → sub(0, a) 的 0）不能把对齐 Q
拉到 Q_MAX——否则升 Q 再降 Q 时中间 shl 溢出丢精度。
"""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from cgracc.frontend.execute import execute                  # noqa: E402
from cgracc.frontend.llvm import lower_function              # noqa: E402


SIG = "define dso_local void @scale(double* %0, double %1) {"


def run_inplace(body, ranges, xs):
    lang = lower_function(SIG, body, "scale", ranges=ranges)
    ia = lang.inputs["%0"]
    q = lambda a: 1 << lang.scales.get(a, 15)
    spad = {a: int(round(v * q(a))) for a, v in lang.consts.items()}
    for i, x in enumerate(xs):
        spad[ia + i] = int(round(x * q(ia + i)))
    spad[lang.scalars["%1"]] = int(round(0.5 * q(lang.scalars["%1"])))
    execute(lang.nodes, spad)
    return lang, [spad[ia + i] / q(ia + i) for i in range(len(xs))]


class TestInPlaceScale(unittest.TestCase):
    def test_inplace_keeps_load_scale(self):
        # out[i] = in[i] * 0.5，in/out 同一地址（in-place）
        body = [
            "  br label %L",
            "L:",
            "  %i = phi i64 [ 0, %entry ], [ %n, %L ]",
            "  %p = getelementptr inbounds double, double* %0, i64 %i",
            "  %v = load double, double* %p, align 8",
            "  %v2 = fmul double %v, %1",
            "  store double %v2, double* %p, align 8",
            "  %n = add nuw nsw i64 %i, 1",
            "  %c = icmp eq i64 %n, 4",
            "  br i1 %c, label %E, label %L",
            "E:",
            "  ret void",
        ]
        # 输入区间覆盖实际值（±4），Q 落在 sx16 安全区
        lang, got = run_inplace(body, {"%0": [(-4.0, 4.0)] * 4,
                                       "%1": (-1.0, 1.0)},
                                [1.0, 2.0, -3.0, 0.5])
        for g, x in zip(got, [1.0, 2.0, -3.0, 0.5]):
            self.assertAlmostEqual(g, x * 0.5, places=3)
        # 关键：in-place 地址写回后 scale 未被 store 值的 Q 覆盖
        ia = lang.inputs["%0"]
        ld_node = next(n for n in lang.nodes if n["op"] == "ld"
                       and n.get("imm") == ia)
        self.assertEqual(lang.node_q.get(ld_node["id"]), lang.scales[ia])


class TestZeroOperandQ(unittest.TestCase):
    def test_fneg_does_not_inflate_q(self):
        # fneg -> sub(0, a)：零常量不应把公共 Q 拉到 Q_MAX
        body = [
            "  br label %L",
            "L:",
            "  %i = phi i64 [ 0, %entry ], [ %n, %L ]",
            "  %p = getelementptr inbounds double, double* %0, i64 %i",
            "  %v = load double, double* %p, align 8",
            "  %nv = fneg double %v",
            "  %v2 = fmul double %nv, %1",
            "  store double %v2, double* %p, align 8",
            "  %n = add nuw nsw i64 %i, 1",
            "  %c = icmp eq i64 %n, 4",
            "  br i1 %c, label %E, label %L",
            "E:",
            "  ret void",
        ]
        _lang, got = run_inplace(body, {"%0": [(-4.0, 4.0)] * 4,
                                        "%1": (-1.0, 1.0)},
                                 [1.0, 2.0, -3.0, 0.5])
        for g, x in zip(got, [1.0, 2.0, -3.0, 0.5]):
            self.assertAlmostEqual(g, -x * 0.5, places=3)


class TestProfileFolding(unittest.TestCase):
    """profile 区间是抽样界，不能当保证界把 select 折成单边。

    acs_ab 的 4 条样本里 pa[22]/pa[23] 的取值范围恰好不相交，
    6 个 max 被折成 m0，换一组输入 pb[43/49/51] 就反相。
    """

    def test_sampled_ranges_do_not_fold_max(self):
        sig = "define dso_local void @mmax(i32* %0, i32* %1, i32* %2) {"
        body = [
            "  %3 = load i32, i32* %0, align 4",
            "  %4 = load i32, i32* %1, align 4",
            "  %5 = icmp slt i32 %3, %4",
            "  %6 = select i1 %5, i32 %4, i32 %3",
            "  store i32 %6, i32* %2, align 4",
            "  ret void",
        ]
        # site 1/2 = 两次 load：抽样区间不相交（0..1 与 2..3）
        hints = {1: (0, 1), 2: (2, 3)}
        lang = lower_function(sig, body, "mmax", hints=hints)
        self.assertTrue(any(n["op"] == "max" for n in lang.nodes),
                        "抽样区间不得把 select 折成单边")

        # 违反抽样区间的新输入：仍是真 max，不能被样本带偏
        spad = {a: int(v) for a, v in lang.consts.items()}
        spad[lang.inputs["%0"]] = 5
        spad[lang.inputs["%1"]] = 2
        execute(lang.nodes, spad)
        self.assertEqual(spad[lang.outputs["%2"]], 5)


if __name__ == "__main__":
    unittest.main(verbosity=2)
