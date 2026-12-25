"""--shape 静态特化回归：运行期循环上界被固定为 N 后应能下沉。"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"


class TestShapeSpecialization(unittest.TestCase):
    def test_runtime_loop_with_shape(self):
        src = (
            "void scale_n(const double *x, double *out, int n)\n"
            "{\n"
            "    for (int i = 0; i < n; i++)\n"
            "        out[i] = x[i] * 2.0;\n"
            "}\n"
        )
        with tempfile.TemporaryDirectory() as td:
            csrc = Path(td) / "shape.c"
            emit = Path(td) / "kernels.h"
            csrc.write_text(src, encoding="utf-8")
            r = subprocess.run(
                [sys.executable, "-m", "cgracc", "compile-c", "--auto",
                 "--arch", "ref_4x4", "--target-path", str(TARGETS),
                 "--src", str(csrc), "--shape", "scale_n:n=4",
                 "--emit", str(emit)],
                cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn("内核 scale_n()", r.stdout)
            self.assertIn("21 拍", r.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
