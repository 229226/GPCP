#!/usr/bin/env python3
"""P1.2 C1 生成器验收：生成 4 个切片核 → cgracc 发射 → 与手写核 cycles 对比。

判定：生成核 cycles ≤ 手写核 cycles / 0.8（即性能 ≥0.8× 手写核；cycles 越小越好）。
需要 WSL（clang + PyYAML）；在 Windows 下自动通过 `wsl -e bash -lc` 调 cgracc。
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def _wsl_path(p: Path) -> str:
    """Windows 路径 → WSL 挂载路径；Linux 原样返回。"""
    if os.name != "nt":
        return str(p)
    posix = p.as_posix()
    return "/mnt/" + posix[0].lower() + posix[2:]


TMP = ROOT / "tmp" / "c1_gen"
OUT = TMP / "out"
GEN_C = TMP / "kernels_gen.c"

HAND = {
    "wl_tslice_scrllr16": 264,
    "wl_tslice_map_qpsk": 28,
    "wl_tslice_map_qam16": 64,
    "wl_tslice_map_qam64": 94 + 80,  # 两段
}


def run(cmd: str) -> subprocess.CompletedProcess:
    if os.name == "nt":
        return subprocess.run(["wsl", "-e", "bash", "-lc", cmd],
                              capture_output=True, text=True)
    return subprocess.run(["bash", "-lc", cmd], capture_output=True, text=True)


def main() -> int:
    # 1) 生成
    gen = run(f"cd {_wsl_path(ROOT)} && python3 tools/gen_slice_kernel.py --all --out {_wsl_path(GEN_C)}")
    print(gen.stdout.strip())
    if gen.returncode != 0:
        print(gen.stderr)
        print("\nP1.2 RESULT: FAIL")
        return 1

    # 2) cgracc emit
    if OUT.exists():
        shutil.rmtree(OUT)
    OUT.mkdir(parents=True, exist_ok=True)
    cmd = (f"cd {_wsl_path(ROOT)}/cgracc && "
           f"CGRACC_EMIT_ASYNC=0 CGRA_ROUTE_LINK_ONLY=1 CGRA_LINK_ROUTE_CAP=16 CGRA_CUT_FINE=1 "
           f"PYTHONPATH=. python3 -m cgracc compile-c --auto "
           f"--src {_wsl_path(GEN_C)} --arch gpcp_4x4_tiled "
           f"--target-path {_wsl_path(ROOT)}/GPCP_RTL/compiler/targets "
           f"--spad-addressing replicate --route "
           f"--emit-host {_wsl_path(OUT)}")
    emit = run(cmd)
    print(emit.stdout.strip())
    if emit.returncode != 0:
        print(emit.stderr)
        print("\nP1.2 RESULT: FAIL")
        return 1

    # 3) 对比
    manifest = json.loads((OUT / "manifest.json").read_text(encoding="utf-8"))
    got = {k["name"]: sum(k["segments"]) for k in manifest}
    ok = True
    for name, hand in HAND.items():
        gen_cycles = got.get(name)
        if gen_cycles is None:
            print(f"[FAIL] 生成产物缺少 {name}")
            ok = False
            continue
        limit = hand / 0.8
        status = "PASS" if gen_cycles <= limit else "FAIL"
        if status == "FAIL":
            ok = False
        print(f"[{status}] {name}: generated={gen_cycles} cycles, hand={hand}, "
              f"limit={limit:.0f} ({hand / gen_cycles:.2f}× hand speed)" if gen_cycles else
              f"[{status}] {name}: generated=0 cycles")

    print("\nP1.2 RESULT: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
