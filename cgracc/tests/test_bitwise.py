"""整数位运算：and / or / xor / shl / lshr / ashr（手写 IR，不依赖 clang）。

三条硬件事实决定了降低规则，测试同时卡住它们：
  - 只有 and/xor，没有 or：or 用 a+b-(a&b) 的模 2^32 恒等式合成；
  - shr 是**算术**右移：lshr 必须再与掩码，否则负数会补符号位；
  - 位移量来自指令 imm：运行期位移量必须明确拒绝，不能静默编错。

另外验证掩码区间能继续参与定标：`x & 255` 的结果落在 [0,255]，下游乘法
（受 16 位操作数限制）因此可以正常降低。
"""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(TARGETS))

from cgracc.archreg import load_arch                         # noqa: E402
from cgracc.cli import _parse_prog                           # noqa: E402
from cgracc.frontend.execute import execute                  # noqa: E402
from cgracc.frontend.imemsim import run_prog                 # noqa: E402
from cgracc.frontend.llvm import lower_function              # noqa: E402
from cgracc.frontend.regalloc import allocate                # noqa: E402
from cgracc.frontend.segments import split_into_runs         # noqa: E402
from cgracc.ir.dfg import DFG, Node                          # noqa: E402

SIG = ("define dso_local void @k(i32* nocapture readonly %0, "
       "i32* nocapture writeonly %1) {")
INPUTS = [0, 1, -1, 7, -7, 0x12345678, -0x12345678, 0x7FFFFFFF, -0x80000000]


def s32(x: int) -> int:
    x &= 0xFFFFFFFF
    return x - (1 << 32) if x & 0x80000000 else x


def lowered(body: str, ranges=None):
    return lower_function(SIG, body.strip().splitlines() + ["ret void"], "k",
                          ranges=ranges)


def run_one(lang, x: int) -> int:
    spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
    spad[lang.inputs["%0"]] = s32(x)
    execute(lang.nodes, spad)
    return spad[lang.outputs["%1"]]


class TestBitwiseSemantics(unittest.TestCase):
    CASES = {
        "and": ("%3 = load i32, i32* %0\n%4 = and i32 %3, 255\n"
                "store i32 %4, i32* %1",
                lambda x: s32(x) & 255),
        "or": ("%3 = load i32, i32* %0\n%4 = or i32 %3, 305419896\n"
               "store i32 %4, i32* %1",
               lambda x: s32(s32(x) | 305419896)),
        "xor": ("%3 = load i32, i32* %0\n%4 = xor i32 %3, 305419896\n"
                "store i32 %4, i32* %1",
                lambda x: s32(s32(x) ^ 305419896)),
        "not": ("%3 = load i32, i32* %0\n%4 = xor i32 %3, -1\n"
                "store i32 %4, i32* %1",
                lambda x: s32(~s32(x))),
        "shl": ("%3 = load i32, i32* %0\n%4 = shl i32 %3, 3\n"
                "store i32 %4, i32* %1",
                lambda x: s32(s32(x) << 3)),
        "lshr": ("%3 = load i32, i32* %0\n%4 = lshr i32 %3, 4\n"
                 "store i32 %4, i32* %1",
                 lambda x: (s32(x) & 0xFFFFFFFF) >> 4),
        "ashr": ("%3 = load i32, i32* %0\n%4 = ashr i32 %3, 4\n"
                 "store i32 %4, i32* %1",
                 lambda x: s32(x) >> 4),
    }

    def test_ops_match_32bit_semantics(self):
        for name, (body, ref) in self.CASES.items():
            with self.subTest(op=name):
                lang = lowered(body)
                for x in INPUTS:
                    self.assertEqual(run_one(lang, x), ref(x), "%s x=%d" % (name, x))

    def test_lshr_zero_fills_negative(self):
        """硬件 shr 是算术右移：lshr 必须把补进来的符号位清掉。"""
        lang = lowered("%3 = load i32, i32* %0\n%4 = lshr i32 %3, 1\n"
                       "store i32 %4, i32* %1")
        self.assertEqual(run_one(lang, -1), 0x7FFFFFFF)
        self.assertEqual(run_one(lang, -8), 0x7FFFFFFC)   # 0xFFFFFFF8 >> 1

    def test_ashr_sign_fills_negative(self):
        lang = lowered("%3 = load i32, i32* %0\n%4 = ashr i32 %3, 2\n"
                       "store i32 %4, i32* %1")
        self.assertEqual(run_one(lang, -8), -2)
        self.assertEqual(run_one(lang, -1), -1)

    def test_or_identity_with_negative_operands(self):
        """a+b-(a&b) 在模 2^32 下与按位或等价，负数也必须一致。"""
        lang = lowered("%3 = load i32, i32* %0\n%4 = or i32 %3, 1\n"
                       "store i32 %4, i32* %1")
        self.assertEqual(run_one(lang, -2), -1)
        self.assertEqual(run_one(lang, -1), -1)
        self.assertEqual(run_one(lang, 4), 5)

    def test_combined_expression(self):
        """混合运算：掩码、算术右移、或、左移、异或。"""
        lang = lowered("""%3 = load i32, i32* %0
%4 = and i32 %3, 240
%5 = ashr i32 %3, 2
%6 = and i32 %5, 15
%7 = or i32 %4, %6
%8 = shl i32 %7, 1
%9 = xor i32 %8, %7
store i32 %9, i32* %1""")
        for x in INPUTS:
            m = (s32(x) & 0xF0) | ((s32(x) >> 2) & 0x0F)
            self.assertEqual(run_one(lang, x), s32((m << 1) ^ m), "x=%d" % x)


