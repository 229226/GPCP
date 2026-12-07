#!/usr/bin/env python3
"""虚拟原型对拍：
  A. ISA 语义：同一份微码在 VP 与 cgracc/frontend/imemsim.py 上跑，spad 逐位一致。
  B. 周期记账：读回 64 计数器，校验互斥状态账本 54+55+56 == cycles。
  C. wlbench：VP 跑出的结果字与纯 CPU golden 逐字一致。
"""
import argparse
import ctypes
import pathlib
import random
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "cgracc"))
from cgracc.frontend import imemsim  # noqa: E402

PES = 16
OPS = list(range(1, 14)) + [14, 15]


def load_probe(path):
    lib = ctypes.CDLL(str(path))
    lib.vp_probe_reset.restype = None
    lib.vp_probe_spad_set.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
    lib.vp_probe_spad_get.argtypes = [ctypes.c_uint32]
    lib.vp_probe_spad_get.restype = ctypes.c_uint32
    lib.vp_probe_imem_set.argtypes = [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32]
    lib.vp_probe_run.argtypes = [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32,
                                 ctypes.c_uint32]
    lib.vp_probe_run.restype = ctypes.c_int
    lib.vp_probe_cycles.restype = ctypes.c_uint64
    lib.vp_probe_perf.argtypes = [ctypes.c_uint32]
    lib.vp_probe_perf.restype = ctypes.c_uint32
    lib.vp_probe_errors.restype = ctypes.c_uint32
    return lib


