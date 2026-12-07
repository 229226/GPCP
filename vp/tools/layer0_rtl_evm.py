#!/usr/bin/env python3
"""T5: layer0(DEG8) 跨页 RTL 端到端 EVM 对账。

把 cgracc 生成的 wl_ldpc_layer_0_compact 微码（data_words=1536，stride=96
紧凑布局，msg 视图跨 page0/page1）装进按 11 位 spad 地址重建的 Verilator 台架
（GPCP_RTL/sim/cgra/build/Vcgra_axi_lite），用硬件循环（start=0,end=359,
count=79）跑 80 轮，读回 spad[0..1535] 与 host 宏版 wl_ldpc_layer_0_cgra
黄金逐位比较。

布局（C-LAYER42-KERNEL@1，视图 stride=96）：
  post 视图 = data[k*96 + r]           k=0..7,  r=0..79   （0..767，r=80..95 空）
  msg  视图 = data[768 + k*96 + r]                       （768..1535，跨页）

spad 逻辑索引 = 数据视图下标；host 写地址 0xA000+i*4，i>=1024 即 page1。
台架 host 窗口与 PE 访存都按 11 位逻辑地址 + spad_swz 映射，因此页由地址
bit10 唯一决定，无需设置 REG_BUF_PAGE。

用法（WSL，台架是 Linux ELF）：
    python3 vp/tools/layer0_rtl_evm.py [--recompile] [--trips N]

输出 `MISMATCH 0/1536` 时退出码 0。--recompile 强制用 cgracc 重新编译
紧凑内核（--auto --hw-loop --outline-inwords，与 verify_all42 一致）。

退出码：0=逐位一致；1=有差异；2=台架不可执行（物理 spad bank 冲突或运行失败）。

注意：视图 stride=96（96=3×32）使 hw-loop 平移后同一 r 的 DEG 个地址物理
bank 两两不同，完整 80 轮应无 1R1W bank 冲突；脚本运行前仍会预检并在冲突时
报具体 r/重复 bank。
"""
from __future__ import annotations

import argparse
import importlib.util
import os
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SIM = REPO / "GPCP" / "sim" / "cgra" / "build" / "Vcgra_axi_lite"
OUT42 = REPO / "vp" / "build" / "t53-hwloop" / "compact" / "_all42"
VERIFY42 = REPO / "vp" / "build" / "t53-hwloop" / "compact" / "verify_all42.py"
WORK = REPO / "vp" / "build" / "layer0_rtl"

LAYER = 0
KERNEL = "wl_ldpc_layer_0_compact"
ZC = 80
STRIDE = 96           # 视图 stride（96=3×32，避免 hw-loop 平移后物理 bank 冲突）
SPAD_BASE = 0xA000
REG_LOOP_CTRL = 0x007C
LOOP_START = 0

LOOP_TRIPS = 80           # loop_count = 79


def load_verify42():
    """复用 verify_all42 的编译/解析/黄金逻辑（同一套 cgracc 产物契约）。"""
    sys.path.insert(0, str(VERIFY42.parent))
    spec = importlib.util.spec_from_file_location("verify_all42", VERIFY42)
    if spec is None or spec.loader is None:
        raise SystemExit("无法加载 %s" % VERIFY42)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def ensure_kernels(v, recompile: bool) -> None:
    kh = OUT42 / "kernels.h"
    st = OUT42 / "host_stubs.c"
    if kh.is_file() and st.is_file() and not recompile:
        return
    params = v.parse_layer_params(v.SRC_LAYERS)
    print("[layer0] 编译 %s → %s" % (v.SRC_COMPACT.name, OUT42))
    rc, log = v.compile_compact(OUT42, params, [])
    (OUT42 / "compile.log").write_text(log, encoding="utf-8")
    if rc != 0 or not kh.is_file() or not st.is_file():
        print(log[-2000:])
        raise SystemExit("compile-c 失败 rc=%d" % rc)


