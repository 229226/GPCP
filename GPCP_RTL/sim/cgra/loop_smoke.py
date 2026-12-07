#!/usr/bin/env python3
"""硬件循环 + 循环索引寻址冒烟（T53 T2）。

同一段微码用 REG_LOOP_CTRL(0x7C) 驱动硬件循环，验证两件事：
  1. loop_count=N 时 `acc += 1` 的循环体执行 N+1 次（spad 结果等于 N+1），
     且一次 loop run 的墙钟耗时显著小于 N+1 次独立 run 之和；
  2. LD/ST 带 imm[14]=1 时，第 iter 次迭代访问 `imm[9:0]+iter` 对应的槽。

用法：python3 sim/cgra/loop_smoke.py
依赖：sim/cgra/build/Vcgra_axi_lite（make -C sim/cgra）
"""
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "cgra", "tools"))
from cgra import Program, spad_addr, spad_idx  # noqa: E402

BIN = os.path.join(HERE, "build", "Vcgra_axi_lite")
OUT = os.path.join(HERE, "build")

REG_LOOP_CTRL = 0x007C

ACC_N = 15          # 循环体额外重复 15 次 → 共 16 次累加
IDX_M = 16          # 索引寻址：16 次迭代覆盖 16 个不同槽
ACC_BANK, ACC_WORD = 0, 0
IDX_SRC_BANK, IDX_DST_BANK = 1, 2
IDX_PROBE_WORDS = 20
SENTINEL = 0xFFFFFFFF

# 循环体紧邻 prologue/epilogue；num_cycles 只需覆盖到 loop_end+1 的结束判定拍。
ACC_CYCLES = 3      # lacc | mac ×16（硬件循环） | st
IDX_CYCLES = 3      # ld/st ×16（硬件循环） | 收尾 nop


def loop_ctrl(start, end, count):
    return ((count & 0x3FFF) << 18) | ((end & 0x1FF) << 9) | (start & 0x1FF)


def write_prog(prog, cycles, name):
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, name)
    with open(path, "w") as f:
        for w in prog.build(cycles):
            f.write("0x%010x\n" % w)
    return path


def write_preload(items, name):
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, name)
    with open(path, "w") as f:
        for a, v in items:
            f.write("%04x %08x\n" % (a, v))
    return path


def run(prog_path, pre_path, cycles, tag):
    """跑一次台架，返回 (spad 字典, 墙钟耗时秒, dump 里的 cycles)。"""
    dump = os.path.join(OUT, "loop_smoke_%s_dump.txt" % tag)
    cmd = [BIN, "--prog", prog_path, "--cycles", str(cycles),
           "--preload", pre_path, "--spad-dump", "0xA000", "832", "--dump", dump]
    t0 = time.perf_counter()
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                       env={k: v for k, v in os.environ.items() if k != "LD_LIBRARY_PATH"})
    elapsed = time.perf_counter() - t0
    if r.returncode != 0:
        print(r.stdout)
        print(r.stderr)
        sys.exit("台架运行失败（%s），returncode=%d" % (tag, r.returncode))
    spad = {}
    cycles_seen = None
    for line in open(dump):
        m = re.match(r"spad ([0-9a-fA-F]{4}) 0x([0-9a-fA-F]{8})", line)
        if m:
            spad[int(m.group(1), 16)] = int(m.group(2), 16)
            continue
        m = re.match(r"cycles (\d+)", line)
        if m:
            cycles_seen = int(m.group(1))
    return spad, elapsed, cycles_seen


def build_acc():
    """acc += 1 循环体：gpcp 的 MAC 用 imm 自身作乘数，1×1 = 1。"""
    prog = Program()
    prog.set(0, 0, "lacc", a="zero")                       # acc = 0
    prog.set(1, 0, "mac", a="imm", b="imm", imm=1)        # acc += 1
    prog.set(2, 0, "st", a="acc", imm=spad_idx(ACC_BANK, ACC_WORD))
    return write_prog(prog, ACC_CYCLES, "loop_acc_prog.hex")


def acc_preloads():
    dst = spad_addr(ACC_BANK, ACC_WORD)
    loop_pre = write_preload([(REG_LOOP_CTRL, loop_ctrl(1, 1, ACC_N)), (dst, 0)],
                             "loop_acc_pre.txt")
    single_pre = write_preload([(REG_LOOP_CTRL, loop_ctrl(1, 1, 0)), (dst, 0)],
                               "loop_acc_single_pre.txt")
    return loop_pre, single_pre, dst


def build_idx():
    """imm[14]=1 的 LD/ST：第 iter 次迭代读/写 imm[9:0]+iter 的槽。"""
    prog = Program()
    prog.set(0, 0, "ld", dst=0, imm=spad_idx(IDX_SRC_BANK, 0, loop_idx=True))
    prog.set(1, 0, "st", a=0, imm=spad_idx(IDX_DST_BANK, 0, loop_idx=True))
    return write_prog(prog, IDX_CYCLES, "loop_idx_prog.hex")


