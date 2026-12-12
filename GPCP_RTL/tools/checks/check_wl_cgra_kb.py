#!/usr/bin/env python3
"""WLKB@1 判定器：SoC 块核通道（`run-wlbench-cgra` / `-smoke`）。

判据（缺一不可）
----------------
1. 跑完：`exit_code == 0x600D`、`timeout == 0`；
2. dump 长度够（>= 194 个 uint32）；
3. 契约自描述：`MAGIC / SCHEMA / NWORDS / EPI` 四个字都对；
4. 桩没报错：`stub_err == 0`、`stub_sat == 0`（整数核出现饱和就是搬运/量化坏了，
   不是"精度差一点"——不能放过）；
5. **header + payload 共 128 字与 golden 逐字一致**（bit-exact，无容差）；
6. 反向证据：`array_busy > 0` 且 `inst_issued > 0`（否则"全 0 也算过"）；
7. 预算：`cycles <= --max-cycles`（防止悄悄退化成长仿真）。

`perf[64]`（128..191）与 `minstret`（192..193）**不参与比对**：它们是 RTL 相关
的计数，不是算法结果，进比对只会让 golden 绑定某一版 RTL。

退出码
------
0 = PASS；1 = FAIL（判定不通过）；2 = 用法/契约错误（`wlkb_spec` 漂移）。
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32            # noqa: E402

try:
    import wlkb_spec as SP
    S = SP.S
    _SPEC_ERROR = ""
    try:
        SP.verify()
    except SP.ContractError as exc:      # 契约本身坏了 → exit 2
        _SPEC_ERROR = str(exc)
except ImportError as exc:               # 缺文件同样是契约错误
    _SPEC_ERROR = "无法 import wlkb_spec：%s" % exc
    S = None


def load_golden(path: Path) -> list[int]:
    """读 golden（`# 注释` + `下标 0x取值` 文本）。缺字直接报错，不静默补 0。"""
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
    missing = [i for i in range(S.COMPARED_WORDS) if i not in out]
    if missing:
        raise SystemExit("[FAIL] golden 缺字：%s（共缺 %d）"
                         % (missing[:8], len(missing)))
    return [out[i] for i in range(S.COMPARED_WORDS)]


def _s32(v: int) -> int:
    v &= 0xFFFFFFFF
    return v - 0x100000000 if v & 0x80000000 else v


def main() -> int:
    ap = argparse.ArgumentParser(description="WLKB@1 SoC 块核通道判定")
    ap.add_argument("dump")
    ap.add_argument("--golden", required=True)
    ap.add_argument("--max-cycles", type=int, default=1_000_000)
    ap.add_argument("--json", default="", help="把结构化结论写进该文件")
    args = ap.parse_args()

    if _SPEC_ERROR:
        print("[FAIL] 契约自检失败（先跑 tools/checks/wlkb_spec.py --selfcheck）：")
        print(_SPEC_ERROR)
        return 2

    dump_p, gold_p = Path(args.dump), Path(args.golden)
    if not dump_p.is_file():
        print("[FAIL] 找不到 dump：%s" % dump_p)
        return 2

    st = parse_dump(dump_p)
    w = words32(st)
    results: list[tuple[str, bool, str]] = []
    g = load_golden(gold_p) if gold_p.is_file() else []
    if not gold_p.is_file():
        print("[FAIL] 找不到 golden：%s" % gold_p)
        return 2

    def check(name: str, cond: bool, got: str) -> bool:
        results.append((name, bool(cond), got))
        print("[%s] %s: %s" % ("OK" if cond else "FAIL", name, got))
        return bool(cond)

    ok = True
    print("contract: WLKB@1 MAGIC=0x%08X SCHEMA=%d NWORDS=%d"
          % (S.MAGIC, S.SCHEMA, S.NWORDS))
    print("golden:   %s" % gold_p)

    ok &= check("exit code 0x600D", st.get("exit_code", 0) == S.EPI,
                "0x%04x" % st.get("exit_code", 0))
    ok &= check("no timeout", st.get("timeout", 0) == 0, str(st.get("timeout", 0)))
    ok &= check("dump 长度 >= %d 字" % S.NWORDS, len(w) >= S.NWORDS,
                "%d 字（tb --nwords %d）" % (len(w), S.NWORDS // 2))
    if len(w) < S.NWORDS:
        print("[FAIL] dump 太短，后面的结构门无法判定")
        return _finish(results, st, w, args, False)

    ok &= check("MAGIC", w[S.H_MAGIC] == S.MAGIC, "0x%08x" % w[S.H_MAGIC])
    ok &= check("SCHEMA", w[S.H_SCHEMA] == S.SCHEMA, str(w[S.H_SCHEMA]))
    ok &= check("NWORDS", w[S.H_NWORDS] == S.NWORDS, str(w[S.H_NWORDS]))
    ok &= check("EPI 0x600D", w[S.H_EPI] == S.EPI, "0x%04x" % w[S.H_EPI])
    ok &= check("stub_err == 0", w[S.H_STUB_ERR] == 0, str(w[S.H_STUB_ERR]))
    ok &= check("stub_sat == 0", w[S.H_STUB_SAT] == 0, str(w[S.H_STUB_SAT]))

    # ---- 逐字对账（header + payload）----
    diff = [(i, w[i], g[i]) for i in range(S.COMPARED_WORDS) if w[i] != g[i]]
    ok &= check("与 golden 逐字一致（前 %d 字）" % S.COMPARED_WORDS, not diff,
                "%d/%d 相同" % (S.COMPARED_WORDS - len(diff), S.COMPARED_WORDS))
    for i, got, exp in diff[:10]:
        print("       word[%3d] got=0x%08x exp=0x%08x" % (i, got, exp))

    # ---- 反向证据：阵列真的忙过 ----
    busy = w[S.PERF + S.PERF_ARRAY_BUSY]
    runs = w[S.PERF + S.PERF_ARRAY_RUNS]
    inst = w[S.PERF + S.PERF_INST_ISSUED]
    beats = w[S.PERF + S.PERF_DMA_BEATS]
    ok &= check("array_busy > 0（阵列真的算过）", busy > 0, str(busy))
    ok &= check("inst_issued > 0（阵列真的取到指令）", inst > 0, str(inst))
    ok &= check("array_runs == K_N（每核 2 次调用各一次 run）",
                runs == w[S.H_K_N], "%d / K_N=%d" % (runs, w[S.H_K_N]))

    cycles = int(st.get("cycles", 0))
    ok &= check("cycles <= %d" % args.max_cycles, cycles <= args.max_cycles,
                str(cycles))
    return _finish(results, st, w, args, ok)


def _finish(results, st, w, args, ok: bool) -> int:
    """打印报告 + 落 JSON，返回退出码。"""
    cycles = int(st.get("cycles", 0))
    inst = 0
    if len(w) > S.MINSTRET + 1:
        inst = w[S.MINSTRET] | (w[S.MINSTRET + 1] << 32)
    cpi = (cycles / float(inst)) if inst else 0.0
    print("--- 报告（非判定项）---")
    print("  cycles=%d  minstret=%d  CPI=%.2f" % (cycles, inst, cpi))
    if len(w) > S.PERF + S.PERF_N:
        names = {S.PERF_ARRAY_BUSY: "array_busy", S.PERF_ARRAY_RUNS: "array_runs",
                 S.PERF_INST_ISSUED: "inst_issued",
                 S.PERF_DMA_BEATS: "dma_beats", 0: "cgra_cycles",
                 54: "state_dma", 56: "state_cpu"}
        parts = ["%s=%d" % (nm, w[S.PERF + i]) for i, nm in sorted(names.items())]
        print("  perf: " + "  ".join(parts))
    print("  K_N=%d SEL=0x%x A_CRC=0x%06x B_CRC=0x%06x"
          % (w[S.H_K_N], w[S.H_SEL], w[S.H_A_CRC] & 0xFFFFFF,
             w[S.H_B_CRC] & 0xFFFFFF) if len(w) > S.H_EPI else "  （header 不可读）")

    verdict = "PASS" if ok else "FAIL"
    print("wlbench_cgra kernel channel: %s" % verdict)
    if args.json:
        payload = {
            "schema": S.SCHEMA,
            "correct": bool(ok),
            "verdict": verdict,
            "cycles": cycles,
            "minstret": inst,
            "cpi": round(cpi, 3),
            "checks": [{"name": n, "ok": c, "got": g} for n, c, g in results],
        }
        Path(args.json).write_text(json.dumps(payload, ensure_ascii=False,
                                              indent=2) + "\n",
                                   encoding="utf-8")
        print("  json -> %s" % args.json)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