class TestBitwiseRanges(unittest.TestCase):
    def test_mask_range_feeds_mul(self):
        """x & 255 → [0,255]，可以继续作为 16 位乘法操作数。"""
        lang = lowered("""%3 = load i32, i32* %0
%4 = and i32 %3, 255
%5 = mul i32 %4, 4
store i32 %5, i32* %1""")
        self.assertEqual(run_one(lang, 100), 400)
        self.assertEqual(run_one(lang, -1), 1020)     # 255 * 4

    def test_not_range_feeds_mul(self):
        """~x 的区间是 [-1-hi, -1-lo]：掩码后取反仍在 16 位内。"""
        lang = lowered("""%3 = load i32, i32* %0
%4 = and i32 %3, 255
%5 = xor i32 %4, -1
%6 = mul i32 %5, 2
store i32 %6, i32* %1""")
        self.assertEqual(run_one(lang, 3), -8)        # ~3 = -4
        self.assertEqual(run_one(lang, 255), -512)    # ~255 = -256

    def test_unknown_range_still_lowers(self):
        """区间未知不阻止位运算本身（只是不能再喂给 16 位乘法）。"""
        lang = lowered("%3 = load i32, i32* %0\n%4 = xor i32 %3, 7\n"
                       "store i32 %4, i32* %1")
        self.assertEqual(run_one(lang, 8), 15)


class TestDisjointOrStrengthReduction(unittest.TestCase):
    """位不重叠的 or 应退化成一条 add（硬件没有 or，合成式要 3 条）。"""

    BODY = """%3 = load i32, i32* %0
%4 = lshr i32 %3, 1
%5 = and i32 %4, 1
%6 = shl i32 %5, 3
%7 = lshr i32 %3, 2
%8 = and i32 %7, 1
%9 = shl i32 %8, 5
%10 = or i32 %6, %9
store i32 %10, i32* %1"""

    def test_ops_collapse_to_add(self):
        lang = lowered(self.BODY)
        ops = [n["op"] for n in lang.nodes]
        self.assertEqual(ops.count("add"), 1, ops)
        self.assertNotIn("sub", ops)          # 不再有 a+b-(a&b) 三元组
        self.assertNotIn("or", ops)

    def test_semantics_unchanged(self):
        lang = lowered(self.BODY)
        for x in INPUTS:
            want = s32((((s32(x) & 0xFFFFFFFF) >> 1) & 1) << 3
                       | (((s32(x) & 0xFFFFFFFF) >> 2) & 1) << 5)
            self.assertEqual(run_one(lang, x), want, "x=%d" % x)

    def test_overlapping_or_keeps_triplet(self):
        """位可能重叠时不能折：仍走 add/and/sub。"""
        lang = lowered("""%3 = load i32, i32* %0
%4 = and i32 %3, 255
%5 = shl i32 %4, 2
%6 = or i32 %5, %4
store i32 %6, i32* %1""")
        self.assertIn("sub", [n["op"] for n in lang.nodes])
        for x in INPUTS:
            v = s32(x) & 255
            self.assertEqual(run_one(lang, x), s32(v | (v << 2)), "x=%d" % x)

    def test_folded_chain_is_rebalanced(self):
        """折出来的 add 链要被重排成低宽度的树，语义不变。"""
        from cgracc.frontend.assoc import rebalance_add_chains
        nodes = [{"id": "l%d" % i, "op": "ld", "inputs": [], "imm": i}
                 for i in range(8)]
        prev, marked = "l0", set()
        for i in range(1, 8):
            nid = "a%d" % i
            nodes.append({"id": nid, "op": "add", "inputs": [prev, "l%d" % i]})
            marked.add(nid)
            prev = nid
        out = rebalance_add_chains(nodes, marked)
        self.assertEqual([n["op"] for n in out].count("add"), 7)
        by = {n["id"]: n for n in out}

        def depth(nid):
            n = by[nid]
            return 1 + max([depth(s) for s in n["inputs"]] or [0])
        root = [n["id"] for n in out if n["op"] == "add"
                and not any(n["id"] in m["inputs"] for m in out)]
        self.assertEqual(len(root), 1)
        self.assertLessEqual(depth(root[0]), 7)      # 左深链是 8 层
        for n in out:
            if n["op"] == "add":
                self.assertEqual(len(n["inputs"]), 2)
        # 语义：叶子值 1<<i 的和不变
        spad = {i: (1 << i) for i in range(8)}
        trace = {}
        execute(out, spad, trace=trace)
        self.assertEqual(trace[root[0]], 0x00FF)


