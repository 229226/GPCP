"""真实 IMEM 编码发射器测试：编码字段、NOP 填充、循环展开、非法操作数。"""
from __future__ import annotations

import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(TARGETS))

from cgracc.archreg import load_arch                          # noqa: E402
from cgracc.ir.dfg import BackEdge, DFG, Node, load_dfg       # noqa: E402
from cgracc.sched.list_sched import ListScheduler             # noqa: E402
from cgracc.sched.modulo import ModuloScheduler               # noqa: E402
from cgracc.emit.base import EmitError                        # noqa: E402
from ref_4x4.emitter import unpack_inst                       # noqa: E402


def parse_words(header: str) -> list[int]:
    body = header.split("= {", 1)[1].split("};", 1)[0]
    return [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{8})u", body)]


class TestImemEmitter(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.model, cls.emitter = load_arch("ref_4x4", TARGETS)

    def test_fields_and_nop_fill(self):
        dfg = load_dfg(ROOT / "examples" / "imem_dot.json")
        sched = ListScheduler().schedule(dfg, self.model)
        header = self.emitter.emit(sched, dfg, self.model)
        words = parse_words(header)
        self.assertEqual(len(words), sched.cycles() * 16)

        for slot in sched.slots:
            inst = unpack_inst(words[slot.cycle * 16 + slot.unit])
            node = dfg.node(slot.node)
            self.assertEqual(inst["op"], {"mul": 4, "ld": 0xE, "st": 0xF}[node.op])
            if node.dst:
                self.assertEqual(inst["dst"], int(node.dst[1:]))
            if node.imm is not None:
                self.assertEqual(inst["imm"], node.imm)

        # m0 = mul(r0, r1) -> r2
        m0 = sched.slot("m0")
        inst = unpack_inst(words[m0.cycle * 16 + m0.unit])
        self.assertEqual((inst["src_a"], inst["src_b"], inst["dst"]), (0, 1, 2))
        # st0 = st(r3) -> spad[1]
        st0 = sched.slot("st0")
        inst = unpack_inst(words[st0.cycle * 16 + st0.unit])
        self.assertEqual((inst["src_a"], inst["dst"], inst["imm"]), (3, 0, 1))

        used = {(s.cycle, s.unit) for s in sched.slots}
        for cyc in range(sched.cycles()):
            for unit in range(16):
                if (cyc, unit) not in used:
                    self.assertEqual(words[cyc * 16 + unit], 0, f"({cyc},{unit}) 应为 NOP")

    def test_loop_is_unrolled(self):
        dfg = load_dfg(ROOT / "examples" / "imem_loop.json")
        sched = ModuloScheduler().schedule(dfg, self.model)
        # mul->mac 有寄存器依赖，PE 私有寄存器堆 -> 同 PE -> 每迭代 2 拍
        self.assertEqual(sched.ii, 2)
        header = self.emitter.emit(sched, dfg, self.model)
        words = parse_words(header)
        total = sched.total_cycles(dfg.trip_count)
        self.assertEqual(total, 3 * 2 + 2)         # (4-1)*2 + span 2
        self.assertEqual(len(words), total * 16)

        # 第 k 次迭代：mul 在 2k 拍，mac 在 2k+1 拍，同一 PE
        mul = sched.slot("mul")
        mac = sched.slot("mac")
        self.assertEqual(mul.unit, mac.unit)
        for it in range(4):
            inst = unpack_inst(words[(it * 2 + mul.cycle) * 16 + mul.unit])
            self.assertEqual(inst["op"], 4)
            inst = unpack_inst(words[(it * 2 + mac.cycle) * 16 + mac.unit])
            self.assertEqual(inst["op"], 5)        # mac，dst 字段为 0
            self.assertEqual(inst["dst"], 0)
        # 最后一拍只有第 4 次迭代的 mac（同一颗 PE），没有残留的 mul
        last = total - 1
        self.assertEqual(unpack_inst(words[last * 16 + mul.unit])["op"], 5)

    def test_illegal_operand_rejected(self):
        dfg = load_dfg(ROOT / "examples" / "loop_dot.json")   # 输入是 x / c，无法编码
        sched = ModuloScheduler().schedule(dfg, self.model)
        with self.assertRaises(EmitError):
            self.emitter.emit(sched, dfg, self.model)

    def test_header_symbols(self):
        dfg = load_dfg(ROOT / "examples" / "imem_dot.json")
        sched = ListScheduler().schedule(dfg, self.model)
        header = self.emitter.emit(sched, dfg, self.model)
        self.assertIn("#define IMEM_DOT_PROG_CYCLES", header)
        self.assertIn("static const unsigned int imem_dot_prog[", header)
        # 存储访问点由编译器导出，C 侧不再写死 bank/word
        self.assertIn("#define IMEM_DOT_ST0_BANK 0", header)
        self.assertIn("#define IMEM_DOT_ST0_WORD 1", header)

    def test_multi_run_header(self):
        """1024 次迭代装不进 512 拍 -> 拆成 4 次 run，每次展开 256 次。"""
        dfg = DFG("imem_long", (
            Node("mul", "mul", ("r0", "r1"), dst="r2"),
            Node("acc", "mac", ("mul", "r3")),
        ), back_edges=(BackEdge("acc", "acc", 1),), trip_count=1024)
        sched = ModuloScheduler().schedule(dfg, self.model)
        self.assertEqual((sched.trips_per_run, sched.runs), (256, 4))
        header = self.emitter.emit(sched, dfg, self.model)
        self.assertIn("#define IMEM_LONG_PROG_CYCLES 512", header)
        self.assertIn("#define IMEM_LONG_PROG_RUNS 4", header)
        self.assertIn("#define IMEM_LONG_PROG_TRIPS_PER_RUN 256", header)
        words = parse_words(header)
        self.assertEqual(len(words), 512 * 16)

        # 最后一次展开的最后一拍：同 PE 上只有第 256 次迭代的 mac
        mul = sched.slot("mul")
        mac = sched.slot("acc")
        self.assertEqual(mul.unit, mac.unit)
        last = 511
        self.assertEqual(unpack_inst(words[last * 16 + mul.unit])["op"], 5)
        self.assertEqual(unpack_inst(words[510 * 16 + mul.unit])["op"], 4)


    def test_add2_parity_with_rule_mapper(self):
        """与固定的 add2 黄金微码逐字对账（fixture 随项目一起版本化）。"""
        import subprocess
        r = subprocess.run([sys.executable, str(ROOT / "tools" / "compare_add2.py")],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("0 差异", r.stdout)


class TestMultiKernel(unittest.TestCase):
    """M7：整文件扫描 + 多内核头文件（不依赖 clang，用合成 IR / Lang）。"""

    @classmethod
    def setUpClass(cls):
        cls.model, cls.emitter = load_arch("ref_4x4", TARGETS)

    def test_iter_functions_skips_declarations(self):
        from cgracc.frontend.llvm import calls_in, iter_functions
        ir = """define dso_local void @k1(double* %0) {
  %2 = fmul double 1.0, 2.0
  ret void
}
declare void @ext()
define dso_local double @host(double* %0) {
  %2 = call double @k1(double* %0)
  ret double %2
}
"""
        funcs = list(iter_functions(ir))
        self.assertEqual([f[2] for f in funcs], ["k1", "host"])
        self.assertEqual(calls_in(funcs[1][1]), ["k1"])

    def _lang(self, q_in: int, q_out: int):
        from cgracc.frontend.lower import Lang
        lang = Lang()
        lang.inputs, lang.input_words = {"%0": 0}, {"%0": 8}
        lang.outputs, lang.output_words = {"%1": 32}, {"%1": 1}
        lang.scales = {4 * i: q_in for i in range(8)}
        lang.scales[32] = q_out
        return lang

    def test_multi_header_exports_abi_per_kernel(self):
        dfg = load_dfg(ROOT / "examples" / "imem_dot.json")
        sched = ListScheduler().schedule(dfg, self.model)
        text = self.emitter.emit_multi(
            [{"name": "k_a", "lang": self._lang(14, 27), "parts": [(dfg, sched)]},
             {"name": "k_b", "lang": self._lang(12, 25), "parts": [(dfg, sched)]}],
            self.model, name="multi")
        # 每个内核独立前缀、独立 ABI 数字，主机不需要写死任何地址
        for macro in ("K_A", "K_B"):
            self.assertIn(f"#define {macro}_IN_P0_BASE 0", text)
            self.assertIn(f"#define {macro}_OUT_P1_BASE 32", text)
            self.assertIn(f"static const signed char k_a_in_p0_q[8] = {{14"
                          if macro == "K_A" else
                          f"static const signed char k_b_in_p0_q[8] = {{12", text)
            self.assertIn(f"#define {macro}_SEGMENTS 1", text)
        self.assertIn("static const unsigned int k_a_prog[", text)
        self.assertIn("static const unsigned int k_b_prog[", text)
        self.assertIn("#ifndef MULTI_KERNELS_H", text)
        # 每段拍数与偏移一致
        self.assertIn("k_a_seg_cycles[1] = {%d}" % sched.cycles(), text)
        self.assertIn("k_a_seg_offset[1] = {0}", text)


class TestDynamicIndex(unittest.TestCase):
    """M8：运行期下标 → 固定地址读 + 选择链；写回必须明确拒绝。"""

    SIG = ("define dso_local void @pick8(double* nocapture readonly %0, "
           "i64 %1, double* nocapture %2) {")
    BODY = [
        "  %4 = getelementptr inbounds double, double* %0, i64 %1",
        "  %5 = load double, double* %4, align 8",
        "  store double %5, double* %2, align 8",
        "  ret void",
    ]

    def test_gather_expands_to_select_chain(self):
        from cgracc.frontend.llvm import lower_function
        lang = lower_function(self.SIG, self.BODY, "pick8",
                              ranges={"%0": [(-4.0, 4.0)] * 8, "%1": (0.0, 7.0)})
        ops = [n["op"] for n in lang.nodes]
        # 8 个固定地址读 + 1 个下标 + 7 个整数常量 + 1 个全 1 掩码常量
        self.assertEqual(ops.count("ld"), 8 + 1 + 7 + 1)
        self.assertEqual(ops.count("shr"), 7)
        self.assertEqual(lang.scalars["%1"], 9)        # 输入 8 字 @0、输出 1 字 @8
        self.assertEqual(lang.scales[9], 0)            # 下标按 Q0（原始整数）传
        self.assertEqual(lang.input_words["%0"], 8)    # 数组按观察到的最大下标开区间

    def test_unknown_index_range_is_rejected(self):
        from cgracc.frontend.llvm import lower_function
        with self.assertRaises(RuntimeError):
            lower_function(self.SIG, self.BODY, "pick8")
        # 第 1 遍（没有向量）允许先按 [0,0] 编出来跑 profile
        lang = lower_function(self.SIG, self.BODY, "pick8", lenient=True)
        self.assertTrue(any("动态下标范围未知" in n for n in lang.notes))

    def test_dynamic_store_is_predicated(self):
        from cgracc.frontend.execute import execute
        from cgracc.frontend.llvm import lower_function
        sig = ("define dso_local void @scatter8(double %0, i64 %1, "
               "double* nocapture %2) {")
        body = [
            "  %4 = getelementptr inbounds double, double* %2, i64 %1",
            "  store double %0, double* %4, align 8",
            "  ret void",
        ]
        lang = lower_function(sig, body, "scatter8", ranges={"%1": (0, 1)})
        self.assertEqual(lang.output_words, {"%2": 2})
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        src = lang.scalars["%0"]
        spad[src] = int(round(0.5 * (1 << lang.scales[src])))
        spad[lang.scalars["%1"]] = 1
        execute(lang.nodes, spad)
        ob = lang.outputs["%2"]
        self.assertEqual(spad[ob], 0)
        self.assertAlmostEqual(spad[ob + 1] / float(1 << lang.scales[ob + 1]), 0.5,
                               places=4)


class TestUnsupportedIR(unittest.TestCase):
    """无法降低的语句必须明确拒绝，不能静默变成“空内核”或错误地址。"""

    def test_i64_store_is_rejected(self):
        from cgracc.frontend.llvm import lower_function
        sig = "define dso_local void @init(double* %0) {"
        body = ["  store i64 500, i64* %1, align 8", "  ret void"]
        with self.assertRaises(RuntimeError) as cm:
            lower_function(sig, body, "init")
        self.assertIn("未支持的 IR 指令", str(cm.exception))

    def test_unresolvable_pointer_is_rejected(self):
        from cgracc.frontend.llvm import lower_function
        sig = "define dso_local void @bad(double* %0) {"
        body = ["  %2 = load double, double* %1, align 8", "  ret void"]
        with self.assertRaises(RuntimeError) as cm:
            lower_function(sig, body, "bad")
        self.assertIn("spad", str(cm.exception))

    def test_immediate_store_is_supported(self):
        from cgracc.frontend.llvm import lower_function
        sig = "define dso_local void @setc(double* %0) {"
        body = ["  store double 1.5, double* %0, align 8", "  ret void"]
        lang = lower_function(sig, body, "setc")
        self.assertEqual(lang.outputs, {"%0": 0})
        self.assertEqual([n["op"] for n in lang.nodes].count("st"), 1)


if __name__ == "__main__":
    unittest.main(verbosity=2)
