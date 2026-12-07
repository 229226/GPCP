#!/usr/bin/env python3
"""CPU 周期折算确定性验证（PRD P0-6 / A1 A2 A7 + 未命中双策略 + fork 漂移检查）。

用法（在 WSL 内、vp 根目录）：
  python3 tests/test_calib.py --fast    # A2/A7/未命中/fork 漂移（秒级）
  python3 tests/test_calib.py           # 追加 A1 标定复现（重跑标定两次，分钟级）
  python3 tests/test_calib.py --a1-preset nr-full --a1-seed 1

前提：make 已构建 build/gpcp-vp；标定表 calib/cpu_insn_table.json 已生成
（A1 除外——它自己重跑标定）。
"""
import argparse
import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
RUNNER = ROOT / "build" / "gpcp-vp"
TABLE = ROOT / "calib" / "cpu_insn_table.json"
WB = pathlib.Path("/mnt/d/Data/GPCP/wlbench")
WORK = ROOT / "build" / "test-calib"


def parse_dump(path):
    """dump 关键行 → dict（cycles/errors/cpu_insn/cpu_cycles/calib_status/perf）。"""
    out = {"perf": {}}
    for line in pathlib.Path(path).read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if not parts or parts[0].startswith("#"):
            continue
        k = parts[0]
        if k == "perf":
            out["perf"][int(parts[1])] = int(parts[2])
        elif k in ("cycles", "errors", "cpu_insn", "cpu_cycles", "calib_status"):
            out[k] = int(parts[1]) if k != "calib_status" else parts[1]
    return out


def run_vp(extra_args, name):
    """跑一次 gpcp-vp，返回 (returncode, dump_dict, stderr_text)。"""
    d = WORK / name
    d.mkdir(parents=True, exist_ok=True)
    dump = d / "cycles.txt"
    cmd = [str(RUNNER), "--cycles", str(dump), "--quiet"] + extra_args
    p = subprocess.run(cmd, cwd=str(ROOT), capture_output=True, text=True)
    dd = parse_dump(dump) if dump.exists() else {}
    return p.returncode, dd, p.stderr


def check_a2():
    """A2 查表路径确定性：同参数跑两次，dump 逐值 diff = 0。
    slots=8（标定验证内点，~1.3G cycles，不溢出 uint32 perf 计数器）。"""
    args = ["--preset", "default", "--slots", "8", "--seed", "1"]
    rc1, d1, _ = run_vp(args, "a2-r1")
    rc2, d2, _ = run_vp(args, "a2-r2")
    assert rc1 == rc2 == 0, f"runner exited {rc1}/{rc2}"
    assert d1 == d2, f"A2 FAIL: dumps differ\n  r1={d1}\n  r2={d2}"
    assert d1["calib_status"] == "ok", f"calib miss: {d1['calib_status']}"
    assert d1["cpu_insn"] > 0, "cpu_insn should be > 0 on hit"
    assert d1["cpu_cycles"] == round(d1["cpu_insn"] / 1.0), \
        "cpu_cycles should equal cpu_insn at IPC=1.0"
    if d1["cycles"] < 2 ** 32:   # perf 计数器是 uint32，超限饱和属既有行为
        assert d1["perf"][0] == d1["cycles"], "P_CYCLES should equal total cycles"
    print(f"PASS A2: deterministic, cpu_insn={d1['cpu_insn']}, "
          f"cpu_cycles={d1['cpu_cycles']}, status=ok")


def check_a7():
    """A7 IPC 线性生效：--ipc 2.0 时 cpu_cycles 精确减半（round 语义）。"""
    args = ["--preset", "default", "--slots", "8", "--seed", "1"]
    rc1, d1, _ = run_vp(args + ["--ipc", "1.0"], "a7-ipc1")
    rc2, d2, _ = run_vp(args + ["--ipc", "2.0"], "a7-ipc2")
    assert rc1 == rc2 == 0, f"runner exited {rc1}/{rc2}"
    insn = d1["cpu_insn"]
    assert insn > 0 and d2["cpu_insn"] == insn, "cpu_insn must not depend on IPC"
    expect = int(insn / 2.0 + 0.5)   # advance 的 +0.5 取整语义
    assert d2["cpu_cycles"] == expect, \
        f"A7 FAIL: ipc=2.0 cycles {d2['cpu_cycles']} != {expect} (insn {insn})"
    assert d2["cycles"] == d1["cycles"] - d1["cpu_cycles"] + d2["cpu_cycles"], \
        "total cycles must change exactly by the CPU delta"
    print(f"PASS A7: ipc 1.0->2.0, cpu_cycles {d1['cpu_cycles']} -> "
          f"{d2['cpu_cycles']} (= insn/2)")


