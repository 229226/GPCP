"""loopstruct 端到端验证：寄存器携带 -> spad 携带 -> 求值 + tiled 模调度。

最小闭环：
  源语义：s = Σ a[i]*b[i]（初值 0，循环后 s 写到 out）
  迭代体（寄存器携带）：mul(lda,ldb); acc = add(acc, mul)   ← acc 自引用
  经 carry_via_spad 变成：ldc=ld[carry]; acc=add(ldc,mul); st[carry]=acc
  1) execute() 按 trip 重放，spad 携带值应等于参考和（验证功能正确）
  2) gpcp_4x4_tiled 上 ModuloScheduler 排出 II，R4/R6/R7 合法
"""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

CGRA = Path(__file__).resolve().parents[1]
PROJ = CGRA.parent
sys.path.insert(0, str(CGRA))

from cgracc.archreg import load_arch                      # noqa: E402
from cgracc.frontend.execute import execute               # noqa: E402
from cgracc.frontend.loopstruct import carry_via_spad, build_loop_plan  # noqa: E402
from cgracc.ir.dfg import DFG, Node                       # noqa: E402
from cgracc.sched.modulo import ModuloScheduler           # noqa: E402
from cgracc.verify.legality import check                  # noqa: E402

N = 4
A_BASE, B_BASE, CARRY, OUT = 0, 8, 16, 24
A = [1, 2, 3, 4]
B = [5, 6, 7, 8]


def _reg_carry_body():
    """寄存器携带的迭代体：acc 自引用（phi 折叠后的形态）。"""
    return [
        {"id": "lda", "op": "ld", "inputs": [], "imm": A_BASE, "loop_idx": True, "space": "spad"},
        {"id": "ldb", "op": "ld", "inputs": [], "imm": B_BASE, "loop_idx": True, "space": "spad"},
        {"id": "mul", "op": "mul", "inputs": ["lda", "ldb"]},
        {"id": "acc", "op": "add", "inputs": ["acc", "mul"]},
    ]


class TestLoopStruct(unittest.TestCase):
    def test_spad_carry_executes_correctly(self):
        body, be = carry_via_spad(_reg_carry_body(), "acc", CARRY)
        self.assertEqual(len(be), 1)
        spad = {}
        for i in range(N):
            spad[A_BASE + i] = A[i]
            spad[B_BASE + i] = B[i]
        spad[CARRY] = 0
        execute(body, spad, trip_count=N)          # loop_idx 让 lda/ldb 每轮 +1
        self.assertEqual(spad[CARRY], sum(A[i] * B[i] for i in range(N)),
                         "spad 携带的累加结果不对")

    def test_full_plan_prologue_body_epilogue(self):
        """init -> body×trip -> epilogue：结果写回 out。"""
        plan = build_loop_plan(_reg_carry_body(), "acc", CARRY, trip=N, out_addr=OUT)
        spad = {}
        for i in range(N):
            spad[A_BASE + i] = A[i]; spad[B_BASE + i] = B[i]
        spad[CARRY] = 0                       # 主机预置初值（动态前缀清零）
        execute(plan.body, spad, trip_count=plan.trip)
        execute(plan.epilogue, spad)          # 尾声只跑一次
        self.assertEqual(spad[OUT], sum(A[i] * B[i] for i in range(N)))

    def test_modulo_schedule_on_tiled(self):
        model, _ = load_arch("gpcp_4x4_tiled",
                             str(PROJ / "GPCP_RTL" / "compiler" / "targets"))
        body, be = carry_via_spad(_reg_carry_body(), "acc", CARRY)
        dfg = DFG(name="dot_body", nodes=tuple(
            Node(id=n["id"], op=n["op"], inputs=tuple(n["inputs"]),
                 imm=n.get("imm"), space=n.get("space"),
                 loop_idx=bool(n.get("loop_idx"))) for n in body),
            back_edges=tuple(be), trip_count=N)
        s = ModuloScheduler().schedule(dfg, model)
        v = check(s, dfg, model)
        self.assertFalse(v, [(x.rule, x.message) for x in v])
        self.assertGreaterEqual(s.ii, 1)
        # 递推链 ldc->acc->stc 必须在同一 PE
        self.assertEqual(len({sl.unit for sl in s.slots}), 1)


if __name__ == "__main__":
    unittest.main()


