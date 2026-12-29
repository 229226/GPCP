#!/usr/bin/env python3
"""wlbench_cgra 变体整链 smoke 判定器（B0@1：CRC 下沉 CGRA，其余 CPU）。

判据（缺一不可）
----------------
1. 跑完：`exit_code == 0x600D`、`timeout == 0`；
2. dump 足够长（>= RESULT_WORDS + 72 个 uint32）；
3. header 24 字与变体 golden 逐字一致（magic/version/length/field_count/
   config_hash 全部在内——config_hash 对不上说明 smoke 参数与 host 不同参）；
4. **非 perf_work 字逐字一致**：`0..RESULT_WORDS` 里排除契约 `cat=perf_work`
   的 13 个工作量计数（phy_fft_ops/phy_ldpc_ops/phy_ldpc_iters、3 载波 ×
   (fft_ops,ldpc_ops)、4 层 phy_ops），其余每一个字都必须与 golden 相同，
   无容差；
5. 尾部协议：marker 0x574C4243、slots == header.slots、seed == 1、0x600D；
6. 桩反向证据：`stub_err == 0`、`stub_sat == 0`（搬运/装载/启动失败或量化
   饱和 = CRC 下沉通道坏了，不是"精度差一点"，不能放过）；
7. 阵列反向证据：`array_busy > 0`、`array_runs > 0`、`inst_issued > 0`
   （否则"CRC 桩根本没碰 CGRA 也算过"）；
8. 预算：`cycles <= --max-cycles`（默认 3e7，防止悄悄退化成长仿真）。

perf_work 的 13 个字**不参与判定**，但会逐字报告差异：它们是工作量计数，
不是算法结果；SoC 与 golden 若不同，说明链路实际执行的工作量与 host 有差，
需要人看（不自动 FAIL 是为了不让 golden 绑定某一版实现细节——与
`wlbench_cgra/testbench/result_spec.py` 的 NON_CONFORMANCE_CATS 口径一致）。

退出码
------
0 = PASS；1 = FAIL；2 = 用法/契约错误。
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32            # noqa: E402

EPI = 0x600D
MARKER = 0x574C4243

# 尾部协议长度（32-bit 字）：marker/slots/seed/epi + 65 perf（含 64=agu_busy）
# + minstret(2) + stub_err/stub_sat + wl_rt_cgra_off + [74]=perf idx65 bus_busy。
# 与 wlbench_cgra_bm.c 一致。
TAIL_WORDS = 75
PERF_OFF, PERF_N = 4, 65
MINSTRET_OFF = 69
STUB_ERR_OFF, STUB_SAT_OFF = 71, 72
BUS_BUSY_OFF = 74

# CGRA 性能计数器索引（sw/include/perf.h）
PERF_ARRAY_BUSY, PERF_ARRAY_RUNS, PERF_INST_ISSUED, PERF_DMA_BEATS = 1, 2, 3, 15


def _repo_root() -> Path:
    # tools/checks/<this> -> GPCP_RTL/tools/checks -> ... -> 仓库根（GPCP）
    return Path(__file__).resolve().parents[3]


def _load_contract(path: Path):
    spec = importlib.util.spec_from_file_location("contract_gen_cgra", path)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load contract: %s" % path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def load_golden(path: Path, nwords: int) -> list[int]:
    """读变体 golden（`下标 十进制值` 文本，首行 # 注释）。缺字直接报错。"""
    out: dict[int, int] = {}
    for ln in path.read_text(encoding="utf-8", errors="replace").splitlines():
        ln = ln.strip()
        if not ln or ln.startswith("#"):
            continue
        t = ln.split()
        if len(t) < 2:
            continue
        try:
            idx = int(t[0], 0)
            val = int(t[1], 0) & 0xFFFFFFFF
        except ValueError:
            continue
        out[idx] = val
    missing = [i for i in range(nwords) if i not in out]
    if missing:
        raise SystemExit("[FAIL] golden 缺字：%s（共缺 %d）"
                         % (missing[:8], len(missing)))
    return [out[i] for i in range(nwords)]