def make_program(rng, cycles, spad_seed):
    """生成物理 bank 不冲突的微码。

    RTL 的 1R1W spad 要求静态调度避开同 bank 不同字（cgra_array.sv:443-458
    在冲突时直接 $error）。逻辑地址必须落在同一个 lb 内，spad_swz 才是
    双射、16 个 PE 才不会撞到同一物理 bank。
    """
    base = (spad_seed // 32) * 32
    grid = []
    for c in range(cycles):
        row = []
        for u in range(PES):
            op = rng.choice(OPS)
            sa = rng.randrange(16)
            sb = rng.randrange(16)
            dst = rng.randrange(8)
            if op in (14, 15):
                imm = base + (u * 3) % 16
            else:
                imm = rng.randrange(65536)
            w = ((op & 0xF) << 27) | ((sa & 0xF) << 23) | ((sb & 0xF) << 19) | \
                ((dst & 0x7) << 16) | (imm & 0xFFFF)
            row.append(w)
        grid.append(row)
    return grid


def check_isa(lib, rounds=6):
    rng = random.Random(0x47504331)
    for t in range(rounds):
        cycles = rng.randrange(8, 40)
        # 硬件 imm[9:0] 是 10 位 spad 地址；imemsim 用扁平键，须限制到同一域
        spad_seed = rng.randrange(0, 900)
        grid = make_program(rng, cycles, spad_seed)

        base = (spad_seed // 32) * 32
        spad = {i: rng.randrange(1 << 32) for i in range(base, base + 16)}
        expected = dict(spad)
        imemsim.run_prog(grid, expected)

        lib.vp_probe_reset()
        for i, v in spad.items():
            lib.vp_probe_spad_set(i, v & 0xFFFFFFFF)
        words = [w for row in grid for w in row]
        for i, w in enumerate(words):
            lib.vp_probe_imem_set(0, i, w)
        rc = lib.vp_probe_run(0, cycles, 0, 0)
        assert rc == 0, f"array_run failed: {rc}"

        bad = []
        for i in sorted(expected):
            got = lib.vp_probe_spad_get(i)
            if got != (expected[i] & 0xFFFFFFFF):
                bad.append((i, hex(expected[i] & 0xFFFFFFFF), hex(got)))
        assert not bad, f"ISA mismatch round {t}: {bad[:6]}"
        assert lib.vp_probe_errors() == 0
    print(f"PASS ISA: {rounds} random programs, spad bit-exact vs imemsim")


def check_counters(lib):
    lib.vp_probe_reset()
    words = [0] * (3 * PES)
    for i, w in enumerate(words):
        lib.vp_probe_imem_set(0, i, w)
    assert lib.vp_probe_run(0, 3, 0, 0) == 0
    c = lib.vp_probe_cycles()
    busy = lib.vp_probe_perf(1)
    a, b, cpu = (lib.vp_probe_perf(i) for i in (54, 55, 56))
    # RTL: 优先级 阵列 > DMA > CPU，三者互斥；wait(55) 是 DMA(54) 的子集
    assert busy + a + cpu == c, f"ledger mismatch: {busy}+{a}+{cpu} != {c}"
    assert b <= a, f"wait {b} should be subset of DMA {a}"
    assert busy == 3, "array_busy should be 3"
    assert lib.vp_probe_perf(2) == 1, "array_runs should be 1"
    print(f"PASS counters: cycles={c}, ledger array={busy} DMA={a} wait={b} CPU={cpu}")


def check_wlbench(runner, slots=5, seed=1):
    root = ROOT
    out = root / "vp" / "build"
    out.mkdir(exist_ok=True)
    base, mixed, cycles = out / "base.txt", out / "vp_result.txt", out / "vp_cycles.txt"
    golden = root / "wlbench" / "build" / "wlbench_host"
    assert golden.exists(), f"missing golden: {golden}"
    # 两边用**完全相同**的全量 CLI（AM 化后 VP 与 host 是同一份程序，
    # 只换了 am/<platform>/；参数解析完全一致，不必再手工对齐子集）。
    common = ["--preset", "nr-full", "--seed", str(seed), "--slots", str(slots)]
    subprocess.run([str(golden)] + common + ["--result", str(base), "--quiet"],
                   check=True)
    subprocess.run([str(runner)] + common +
                   ["--result", str(mixed), "--cycles", str(cycles), "--quiet"],
                   check=True)
    a = base.read_text(encoding="utf-8").splitlines()
    b = mixed.read_text(encoding="utf-8").splitlines()
    assert a == b, "wlbench result mismatch (VP vs CPU golden)"
    print(f"PASS wlbench: {slots} slots seed={seed}, {len(b)} result words bit-exact")
    check_cpu_ledger(cycles, slots=slots)


def check_cpu_ledger(dump_path, slots=5):
    """CPU 账本用例：dump 在 errors 行后追加 cpu_insn/cpu_cycles/calib_status。

    nr-full@5 未在锚点且表项 low_confidence 时按 Q3 降级：calib_status 必须
    显式 missing(...)，禁止静默 0；命中时 cpu_cycles == round(cpu_insn/IPC)。"""
    d = parse_dump(dump_path)
    assert "calib_status" in d, "dump missing calib_status line"
    assert "cpu_insn" in d and "cpu_cycles" in d, "dump missing cpu_* lines"
    if d["calib_status"] == "ok":
        assert d["cpu_insn"] > 0, "hit but cpu_insn is 0"
        assert d["cpu_cycles"] > 0
        print(f"PASS cpu-ledger: hit, cpu_insn={d['cpu_insn']}, "
              f"cpu_cycles={d['cpu_cycles']}")
    else:
        assert d["calib_status"].startswith("missing("), \
            f"calib_status not explicit: {d['calib_status']}"
        assert d["cpu_insn"] == 0 and d["cpu_cycles"] == 0, \
            "miss path must record 0 cpu with explicit missing(...) status"
        print(f"PASS cpu-ledger: degraded, calib_status={d['calib_status']} "
              "(no silent zero)")


def parse_dump(path):
    """gpcp-vp 的 --cycles dump 关键行 → dict（供 CPU 账本用例）。"""
    out = {}
    for line in pathlib.Path(path).read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] in ("cycles", "errors", "cpu_insn",
                                            "cpu_cycles", "calib_status"):
            out[parts[0]] = (parts[1] if parts[0] == "calib_status"
                             else int(parts[1]))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runner", required=True)
    ap.add_argument("--probe", required=True)
    ap.add_argument("--slots", type=int, default=5)
    args = ap.parse_args()

    lib = load_probe(args.probe)
    check_isa(lib)
    check_counters(lib)
    check_wlbench(args.runner, slots=args.slots)


if __name__ == "__main__":
    main()
