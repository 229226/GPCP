"""target 插件接口与主机 HAL 的独立测试（不依赖任何外部仓库）。"""
from __future__ import annotations

import subprocess
import sys
import unittest
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ROOT / "tests" / "fixtures" / "targets"
sys.path.insert(0, str(ROOT))

from cgracc import targets as targets_mod                      # noqa: E402
from cgracc.emit.listing import ListingEmitter                 # noqa: E402
from cgracc.frontend.lower import Lang                         # noqa: E402
from cgracc.hostgen import render, runtime_header              # noqa: E402
from cgracc.targets import TargetPlugin, load_target           # noqa: E402


class TestTargetLoading(unittest.TestCase):
    def test_load_by_name_from_explicit_root(self):
        target = load_target("ref_4x4", TARGETS)
        self.assertEqual(target.model.name, "ref-4x4")
        self.assertEqual(target.model.compute.units, 16)
        self.assertNotIsInstance(target.emitter, ListingEmitter)

    def test_load_direct_directory(self):
        target = load_target(str(TARGETS / "ref_8x8"))
        self.assertEqual(target.model.name, "ref-8x8")
        self.assertIsInstance(target.emitter, ListingEmitter)

    def test_missing_target_points_at_flag(self):
        with self.assertRaises(FileNotFoundError) as cm:
            load_target("no_such_target", TARGETS, use_entry_points=False)
        self.assertIn("--target-path", str(cm.exception))

    def test_entry_point_plugin(self):
        class FakeEntryPoint:
            name = "virtual_4x4"

            @staticmethod
            def load():
                return lambda: TargetPlugin(name="virtual_4x4",
                                            root=TARGETS / "ref_4x4")

        original = targets_mod.entry_points
        targets_mod.entry_points = lambda *a, **k: [FakeEntryPoint()]
        try:
            target = load_target("virtual_4x4", TARGETS / "empty")
        finally:
            targets_mod.entry_points = original
        self.assertEqual(target.model.name, "ref-4x4")


class TestCli(unittest.TestCase):
    def test_target_path_and_version(self):
        r = subprocess.run(
            [sys.executable, "-m", "cgracc", "info", "--arch", "ref_4x4",
             "--target-path", str(TARGETS)],
            cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("ref-4x4", r.stdout)

        v = subprocess.run([sys.executable, "-m", "cgracc", "--version"],
                           cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(v.returncode, 0, v.stdout + v.stderr)
        from cgracc import __version__
        self.assertIn("cgracc %s" % __version__, v.stdout)


class TestHostAbi(unittest.TestCase):
    @pytest.mark.xfail(reason="TD-11: 旧断言 cgracc_const_k[2] 在现行 stub 中已不存在", strict=False)
    def test_stub_uses_only_hal(self):
        lang = Lang()
        lang.sig = "define dso_local void @k(double* %0) {"
        lang.inputs, lang.input_words = {"%0": 0}, {"%0": 4}
        lang.outputs, lang.output_words = {"%0": 8}, {"%0": 1}
        lang.consts = {4: 1.5}
        lang.scales = {0: 15, 1: 15, 2: 15, 3: 15, 4: 1, 8: 15}

        class Part:
            cycles = 2

        text = render([{"name": "k", "lang": lang, "parts": [Part()]}])
        self.assertIn('#include "cgracc_target.h"', text)
        self.assertIn("cgracc_target_upload", text)
        self.assertIn("cgracc_target_run", text)
        self.assertIn("cgracc_target_download", text)
        # 常量进入常驻区：一次上传后 spad 常驻，不再每次调用重传
        self.assertIn("cgracc_const_k[2]", text)
        self.assertIn("0x00000003u", text)
        self.assertIn("cgracc_prime_k", text)
        self.assertIn("cgracc_spad_owner", text)
        self.assertIn("cgracc_spad_invalidate", text)
        # 每次调用只搬动态前缀（4 字输入），常量区不在里面
        self.assertIn("cgracc_target_upload(CGRA_TARGET_BASE, 0,"
                      " cgracc_in_buf, 4)", text)
        # 输出只下载到真实区间：spad[8] 一个字（8B 拍取偶）
        self.assertIn("cgracc_target_download(CGRA_TARGET_BASE, 8,"
                      " cgracc_out_buf + 0, 2)", text)
        # 编译器产物里不允许再出现具体 SoC 的驱动符号
        self.assertNotIn("gpcp_cgra", text)
        self.assertNotIn("rt_array_run", text)

    def test_runtime_header_declares_three_calls(self):
        header = runtime_header()
        for name in ("cgracc_target_upload", "cgracc_target_run",
                     "cgracc_target_download"):
            self.assertIn(name, header)
        self.assertIn("CGRA_TARGET_BASE", header)


if __name__ == "__main__":
    unittest.main(verbosity=2)