def _unrolled_dot(K, a0, b0):
    nodes = []
    prev = "init"
    for k in range(K):
        nodes.append({"id": f"la{k}", "op": "ld", "inputs": [], "imm": a0 + k, "space": "spad"})
        nodes.append({"id": f"lb{k}", "op": "ld", "inputs": [], "imm": b0 + k, "space": "spad"})
        nodes.append({"id": f"m{k}", "op": "mul", "inputs": [f"la{k}", f"lb{k}"]})
        nodes.append({"id": f"ac{k}", "op": "add", "inputs": [prev, f"m{k}"]})
        prev = f"ac{k}"
    return nodes, prev


class TestReroll(unittest.TestCase):
    def test_reroll_matches_unrolled_execution(self):
        from cgracc.frontend.loopstruct import reroll_reduction
        K, a0, b0, SEED, CARRY2, OUT2 = 4, 0, 8, 100, 200, 201
        unrolled, last = _unrolled_dot(K, a0, b0)
        unrolled = [{"id": "init", "op": "ld", "inputs": [], "imm": SEED, "space": "spad"}] + unrolled
        unrolled = unrolled + [{"id": "ref_st", "op": "st", "inputs": [last],
                                "imm": OUT2, "space": "spad"}]
        plan = reroll_reduction(unrolled, CARRY2, OUT2)
        self.assertEqual(plan.trip, K)

        def mk():
            sp = {SEED: 7}                      # 初值（模拟 acc 起始）
            for i in range(K):
                sp[a0 + i] = i + 1
                sp[b0 + i] = 2 * (i + 1)
            return sp

        # 参考：直接跑展开图
        sp_ref = mk(); execute(unrolled, sp_ref)
        # 卷回：prologue -> body×trip -> epilogue
        sp_roll = mk()
        execute(plan.prologue, sp_roll)
        execute(plan.body, sp_roll, trip_count=plan.trip)
        execute(plan.epilogue, sp_roll)
        self.assertEqual(sp_roll[OUT2], sp_ref[OUT2],
                         "卷回后的结果与展开执行不一致")


class TestEmitSegments(unittest.TestCase):
    def test_emit_three_programs(self):
        import re
        from cgracc.frontend.loopstruct import reroll_reduction, emit_loop_plan
        model, em = load_arch("gpcp_4x4_tiled",
                              str(PROJ / "GPCP_RTL" / "compiler" / "targets"))
        K, a0, b0, SEED, CARRY, OUT = 4, 0, 8, 100, 110, 111
        nodes = [{"id": "init", "op": "ld", "inputs": [], "imm": SEED, "space": "spad"}]
        prev = "init"
        for k in range(K):
            nodes += [{"id": f"la{k}", "op": "ld", "inputs": [], "imm": a0 + k, "space": "spad"},
                      {"id": f"lb{k}", "op": "ld", "inputs": [], "imm": b0 + k, "space": "spad"},
                      {"id": f"m{k}", "op": "mul", "inputs": [f"la{k}", f"lb{k}"]},
                      {"id": f"ac{k}", "op": "add", "inputs": [prev, f"m{k}"]}]
            prev = f"ac{k}"
        nodes += [{"id": "ref_st", "op": "st", "inputs": [prev], "imm": OUT, "space": "spad"}]
        plan = reroll_reduction(nodes, CARRY, OUT)
        header, steps = emit_loop_plan(plan, model, em, "dot")
        tags = [t for t, *_ in steps]
        self.assertEqual(tags, ["prologue", "body", "epilogue"])
        body = [s for s in steps if s[0] == "body"][0]
        # 硬件循环模型：body 只放一次迭代（tpr=1），trip 交给 loop_ctrl
        self.assertEqual(body[2], 1)
        cyc = dict(re.findall(r"#define DOT_(\w+)_PROG_CYCLES (\d+)", header))
        self.assertIn("BODY", cyc)
        self.assertGreater(int(cyc["BODY"]), 0)


