"""LDPC 分层差分门（wlbench_ldpc_layers）判定器与门禁挂接的静态测试。

背景：2026-12-21 修复的 c=0 msg gather 漏加 lbase 偏移被 smoke 的首迭代
zero_msg=1 掩盖，只有多迭代/非零 msg 才暴露。差分门把“42 层单层（非零 msg）
+ 整解码 1/2/1 迭代”固化成 smoke 前置门，这里锁定：
  1. 判定器对通过 dump 返回 0、对失败 dump 返回 1 并指出首个失败层/类型；
  2. 差分门 bench 必须覆盖非零 msg 与 2 迭代；
  3. 仿真 Makefile 的 smoke 目标必须依赖差分门（防止门禁被摘掉）。
"""
from __future__ import annotations

import importlib.util
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]          # cgracc/
REPO = ROOT.parent

_spec = importlib.util.spec_from_file_location(
    "check_ldpc_layers",
    REPO / "GPCP_RTL" / "tools" / "checks" / "check_ldpc_layers.py")
chk = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(chk)


def _write_dump(path: Path, w32: list[int], exit_code: int = 0x600D,
                timeout: int = 0) -> None:
    words = [w32[2 * i] | ((w32[2 * i + 1] & 0xFFFFFFFF) << 32)
             for i in range(len(w32) // 2)]
    lines = ["cycles 100", f"timeout {timeout}",
             f"exit_code 0x{exit_code:x}"]
    lines += [f"word {i} 0x{w:016x}" for i, w in enumerate(words)]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def _base_words() -> list[int]:
    w = [0] * 32
    w[0] = 42          # layers_total
    w[1] = 0           # layers_failed
    w[2] = 0xFFFFFFFF  # first_bad_layer
    w[7] = 0           # stub_err
    for c in range(3):
        o = 8 + 7 * c
        w[o] = 0       # post_diffs
        w[o + 1] = 0   # cw_diffs
        w[o + 2] = 1   # it_hw
        w[o + 3] = 1   # it_gold
        w[o + 4] = 0xFFFFFFFF
        w[o + 5] = 2082
        w[o + 6] = 2082
    w[29] = 0x600D
    return w


class TestLdpcLayersChecker(unittest.TestCase):
    def _run(self, w32: list[int], **kw) -> subprocess.CompletedProcess:
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "dump.txt"
            _write_dump(p, w32, **kw)
            return subprocess.run(
                [sys.executable, str(REPO / "GPCP_RTL" / "tools" / "checks" /
                                    "check_ldpc_layers.py"), str(p)],
                capture_output=True, text=True)

    def test_pass_dump(self):
        r = self._run(_base_words())
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("42/42 层一致", r.stdout)
        self.assertIn("[PASS]", r.stdout)

    def test_layer_mismatch_reports_layer_and_kind(self):
        w = _base_words()
        w[1] = 1
        w[2] = 27
        w[3] = 1               # msg
        w[4] = 11205
        w[5] = (-123) & 0xFFFFFFFF
        w[6] = 456
        r = self._run(w)
        self.assertEqual(r.returncode, 1)
        self.assertIn("L=27", r.stdout)
        self.assertIn("类型=msg", r.stdout)
        self.assertIn("[FAIL]", r.stdout)

    def test_decode_case_mismatch_fails(self):
        w = _base_words()
        w[8 + 7 + 0] = 5       # case1 post_diffs
        r = self._run(w)
        self.assertEqual(r.returncode, 1)
        self.assertIn("case1", r.stdout)

    def test_stub_err_fails(self):
        w = _base_words()
        w[7] = 3
        r = self._run(w)
        self.assertEqual(r.returncode, 1)

    def test_bad_exit_code_fails(self):
        r = self._run(_base_words(), exit_code=0xDEAD)
        self.assertEqual(r.returncode, 1)


class TestLdpcLayersWiring(unittest.TestCase):
    def test_bench_covers_nonzero_msg_and_two_iter(self):
        src = (REPO / "GPCP_RTL" / "sw" / "soc" / "bench" /
               "wlbench_ldpc_layers.c").read_text(encoding="utf-8")
        # 单层测试必须跑非零 msg（zero_msg=0, skip_msg_out=0）
        self.assertIn("wl_tiled_test_layer(L, g_post_hw, g_msg_hw)", src)
        # 整解码必须覆盖 2 迭代
        self.assertIn("(c == 1) ? 2 : 1", src)
        # 单层直接改 SPAD 后必须让桩位图失效，否则解码段会跳过常量上传
        self.assertIn("cgracc_spad_invalidate()", src)

    def test_test_layer_uses_nonzero_msg_path(self):
        src = (REPO / "wlbench_cgra" / "core" / "wl_ldpc_cgra.c").read_text(
            encoding="utf-8")
        i = src.index("void wl_tiled_test_layer(")
        body = src[i:i + 400]
        self.assertIn("post, msg, 0, 0", body,
                      "单层测试入口必须用 zero_msg=0 / skip_msg_out=0")

    def test_smoke_depends_on_layers_gate(self):
        mk = (REPO / "GPCP_RTL" / "sim" / "soc" / "Makefile").read_text(
            encoding="utf-8")
        self.assertIn("run-wlbench-cgra-tiled-smoke: run-wlbench-ldpc-layers",
                      mk, "smoke 必须先依赖 LDPC 分层差分门")
        self.assertIn("run-wlbench-ldpc-layers:", mk)


if __name__ == "__main__":
    unittest.main()
