#!/usr/bin/env python3
"""SoC 基本功能测试集的数值对拍。

每个 case 的期望值在这里独立手算（不读取 bench 里的 expected 副本作为唯一
依据），与 Verilator dump 里 CPU 读回的 CGRA 输出逐字比较；同时校验 bench
写入的预计算副本、marker、cgracc 搬运错误计数、结尾字与超时。
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32  # noqa: E402

MARKER = 0x53554954  # "SUIT"
EXIT_MAGIC = 0x600D


def crc24b_rep_expected() -> list[int]:
    """crc24b_rep 的独立期望：位串行 LFSR 直接实现 TS 38.212 gCRC24B
    （0x1800063），与 wlbench/core/wl_crc.c 的矩阵/查表实现、与 DUT 均无关。
    链式三次：in=[0x00000002, o1, o2]。"""
    def lfsr(crc: int, word: int) -> int:
        for i in range(32):
            fb = ((crc >> 23) & 1) ^ ((word >> i) & 1)
            crc = (crc << 1) & 0xFFFFFF
            if fb:
                crc ^= 0x800063
        return crc

    x = 0x00000002
    out = []
    for _ in range(3):
        x = lfsr(0, x)          # 内核每次都从 crc=0 起（见 crc24b_rep.c）
        out.append(x)
    return out


CASES = {
    "dot8": {
        "n": 1,
        "expect": [240],  # sum i*(i+2), i=1..8
        "inputs": "a=1..8 b=2..9",
            "runs": 1,
    },
    "vadd8": {
        "n": 8,
        "expect": [11, 22, 33, 44, 55, 66, 77, 88],
        "inputs": "a=1..8 b=10,20,..,80",
            "runs": 1,
    },
    "scale8": {
        "n": 8,
        "expect": [3, 6, 9, 12, 15, 18, 21, 24],
        "inputs": "in=1..8 k=3",
            "runs": 1,
    },
    "relu8": {
        "n": 8,
        "expect": [0, 3, 0, 7, 0, 0, 9, 0],
        "inputs": "in=-5,3,-2,7,0,-1,9,-8",
            "runs": 1,
    },
    "sum16": {
        "n": 1,
        "expect": [136],  # 1+...+16
        "inputs": "in=1..16",
            "runs": 1,
    },
    "bitop": {
        "n": 8,
        "expect": [40, 81, 123, 162, 202, 247, 285, 324],
        "inputs": "a=1..8 b=10,20,..,80",
            "runs": 1,
    },
    "clamp8": {
        "n": 8,
        "expect": [0, 50, 100, 100, 0, 0, 99, 100],
        "inputs": "in=-5,50,200,100,-1,0,99,101",
            "runs": 1,
    },
    "maxmin8": {
        "n": 8,
        "expect": [3, 3, 3, 5, 6, 7, 5, 3],
        "inputs": "a=1,5,9,3,7,2,8,4 b=4,2,6,8,1,9,3,7",
            "runs": 1,
    },
    "div4": {
        "n": 8,
        "expect": [0, 1, 1, 3, 5, 6, 7, 0],
        "inputs": "in=1,4,7,12,20,24,31,0",
            "runs": 1,
    },
    "loop_scale8": {
        "n": 8,
        "expect": [4, 7, 10, 13, 16, 19, 22, 25],
        "inputs": "in=1..8, out=in*3+1",
            "runs": 1,
    },
    "dot256": {
        "n": 1,
        "expect": [5625216],  # sum_{i=1..256} i*i
        "inputs": "a=b=1..256",
            "runs": 1,
    },
    "multi": {
        "n": 24,
        "expect": [
            101, 102, 103, 104, 105, 106, 107, 108,
            -1, -2, -3, -4, -5, -6, -7, -8,
            1, 4, 9, 16, 25, 36, 49, 64,
        ],
        "inputs": "madd8/mneg8/msqr8 on in=1..8",
        "runs": 3,   # 三个内核各调一次
    },
    "matvec4": {
        "n": 4,
        "expect": [30, 70, 110, 150],
        "inputs": "A=1..16 row-major, x=1,2,3,4",
        "runs": 1,
    },
    "crc24b_rep": {
        "n": 3,
        "expect": crc24b_rep_expected(),
        "runs": 3,   # 同核链式 3 次调用，每次 1 段 1 个 run start
        "inputs": "in=[0x00000002, o1, o2]（链式：第 k+1 次输入 = 第 k 次输出）",
    },
}



def s32(v: int) -> int:
    """dump 按 32-bit 无符号展开；内核输出语义是 int32。"""
    return v - (1 << 32) if v & 0x80000000 else v


def check_case(case: str, path: str) -> int:
    spec = CASES[case]
    n = spec["n"]
    expect = spec["expect"]

    st = parse_dump(path)
    w = words32(st)
    ok = True

    def check(name: str, cond: bool, got: str) -> None:
        nonlocal ok
        print(f"[{'OK' if cond else 'FAIL'}] {name}: {got}")
        ok = ok and cond

    check("exit code 0x600D", st.get("exit_code", 0) == EXIT_MAGIC,
          hex(st.get("exit_code", 0)))
    check("no timeout", st.get("timeout", 0) == 0, str(st.get("timeout", 0)))

    need = 3 + 2 * n + 2
    if len(w) < need:
        print(f"[FAIL] dump 太短：{len(w)} words，需要 {need}")
        return 2

    check("marker", w[0] == MARKER, hex(w[0]))
    check("result count", w[1] == n, str(w[1]))
    check("cgracc_stub_err == 0", w[2] == 0, str(w[2]))

    actual = [s32(x) for x in w[3:3 + n]]
    bench_expected = [s32(x) for x in w[3 + n:3 + 2 * n]]
    # suite_common.h 在 [3+2n] 上报 PERF_ARRAY_RUNS（本 bench 的 CGRA 启动
    # 次数）。每个 case 在 CASES["runs"] 里给出预期启动次数：数值碰巧对但
    # start 被丢弃/多跑的情形在这里被抓住（执行次数与数值独立校验）。
    check("array_runs", w[3 + 2 * n] == spec["runs"],
          f"{w[3 + 2 * n]} (expect {spec['runs']})")
    for i, (got, want) in enumerate(zip(actual, expect)):
        check(f"actual[{i}] == {want}", got == want, str(got))
    check("bench expected == python expected", bench_expected == expect,
          str(bench_expected))
    check("epilogue 0x600D", w[3 + 2 * n + 1] == EXIT_MAGIC, hex(w[3 + 2 * n + 1]))

    print(f"[{case}] {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def main() -> int:
    if len(sys.argv) != 3 or sys.argv[1] not in CASES:
        print("usage: check_suite.py <case> <dump>", file=sys.stderr)
        print("cases: " + " ".join(CASES), file=sys.stderr)
        return 2
    return check_case(sys.argv[1], sys.argv[2])


if __name__ == "__main__":
    raise SystemExit(main())