class TestRealDot8(unittest.TestCase):
    """真实 clang 输出（examples/dot8.c 的 dot8_plain）：卷回后与展开执行对拍。"""

    def test_dot8_plain_reroll_equivalent(self):
        import os
        from cgracc.clic import _lower_with_cases
        from cgracc.frontend.loopstruct import reroll_reduction
        old = os.environ.get("CGRA_NO_UNROLL")
        os.environ["CGRA_NO_UNROLL"] = "1"
        try:
            lang = _lower_with_cases(str(CGRA / "examples" / "dot8.c"),
                                     "dot8_plain", "", None, None, "",
                                     includes=[str(CGRA / "examples")],
                                     max_unroll=64, hw_loop=False)
        except Exception as e:                     # 没有 clang/WSL 时跳过
            self.skipTest("clang 不可用：%s" % e)
        finally:
            if old is None:
                os.environ.pop("CGRA_NO_UNROLL", None)
            else:
                os.environ["CGRA_NO_UNROLL"] = old
        out = list(lang.outputs.values())[0]
        plan = reroll_reduction(lang.nodes, 100, out)

        def mk():
            sp = {}
            for a, v in lang.consts.items():
                sp[a] = int(round(v * (1 << lang.scales.get(a, 0))))
            for i in range(8):
                sp[0 + i] = i + 1
                sp[8 + i] = 2 * (i + 1)
            return sp

        sp_ref = mk(); execute(lang.nodes, sp_ref)
        sp = mk(); execute(plan.prologue, sp)
        execute(plan.body, sp, trip_count=plan.trip)
        execute(plan.epilogue, sp)
        self.assertEqual(sp[out], sp_ref[out], "真实内核卷回与展开不一致")

    def test_real_stub_generated(self):
        """真实内核：hostgen.render 能为 3 段循环内核生成主机桩。"""
        import os
        from cgracc.clic import _lower_with_cases
        from cgracc.frontend.loopstruct import reroll_reduction, loop_parts
        from cgracc.frontend.segments import Part
        from cgracc import hostgen
        model, em = load_arch("gpcp_4x4_tiled",
                              str(PROJ / "GPCP_RTL" / "compiler" / "targets"))
        old = os.environ.get("CGRA_NO_UNROLL")
        os.environ["CGRA_NO_UNROLL"] = "1"
        try:
            lang = _lower_with_cases(str(CGRA / "examples" / "dot8.c"),
                                     "dot8_plain", "", None, None, "",
                                     includes=[str(CGRA / "examples")],
                                     max_unroll=64, hw_loop=False)
        except Exception as e:
            self.skipTest("clang 不可用：%s" % e)
        finally:
            if old is None: os.environ.pop("CGRA_NO_UNROLL", None)
            else: os.environ["CGRA_NO_UNROLL"] = old
        out = list(lang.outputs.values())[0]
        plan = reroll_reduction(lang.nodes, 100, out)
        parts = [Part([], d, s, "") for d, s in loop_parts(plan, model)]
        segs = [p.cycles for p in parts]
        self.assertEqual(len(segs), 3)
        stub = hostgen.render(
            [{"name": "dot8_plain", "lang": lang, "parts": parts, "segments": segs}],
            spad_words=2048, float32=(getattr(model, "datapath", "int") == "float32"),
            spad_tiles=16, spad_words_per_tile=128)
        self.assertIn("void dot8_plain(", stub)


class TestAccIdSanitize(unittest.TestCase):
    """累加节点叫 acc 时会被 SRC 关键字吞掉（选择子 22）——必须改名，ST 源才是 rN。"""

    def test_acc_renamed_and_st_src_is_reg(self):
        import importlib.util
        from cgracc.frontend.loopstruct import build_loop_plan, loop_parts
        from cgracc.archreg import load_arch
        model, emt = load_arch("gpcp_4x4_tiled",
                               str(PROJ / "GPCP_RTL" / "compiler" / "targets"))
        spec = importlib.util.spec_from_file_location(
            "em4", str(PROJ / "GPCP_RTL" / "compiler" / "targets" / "gpcp_4x4" / "emitter.py"))
        em = importlib.util.module_from_spec(spec); spec.loader.exec_module(em)
        plan = build_loop_plan(_reg_carry_body(), "acc", CARRY, trip=N, out_addr=OUT)
        body_dfg, sched = loop_parts(plan, model)[0]
        ids = {n.id for n in body_dfg.nodes}
        self.assertNotIn("acc", ids, "acc 必须被改名，否则 _sel 当累加器选择子")
        by = {n.id: n for n in body_dfg.nodes}
        st = next(n for n in body_dfg.nodes if n.op == "st")
        w = emt._encode(by[st.id], by, sched, 0, model)
        self.assertLess(em.unpack_inst(w)["src_a"], 16,
                        "ST 的源必须是寄存器 rN，不能是 acc/link 选择子")


