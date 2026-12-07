#!/usr/bin/env python3
"""TC4: VP 侧 PHY kernel 下沉 —— 端到端对账 + CGRA 利用率（C-ACCEPT@1 执行侧）。

在 WSL 内运行（python3）。默认对当前 `vp/build/cgra-gen/selected_kernels.json` 的选型
构建混合可执行 `build/gpcp-vp-cgra`，跑纯 C golden 与混合，做 layered 对账，
再用 report_cgra_util 出 VP 口径利用率。

用法（WSL）:
  python3 vp/tools/verify_phy_cgra.py [--preset nr-full] [--slots 5] [--seed 1]
                                     [--kind int|float] [--tol 1e-3] [--no-build]

说明:
  * 当前可稳定端到端的是 CRC24A（int，逐字一致）。
  * `map`/`fft` 需 cgracc `--outline` 特化且受 wl_phy 多源构建性能限制（见
    vp/docs/phy-cgra-status.md）；`demap`/`channel` 仍未数值达标，不得启用。
"""
import argparse
import os
import subprocess
import sys
import tempfile


def sh(cmd, cwd=None, check=True):
    print("+ " + " ".join(cmd), flush=True)
    r = subprocess.run(cmd, cwd=cwd)
    if check and r.returncode != 0:
        sys.exit(r.returncode)
    return r.returncode


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description="VP PHY CGRA 端到端对账与利用率")
    ap.add_argument("--root", default=os.path.abspath(os.path.join(here, "..", "..")))
    ap.add_argument("--preset", default="nr-full")
    ap.add_argument("--slots", default="5")
    ap.add_argument("--seed", default="1")
    ap.add_argument("--kind", default="int", choices=["int", "float"])
    ap.add_argument("--tol", default="1e-3")
    ap.add_argument("--no-build", action="store_true")
    a = ap.parse_args()

    root = a.root
    vp = os.path.join(root, "vp")
    gold = os.path.join(vp, "build", "gpcp-vp")
    mixed = os.path.join(vp, "build", "gpcp-vp-cgra")
    py = sys.executable

    if not a.no_build:
        print("== 构建混合可执行 (make -C vp cgra) ==", flush=True)
        sh(["make", "-C", vp, "cgra"])
    for exe in (gold, mixed):
        if not os.path.exists(exe):
            sys.exit("[verify_phy_cgra] 缺少可执行: %s" % exe)

    td = tempfile.mkdtemp(prefix="verify_phy_")
    gr = os.path.join(td, "golden.txt")
    mr = os.path.join(td, "mixed.txt")
    mc = os.path.join(td, "cycles.txt")
    common = ["--preset", a.preset, "--slots", a.slots, "--seed", a.seed, "--quiet"]

    print("== 跑纯 C golden ==", flush=True)
    sh([gold, "--result", gr] + common)
    print("== 跑混合 (CGRA) ==", flush=True)
    sh([mixed, "--result", mr, "--cycles", mc] + common)

    print("== 分层对账 (kind=%s) ==" % a.kind, flush=True)
    rc = sh([py, os.path.join(vp, "tools", "mixed_check.py"),
             "--golden", gr, "--mixed", mr, "--kind", a.kind, "--tol-rel", a.tol],
            check=False)

    print("== VP 口径 CGRA 利用率 ==", flush=True)
    sh([py, os.path.join(vp, "tools", "report_cgra_util.py"), "--cycles", mc])

    print("\n结论: 对账 %s" % ("PASS" if rc == 0 else "FAIL"), flush=True)
    sys.exit(rc)


if __name__ == "__main__":
    main()