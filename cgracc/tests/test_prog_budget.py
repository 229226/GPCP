"""微码预算：--max-prog-words 把装不进小 RAM 的内核留在主机。

wlbench 的 wl_sqrt 展开后 13 段共 4938 拍 × 16 PE ≈ 316 KB 微码；GPCP 的
裸机 link.ld 只有 512 KB RAM，和 wl_state 一起放不下。这个开关让编译器按
预算裁剪，被裁掉的内核保留原函数（不进弱符号表）。
"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"

SIG = "define dso_local void @%s(double* nocapture %s) {\n"


def chain(name: str, n: int) -> str:
    lines = [SIG % (name, "%0")]
    lines.append("  %2 = load double, double* %0, align 8")
    prev = "%2"
    for i in range(n):
        cur = "%%%d" % (i + 3)
        lines.append("  %s = fadd double %s, 1.0" % (cur, prev))
        prev = cur
    lines.append("  store double %s, double* %%0, align 8" % prev)
    lines.append("  ret void")
    lines.append("}")
    return "\n".join(lines)


class TestProgBudget(unittest.TestCase):
    def _run(self, cap: int, exclude=()):
        with tempfile.TemporaryDirectory() as td:
            td = Path(td)
            ll = td / "k.ll"
            ll.write_text(chain("tiny", 1) + "\n" + chain("big", 60) + "\n",
                          encoding="utf-8")
            out = td / "host"
            part = td / "partition.json"
            mk = td / "build"
            r = subprocess.run(
                [sys.executable, "-m", "cgracc", "compile-c", "--auto",
                 "--ll", str(ll), "--arch", "ref_4x4",
                 "--target-path", str(TARGETS),
                 "--max-prog-words", str(cap),
                 "--emit-host", str(out), "--emit-build", str(mk),
                 "--partition", str(part),
                 *[a for x in exclude for a in ("--exclude", x)]],
                cwd=str(ROOT), capture_output=True, text=True)
            data = (json.loads(part.read_text(encoding="utf-8"))
                    if part.exists() else None)
            mk_text = ((mk / "partition.mk").read_text(encoding="utf-8")
                       if (mk / "partition.mk").exists() else "")
            return r, data, mk_text

    def test_over_budget_kernel_stays_host(self):
        r, data, mk_text = self._run(100)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("big()", r.stdout)
        self.assertIn("保留主机：微码", r.stdout)

        kinds = {f["name"]: f["kind"] for f in data["functions"]}
        self.assertEqual(kinds["tiny"], "kernel")
        self.assertEqual(kinds["big"], "host")

        # 弱符号表只包含真正下沉的内核
        weak = next(ln for ln in mk_text.splitlines()
                    if ln.startswith("CGRACC_WEAK"))
        self.assertIn("tiny", weak)
        self.assertNotIn("big", weak)

    def test_excluded_kernel_stays_host(self):
        r, data, mk_text = self._run(0, exclude=["big"])
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        kinds = {f["name"]: f["kind"] for f in data["functions"]}
        self.assertEqual(kinds["big"], "host")
        weak = next(ln for ln in mk_text.splitlines()
                    if ln.startswith("CGRACC_WEAK"))
        self.assertNotIn("big", weak)

    def test_unlimited_keeps_both(self):
        r, data, _ = self._run(0)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        kinds = {f["name"]: f["kind"] for f in data["functions"]}
        self.assertEqual(kinds, {"tiny": "kernel", "big": "kernel"})


if __name__ == "__main__":
    unittest.main(verbosity=2)