class TestMultiAccum(unittest.TestCase):
    def test_two_chains_equivalent(self):
        from cgracc.frontend.loopstruct import reroll_multi
        K = 3
        A0, B0, C0, D0 = 0, 8, 32, 40
        CA, CB, PB, OUT = 100, 101, 102, 16
        nodes = [{"id": "i0", "op": "mov", "inputs": ["imm"], "imm": 0},
                 {"id": "i1", "op": "mov", "inputs": ["imm"], "imm": 0}]
        pa, pb = "i0", "i1"
        for k in range(K):
            nodes += [
                {"id": f"la{k}", "op": "ld", "inputs": [], "imm": A0 + k, "space": "spad"},
                {"id": f"lb{k}", "op": "ld", "inputs": [], "imm": B0 + k, "space": "spad"},
                {"id": f"ma{k}", "op": "mul", "inputs": [f"la{k}", f"lb{k}"]},
                {"id": f"aa{k}", "op": "add", "inputs": [pa, f"ma{k}"]},
                {"id": f"lc{k}", "op": "ld", "inputs": [], "imm": C0 + k, "space": "spad"},
                {"id": f"ld{k}", "op": "ld", "inputs": [], "imm": D0 + k, "space": "spad"},
                {"id": f"mb{k}", "op": "mul", "inputs": [f"lc{k}", f"ld{k}"]},
                {"id": f"ab{k}", "op": "add", "inputs": [pb, f"mb{k}"]},
            ]
            pa, pb = f"aa{k}", f"ab{k}"
        nodes += [{"id": "s0", "op": "st", "inputs": [pa], "imm": OUT, "space": "spad"},
                  {"id": "s1", "op": "st", "inputs": [pb], "imm": OUT + 1, "space": "spad"}]
        plan = reroll_multi(nodes, CA, PB, OUT)
        self.assertEqual(plan.trip, K)

        def mk():
            sp = {}
            for i in range(K):
                sp[A0 + i] = i + 1
                sp[B0 + i] = 2 * (i + 1)
                sp[C0 + i] = i + 2
                sp[D0 + i] = 3 * (i + 2)
            return sp

        sp_ref = mk(); execute(nodes, sp_ref)
        sp = mk(); execute(plan.prologue, sp)
        execute(plan.body, sp, trip_count=plan.trip)
        execute(plan.epilogue, sp)
        self.assertEqual(sp[OUT], sp_ref[OUT])
        self.assertEqual(sp[OUT + 1], sp_ref[OUT + 1])


class TestFIR(unittest.TestCase):
    def test_fir_multi_tap_stride_equivalent(self):
        from cgracc.frontend.loopstruct import reroll_fir
        K, S, TRIP = 3, 2, 4
        nodes = [{"id": "i0", "op": "mov", "inputs": ["imm"], "imm": 0}]
        prev = "i0"
        for g in range(TRIP):
            for k in range(K):
                nodes += [
                    {"id": f"h{g}_{k}", "op": "ld", "inputs": [], "imm": k, "space": "spad"},
                    {"id": f"x{g}_{k}", "op": "ld", "inputs": [], "imm": (g * K + k) * S, "space": "spad"},
                    {"id": f"m{g}_{k}", "op": "mul", "inputs": [f"h{g}_{k}", f"x{g}_{k}"]},
                    {"id": f"a{g}_{k}", "op": "add", "inputs": [prev, f"m{g}_{k}"]},
                ]
                prev = f"a{g}_{k}"
        nodes.append({"id": "s", "op": "st", "inputs": [prev], "imm": 40, "space": "spad"})
        plan = reroll_fir(nodes, 60, 61, 40)
        self.assertEqual(plan.trip, TRIP)
        sp = {k: k + 1 for k in range(K)}
        for i in range(TRIP * K * S):
            sp[8 + i] = i + 1
        ref = dict(sp); execute(nodes, ref)
        got = dict(sp)
        execute(plan.prologue, got)
        execute(plan.body, got, trip_count=plan.trip)
        execute(plan.epilogue, got)
        self.assertEqual(got[40], ref[40], "FIR 多 tap+步长卷回与展开不一致")


