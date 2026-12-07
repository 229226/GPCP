#!/usr/bin/env python3
"""冲突场景验证：真 RTL 的 1R1W spad 广播语义 vs VP。

构造同一物理 bank 两个 PE 同时 LD 不同字：
  logical 1  → phys 32 (bank 1)
  logical 47 → phys 33 (bank 1)
RTL 仲裁后两个 PE 都读到赢家（PE0）的数据；旧 VP 各读各的。
随后两个 PE 把各自 r0 ST 到不冲突的地址 100/200，dump 即可区分。

必须在 WSL 里运行（VP 库是 Linux .so）。
"""
import ctypes
import os
import pathlib
import re
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[2]
SPAD_MMIO = 0xA000


def wsl_path(p):
    p = os.path.abspath(p)
    if os.name != "nt":
        return p
    return "/mnt/%s%s" % (p[0].lower(), p[2:].replace("\\", "/"))


def main():
    tmp = ROOT / "vp/build/cmp/spad_arb"
    tmp.mkdir(parents=True, exist_ok=True)
    prog = [0x70000001, 0x7000002F] + [0] * 14 + [0x78000064, 0x780000C8] + [0] * 14
    pp, pre = tmp / "prog.hex", tmp / "pre.txt"
    pp.write_text("".join("0x%08x\n" % w for w in prog), encoding="utf-8")
    pre.write_text("%x %08x\n%x %08x\n" %
                   (SPAD_MMIO + 1 * 4, 0x11111111,
                    SPAD_MMIO + 47 * 4, 0x22222222), encoding="utf-8")

    sim = ROOT / "GPCP_RTL/sim/cgra/build/Vcgra_axi_lite"
    cmd = [str(sim), "--prog", str(pp), "--cycles", "2",
           "--preload", str(pre), "--spad-dump", hex(SPAD_MMIO), "2048"]
    if os.name == "nt":
        cmd = ["wsl", "-e"] + [wsl_path(c) if os.path.exists(c) else c for c in cmd]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120,
                       encoding="utf-8", errors="replace")
    rtl = {}
    for ln in r.stdout.splitlines():
        m = re.match(r"spad ([0-9a-fA-F]+) 0x([0-9a-fA-F]+)", ln.strip())
        if m:
            rtl[(int(m.group(1), 16) - SPAD_MMIO) // 4] = int(m.group(2), 16)

    lib = ctypes.CDLL(str(ROOT / "vp/build/libgpcp_vp.so"))
    lib.vp_probe_reset.restype = None
    lib.vp_probe_spad_set.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
    lib.vp_probe_imem_set.argtypes = [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32]
    lib.vp_probe_run.argtypes = [ctypes.c_uint32, ctypes.c_uint32,
                                 ctypes.c_uint32, ctypes.c_uint32]
    lib.vp_probe_run.restype = ctypes.c_int
    lib.vp_probe_spad_get.argtypes = [ctypes.c_uint32]
    lib.vp_probe_spad_get.restype = ctypes.c_uint32
    lib.vp_probe_reset()
    lib.vp_probe_spad_set(1, 0x11111111)
    lib.vp_probe_spad_set(47, 0x22222222)
    for i, w in enumerate(prog):
        lib.vp_probe_imem_set(0, i, w)
    rc = lib.vp_probe_run(0, 2, 0, 0)

    stopped = "Assertion failed" in r.stdout or "Verilog $stop" in r.stdout
    print("冲突微码：PE0 LD logical 1 (phys 32)，PE1 LD logical 47 (phys 33)，同属 bank 1")
    print("真 RTL: rc=%d，%s（cgra_array.sv:443-458 对冲突直接 $stop）" %
          (r.returncode, "已拒绝该微码" if stopped else "未拒绝"))
    print("")
    print("按 RTL 仲裁语义（cgra_array.sv:350-364, 536-538）：同 bank 的唯一读地址"
          "由 PE0 赢，PE1 广播读到 PE0 的地址，即 0x11111111。")
    print("%-8s %-14s %-14s %-14s %s" %
          ("addr", "RTL 语义", "新VP", "旧VP", "判定"))
    expect = {100: 0x11111111, 200: 0x11111111}
    old = {100: 0x11111111, 200: 0x22222222}
    ok = stopped
    for a in (100, 200):
        pv = lib.vp_probe_spad_get(a)
        good = pv == expect[a]
        ok &= good
        print("%-8d 0x%08x   0x%08x   0x%08x   %s" %
              (a, expect[a], pv, old[a], "OK" if good else "MISMATCH"))
    print("VP run rc=%d" % rc)
    print("VERDICT: %s" %
          ("PASS：新 VP 与 RTL 仲裁/广播语义一致，且 RTL 拒绝该非法微码"
           if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
