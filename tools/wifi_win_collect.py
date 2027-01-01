#!/usr/bin/env python3
"""WiFi 11be 4 档 WL_WIFI_WIN_PROF 窗口自动采集（C16）。

用法（在 WSL Ubuntu-22.04 下运行，仓库根目录为 cwd）：
    python3 tools/wifi_win_collect.py --tag C16

对 WIN_PROF = 0..3 依次：
  1) make -C GPCP_RTL/sw/soc BUILD=<build> WCC_TILED=1 WL_BSS_CLEAR=0
     WL_WIFI_STAGE_PROF=1 WL_WIFI_WIN_PROF=<k> wlbench_wifi_11be
     （WCC_FLAGS_SIG 已含 prof 宏，换档自动重编，无需手删 .o）
  2) 用同一仿真器跑整链，dump 到 docs/reports/data/<TAG>-wifi-win<k>-dump.txt
  3) check_wifi_11be.py 校验 bit-exact PASS（失败即中止）
  4) 输出 <TAG>-wifi-win-collect.json（每档 res[64] 窗口拍数与 65-counter 摘要）

窗口语义（GPCP_RTL/sw/soc/bench/wlbench_wifi_11be.c）：
  0 = FFT256+前端（wifi_ofdm_demodulate_fft）
  1 = Viterbi（wifi_viterbi）
  2 = tiled LDPC（perf_clear 后 wl_wifi_decode_cgra_tiled）
  3 = est+eq+demap（未下沉 CPU 段）
所有 4 档窗口计数器落在 res[64..129]（dump 64-bit word 32..64 的 32-bit 半区）。
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = {0: "fft256", 1: "viterbi", 2: "tiled_ldpc", 3: "est_eq_demap"}
COUNTER_IDX = {"cycles": 64, "array_busy": 65, "inst_issued": 67, "inst_nop": 68,
               "dma_beats": 79, "agu_busy": 128, "bus_busy": 129}


def run(cmd: list[str], *, log: Path | None = None) -> str:
    env = dict(os.environ)
    env.pop("LD_LIBRARY_PATH", None)  # WSL 外层可能注入 Windows DLL 路径
    p = subprocess.run(cmd, cwd=ROOT, env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    out = p.stdout
    if log:
        log.parent.mkdir(parents=True, exist_ok=True)
        log.write_text(out, encoding="utf-8")
    if p.returncode != 0:
        print("".join(out.splitlines(keepends=True)[-30:]), file=sys.stderr)
        raise RuntimeError(f"command failed ({p.returncode}): {' '.join(cmd)}")
    return out


def w32(u: dict[int, int], idx: int) -> int:
    d = u.get(idx // 2, 0)
    return (d >> (32 * (idx % 2))) & 0xFFFFFFFF


def parse_u64(path: Path) -> dict[int, int]:
    out: dict[int, int] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        t = line.split()
        if len(t) >= 3 and t[0] == "word":
            out[int(t[1])] = int(t[2], 16)
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", default="C16", help="轮次标签（默认 C16）")
    ap.add_argument("--build", default="", help="固件 BUILD 相对路径（默认 GPCP_RTL/build/sw_<tag>_wifi）")
    ap.add_argument("--sim", default="GPCP_RTL/sim/soc/build_tiled/Vgpcp_soc")
    ap.add_argument("--out", default="docs/reports/data", help="dump 输出目录")
    args = ap.parse_args()

    tag = args.tag
    build = args.build or f"GPCP_RTL/build/sw_{tag.lower()}_wifi"
    out_dir = ROOT / args.out
    out_dir.mkdir(parents=True, exist_ok=True)
    log_dir = ROOT / "docs/reports/logs"
    log_dir.mkdir(parents=True, exist_ok=True)

    summary: dict = {"schema": "C-WIFI-WIN@1", "tag": tag, "build": build,
                     "sim": args.sim, "windows": {}}
    for k, name in WINDOWS.items():
        dump = out_dir / f"{tag}-wifi-win{k}-dump.txt"
        log = log_dir / f"{tag}-wifi-win{k}.log"
        make_cmd = ["make", "-C", "GPCP_RTL/sw/soc", f"BUILD=../../build/{Path(build).name}",
                    "WCC_TILED=1", "WL_BSS_CLEAR=0", "WL_WIFI_STAGE_PROF=1",
                    f"WL_WIFI_WIN_PROF={k}", "wlbench_wifi_11be"]
        print(f"[win{k}:{name}] build ...", flush=True)
        run(make_cmd, log=log)

        sim_cmd = [args.sim,
                   "--load", f"{build}/wlbench_wifi_11be.bin@0x80000000",
                   "--load", "GPCP_RTL/build/proto/wifi_11be/stimulus.bin@0x80400000",
                   "--load", "GPCP_RTL/build/fft/fft256_tw.bin@0x80800000",
                   "--results", "0x80070000", "--nwords", "65",
                   "--max-cycles", "30000000", "--dump", str(dump)]
        print(f"[win{k}:{name}] simulate ...", flush=True)
        run(sim_cmd, log=log)

        chk = run(["python3", "GPCP_RTL/tools/checks/check_wifi_11be.py", str(dump)], log=log)
        if "[PASS]" not in chk:
            raise RuntimeError(f"check_wifi_11be failed for win{k}: {dump}")

        u = parse_u64(dump)
        c = {key: w32(u, idx) for key, idx in COUNTER_IDX.items()}
        summary["windows"][str(k)] = {"name": name, "dump": f"{args.out}/{dump.name}",
                                      "counters": c}
        print(f"[win{k}:{name}] PASS cycles={c['cycles']:,} "
              f"array={c['array_busy']:,} agu={c['agu_busy']:,} bus={c['bus_busy']:,}",
              flush=True)

    js = out_dir / f"{tag}-wifi-win-collect.json"
    js.write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"summary -> {js}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