class TestQMap(unittest.TestCase):
    def test_q_propagation(self):
        from cgracc.frontend.loopstruct import node_q_map
        nodes = [
            {"id": "a", "op": "ld", "inputs": [], "imm": 0},
            {"id": "b", "op": "ld", "inputs": [], "imm": 1},
            {"id": "m", "op": "mul", "inputs": ["a", "b"]},
            {"id": "s", "op": "shr", "inputs": ["m"], "imm": 2},
            {"id": "z", "op": "add", "inputs": ["s", "m"]},
        ]
        q = node_q_map(nodes, {0: 14, 1: 14})
        self.assertEqual(q["m"], 28)
        self.assertEqual(q["s"], 26)
        self.assertEqual(q["z"], 28)     # add 取较大 Q


class TestFIRQNorm(unittest.TestCase):
    def test_q_normalized_fir_matches_double_reference(self):
        from cgracc.frontend.loopstruct import reroll_fir
        # 与 examples/fir4.c 的 Lang 一致：h@0(Q14), x@3(Q14), out@4(Q24)
        K, S, TRIP = 3, 2, 4
        nodes = [{"id": "i0", "op": "mov", "inputs": ["imm"], "imm": 0}]
        prev = "i0"
        for g in range(TRIP):
            for k in range(K):
                nodes += [
                    {"id": f"h{g}_{k}", "op": "ld", "inputs": [], "imm": k},
                    {"id": f"x{g}_{k}", "op": "ld", "inputs": [], "imm": 3 + (g * K + k) * S},
                    {"id": f"m{g}_{k}", "op": "mul", "inputs": [f"h{g}_{k}", f"x{g}_{k}"]},
                    {"id": f"a{g}_{k}", "op": "add", "inputs": [prev, f"m{g}_{k}"]},
                ]
                prev = f"a{g}_{k}"
        plan = reroll_fir(nodes, 60, 61, 4, scales={0: 14, 3: 14, 4: 24}, out_q=24)
        sp = {k: int(round(0.01 * (k + 1) * (1 << 14))) for k in range(3)}
        for i in range(24):
            sp[3 + i] = int(round(0.01 * (i + 1) * (1 << 14)))
        execute(plan.prologue, sp)
        execute(plan.body, sp, trip_count=plan.trip)
        execute(plan.epilogue, sp)
        got = sp[4] / float(1 << 24)
        exp = sum(0.01 * (k + 1) * 0.01 * (2 * (g * 3 + k) + 1)
                  for g in range(TRIP) for k in range(K))
        self.assertLess(abs(got - exp), 1e-4)


def _run_plans(plans, sp):
    for p in plans:
        execute(p.prologue, sp)
        execute(p.body, sp, trip_count=p.trip)
        execute(p.epilogue, sp)


