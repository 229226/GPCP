"""指针空判断折叠：切片核数组参数由 host 保证非空，`p != NULL` 恒真。

host 侧 bitops/rate-match 一类内核都带 `if (!p) return` 防御性检查；
前端若把它当普通 icmp 解析，会在整个函数上失败。这里锁住折叠行为。
"""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from cgracc.frontend.llvm import compile_c

SRC = """
void copy4(int *out, const int *in)
{
    if (!in || !out)
        return;
    out[0] = in[0];
    out[1] = in[1];
    out[2] = in[2];
    out[3] = in[3];
}

int pick4(int *out, const int *a, int n)
{
    if (a == 0 || out == 0 || n <= 0)
        return -1;
    out[0] = a[0];
    out[1] = a[1];
    return 0;
}
"""


class TestPointerNull(unittest.TestCase):
    def test_pointer_null_folds(self):
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "pnull.c"
            src.write_text(SRC, encoding="utf-8")
            lang = compile_c(str(src), "copy4", str(Path(td) / "pnull.ll"),
                             lenient=True)
            self.assertEqual(lang.outputs, {"%0": 0})
            lang2 = compile_c(str(src), "pick4", str(Path(td) / "pnull2.ll"),
                              lenient=True)
            self.assertIn("%0", lang2.outputs)


if __name__ == "__main__":
    unittest.main()