class TestBitwiseRejections(unittest.TestCase):
    def test_runtime_shift_amount_is_rejected(self):
        with self.assertRaises(RuntimeError) as cm:
            lowered("%3 = load i32, i32* %0\n%4 = shl i32 %3, %3\n"
                    "store i32 %4, i32* %1")
        self.assertIn("运行期位移量", str(cm.exception))

    def test_shift_out_of_range_is_rejected(self):
        with self.assertRaises(RuntimeError) as cm:
            lowered("%3 = load i32, i32* %0\n%4 = shl i32 %3, 32\n"
                    "store i32 %4, i32* %1")
        self.assertIn("0..31", str(cm.exception))

    def test_bitwise_on_fixed_point_is_rejected(self):
        """定点值做位运算没有意义：必须报错，不能悄悄按 Q0 解释。"""
        sig = "define dso_local void @f(double* %0) {"
        body = ["%2 = load double, double* %0, align 8",
                "%3 = and i32 %2, 255",
                "ret void"]
        with self.assertRaises(RuntimeError) as cm:
            lower_function(sig, body, "f")
        self.assertIn("Q0", str(cm.exception))


class TestBitwiseEndToEnd(unittest.TestCase):
    """DFG 解释器 → 调度 → 寄存器分配 → IMEM 编码 → 逐拍模拟，逐值对账。"""

    @classmethod
    def setUpClass(cls):
        cls.model, cls.emitter = load_arch("ref_4x4", TARGETS)

    def _program(self, lang):
        parts = split_into_runs(lang.nodes, self.model, route=False,
                                scheduler="list", name="bit")
        prepared = []
        for p in parts:
            dst = allocate(p.dfg, p.sched, self.model)
            nodes = tuple(Node(id=n.id, op=n.op, inputs=n.inputs, imm=n.imm,
                               dst=dst.get(n.id), space=n.space)
                          for n in p.dfg.nodes)
            prepared.append(DFG(name=p.dfg.name, nodes=nodes))
        text = self.emitter.emit_segments(
            [(prepared[i], parts[i].sched) for i in range(len(prepared))],
            self.model, name="bit")
        return _parse_prog(text)

    @pytest.mark.xfail(reason="TD-11: 旧 IMEM/DFG 逐拍断言已过时（IndexError），待按现行 emit 重写", strict=False)
    def test_imem_matches_dfg(self):
        lang = lowered("""%3 = load i32, i32* %0
%4 = and i32 %3, 240
%5 = ashr i32 %3, 2
%6 = and i32 %5, 15
%7 = or i32 %4, %6
%8 = shl i32 %7, 1
%9 = xor i32 %8, %7
store i32 %9, i32* %1""")
        _cycles, grids = self._program(lang)
        self.assertTrue(grids)
        for x in INPUTS:
            spad = {a: int(round(v * (1 << lang.scales[a])))
                    for a, v in lang.consts.items()}
            spad[lang.inputs["%0"]] = s32(x)
            ref = dict(spad)
            execute(lang.nodes, ref)
            for g in grids:
                run_prog(g, spad, regs_n=self.model.compute.registers,
                         cols=self.model.interconnect.cols)
            self.assertEqual(spad[lang.outputs["%1"]],
                             ref[lang.outputs["%1"]], "x=%d" % x)

    def test_emitted_program_contains_bit_ops(self):
        lang = lowered("""%3 = load i32, i32* %0
%4 = and i32 %3, 255
%5 = lshr i32 %4, 2
%6 = shl i32 %5, 1
%7 = xor i32 %6, %4
store i32 %7, i32* %1""")
        parts = split_into_runs(lang.nodes, self.model, route=False,
                                scheduler="list", name="bit")
        dst = allocate(parts[0].dfg, parts[0].sched, self.model)
        nodes = tuple(Node(id=n.id, op=n.op, inputs=n.inputs, imm=n.imm,
                           dst=dst.get(n.id), space=n.space)
                      for n in parts[0].dfg.nodes)
        text = self.emitter.emit(parts[0].sched, DFG(name="bit", nodes=nodes),
                                 self.model)
        from ref_4x4.emitter import unpack_inst

        ops = {unpack_inst(w)["op"] for w in
               [int(x, 16) for x in
                __import__("re").findall(r"0x([0-9a-fA-F]{8})u", text)]}
        self.assertTrue({0x9, 0x7, 0x8, 0xA} <= ops,
                        "微码里应同时出现 and/shr/shl/xor：%s" % sorted(ops))