class TestGenericChains(unittest.TestCase):
    """通用多链卷回：不同 trip、按寄存器压力拆 phase、不变操作数 + Q 归一化。"""

    def test_different_trip_chains_outputs_inferred_from_st(self):
        from cgracc.frontend.loopstruct import reroll_chain_plans
        # 共享零初值 z；链 A trip=8 写 @25，链 B trip=4 写 @24
        # （输出地址与链长排序无关，必须从链尾 st 推断）
        nodes = [{"id": "z", "op": "ld", "inputs": [], "imm": 90, "space": "spad"}]
        prev1 = "z"
        for k in range(8):
            nodes += [
                {"id": f"a{k}", "op": "ld", "inputs": [], "imm": 0 + k, "space": "spad"},
                {"id": f"b{k}", "op": "ld", "inputs": [], "imm": 16 + k, "space": "spad"},
                {"id": f"m1_{k}", "op": "mul", "inputs": [f"a{k}", f"b{k}"]},
                {"id": f"s1_{k}", "op": "add", "inputs": [prev1, f"m1_{k}"]},
            ]
            prev1 = f"s1_{k}"
        prev2 = "z"
        for k in range(4):
            nodes += [
                {"id": f"c{k}", "op": "ld", "inputs": [], "imm": 32 + k, "space": "spad"},
                {"id": f"d{k}", "op": "ld", "inputs": [], "imm": 40 + k, "space": "spad"},
                {"id": f"m2_{k}", "op": "mul", "inputs": [f"c{k}", f"d{k}"]},
                {"id": f"s2_{k}", "op": "add", "inputs": [prev2, f"m2_{k}"]},
            ]
            prev2 = f"s2_{k}"
        nodes += [
            {"id": "st1", "op": "st", "inputs": [prev1], "imm": 25, "space": "spad"},
            {"id": "st2", "op": "st", "inputs": [prev2], "imm": 24, "space": "spad"},
        ]
        plans = reroll_chain_plans(nodes, list(range(100, 140)), out_base=24)
        self.assertEqual(sorted(p.trip for p in plans), [4, 8])
        sp = {90: 0}
        for k in range(8):
            sp[0 + k] = 2 * k + 1
            sp[16 + k] = k + 3
        for k in range(4):
            sp[32 + k] = 3 * k + 2
            sp[40 + k] = k + 5
        ref = dict(sp); execute(nodes, ref)
        got = dict(sp); _run_plans(plans, got)
        self.assertEqual(got[25], ref[25], "trip=8 链输出错（输出地址应按 st 推断）")
        self.assertEqual(got[24], ref[24], "trip=4 链输出错")

    def test_phase_split_under_register_pressure(self):
        from cgracc.frontend.loopstruct import reroll_chain_plans
        # 4 条同 trip 链（矩阵向量乘形态）：sched 回调模拟单 PE 只能放 2 条链
        nodes = [{"id": "z", "op": "ld", "inputs": [], "imm": 90, "space": "spad"}]
        for i in range(4):
            prev = "z"
            for k in range(4):
                nodes += [
                    {"id": f"m{i}_{k}", "op": "ld", "inputs": [], "imm": i * 4 + k,
                     "space": "spad"},
                    {"id": f"x{i}_{k}", "op": "ld", "inputs": [], "imm": 16 + k,
                     "space": "spad"},
                    {"id": f"p{i}_{k}", "op": "mul", "inputs": [f"m{i}_{k}", f"x{i}_{k}"]},
                    {"id": f"s{i}_{k}", "op": "add", "inputs": [prev, f"p{i}_{k}"]},
                ]
                prev = f"s{i}_{k}"
            nodes.append({"id": f"st{i}", "op": "st", "inputs": [prev],
                          "imm": 20 + i, "space": "spad"})
        calls = []

        def sched_parts(plan):
            nmul = sum(1 for n in plan.body if n["op"] == "mul")
            calls.append(nmul)
            if nmul > 2:
                raise RuntimeError("模拟寄存器耗尽")
            return True

        plans = reroll_chain_plans(nodes, list(range(100, 140)), out_base=20,
                                   sched_parts=sched_parts)
        self.assertEqual(len(plans), 2, "4 链应二分拆成 2 个 phase")
        self.assertTrue(all(p.trip == 4 for p in plans))
        self.assertEqual(calls[0], 4, "先试整组 4 链，失败后才拆")
        sp = {90: 0}
        for i in range(16):
            sp[i] = (i * 7) % 11 + 1
        for i in range(4):
            sp[16 + i] = i + 2
        ref = dict(sp); execute(nodes, ref)
        got = dict(sp); _run_plans(plans, got)
        for i in range(4):
            self.assertEqual(got[20 + i], ref[20 + i], "拆 phase 后输出 %d 错" % i)

    def test_q_norm_invariant_stream_and_tail_shrink(self):
        from cgracc.frontend.loopstruct import reroll_chain_plans
        # 链：Σ x[i]*const(3.0)，x 变址（8..15），const@20 不变流；
        # 初值 shr(const0@21,3)，尾段 clang 插入 shr 缩放，输出 @17 (Q26)
        scales = {**{8 + k: 14 for k in range(8)}, 20: 13, 21: 30, 17: 26}
        nodes = [
            {"id": "c0", "op": "ld", "inputs": [], "imm": 21, "space": "spad"},
            {"id": "init", "op": "shr", "inputs": ["c0"], "imm": 3},
            {"id": "k3", "op": "ld", "inputs": [], "imm": 20, "space": "spad"},
        ]
        prev = None
        for k in range(8):
            nodes += [
                {"id": f"x{k}", "op": "ld", "inputs": [], "imm": 8 + k, "space": "spad"},
                {"id": f"p{k}", "op": "mul", "inputs": [f"x{k}", "k3"]},
            ]
            if k == 0:
                prev = "a0"
                nodes.append({"id": prev, "op": "add", "inputs": ["p0", "init"]})
            elif k == 5:
                nodes += [
                    {"id": "rp5", "op": "shr", "inputs": ["p5"], "imm": 1},
                    {"id": "ra4", "op": "shr", "inputs": [prev], "imm": 1},
                    {"id": "a5", "op": "add", "inputs": ["rp5", "ra4"]},
                ]
                prev = "a5"
            elif k > 5:
                nodes += [
                    {"id": f"rp{k}", "op": "shr", "inputs": [f"p{k}"], "imm": 1},
                    {"id": f"a{k}", "op": "add", "inputs": [f"rp{k}", prev]},
                ]
                prev = f"a{k}"
            else:
                nodes.append({"id": f"a{k}", "op": "add",
                              "inputs": [prev, f"p{k}"]})
                prev = f"a{k}"
        nodes.append({"id": "out_st", "op": "st", "inputs": [prev],
                      "imm": 17, "space": "spad"})
        plans = reroll_chain_plans(nodes, list(range(100, 120)), out_base=17,
                                   scales=scales)
        self.assertEqual(len(plans), 1)
        plan = plans[0]
        self.assertEqual(plan.trip, 8)
        # 不变流用直接读，不占指针槽：body 只有一个间接读（x 流）
        self.assertEqual(sum(1 for n in plan.body if n.get("indirect")), 1)
        self.assertTrue(any(n["op"] == "ld" and n.get("imm") == 20
                            for n in plan.body))
        self.assertTrue(any(n["op"] == "add" and n.get("inputs", [None, None])[1] == "imm"
                            and n.get("imm") == 1 for n in plan.body))
        self.assertTrue(any(n["op"] == "shr" and n.get("imm") == 1
                            for n in plan.epilogue))
        sp = {21: 0, 20: 24576}                  # 3.0 @ Q13
        for k in range(8):
            sp[8 + k] = 2 * k + 3                # 全奇数，触发 -1 LSB 级舍入差
        ref = dict(sp); execute(nodes, ref)
        got = dict(sp); _run_plans(plans, got)
        self.assertLessEqual(abs(got[17] - ref[17]), 2,
                             "Q 归一化卷回与展开执行差超过 2 LSB")

    def test_uncovered_mul_or_store_rejected(self):
        from cgracc.frontend.loopstruct import reroll_chain_plans
        nodes = [
            {"id": "z", "op": "ld", "inputs": [], "imm": 90, "space": "spad"},
            {"id": "a0", "op": "ld", "inputs": [], "imm": 0, "space": "spad"},
            {"id": "b0", "op": "ld", "inputs": [], "imm": 8, "space": "spad"},
            {"id": "m0", "op": "mul", "inputs": ["a0", "b0"]},
            {"id": "s0", "op": "add", "inputs": ["z", "m0"]},
            {"id": "a1", "op": "ld", "inputs": [], "imm": 1, "space": "spad"},
            {"id": "b1", "op": "ld", "inputs": [], "imm": 9, "space": "spad"},
            {"id": "m1", "op": "mul", "inputs": ["a1", "b1"]},
            {"id": "s1", "op": "add", "inputs": ["s0", "m1"]},
            {"id": "st", "op": "st", "inputs": ["s1"], "imm": 16, "space": "spad"},
            # 链外的乘法 + 写回（类似嵌套归约的组常数缩放）必须被拒绝
            {"id": "g", "op": "ld", "inputs": [], "imm": 30, "space": "spad"},
            {"id": "gm", "op": "mul", "inputs": ["s1", "g"]},
            {"id": "gst", "op": "st", "inputs": ["gm"], "imm": 17, "space": "spad"},
        ]
        with self.assertRaises(ValueError):
            reroll_chain_plans(nodes, list(range(100, 120)), out_base=16)