def idx_preload():
    items = [(REG_LOOP_CTRL, loop_ctrl(0, 1, IDX_M - 1))]
    for i in range(IDX_PROBE_WORDS):
        items.append((spad_addr(IDX_SRC_BANK, i),
                      (0x100 + i) if i < IDX_M else SENTINEL))
        items.append((spad_addr(IDX_DST_BANK, i), SENTINEL))
    return write_preload(items, "loop_idx_pre.txt")


def check_acc():
    """返回错误条数；同时打印循环次数与耗时对比。"""
    bad = 0
    prog = build_acc()
    pre_loop, pre_single, dst = acc_preloads()

    # 预热一次，避免首次进程启动 / 页缓存把计时拉偏
    run(prog, pre_single, ACC_CYCLES, "acc_warmup")

    spad, t_loop, cyc_loop = run(prog, pre_loop, ACC_CYCLES, "acc_loop")
    want = ACC_N + 1
    got = spad.get(dst)
    if got != want:
        print("  FAIL loop-count acc: got=%s want=0x%08x（%d 次累加）"
              % (hex(got) if got is not None else None, want, want))
        bad += 1
    else:
        print("[OK] loop-count：loop_count=%d 的 acc+=1 循环体累加 %d 次，"
              "spad[0x%04x]=0x%08x" % (ACC_N, want, dst, got))

    t_indep = 0.0
    cyc_indep = 0
    for k in range(ACC_N + 1):
        s, dt, cyc = run(prog, pre_single, ACC_CYCLES, "acc_single_%02d" % k)
        t_indep += dt
        cyc_indep += cyc or 0
        got1 = s.get(dst)
        if got1 != 1:
            print("  FAIL 独立 run #%d: acc=%s，期望 0x00000001"
                  % (k, hex(got1) if got1 is not None else None))
            bad += 1
            break

    speed = (t_indep / t_loop) if t_loop > 0 else 0.0
    print("[INFO] 耗时：loop run %.1f ms，%d 次独立 run 合计 %.1f ms（%.2fx）"
          % (t_loop * 1e3, ACC_N + 1, t_indep * 1e3, speed))
    print("[INFO] 阵列拍数：loop run %s vs %d 次独立 run %d"
          % (cyc_loop, ACC_N + 1, cyc_indep))
    if t_loop * 2.0 > t_indep:
        print("  FAIL loop-timing：loop run 未显著快于 %d 次独立 run"
              "（%.1f ms vs %.1f ms）" % (ACC_N + 1, t_loop * 1e3, t_indep * 1e3))
        bad += 1
    else:
        print("[OK] loop-timing：单次 loop run 比 %d 次独立 run 快 %.2fx"
              % (ACC_N + 1, speed))
    return bad


def check_idx():
    bad = 0
    spad, _, _ = run(build_idx(), idx_preload(), IDX_CYCLES, "idx")

    distinct = set()
    for i in range(IDX_M):
        want = 0x100 + i
        got = spad.get(spad_addr(IDX_DST_BANK, i))
        distinct.add(got)
        if got != want:
            if bad < 12:
                print("  FAIL loop-idx iter=%d dst_addr=0x%04x got=%s want=0x%08x"
                      % (i, spad_addr(IDX_DST_BANK, i),
                         hex(got) if got is not None else None, want))
            bad += 1
        if spad.get(spad_addr(IDX_SRC_BANK, i)) != want:
            if bad < 12:
                print("  FAIL loop-idx iter=%d 源槽被改写" % i)
            bad += 1

    for i in range(IDX_M, IDX_PROBE_WORDS):
        if spad.get(spad_addr(IDX_DST_BANK, i)) != SENTINEL:
            if bad < 12:
                print("  FAIL loop-idx 越界槽 dst word%d 被写" % i)
            bad += 1

    if bad == 0:
        print("[OK] loop-idx：imm[14]=1 的 LD/ST 在 %d 次迭代中依次访问 "
              "imm[9:0]+iter（%d 个不同槽），互不覆盖"
              % (IDX_M, len(distinct)))
    return bad


def main():
    if not os.path.exists(BIN):
        sys.exit("先构建台架：make -C sim/cgra")

    bad = check_acc()
    bad += check_idx()
    if bad:
        print("LOOP_SMOKE: FAIL (%d)" % bad)
        return 1
    print("LOOP_SMOKE: PASS — 硬件循环重复 N+1 次、耗时显著少于 N+1 次独立 run，"
          "且 imm[14] 索引寻址跨迭代访问不同槽")
    return 0


if __name__ == "__main__":
    sys.exit(main())