def check_miss_paths():
    """未命中双策略（Q3）：--gate 硬失败 exit 3；交互 WARN + missing(...)。"""
    # 1) 无表项的 preset（phy-heavy 未标定）
    args = ["--preset", "phy-heavy", "--slots", "4", "--seed", "1"]
    rc, _, err = run_vp(args + ["--gate"], "miss-gate")
    assert rc == 3, f"gate should exit 3, got {rc}"
    assert "calib gate failure" in err, err
    rc, dd, err = run_vp(args, "miss-interactive")
    assert rc == 0 and dd["calib_status"].startswith("missing("), \
        f"interactive miss should mark calib_status, got {dd.get('calib_status')}"
    assert "WARN: cpu calib miss" in err
    assert dd["cpu_insn"] == 0 and dd["cpu_cycles"] == 0
    # 2) 指纹不匹配：digest 被篡改的表副本
    table = json.loads(TABLE.read_text(encoding="utf-8"))
    table["wlbench_fingerprint"]["digest"] = "0" * 64
    bad = WORK / "bad_digest_table.json"
    bad.write_text(json.dumps(table), encoding="utf-8")
    args = ["--preset", "default", "--slots", "4", "--seed", "1",
            "--calib", str(bad)]
    rc, _, err = run_vp(args + ["--gate"], "miss-fingerprint")
    assert rc == 3 and "missing(fingerprint)" in err, (rc, err)
    # 3) 表文件缺失
    rc, _, err = run_vp(["--preset", "default", "--slots", "4", "--seed", "1",
                         "--calib", str(WORK / "no_such_table.json"), "--gate"],
                        "miss-notable")
    assert rc == 3 and "missing(no-table)" in err, (rc, err)
    print("PASS miss: gate=exit3, interactive=WARN+missing(...), "
          "fingerprint/no-table both gated")


def check_ipc_arg_error():
    """--ipc 0 为参数错误（退出码 1）。"""
    rc, _, _ = run_vp(["--preset", "default", "--slots", "2", "--seed", "1",
                       "--ipc", "0"], "ipc-zero")
    assert rc == 1, f"--ipc 0 should be a usage error, got {rc}"
    print("PASS args: --ipc 0 rejected")


def check_fork_drift():
    """am_vp_cpu.c 与 wlbench am/vp/am_vp.c 的公共部分（4 原语 + main）
    必须机械一致（A6：fork 只允许 CPU 折算增量）。"""
    def fn_body(path, names):
        text = pathlib.Path(path).read_text(encoding="utf-8")
        out = {}
        for name in names:
            i = text.find(name)
            assert i >= 0, f"{name} not found in {path}"
            j = text.find("{", i)
            depth, k = 0, j
            while k < len(text):
                if text[k] == "{":
                    depth += 1
                elif text[k] == "}":
                    depth -= 1
                    if depth == 0:
                        break
                k += 1
            out[name] = text[i:k + 1]
        return out

    ours = str(ROOT / "src" / "am_vp_cpu.c")
    orig = str(WB / "am" / "vp" / "am_vp.c")
    names = ["wl_am_putch(char", "wl_am_putstr(const char",
             "uint64_t wl_am_uptime_us(void)", "wl_am_halt(int code)",
             "int main(int argc, char **argv)"]
    a, b = fn_body(ours, names), fn_body(orig, names)
    diff = [n for n in names if a[n] != b[n]]
    assert not diff, f"fork drift in shared code: {diff}"
    print(f"PASS fork-drift: {len(names)} shared functions identical to "
          f"wlbench am/vp/am_vp.c")


def table_view(path):
    """A1 对比视图：忽略 meta / expected_total_cycles_range / per_function_top10。"""
    t = json.loads(pathlib.Path(path).read_text(encoding="utf-8"))
    entries = []
    for e in t["entries"]:
        entries.append({
            "key": e["key"], "model": e["model"], "anchors": e["anchors"],
            "validation": e["validation"],
        })
    return {"schema_version": t["schema_version"],
            "fingerprint": t["wlbench_fingerprint"],
            "calib": t["calib"], "entries": entries}


def check_a1(preset, seed):
    """A1 标定可复现：同 preset+seed 重跑标定两次，对比视图逐值一致。"""
    out1 = WORK / "a1-run1.json"
    out2 = WORK / "a1-run2.json"
    base = ["bash", "tools/calibrate_cpu.sh", "--preset", preset,
            "--seed", str(seed)]
    for i, out in enumerate((out1, out2), 1):
        subprocess.run(base + ["--out", str(out)], cwd=str(ROOT), check=True)
        print(f"  A1 calibration run {i} done")
    v1, v2 = table_view(out1), table_view(out2)
    assert v1 == v2, f"A1 FAIL: table views differ\n  run1={json.dumps(v1, indent=1)}\n  run2={json.dumps(v2, indent=1)}"
    print(f"PASS A1: calibration reproducible for {preset}/seed={seed} "
          f"({len(v1['entries'])} entries)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--fast", action="store_true",
                    help="跳过 A1（不重跑标定）")
    ap.add_argument("--a1-preset", default="default")
    ap.add_argument("--a1-seed", type=int, default=1)
    args = ap.parse_args()

    WORK.mkdir(parents=True, exist_ok=True)
    assert RUNNER.exists(), f"missing runner: {RUNNER}（先 make）"
    assert WB.exists(), f"missing wlbench: {WB}"

    check_fork_drift()
    check_ipc_arg_error()
    if not TABLE.exists():
        print(f"SKIP A2/A7/miss: no table at {TABLE}（先 make calibrate）")
    else:
        check_a2()
        check_a7()
        check_miss_paths()
    if not args.fast:
        check_a1(args.a1_preset, args.a1_seed)
    else:
        print("SKIP A1 (--fast)")
    print("ALL PASS")


if __name__ == "__main__":
    main()