class TestFIROffset(unittest.TestCase):
    def test_h_offset_and_stride_equivalent(self):
        from cgracc.frontend.loopstruct import reroll_fir
        K, S, TRIP, H0, X0, OUT = 3, 2, 4, 10, 30, 50
        nodes = [{"id": "i0", "op": "mov", "inputs": ["imm"], "imm": 0}]
        prev = "i0"
        for g in range(TRIP):
            for k in range(K):
                nodes += [
                    {"id": f"h{g}_{k}", "op": "ld", "inputs": [], "imm": H0 + k,
                     "space": "spad"},
                    {"id": f"x{g}_{k}", "op": "ld", "inputs": [], "imm": X0 + (g * K + k) * S,
                     "space": "spad"},
                    {"id": f"m{g}_{k}", "op": "mul", "inputs": [f"h{g}_{k}", f"x{g}_{k}"]},
                    {"id": f"a{g}_{k}", "op": "add", "inputs": [prev, f"m{g}_{k}"]},
                ]
                prev = f"a{g}_{k}"
        nodes.append({"id": "s", "op": "st", "inputs": [prev], "imm": OUT,
                      "space": "spad"})
        plan = reroll_fir(nodes, 60, 61, OUT)
        self.assertEqual(plan.trip, TRIP)
        sp = {H0 + k: k + 1 for k in range(K)}
        for i in range(TRIP * K * S):
            sp[X0 + i] = i + 1
        ref = dict(sp); execute(nodes, ref)
        got = dict(sp)
        execute(plan.prologue, got)
        execute(plan.body, got, trip_count=plan.trip)
        execute(plan.epilogue, got)
        self.assertEqual(got[OUT], ref[OUT], "h 偏移 FIR 卷回与展开不一致")

    def test_leftover_mul_rejected(self):
        from cgracc.frontend.loopstruct import reroll_fir
        K, TRIP = 2, 2
        nodes = [{"id": "i0", "op": "mov", "inputs": ["imm"], "imm": 0}]
        prev = "i0"
        for g in range(TRIP):
            for k in range(K):
                nodes += [
                    {"id": f"h{g}_{k}", "op": "ld", "inputs": [], "imm": k},
                    {"id": f"x{g}_{k}", "op": "ld", "inputs": [], "imm": 8 + (g * K + k)},
                    {"id": f"m{g}_{k}", "op": "mul", "inputs": [f"h{g}_{k}", f"x{g}_{k}"]},
                    {"id": f"a{g}_{k}", "op": "add", "inputs": [prev, f"m{g}_{k}"]},
                ]
                prev = f"a{g}_{k}"
        nodes += [
            {"id": "gain", "op": "ld", "inputs": [], "imm": 20},
            {"id": "gm", "op": "mul", "inputs": [prev, "gain"]},
            {"id": "st", "op": "st", "inputs": ["gm"], "imm": 40, "space": "spad"},
        ]
        with self.assertRaises(ValueError):
            reroll_fir(nodes, 60, 61, 40)


