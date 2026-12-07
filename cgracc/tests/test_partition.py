"""整文件混合编译框架：头文件搜索、主机/内核划分、零内核成功。"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"
CFIX = ROOT / "tests" / "fixtures" / "c"


def run_auto(src: Path, partition: Path, include: Path | None = None,
             emit_build: Path | None = None):
    cmd = [sys.executable, "-m", "cgracc", "compile-c",
           "--arch", "ref_4x4", "--target-path", str(TARGETS),
           "--src", str(src), "--auto", "--partition", str(partition)]
    if include is not None:
        cmd += ["--include", str(include)]
    if emit_build is not None:
        cmd += ["--emit-build", str(emit_build)]
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)


class TestWholeFilePartition(unittest.TestCase):
    def test_mixed_file_partition(self):
        with tempfile.TemporaryDirectory() as td:
            part = Path(td) / "partition.json"
            bdir = Path(td) / "build"
            r = run_auto(CFIX / "src" / "mixed.c", part, CFIX / "include", bdir)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertTrue((bdir / "host_stubs.c").is_file())
            self.assertTrue((bdir / "kernels.h").is_file())
            mk = (bdir / "partition.mk").read_text(encoding="utf-8")
            self.assertIn("--weaken-symbol=$$s", mk)
            self.assertIn("CGRACC_WEAK := vec_add8", mk)
            self.assertIn("-fno-inline", mk)

            data = json.loads(part.read_text(encoding="utf-8"))
            self.assertEqual(data["summary"]["functions"], 3)
            self.assertEqual(data["summary"]["kernels"], 2)
            self.assertEqual(data["summary"]["hosts"], 1)
            self.assertEqual(data["summary"]["stubs"], 2)

            funcs = {f["name"]: f for f in data["functions"]}
            self.assertEqual(funcs["vec_add8"]["kind"], "kernel")
            self.assertTrue(funcs["vec_add8"]["stub"])
            self.assertGreater(funcs["vec_add8"]["nodes"], 0)
            self.assertEqual(funcs["host_loop"]["kind"], "host")
            self.assertTrue(any("control_flow" in b
                                for b in funcs["host_loop"]["blockers"]))
            self.assertEqual(funcs["scalar_ret"]["kind"], "kernel")
            self.assertTrue(funcs["scalar_ret"]["stub"])

    def test_zero_kernel_file_still_succeeds(self):
        with tempfile.TemporaryDirectory() as td:
            part = Path(td) / "partition.json"
            bdir = Path(td) / "build"
            r = run_auto(CFIX / "src" / "host_only.c", part, emit_build=bdir)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            mk = (bdir / "partition.mk").read_text(encoding="utf-8")
            self.assertIn("CGRACC_WEAK := \n", mk)
            self.assertNotIn("CGRACC_STUBS :=", mk)
            data = json.loads(part.read_text(encoding="utf-8"))
            self.assertEqual(data["summary"]["kernels"], 0)
            self.assertEqual(data["summary"]["hosts"], 1)
            self.assertEqual(data["summary"]["stubs"], 0)
            self.assertIn("保留在主机执行", r.stdout)


class TestCallInlining(unittest.TestCase):
    SRC = """
__attribute__((noinline)) static double sq(double x) { return x * x; }
__attribute__((noinline)) static double mix(double a, double b) { return a * b + sq(a); }
void scale(const double *x, double *out) { out[0] = mix(x[0], x[1]) + 1.0; }
"""

    def test_nested_static_call_is_inlined(self):
        from cgracc.frontend.execute import execute
        from cgracc.frontend.llvm import compile_c_scan

        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "inl.c"
            src.write_text(self.SRC, encoding="utf-8")
            kernels, hosts, _ = compile_c_scan(str(src), str(Path(td) / "inl.ll"))
        self.assertEqual(hosts, [])
        lang = dict(kernels)["scale"]
        spad = {a: int(round(v * (1 << lang.scales[a]))) for a, v in lang.consts.items()}
        ib, ob = lang.inputs["%0"], lang.outputs["%1"]
        for i, v in enumerate((0.5, 0.75)):
            spad[ib + i] = int(round(v * (1 << lang.scales[ib + i])))
        execute(lang.nodes, spad)
        # 两层调用都展开：mix(0.5,0.75) = 0.375 + 0.25，再 +1
        self.assertAlmostEqual(spad[ob] / float(1 << lang.scales[ob]), 1.625, places=4)

    def test_recursive_call_stays_host(self):
        from cgracc.frontend.llvm import compile_c_scan

        src_text = ("__attribute__((noinline)) static double rec(const double *x, int n)"
                    " { return n ? x[n] + rec(x, n - 1) : 0.0; }\n"
                    "void run(const double *x, double *o, int n) { o[0] = rec(x, n); }\n")
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "rec.c"
            p.write_text(src_text, encoding="utf-8")
            kernels, hosts, _ = compile_c_scan(str(p), str(Path(td) / "rec.ll"))
        self.assertEqual(kernels, [])
        self.assertEqual(sorted(h[0] for h in hosts), ["rec", "run"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