def main() -> int:
    ap = argparse.ArgumentParser(description="wlbench_cgra 变体整链 smoke 判定")
    ap.add_argument("dump")
    ap.add_argument("--golden", default="",
                    help="变体 golden；默认 wlbench_cgra/testbench/golden/smoke_s1_seed1.txt")
    ap.add_argument("--max-cycles", type=int, default=30_000_000)
    ap.add_argument("--cpu-reference", action="store_true",
                    help="CPU 参考运行（同 ELF 运行期开关关闭 CGRA）：跳过 array_busy/array_runs/inst_issued 的反向证据检查")
    ap.add_argument("--allow-derived-stats", action="store_true",
                    help="允许 phy_post_ber_ppm / phy_evm_mdb 两个派生浮点统计字"
                         "有界偏差（tiled RISC-V CPU 与 host x86 舍入差）；"
                         "整数/协议/桩证据仍逐字严格")
    ap.add_argument("--fx-phy", action="store_true",
                    help="定点 CGRA PHY 新契约（WL_PHY_FX_FFT）：1 PRB 的 TX IFFT /"
                         " RX FFT 走 FFT8 两级定点核，仅 5 个派生浮点统计字段"
                         "（raw/post BER、EVM/NMSE/SNR 估计）允许有界偏差，"
                         "其余 291 字（含所有协议/KPI/decode 计数）仍逐字")
    ap.add_argument("--json", default="", help="把结构化结论写进该文件")
    args = ap.parse_args()

    root = _repo_root()
    golden_p = (Path(args.golden) if args.golden
                else root / "wlbench_cgra/testbench/golden/smoke_s1_seed1.txt")
    contract_p = root / "wlbench_cgra/testbench/contract.gen.py"
    dump_p = Path(args.dump)

    for p, what in ((dump_p, "dump"), (golden_p, "golden"),
                    (contract_p, "契约 contract.gen.py")):
        if not p.is_file():
            print("[FAIL] 找不到%s：%s" % (what, p))
            return 2

    try:
        C = _load_contract(contract_p)
    except Exception as exc:                       # noqa: BLE001 —— 契约坏了就是 exit 2
        print("[FAIL] 载入契约失败：%s" % exc)
        return 2

    NW = int(C.RESULT_WORDS)
    if int(C.MAGIC) != MARKER or NW <= 0:
        print("[FAIL] 契约常量异常：MAGIC=0x%08x RESULT_WORDS=%d"
              % (int(C.MAGIC), NW))
        return 2
    perf_set = {int(f["index"]) for f in C.FIELDS if f.get("cat") == "perf_work"}
    perf_names = {int(f["index"]): f["name"] for f in C.FIELDS
                  if f.get("cat") == "perf_work"}
    non_perf = [i for i in range(NW) if i not in perf_set]
    need = NW + TAIL_WORDS

    st = parse_dump(dump_p)
    w = words32(st)
    g = load_golden(golden_p, NW)

    results: list[tuple[str, bool, str]] = []

    def check(name: str, cond: bool, got: str) -> bool:
        results.append((name, bool(cond), got))
        print("[%s] %s: %s" % ("OK" if cond else "FAIL", name, got))
        return bool(cond)

    ok = True
    print("contract: wlbench_cgra v5 MAGIC=0x%08X RESULT_WORDS=%d "
          "perf_work=%d 字" % (MARKER, NW, len(perf_set)))
    print("golden:   %s" % golden_p)

    ok &= check("exit code 0x600D", int(st.get("exit_code", 0)) == EPI,
                "0x%04x" % int(st.get("exit_code", 0)))
    ok &= check("no timeout", int(st.get("timeout", 0)) == 0,
                str(st.get("timeout", 0)))
    ok &= check("dump 长度 >= %d 字" % need, len(w) >= need,
                "%d 字（tb --nwords %d）" % (len(w), (need + 1) // 2))
    if len(w) < need:
        print("[FAIL] dump 太短，尾部协议/stub 证据无法判定")
        return _finish(results, st, w, args, NW, False)

    # ---- 1) header 24 字逐字（config_hash 是"同参"证据）----
    hdr_diff = [(i, w[i], g[i]) for i in range(int(C.HEAD_WORDS)) if w[i] != g[i]]
    ok &= check("header %d 字与 golden 一致" % int(C.HEAD_WORDS), not hdr_diff,
                "%d/%d 相同" % (int(C.HEAD_WORDS) - len(hdr_diff),
                                int(C.HEAD_WORDS)))
    for i, got, exp in hdr_diff[:10]:
        print("       header[%2d] got=0x%08x exp=0x%08x" % (i, got, exp))

    # ---- 2) 非 perf_work 字逐字（B0 的核心判定）----
    # tiled 变体允许两个"派生浮点统计"字有界：phy_post_ber_ppm / phy_evm_mdb
    # 由 CPU double 链路算出，RISC-V 裸机 GCC/CVA6 FPU 与 host x86 的舍入差
    # 会让它们偏移（实测 post_ber ~2%、EVM ~0.2 mdB）；其余整数结果仍逐字。
    relax = {}
    if getattr(args, "allow_derived_stats", False):
        fld = {f["name"]: f for f in C.FIELDS}
        for nm, tol in (("phy_post_ber_ppm", 50000), ("phy_evm_mdb", 600)):
            f = fld.get(nm)
            if f is not None:
                relax[int(f["index"])] = (tol, f.get("sign") == "s")
    if getattr(args, "fx_phy", False):
        fld = {f["name"]: f for f in C.FIELDS}
        for nm, tol in (("phy_raw_ber_ppm", 20000),
                        ("phy_post_ber_ppm", 50000),
                        ("phy_evm_mdb", 100),
                        ("phy_nmse_mdb", 200),
                        ("phy_snr_est_mdb", 100)):
            f = fld.get(nm)
            if f is not None:
                relax[int(f["index"])] = (tol, f.get("sign") == "s")
    diff, tdiff = [], []
    for i in non_perf:
        if w[i] == g[i]:
            continue
        if i in relax:
            tol, signed = relax[i]
            if signed:
                delta = abs((w[i] if w[i] < 0x80000000 else w[i] - 0x100000000)
                            - (g[i] if g[i] < 0x80000000 else g[i] - 0x100000000))
            else:
                delta = abs(w[i] - g[i])
            if delta <= tol:
                tdiff.append((i, w[i], g[i], delta))
                continue
        diff.append((i, w[i], g[i]))
    ok &= check("非 perf_work %d 字与 golden %s%s"
                % (len(non_perf),
                   "一致" if not getattr(args, "fx_phy", False) else "新契约",
                   "（允许派生统计容差）" if relax else ""),
                not diff, "%d/%d 相同" % (len(non_perf) - len(diff), len(non_perf)))
    for i, got, exp in diff[:20]:
        print("       word[%3d] got=0x%08x exp=0x%08x" % (i, got, exp))
    if len(diff) > 20:
        print("       ... 共 %d 个差异字（只列前 20）" % len(diff))
    for i, got, exp, delta in tdiff:
        print("[--] 派生统计容差 word[%3d] got=0x%08x exp=0x%08x Δ=%d（不参与判定）"
              % (i, got, exp, delta))

    # ---- 3) perf_work 13 字：不判定，但报告 ----
    pdiff = [(i, w[i], g[i]) for i in sorted(perf_set) if w[i] != g[i]]
    print("[--] perf_work %d 字：%d 与 golden 相同，%d 不同（不参与判定）"
          % (len(perf_set), len(perf_set) - len(pdiff), len(pdiff)))
    for i, got, exp in pdiff:
        print("       %-18s word[%3d] got=%d exp=%d"
              % (perf_names.get(i, "?"), i, got, exp))

    # ---- 4) 尾部协议 ----
    T = NW
    ok &= check("marker 0x574C4243", w[T + 0] == MARKER, "0x%08x" % w[T + 0])
    slots = w[T + 1]
    ok &= check("slots == header.slots", slots == w[C.LAYOUT["slots"]],
                "%d / header=%d" % (slots, w[C.LAYOUT["slots"]]))
    ok &= check("seed == 1", w[T + 2] == 1, str(w[T + 2]))
    ok &= check("结尾字 0x600D", w[T + 3] == EPI, "0x%04x" % w[T + 3])

    # ---- 5) 桩反向证据 ----
    stub_err, stub_sat = w[T + STUB_ERR_OFF], w[T + STUB_SAT_OFF]
    ok &= check("cgracc_stub_err == 0", stub_err == 0, str(stub_err))
    ok &= check("cgracc_stub_sat == 0", stub_sat == 0, str(stub_sat))

    # ---- 6) 阵列反向证据 ----
    perf = w[T + PERF_OFF: T + PERF_OFF + PERF_N]
    busy, runs = perf[PERF_ARRAY_BUSY], perf[PERF_ARRAY_RUNS]
    inst = perf[PERF_INST_ISSUED]
    if not getattr(args, "cpu_reference", False):
        ok &= check("array_busy > 0（阵列真的算过）", busy > 0, str(busy))
    if not getattr(args, "cpu_reference", False):
        ok &= check("array_runs > 0（CRC 桩真的下发过 run）", runs > 0, str(runs))
        ok &= check("inst_issued > 0（阵列真的取到指令）", inst > 0, str(inst))

    # ---- 7) 预算 ----
    cycles = int(st.get("cycles", 0))
    ok &= check("cycles <= %d" % args.max_cycles, cycles <= args.max_cycles,
                str(cycles))
    return _finish(results, st, w, args, NW, ok)


def _finish(results, st, w, args, NW: int, ok: bool) -> int:
    cycles = int(st.get("cycles", 0))
    instret = 0
    if len(w) >= NW + TAIL_WORDS:
        instret = w[NW + MINSTRET_OFF] | (w[NW + MINSTRET_OFF + 1] << 32)
    cpi = (cycles / float(instret)) if instret else 0.0
    print("--- 报告（非判定项）---")
    print("  cycles=%d  minstret=%d  CPI=%.2f" % (cycles, instret, cpi))
    if len(w) >= NW + TAIL_WORDS:
        perf = w[NW + PERF_OFF: NW + PERF_OFF + PERF_N]
        print("  perf: array_busy=%d  array_runs(CRC run 次数)=%d  "
              "inst_issued=%d  dma_beats=%d"
              % (perf[PERF_ARRAY_BUSY], perf[PERF_ARRAY_RUNS],
                 perf[PERF_INST_ISSUED], perf[PERF_DMA_BEATS]))
        print("  stub: err=%d  sat=%d"
              % (w[NW + STUB_ERR_OFF], w[NW + STUB_SAT_OFF]))
        if len(w) >= NW + 75:
            bb = w[NW + BUS_BUSY_OFF]
            print("  总线事务: bus_busy=%d 拍，占整链 %.2f%%（cycles=%d；地址相位+等待+响应）"
                  % (bb, (100.0 * bb / cycles) if cycles else 0.0, cycles))
        print("  slots=%d seed=%d" % (w[NW + 1], w[NW + 2]))
    verdict = "PASS" if ok else "FAIL"
    print("wlbench_cgra chain smoke (B0@1): %s" % verdict)
    if args.json:
        payload = {
            "schema": 5,
            "correct": bool(ok),
            "verdict": verdict,
            "cycles": cycles,
            "minstret": instret,
            "cpi": round(cpi, 3),
            "checks": [{"name": n, "ok": c, "got": g} for n, c, g in results],
        }
        if len(w) >= NW + TAIL_WORDS:
            perf = w[NW + PERF_OFF: NW + PERF_OFF + PERF_N]
            payload.update({
                "stub_err": w[NW + STUB_ERR_OFF],
                "stub_sat": w[NW + STUB_SAT_OFF],
                "array_busy": perf[PERF_ARRAY_BUSY],
                "array_runs": perf[PERF_ARRAY_RUNS],
                "inst_issued": perf[PERF_INST_ISSUED],
                "dma_beats": perf[PERF_DMA_BEATS],
                "bus_busy": w[NW + BUS_BUSY_OFF] if len(w) >= NW + 75 else None,
            })
        Path(args.json).write_text(json.dumps(payload, ensure_ascii=False,
                                              indent=2) + "\n",
                                   encoding="utf-8")
        print("  json -> %s" % args.json)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