class TestRealLoopsExt(unittest.TestCase):
    """examples/rtl_loops.c 新增三形态：真实 clang lowering -> 规划/分段对拍。"""

    def _lower(self, name):
        from cgracc.clic import _lower_with_cases
        try:
            lang = _lower_with_cases(str(CGRA / "examples" / "rtl_loops.c"),
                                     name, "", None, None, "",
                                     includes=[str(CGRA / "examples")],
                                     max_unroll=64, hw_loop=False)
        except Exception as e:
            self.skipTest("clang 不可用：%s" % e)
        return lang

    def test_new_shapes_parts_and_equiv(self):
        from cgracc.clic import _loop_struct_parts
        from cgracc.frontend.loopstruct import reroll_chain_plans
        model, _ = load_arch("gpcp_4x4_tiled",
                             str(PROJ / "GPCP_RTL" / "compiler" / "targets"))
        cases = {"twotrip": ([8, 4], 2), "mixc": ([8, 4], 2),
                 "matvec4": ([4, 4], 2)}
        for name, (trips, phases) in cases.items():
            lang = self._lower(name)
            lp = _loop_struct_parts(lang, model, name)
            self.assertIsNotNone(lp, "%s 应被卷回" % name)
            self.assertEqual(len(lp), 3 * phases,
                             "%s 应为 %d 个 phase × 3 段" % (name, phases))
            self.assertEqual([p.dfg.trip_count for p in lp if p.dfg.jump],
                             trips, "%s 各 phase trip 不对" % name)
            out_addr = min(lang.outputs.values())
            plans = reroll_chain_plans(lang.nodes, list(range(100, 140)),
                                       out_base=out_addr, scales=lang.scales)
            sp = {}
            for key, base in lang.inputs.items():
                n = int(lang.input_words.get(key, 0))
                for i in range(n):
                    sp[base + i] = ((i * 37 + base * 11) % 90) + 3
            for a, v in lang.consts.items():
                sp[a] = int(round(v * (1 << int(lang.scales.get(a, 0)))))
            ref = dict(sp); execute(lang.nodes, ref)
            got = dict(sp); _run_plans(plans, got)
            for key, ob in lang.outputs.items():
                for i in range(int(lang.output_words.get(key, 1))):
                    a = ob + i
                    self.assertLessEqual(
                        abs(got.get(a, 0) - ref.get(a, 0)), 4,
                        "%s 输出 @%d 卷回与展开差过大" % (name, a))