def make_data(seed: int, prm: dict) -> list[int]:
    """确定性 LCG，只填有效视图，stride=96 的 padding 区（r=ZC..95）保持 0。

    有效视图：post = k*STRIDE+r，msg = MSG_OFF+k*STRIDE+r（k<DEG, r<ZC）。
    与 verify_all42 的 make_case / golden 输出口径一致，padding 不参与计算。
    """
    deg, msg_off, n = prm["deg"], prm["msg_off"], prm["data_words"]
    x = seed & 0xFFFFFFFF
    out = [0] * n

    def _next() -> int:
        nonlocal x
        x = (1103515245 * x + 12345) & 0x7FFFFFFF
        return (x >> 5) % 60001 - 30000

    for k in range(deg):
        for r in range(ZC):
            out[k * STRIDE + r] = _next()
    for k in range(deg):
        for r in range(ZC):
            out[msg_off + k * STRIDE + r] = _next()
    return out


def write_inputs(work: Path, prog: list[int], loop_ctrl: int,
                 data: list[int], consts: dict[int, int]) -> tuple[Path, Path]:
    work.mkdir(parents=True, exist_ok=True)
    pprog = work / "layer0_prog.hex"
    ppre = work / "layer0_preload.txt"
    with open(pprog, "w") as f:
        f.write("\n".join("0x%016x" % (w & 0xFFFFFFFFFFFFFFFF) for w in prog) + "\n")
    # 常量常驻区（如 spad[1285]=Q8 缩放、[1286]=32000 钳位）也在 page1，
    # 必须与 cgracc_prime 的 upload 一致地预置，否则微码读到 0。
    words = dict(consts)
    for i, v in enumerate(data):
        words[i] = v
    lines = ["%x %x" % (SPAD_BASE + i * 4, v & 0xFFFFFFFF)
             for i, v in sorted(words.items())]
    lines.append("%x %x" % (REG_LOOP_CTRL, loop_ctrl & 0xFFFFFFFF))
    with open(ppre, "w") as f:
        f.write("\n".join(lines) + "\n")
    return pprog, ppre