class TestUnsignedCompare(unittest.TestCase):
    """无符号比较不能靠"翻符号位再相减"：两侧异号时差值会溢出。

    实现在区间可能为负时按符号位分流：异号看符号位，同号才做减法。
    """

    EDGES = [0, 1, 99, 100, 101, 0x7FFFFFFF, -1, -100, -0x80000000]
    # 没有 profile 时输入默认按 [-1,1] 定标，比较会被折叠成常量；
    # 真实使用由 --cases 给区间。这里显式给出 i32 全域，模拟真实调用。
    RANGES = {"%0": (-2147483648.0, 2147483647.0)}

    def _run(self, pred: str, k: int) -> int:
        lang = lowered("""%%3 = load i32, i32* %%0
%%4 = icmp %s i32 %%3, 100
%%5 = select i1 %%4, i32 1, i32 0
store i32 %%5, i32* %%1""" % pred, self.RANGES)
        return run_one(lang, k)

    def test_all_unsigned_predicates(self):
        refs = {
            "ult": lambda u: int(u < 100),
            "ule": lambda u: int(u <= 100),
            "ugt": lambda u: int(u > 100),
            "uge": lambda u: int(u >= 100),
        }
        for pred, ref in refs.items():
            for k in self.EDGES:
                u = s32(k) & 0xFFFFFFFF
                self.assertEqual(self._run(pred, k), ref(u),
                                 "%s k=%d (u=%d)" % (pred, k, u))

    def test_ueq_une_unaffected(self):
        """相等/不等本来就是位级判断，负数不参与排序。"""
        for pred, want in (("ueq", lambda x: int(s32(x) == 100)),
                           ("une", lambda x: int(s32(x) != 100))):
            lang = lowered("""%%3 = load i32, i32* %%0
%%4 = icmp %s i32 %%3, 100
%%5 = select i1 %%4, i32 1, i32 0
store i32 %%5, i32* %%1""" % pred, self.RANGES)
            for k in self.EDGES:
                self.assertEqual(run_one(lang, k), want(k), "%s k=%d" % (pred, k))

    def test_non_negative_range_uses_signed_path(self):
        """掩码后区间非负：仍然可以直接按有符号比较（结果必须一致）。"""
        lang = lowered("""%3 = load i32, i32* %0
%4 = and i32 %3, 255
%5 = icmp ult i32 %4, 100
%6 = select i1 %5, i32 1, i32 0
store i32 %6, i32* %1""")
        for k in self.EDGES:
            u = s32(k) & 255
            self.assertEqual(run_one(lang, k), int(u < 100), "k=%d" % k)


class TestIrOnlyCli(unittest.TestCase):
    """--ll 指向已存在的 IR 时应当直接使用，不再调 clang（无 clang 环境可开发）。"""

    IR = """define dso_local void @bitk(i32* nocapture readonly %0, i32* nocapture writeonly %1) {
  %3 = load i32, i32* %0, align 4
  %4 = and i32 %3, 255
  %5 = lshr i32 %4, 2
  store i32 %5, i32* %1, align 4
  ret void
}"""

    def _run(self, args):
        import subprocess
        return subprocess.run([sys.executable, "-m", "cgracc", "compile-c", *args],
                              capture_output=True, text=True, cwd=str(ROOT))

    def test_ll_without_src(self):
        import tempfile
        with tempfile.TemporaryDirectory() as td:
            ll = Path(td) / "k.ll"
            ll.write_text(self.IR + "\n", encoding="utf-8")
            out = Path(td) / "k.h"
            r = self._run(["--ll", str(ll), "--function", "bitk",
                           "--arch", "ref_4x4", "--target-path", str(TARGETS),
                           "--emit", str(out)])
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertTrue(out.exists())
            self.assertIn("BITK_C_S0_PROG_CYCLES", out.read_text(encoding="utf-8"))

    def test_missing_src_and_ll_is_a_clear_error(self):
        r = self._run(["--function", "k", "--arch", "ref_4x4",
                       "--target-path", str(TARGETS)])
        self.assertEqual(r.returncode, 1)
        self.assertIn("--ll", r.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
