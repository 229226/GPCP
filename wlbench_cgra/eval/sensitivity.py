#!/usr/bin/env python3
"""wlbench_cgra meta-validation：KPI 稳定性 + 配置区分度自检。

两件事，都不依赖外部数据：

1. 稳定性：同一 preset 在 seed 集合上重复运行，统计关键 KPI 的均值/标准差/
   变异系数（CV）。确定性实现下 CV 应很小；CV 过大说明该 KPI 被单点噪声主导，
   不适合作为门禁判据。
2. 区分度：两组配置（默认 default vs combo-s）在相同 seed 集合上比较 KPI 均值
   差异与 seed 间噪声，z = |Δ| / pooled_sigma。z 过小说明 benchmark 分辨不出
   "好/坏"配置，KPI 无区分度。

退出码 0 = META PASS（稳定且至少一个 KPI 能区分）；1 = FAIL。
"""
from __future__ import annotations

import argparse
import json
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "testbench"))
import result_spec as S  # noqa: E402

DEFAULT_KPIS = ("nr_dl_bits", "nr_dl_tb", "phy_bler_ppm", "lat_mean_mslot",
                "cell_neighbor_count")
# 对 CV 做稳定性判定的 KPI：TB 计数与时延的 seed 间波动应很小。
# nr_dl_bits 在"高 BLER 工作点"由少数成功 TB 主导，天然方差大，只作信息输出。
STAB_KPIS = ("nr_dl_tb", "lat_mean_mslot")


def run_host(host: str, base: list[str], preset: str, slots: int,
             seed: int) -> dict[str, int]:
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "r.txt"
        cmd = ([host] + base + ["--preset", preset, "--slots", str(slots),
                                "--seed", str(seed), "--quiet",
                                "--result", str(out)])
        proc = subprocess.run(cmd, capture_output=True, text=True)
        if proc.returncode != 0 or not out.exists():
            raise SystemExit("host 运行失败：%s\n%s" % (cmd, proc.stderr))
        words: dict[int, int] = {}
        for line in out.read_text(encoding="utf-8").splitlines():
            t = line.split()
            if len(t) >= 2 and not line.startswith("#"):
                try:
                    words[int(t[0], 0)] = int(t[1], 0) & 0xFFFFFFFF
                except ValueError:
                    pass
        return S.named_values(words)


def mean_std(vals: list[float]) -> tuple[float, float]:
    m = statistics.fmean(vals)
    sd = statistics.pstdev(vals) if len(vals) > 1 else 0.0
    return m, sd


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="wlbench-cgra-sensitivity")
    ap.add_argument("--host", default="build/wlbench_cgra_host")
    ap.add_argument("--base", default="",
                    help="传给 host 的基础参数（变体无 --scenario，默认空）")
    ap.add_argument("--slots", type=int, default=20)
    ap.add_argument("--seeds", default="1,2,3,4,5")
    ap.add_argument("--pair", default="default:combo-s",
                    help="区分度对比的两个 preset（A:B）")
    ap.add_argument("--stab-cv", type=float, default=0.35,
                    help="稳定性阈值：计数/比特/时延 KPI 的 CV 上限")
    ap.add_argument("--bler-sd-max", type=float, default=200000.0,
                    help="BLER(ppm) 的 seed 间标准差上限")
    ap.add_argument("--z-min", type=float, default=2.0,
                    help="区分度阈值：|Δ均值| / seed 间合并标准差")
    ap.add_argument("--json", default="", help="把结论写到 JSON")
    a = ap.parse_args(argv)

    seeds = [int(x) for x in a.seeds.split(",") if x.strip()]
    if len(seeds) < 2:
        raise SystemExit("至少需要 2 个 seed")
    base = a.base.split()
    kpis = list(DEFAULT_KPIS)

    # 1. 稳定性（用对比组的 A preset，默认 default）
    a_preset, b_preset = a.pair.split(":", 1)
    runs_a = [run_host(a.host, base, a_preset, a.slots, s) for s in seeds]
    runs_b = [run_host(a.host, base, b_preset, a.slots, s) for s in seeds]

    print(f"== 稳定性：preset={a_preset} slots={a.slots} seeds={seeds}")
    stable = True
    for name in STAB_KPIS:
        vals = [float(r.get(name, 0)) for r in runs_a]
        m, sd = mean_std(vals)
        cv = sd / m if m > 0 else (0.0 if sd == 0 else float("inf"))
        ok = cv <= a.stab_cv
        stable = stable and ok
        print("   [%s] %-16s mean=%-14.2f std=%-12.2f cv=%.4f (<=%.2f)"
              % ("OK" if ok else "FAIL", name, m, sd, cv, a.stab_cv))
    bits = [float(r.get("nr_dl_bits", 0)) for r in runs_a]
    bm2, bsd2 = mean_std(bits)
    print("   [INFO] %-16s mean=%-14.2f std=%-12.2f cv=%.4f（高 BLER 工作点仅作参考）"
          % ("nr_dl_bits", bm2, bsd2, bsd2 / bm2 if bm2 > 0 else 0.0))
    bler = [float(r.get("phy_bler_ppm", 0)) for r in runs_a]
    bm, bsd = mean_std(bler)
    ok = bsd <= a.bler_sd_max and 0.0 <= bm <= 1000000.0
    stable = stable and ok
    print("   [%s] %-16s mean=%-14.2f std=%-12.2f (sd<=%.0f)"
          % ("OK" if ok else "FAIL", "phy_bler_ppm", bm, bsd, a.bler_sd_max))

    # 2. 区分度（A vs B）
    print(f"== 区分度：{a_preset} vs {b_preset}（同 seed 集，n={len(seeds)}）")
    separated = 0
    detail: dict[str, dict[str, float]] = {}
    for name in kpis:
        va = [float(r.get(name, 0)) for r in runs_a]
        vb = [float(r.get(name, 0)) for r in runs_b]
        ma, sa = mean_std(va)
        mb, sb = mean_std(vb)
        pooled = ((sa * sa + sb * sb) / 2.0) ** 0.5
        z = abs(ma - mb) / pooled if pooled > 0 else float("inf")
        ok = z >= a.z_min
        if ok:
            separated += 1
        ratio = (mb / ma) if ma > 0 else float("inf")
        detail[name] = {"a_mean": ma, "a_std": sa, "b_mean": mb,
                        "b_std": sb, "z": z, "ratio": ratio}
        print("   [%s] %-18s A=%-12.2f B=%-12.2f z=%-7.3f ratio=%.3f"
              % ("OK" if ok else "  ", name, ma, mb, z, ratio))

    verdict = "PASS" if stable and separated >= 1 else "FAIL"
    print(f"== meta: stability={'OK' if stable else 'FAIL'}  "
          f"separated_kpis={separated}/{len(kpis)}  verdict={verdict}")

    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump({"schema": "wlbench-cgra-meta/1", "verdict": verdict,
                       "stable": stable, "separated": separated,
                       "seeds": seeds, "slots": a.slots,
                       "pair": [a_preset, b_preset], "kpis": detail},
                      f, indent=2, ensure_ascii=False)
            f.write("\n")
    return 0 if verdict == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())