def run_rtl(work: Path, prog: list[int], loop_ctrl: int, data: list[int],
            consts: dict[int, int], cycles: int) -> dict[int, int]:
    pprog, ppre = write_inputs(work, prog, loop_ctrl, data, consts)
    pdump = work / "layer0_rtl_dump.txt"
    cmd = [str(SIM), "--prog", str(pprog), "--cycles", str(cycles),
           "--preload", str(ppre),
           "--spad-dump", "0xA000", str(len(data)), "--dump", str(pdump)]
    env = dict(os.environ)
    env.pop("LD_LIBRARY_PATH", None)
    r = subprocess.run(cmd, capture_output=True, text=True, env=env)
    if r.returncode != 0:
        raise SystemExit("台架运行失败 rc=%d: %s"
                         % (r.returncode, (r.stderr or "")[-800:]))
    got: dict[int, int] = {}
    for ln in pdump.read_text(errors="replace").splitlines():
        m = re.match(r"spad ([0-9a-fA-F]+) 0x([0-9a-fA-F]+)", ln)
        if m:
            got[(int(m.group(1), 16) - SPAD_BASE) // 4] = int(m.group(2), 16)
    return got


def _bank_helpers():
    """取通用物理 bank 模型（C-BANK-MODEL@1）的 phys_bank / phys_word。"""
    cgra_path = str(REPO / "cgracc")
    if cgra_path not in sys.path:
        sys.path.insert(0, cgra_path)
    from cgracc.sched.spad_bank import phys_bank, phys_word
    return phys_bank, phys_word


def first_bank_conflict(v, kern: dict, loop_ctrl: int, body_cycles: int):
    """展开硬件循环后逐拍检查 1R1W spad 的读/写口冲突。

    物理映射复用 cgracc.sched.spad_bank（C-BANK-MODEL@1，与 cgra_array.sv 的
    spad_swz/spad_hash 逐位一致）。返回
    (轮次, 机身拍, 'LD'/'ST', 物理 bank, 该 bank 上的不同字集合)，无冲突返回 None。
    """
    phys_bank, phys_word = _bank_helpers()
    pes = kern["pes"]
    words = kern["prog"]
    grid = [words[r * pes:(r + 1) * pes] for r in range(body_cycles)]
    rows = v._expand_loop(grid, loop_ctrl)
    for ci, row in enumerate(rows):
        for want_ld in (True, False):
            words_by_bank: dict[int, set[int]] = {}
            for w in row:
                op = (w >> 30) & 0xF
                if (op == 14) != want_ld or op not in (14, 15):
                    continue
                addr = w & 0x7FF
                bank = phys_bank(addr)
                words_by_bank.setdefault(bank, set()).add(phys_word(addr))
            for bank, wset in words_by_bank.items():
                if len(wset) > 1:
                    return ci // body_cycles, ci % body_cycles, \
                        ("LD" if want_ld else "ST"), bank, sorted(wset)
    return None


def partial_ref(data: list[int], prm: dict, r_max: int) -> list[int]:
    """wl_ldpc_layer_0_compact 的逐位等价参考，只处理 r < r_max。

    直接以紧凑 data 视图（post=k*80+r，msg=MSG_OFF+k*80+r）计算；
    r_max=80 时与 host 宏版结果一致，r_max<80 时未处理的字保持输入值。
    """
    deg, msg_off = prm["deg"], prm["msg_off"]

    def s32(x: int) -> int:
        x &= 0xFFFFFFFF
        return x - (1 << 32) if x & 0x80000000 else x

    out = [v & 0xFFFFFFFF for v in data]
    for r in range(r_max):
        signs = 0
        a = []
        xs = []
        for k in range(deg):
            x = s32(out[k * STRIDE + r] - out[msg_off + k * STRIDE + r])
            n = -1 if x < 0 else 0
            mag = (x + n) ^ n
            signs ^= n
            xs.append(x)
            a.append(mag if mag < 32000 else 32000)
        min1, min2, idx1 = 0x7FFFFFFF, 0x7FFFFFFF, -1
        for k, ak in enumerate(a):
            if ak < min1:
                min2, min1, idx1 = min1, ak, k
            elif ak < min2:
                min2 = ak
        for k in range(deg):
            out_k = min(a[j] for j in range(deg) if j != k)
            mag = out_k - ((out_k + 3) >> 2)
            mask = signs ^ (-1 if xs[k] < 0 else 0)
            e = s32((mag ^ mask) - mask)
            out[k * STRIDE + r] = s32(xs[k] + e)
            out[msg_off + k * STRIDE + r] = e
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="layer0(DEG8) 跨页 RTL 端到端对账")
    ap.add_argument("--recompile", action="store_true",
                    help="强制用 cgracc 重新编译紧凑内核")
    ap.add_argument("--seed", type=int, default=20261203, help="输入 LCG 种子")
    ap.add_argument("--trips", type=int, default=0,
                    help="硬件循环轮数（默认取微码 loop_ctrl 的完整轮数；更小为前缀诊断）")
    args = ap.parse_args(argv)

    v = load_verify42()
    ensure_kernels(v, args.recompile)

    ktext = (OUT42 / "kernels.h").read_text(encoding="utf-8", errors="replace")
    stext = (OUT42 / "host_stubs.c").read_text(encoding="utf-8", errors="replace")
    kern = v.parse_kernel(ktext, KERNEL)
    consts = v.parse_consts_from_stubs(stext, KERNEL)
    if not kern["prog"] or not kern["cycles"]:
        raise SystemExit("kernels.h 中未解析到 %s（未发射/未下沉）" % KERNEL)
    if len(kern["cycles"]) != 1:
        raise SystemExit("layer0 期望单段，实际 %d 段" % len(kern["cycles"]))
    cycles = kern["cycles"][0]
    loop_ctrl = kern["loop_ctrl"][0] if kern["loop_ctrl"] else 0
    if not loop_ctrl:
        raise SystemExit("layer0 微码未启用硬件循环（loop_ctrl=0）")

    params = v.parse_layer_params(v.SRC_LAYERS)
    prm = params[LAYER]
    dw = prm["data_words"]
    if dw != 1536:
        raise SystemExit("layer0 data_words=%d != 1536（未按 DEG8 stride=96 布局生成）" % dw)

    # 循环契约：机身必须覆盖整段（end = seg_cycles-1），完整轮数由 loop_ctrl 决定
    # （列并行后 DEG8 的 trip 不再是 80，而是 80/K）。
    start, end, count = loop_ctrl & 0x1FF, (loop_ctrl >> 9) & 0x1FF, (loop_ctrl >> 18) & 0xFFFF
    full_trips = count + 1
    if start != LOOP_START or end + 1 != cycles:
        print("[layer0] 警告：微码 loop_ctrl=%#x 与期望 (0,%d,%d) 不一致"
              % (loop_ctrl, cycles - 1, full_trips - 1))
    trips = args.trips or full_trips
    if not 1 <= trips <= full_trips:
        raise SystemExit("--trips 必须在 1..%d" % full_trips)
    run_ctrl = start | (end << 9) | ((trips - 1) << 18)
    print("[layer0] DEG=%d data_words=%d seg_cycles=%d loop(start=%d,end=%d,trips=%d) "
          "post[0..767] msg[768..1535]"
          % (prm["deg"], dw, cycles, start, end, trips))
    if trips < full_trips:
        print("[layer0] PARTIAL：只跑前 %d 轮（诊断跨页访问）" % trips)

    # 硬件 1R1W spad 无法同拍同 bank 读两个不同字：调度在 loop_idx 平移后
    # 必须无冲突，否则台架断言直接中止（与 page 无关也可触发）。
    conflict = first_bank_conflict(v, kern, run_ctrl, cycles)
    if conflict is not None:
        r, body, kind, bank, wset = conflict
        print("[layer0] BLOCKED：hw-loop 展开后 r=%d 机身拍 %d 出现 %s 物理 bank 冲突："
              "bank=%d(page%d) 不同字=%s"
              % (r, body, kind, bank, bank >> 5, wset))
        print("[layer0] 根因：微码调度只保证 loop_idx=0 的 bank 分布，"
              "loop_idx 平移后同一物理 bank 落在多个不同字；"
              "RTL 1R1W spad 无暂停能力，cgra_array 仿真断言 $error 中止。")
        print("[layer0] 该冲突在 page0（bit10=0）即可触发，与本次 11 位跨页寻址无关。")
        return 2

    data = make_data(args.seed, prm)
    # 列并行后每次硬件循环处理 K=ZC/full_trips 列；一次完整循环覆盖全部 80 列，
    # 用 host 宏版黄金；前缀诊断只覆盖前 trips*K 列，用等价 Python 参考。
    cols_per_trip = ZC // full_trips
    expected = (v.Golden(WORK / "golden").compute(LAYER, prm, data, "layer0")
                if trips == full_trips
                else partial_ref(data, prm, min(ZC, trips * cols_per_trip)))
    got = run_rtl(WORK, kern["prog"], run_ctrl, data, consts, cycles)

    bad = 0
    missing = 0
    for i in range(dw):
        if i not in got:
            missing += 1
            if missing <= 8:
                print("  data[%d] (page%d) 未读回" % (i, i >> 10))
            bad += 1
            continue
        if (got[i] & 0xFFFFFFFF) != (expected[i] & 0xFFFFFFFF):
            if bad < 8:
                print("  data[%d] (page%d) RTL=%08x ref=%08x"
                      % (i, i >> 10, got[i] & 0xFFFFFFFF, expected[i] & 0xFFFFFFFF))
            bad += 1
    tag = "host 黄金" if trips == LOOP_TRIPS else "PARTIAL 参考(trips=%d)" % trips
    print("layer0 RTL vs %s: MISMATCH %d/%d" % (tag, bad, dw))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())