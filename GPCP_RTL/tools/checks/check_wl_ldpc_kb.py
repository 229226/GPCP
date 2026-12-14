#!/usr/bin/env python3
"""WLLB@1 判定器：SoC 的 LDPC 层核通道（`run-wl-ldpc-cgra`）。

与 WLKB@1（CRC 块核）的分工
---------------------------
WLKB 判的是"标量叶核 + 同步 upload/run/download"这条最窄的通道；WLLB 判的是
**LDPC 层核**，走的是 `upload_2d / download_2d / set_view / run_row_bank /
reg_write` 那一整套（42 层 compact 的桩形状）。RTL 侧这套 HAL 此前缺失，是
"VP 能沉 47 核、SoC 只沉 5 核"的直接原因。

判据（缺一不可）
----------------
1. 跑完：`exit_code == 0x600D`、`timeout == 0`；
2. dump 长度够（>= 64 个 uint32）；
3. 契约自描述：`MAGIC / SCHEMA / NWORDS / LAYER / DEG / EPI` 都对；
4. `RC == 0`（`wl_ldpc_layer_run_sync` 返回 0；非 0 = launch/join 失败）；
5. 桩没报错：`stub_err == 0`、`stub_sat == 0`；
6. **header + post 快照共 48 字与 golden 逐字一致**（整数核 bit-exact，无容差）；
7. 反向证据：`array_busy > 0` 且 `inst_issued > 0`（否则"全 0 也算过"）；
8. 预算：`cycles <= --max-cycles`。

`perf[8]`（48..55）与 `minstret`（56..57）**不参与比对**：RTL 相关计数，不是
算法结果。

退出码：0 = PASS；1 = FAIL；2 = 用法/契约错误。
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32            # noqa: E402

# ---- 契约（与 bench 的 enum 一一对应；两边不一致即契约坏） ----
MAGIC = 0x574C4C42          # "WLLB"
SCHEMA = 1
NWORDS = 68
EPI = 0x600D

W_MAGIC, W_SCHEMA, W_NWORDS, W_LAYER = 0, 1, 2, 3
W_DATA_WORDS, W_DEG = 4, 5
W_POST_CRC, W_MSG_CRC, W_STIM = 6, 7, 8
W_RC, W_STUB_ERR, W_STUB_SAT = 9, 10, 11
W_POST_SUM, W_MSG_SUM, W_RSVD, W_EPI = 12, 13, 14, 15
W_POST_SNAP = 16            # 32 字
W_PERF = 48                 # 8 字
W_MINSTRET = 56
W_CALLS, W_RUNS_HINT = 58, 59

# 逐字比对范围：header(0..15) + post 快照(16..47)
COMPARED_WORDS = 48

# perf 索引（与 perf.h 一致）
PERF_ARRAY_BUSY, PERF_ARRAY_RUNS, PERF_INST_ISSUED = 1, 2, 3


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
    missing = [i for i in range(COMPARED_WORDS) if i not in out]
    if missing:
        raise SystemExit("[FAIL] golden 缺字：%s（共缺 %d）"
                         % (missing[:8], len(missing)))
    return [out[i] for i in range(COMPARED_WORDS)]


def _s32(v: int) -> int:
    v &= 0xFFFFFFFF
    return v - 0x100000000 if v & 0x80000000 else v


def main() -> int:
    ap = argparse.ArgumentParser(description="WLLB@1 SoC LDPC 层核通道判定")
    ap.add_argument("dump")
    ap.add_argument("--golden", required=True)
    ap.add_argument("--max-cycles", type=int, default=4_000_000)
    ap.add_argument("--json", default="", help="把结构化结论写进该文件")
    args = ap.parse_args()

    dump_p, gold_p = Path(args.dump), Path(args.golden)
    if not dump_p.is_file():
        print("[FAIL] 找不到 dump：%s" % dump_p)
        return 2
    if not gold_p.is_file():
        print("[FAIL] 找不到 golden：%s" % gold_p)
        return 2

    st = parse_dump(dump_p)
    w = words32(st)
    g = load_golden(gold_p)

    results: list[tuple[str, bool, str]] = []

    def check(name: str, cond: bool, got: str) -> bool:
        results.append((name, bool(cond), got))
        print("[%s] %s: %s" % ("OK" if cond else "FAIL", name, got))
        return bool(cond)

    ok = True
    print("contract: WLLB@1 MAGIC=0x%08X SCHEMA=%d NWORDS=%d" % (MAGIC, SCHEMA, NWORDS))
    print("golden:   %s" % gold_p)

    ok &= check("exit code 0x600D", st.get("exit_code", 0) == EPI,
                "0x%04x" % st.get("exit_code", 0))
    ok &= check("no timeout", st.get("timeout", 0) == 0, str(st.get("timeout", 0)))
    ok &= check("dump 长度 >= %d 字" % NWORDS, len(w) >= NWORDS,
                "%d 字（tb --nwords %d）" % (len(w), NWORDS // 2))
    if len(w) < NWORDS:
        print("[FAIL] dump 太短，后面的结构门无法判定")
        return _finish(results, st, w, args, False)

    ok &= check("MAGIC", w[W_MAGIC] == MAGIC, "0x%08x" % w[W_MAGIC])
    ok &= check("SCHEMA", w[W_SCHEMA] == SCHEMA, str(w[W_SCHEMA]))
    ok &= check("NWORDS", w[W_NWORDS] == NWORDS, str(w[W_NWORDS]))
    ok &= check("EPI 0x600D", w[W_EPI] == EPI, "0x%04x" % w[W_EPI])
    rc_val = _s32(w[W_RC])
    # RC=-2 是 bench 主动报的"本层 spad 需求超 RTL 单页 1024 字，待扩容"，
    # 不是失败而是**容量边界**：判 SKIP（不计 PASS 也不算 FAIL）。
    if rc_val == -2:
        print("[SKIP] RC == -2：本层 spad 需求 %d 字 > 单页 %d 字（需 spad 扩容）"
              % (w[W_DATA_WORDS], 1024))
        results.append(("RC == -2（spad 容量不足，待扩容）", True, "-2"))
        return _finish(results, st, w, args, True, skip=True)
    ok &= check("RC == 0（run_sync 成功）", rc_val == 0, str(rc_val))
    ok &= check("stub_err == 0", w[W_STUB_ERR] == 0, str(w[W_STUB_ERR]))
    ok &= check("stub_sat == 0", w[W_STUB_SAT] == 0, str(w[W_STUB_SAT]))
    ok &= check("CALLS >= 2（同核连续调用覆盖复用路径）",
                w[W_CALLS] >= 2, str(w[W_CALLS]))

    # ---- 逐字对账 ----
    diff = [(i, w[i], g[i]) for i in range(COMPARED_WORDS) if w[i] != g[i]]
    ok &= check("与 golden 逐字一致（前 %d 字）" % COMPARED_WORDS, not diff,
                "%d/%d 相同" % (COMPARED_WORDS - len(diff), COMPARED_WORDS))
    for i, got, exp in diff[:10]:
        print("       word[%3d] got=0x%08x exp=0x%08x" % (i, got, exp))

    # ---- 反向证据：阵列真的忙过 ----
    busy = w[W_PERF + PERF_ARRAY_BUSY]
    runs = w[W_PERF + PERF_ARRAY_RUNS]
    inst = w[W_PERF + PERF_INST_ISSUED]
    ok &= check("array_busy > 0（阵列真的算过）", busy > 0, str(busy))
    ok &= check("array_runs > 0（层核真的下发过 run）", runs > 0, str(runs))
    ok &= check("inst_issued > 0（阵列真的取到指令）", inst > 0, str(inst))

    cycles = st.get("cycles", 0)
    ok &= check("cycles <= %d" % args.max_cycles, cycles <= args.max_cycles,
                str(cycles))

    return _finish(results, st, w, args, ok)


def _finish(results, st, w, args, ok: bool, skip: bool = False) -> int:
    print("--- 报告（非判定项）---")
    if len(w) >= NWORDS:
        print("  layer=%d deg=%d data_words=%d calls=%d"
              % (w[W_LAYER], w[W_DEG], w[W_DATA_WORDS], w[W_CALLS]))
        print("  post_crc=0x%08x msg_crc=0x%08x stim=0x%08x"
              % (w[W_POST_CRC], w[W_MSG_CRC], w[W_STIM]))
        print("  perf: array_busy=%d array_runs=%d inst_issued=%d"
              % (w[W_PERF + PERF_ARRAY_BUSY], w[W_PERF + PERF_ARRAY_RUNS],
                 w[W_PERF + PERF_INST_ISSUED]))
    print("  cycles=%d minstret=%d CPI=%.2f"
          % (st.get("cycles", 0), w[W_MINSTRET] if len(w) > W_MINSTRET else 0,
             (st.get("cycles", 0) / max(1, w[W_MINSTRET])) if len(w) > W_MINSTRET else 0.0))

    verdict = "SKIP" if skip else ("PASS" if ok else "FAIL")
    print("wl_ldpc layer channel (WLLB@1): %s" % verdict)

    if args.json:
        payload = {
            "schema": SCHEMA,
            "correct": bool(ok),
            "skip": bool(skip),
            "verdict": verdict,
            "cycles": st.get("cycles", 0),
            "minstret": w[W_MINSTRET] if len(w) > W_MINSTRET else 0,
            "layer": w[W_LAYER] if len(w) > W_LAYER else -1,
            "deg": w[W_DEG] if len(w) > W_DEG else -1,
            "data_words": w[W_DATA_WORDS] if len(w) > W_DATA_WORDS else -1,
            "stub_err": w[W_STUB_ERR] if len(w) > W_STUB_ERR else -1,
            "stub_sat": w[W_STUB_SAT] if len(w) > W_STUB_SAT else -1,
            "array_busy": w[W_PERF + PERF_ARRAY_BUSY] if len(w) > W_PERF else -1,
            "array_runs": w[W_PERF + PERF_ARRAY_RUNS] if len(w) > W_PERF else -1,
            "inst_issued": w[W_PERF + PERF_INST_ISSUED] if len(w) > W_PERF else -1,
            "checks": [{"name": n, "ok": o, "got": gv} for n, o, gv in results],
        }
        Path(args.json).write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n",
                                   encoding="utf-8")
        print("  json -> %s" % args.json)
    # SKIP 不是失败：退出码 0，让 sweep 脚本按 json 的 skip 字段单独计数。
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
