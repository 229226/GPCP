#!/usr/bin/env python3
"""wlbench 性能报告：自参照加速比 + 可选 PPA 能效（``wlbench-perf/1``）。

口径见 ``docs/spec/performance-measurement.md``：
  - P1 计时边界：计时区只含 ``wl_run``，prepare/init 在计时区外；
  - P2 仿真 → PPA：``T = cycles / fmax``、``E = P * T``；
  - P6 报告 schema：``wlbench-perf/1``。

输入是两份 dump（base = CVA6-only、dut = CVA6+CGRA），格式与普通 dump 相同
（每行 ``word <i> 0x<hex64>``）。性能结论之前必须先做功能对账：两份 dump 的
结果区前 ``RESULT_WORDS`` 个 32 位字必须逐字一致，否则结论降级为
``UNVERIFIED``、不产出 speedup。

``--profile-offset`` 指 profile 区在 dump 中的 64 位字起始下标：普通单 profile
dump 为 0（``word[12]`` 是 ``wl_run`` 总周期、``word[14]`` 是 slots）；一次
dump 大块（结果区 + profile 区）时应传结果区的 64 位字数（如 65536）。

用法：
    perf_report.py --base-dump base.txt --dut-dump dut.txt \
        [--profile-offset 65536] [--out perf.json]
    perf_report.py --selftest
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import math
import os
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SCHEMA = "wlbench-perf/1"
CYCLE_WORD = 12
SLOTS_WORD = 14

COMPARABLE_TO = ("cva6+cgra@{pdk}", "cva6-only@{pdk}")
NOT_COMPARABLE_TO = ("q16", "x86-host", "other-pdk")
REASON = (
    "同一 SoC 上纯 CVA6 软件执行与 CVA6+CGRA 卸载的同工艺自参照；"
    "不跨 x86 host（混架构差）、Q16（算法口径不同）或其他 PDK 比较。"
)


def _load_result_words() -> int:
    """从权威契约加载 RESULT_WORDS（禁止本脚本硬编码结果区长度）。"""
    env_path = os.environ.get("WLBENCH_CONTRACT", "")
    path = Path(env_path) if env_path else (
        Path(__file__).resolve().parents[1] / "testbench" / "contract.gen.py")
    if not path.is_file():
        sys.exit("[FAIL] 找不到结果字契约：%s（可用 WLBENCH_CONTRACT 覆盖）"
                 % path)
    spec = importlib.util.spec_from_file_location("wl_contract", str(path))
    if spec is None or spec.loader is None:
        sys.exit("[FAIL] 无法加载结果字契约：%s" % path)
    module = importlib.util.module_from_spec(spec)
    try:
        spec.loader.exec_module(module)
    except Exception as exc:                      # noqa: BLE001 - 契约坏了直接退出
        sys.exit("[FAIL] 结果字契约加载失败：%s（%s）" % (path, exc))
    return int(module.RESULT_WORDS)


RESULT_WORDS = _load_result_words()


def parse_profile(path: str) -> Dict[int, int]:
    """解析 dump：只取 ``word <i> 0x<hex64>`` 行，返回 index->uint64。"""
    words: Dict[int, int] = {}
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            parts = line.split()
            if len(parts) < 3 or parts[0] != "word":
                continue
            try:
                words[int(parts[1], 0)] = int(parts[2], 16)
            except ValueError:
                continue
    return words


def _result_words32(words: Dict[int, int]) -> Optional[List[int]]:
    """把结果区 64 位 dump 字拆成 low/high 两个 32 位字（low 在前）。"""
    out: List[int] = []
    for k in range(RESULT_WORDS):
        w = words.get(k >> 1)
        if w is None:
            return None
        out.append((w & 0xFFFFFFFF) if (k & 1) == 0
                   else ((w >> 32) & 0xFFFFFFFF))
    return out


def check_conformance(base: Dict[int, int], dut: Dict[int, int]) -> dict:
    """base↔dut 结果区前 RESULT_WORDS 个 32 位字逐字对账。"""
    base32 = _result_words32(base)
    dut32 = _result_words32(dut)
    if base32 is None or dut32 is None:
        first_bad = 0
        for k in range(RESULT_WORDS):
            if (k >> 1) not in base or (k >> 1) not in dut:
                first_bad = k
                break
        return {
            "match": False,
            "first_bad_index": first_bad,
            "got": None,
            "exp": None,
            "reason": "dump 未覆盖结果区前 %d 个 32 位字" % RESULT_WORDS,
        }
    for idx, (got, exp) in enumerate(zip(dut32, base32)):
        if got != exp:
            return {
                "match": False,
                "first_bad_index": idx,
                "got": got,
                "exp": exp,
            }
    return {"match": True}


def _pick_slots(args, base: Dict[int, int], dut: Dict[int, int]) -> int:
    if args.slots is not None:
        return int(args.slots)
    offset = int(getattr(args, "profile_offset", 0) or 0)
    for words in (base, dut):
        idx = offset + SLOTS_WORD
        if idx in words and words[idx] > 0:
            return int(words[idx])
    return 1


def _clock_hz(args) -> Optional[float]:
    if args.clock_hz is not None:
        return float(args.clock_hz)
    if args.clock_mhz is not None:
        return float(args.clock_mhz) * 1e6
    return None


def build_report(args, base: Dict[int, int],
                 dut: Dict[int, int]) -> Tuple[dict, int]:
    """构造 ``wlbench-perf/1`` 报告；返回 (report, exit_code)。

    exit_code 0 = 可信（MEASURED），1 = UNVERIFIED（含功能对账失败）。
    """
    offset = int(getattr(args, "profile_offset", 0) or 0)
    conformance = check_conformance(base, dut)

    slots = _pick_slots(args, base, dut)
    base_cycles = base.get(offset + CYCLE_WORD)
    dut_cycles = dut.get(offset + CYCLE_WORD)

    errors = []
    if not conformance["match"]:
        errors.append(
            "功能对账失败：结果区前 %d 字不一致（first_bad_index=%d）"
            % (RESULT_WORDS, conformance["first_bad_index"]))
    speedup: Optional[float] = None
    if base_cycles is None:
        errors.append("base dump 缺少 word[%d]（wl_run 周期）"
                      % (offset + CYCLE_WORD))
    if dut_cycles is None:
        errors.append("dut dump 缺少 word[%d]（wl_run 周期）"
                      % (offset + CYCLE_WORD))
    if base_cycles is not None and dut_cycles == 0:
        errors.append("dut word[%d] 为 0，无法计算加速比"
                      % (offset + CYCLE_WORD))
    if not errors and base_cycles is not None and dut_cycles:
        speedup = base_cycles / dut_cycles

    # --- PPA：只有四项（base/dut 的 fmax 与 power）齐全才换算 -------------
    fmax_base = args.fmax_base_hz if args.fmax_base_hz is not None \
        else _clock_hz(args)
    fmax_dut = args.fmax_dut_hz
    power_base = args.power_base_w
    power_dut = args.power_dut_w
    ppa_ready = all(v is not None
                    for v in (fmax_base, fmax_dut, power_base, power_dut))

    energy_ratio: Optional[float] = None
    pj_per_bit: Optional[float] = None
    gbps_per_w: Optional[float] = None
    energy_status = "PPA_NOT_PROVIDED"
    ppa = None

    if ppa_ready and not errors:
        t_base = base_cycles / fmax_base
        t_dut = dut_cycles / fmax_dut
        e_base = power_base * t_base
        e_dut = power_dut * t_dut
        energy_ratio = e_dut / e_base
        if args.bits is not None and args.bits > 0:
            pj_per_bit = e_dut / args.bits * 1e12
            gbps_per_w = (args.bits / t_dut) / power_dut / 1e9
        energy_status = "MEASURED"

    if ppa_ready:
        ppa = {
            "pdk": args.pdk,
            "voltage_v": args.voltage_v,
            "temp_c": args.temp_c,
            "fmax_dut_hz": fmax_dut,
            "fmax_base_hz": fmax_base,
            "power_dut_w": power_dut,
            "power_base_w": power_base,
            "activity_source": args.activity_source,
            "tool": args.tool,
        }

    verdict = "MEASURED" if not errors and speedup is not None else "UNVERIFIED"
    pdk = args.pdk or "pn"

    report = {
        "schema": SCHEMA,
        "workload": {
            "preset": args.workload_preset,
            "seed": int(args.workload_seed),
            "slots": slots,
        },
        "dut": {"name": args.dut_name, "platform": "soc"},
        "base": {"name": args.base_name, "platform": "soc"},
        "clock": {"source": "rdcycle", "unit": "cyc", "warmup": 0, "reps": 1},
        "phase": {"prepare_excluded": True, "timed_region": "wl_run"},
        "metrics": {
            "cycles_base": base_cycles,
            "cycles_dut": dut_cycles,
            "speedup": speedup,
            "energy_ratio": energy_ratio,
            "pJ_per_bit": pj_per_bit,
            "Gbps_per_W": gbps_per_w,
            "energy_status": energy_status,
            "conformance": conformance,
        },
        "ppa": ppa,
        "comparability": {
            "comparable_to": [s.format(pdk=pdk) for s in COMPARABLE_TO],
            "not_comparable_to": list(NOT_COMPARABLE_TO),
            "reason": REASON,
        },
        "verdict": verdict,
    }
    if errors:
        for msg in errors:
            sys.stderr.write("[ERROR] %s\n" % msg)
    return report, 0 if verdict == "MEASURED" else 1


def summarize(report: dict) -> str:
    """人读摘要（不改变 JSON 结论）。"""
    metrics = report["metrics"]
    lines = [
        "wlbench perf: %s" % report["verdict"],
        "  workload: preset=%s seed=%s slots=%s"
        % (report["workload"]["preset"], report["workload"]["seed"],
           report["workload"]["slots"]),
        "  cycles: base=%s dut=%s"
        % (metrics["cycles_base"], metrics["cycles_dut"]),
    ]
    conf = metrics.get("conformance", {})
    if conf.get("match"):
        lines.append("  conformance: MATCH（结果区前 %d 字逐字一致）"
                     % RESULT_WORDS)
    else:
        lines.append(
            "  conformance: MISMATCH @ word[%s] got=%s exp=%s"
            % (conf.get("first_bad_index"), conf.get("got"), conf.get("exp")))
    speedup = metrics["speedup"]
    lines.append("  speedup: %s" % (
        ("%.3fx" % speedup) if speedup is not None else "N/A"))
    if metrics["energy_status"] == "MEASURED":
        lines.append("  energy_ratio: %.4f（<1 更省）" % metrics["energy_ratio"])
        if metrics["pJ_per_bit"] is not None:
            lines.append("  pJ/bit: %.4f   Gbps/W: %.4f"
                         % (metrics["pJ_per_bit"], metrics["Gbps_per_W"]))
    else:
        lines.append("  energy: 未提供 PPA（缺 fmax/power 声明），"
                     "energy_status=PPA_NOT_PROVIDED")
    return "\n".join(lines)


def _write(path: Optional[str], report: dict) -> None:
    text = json.dumps(report, ensure_ascii=False, indent=2) + "\n"
    if path:
        Path(path).parent.mkdir(parents=True, exist_ok=True)
        Path(path).write_text(text, encoding="utf-8")
        print("wrote %s" % path)
    else:
        sys.stdout.write(text)


def _selftest() -> int:
    """四例：无 PPA / 有 PPA / 缺周期 / 结果区不一致 → UNVERIFIED。"""
    ok = True
    profile_offset = 65536

    def expect(label: str, cond: bool, detail: str = "") -> None:
        nonlocal ok
        print("[%s] %s%s" % (" OK " if cond else "FAIL", label,
                             ("：" + detail) if detail else ""))
        ok = ok and cond

    def args(**kw):
        base = dict(
            base_dump=None, dut_dump=None, slots=None,
            clock_hz=None, clock_mhz=None,
            fmax_base_hz=None, fmax_dut_hz=None,
            power_base_w=None, power_dut_w=None,
            pdk=None, voltage_v=None, temp_c=None,
            activity_source=None, tool=None, bits=None,
            profile_offset=profile_offset,
            dut_name="cva6+cgra", base_name="cva6-only-software",
            workload_preset="default", workload_seed=1, out=None,
            selftest=False,
        )
        base.update(kw)
        return argparse.Namespace(**base)

    def result_block(flip_word: Optional[int] = None) -> Dict[int, int]:
        """前 RESULT_WORDS 个 32 位结果字的确定性内容（打包成 64 位 dump 字）。"""
        words: Dict[int, int] = {}
        for wi in range((RESULT_WORDS + 1) // 2):
            lo = (0x1000 + wi) & 0xFFFFFFFF
            hi = (0x2000 + wi) & 0xFFFFFFFF
            words[wi] = (hi << 32) | lo
        if flip_word is not None:
            wi = flip_word >> 1
            val = words[wi]
            if flip_word & 1:
                hi = ((val >> 32) & 0xFFFFFFFF) ^ 0x1
                words[wi] = (val & 0xFFFFFFFF) | (hi << 32)
            else:
                lo = (val & 0xFFFFFFFF) ^ 0x1
                words[wi] = (val & ~0xFFFFFFFF) | lo
        return words

    with tempfile.TemporaryDirectory() as td:
        def dump(name: str, words: Dict[int, int]) -> str:
            path = Path(td) / name
            path.write_text("".join(
                "word %d 0x%016x\n" % (i, v) for i, v in words.items())
                + "cycles 1000\ntimeout 0\nexit_code 0x600d\n",
                encoding="utf-8")
            return str(path)

        b_words = result_block()
        b_words[profile_offset + CYCLE_WORD] = 300
        b_words[profile_offset + SLOTS_WORD] = 200
        d_words = result_block()
        d_words[profile_offset + CYCLE_WORD] = 100
        d_words[profile_offset + SLOTS_WORD] = 200

        b = dump("base.txt", b_words)
        d = dump("dut.txt", d_words)

        # 例 1：仅加速比，无 PPA
        r1, rc1 = build_report(args(), parse_profile(b), parse_profile(d))
        expect("例1 schema", r1["schema"] == SCHEMA, r1["schema"])
        expect("例1 speedup≈3.0",
               r1["metrics"]["speedup"] is not None
               and math.isclose(r1["metrics"]["speedup"], 3.0, rel_tol=1e-9),
               str(r1["metrics"]["speedup"]))
        expect("例1 slots 取自 word[profile_offset+14]",
               r1["workload"]["slots"] == 200)
        expect("例1 verdict=MEASURED", r1["verdict"] == "MEASURED", r1["verdict"])
        expect("例1 conformance.match=True",
               r1["metrics"]["conformance"]["match"] is True)
        expect("例1 energy_status=PPA_NOT_PROVIDED",
               r1["metrics"]["energy_status"] == "PPA_NOT_PROVIDED")
        expect("例1 ppa 为 null", r1["ppa"] is None)
        expect("例1 rc=0", rc1 == 0, str(rc1))

        # 例 2：给 PPA（base 300cyc@1GHz 1W，dut 100cyc@1GHz 0.5W，bits=1e6）
        r2, rc2 = build_report(
            args(fmax_base_hz=1e9, fmax_dut_hz=1e9,
                 power_base_w=1.0, power_dut_w=0.5, bits=1e6,
                 pdk="nangate45", voltage_v=1.1, temp_c=25,
                 activity_source="cgra_perf_counter", tool="OpenSTA"),
            parse_profile(b), parse_profile(d))
        expect("例2 speedup≈3.0",
               math.isclose(r2["metrics"]["speedup"], 3.0, rel_tol=1e-9))
        expect("例2 energy_status=MEASURED",
               r2["metrics"]["energy_status"] == "MEASURED")
        expect("例2 energy_ratio≈1/6",
               math.isclose(r2["metrics"]["energy_ratio"], 1 / 6, rel_tol=1e-9),
               str(r2["metrics"]["energy_ratio"]))
        expect("例2 pJ_per_bit≈0.05",
               math.isclose(r2["metrics"]["pJ_per_bit"], 0.05, rel_tol=1e-9),
               str(r2["metrics"]["pJ_per_bit"]))
        expect("例2 Gbps_per_W≈20000",
               math.isclose(r2["metrics"]["Gbps_per_W"], 20000.0, rel_tol=1e-9),
               str(r2["metrics"]["Gbps_per_W"]))
        expect("例2 ppa.pdk", r2["ppa"]["pdk"] == "nangate45")
        expect("例2 verdict=MEASURED", r2["verdict"] == "MEASURED")
        expect("例2 rc=0", rc2 == 0)

        # 例 3：dut 缺 profile 周期字 → UNVERIFIED / 返回 1
        d_bad_words = result_block()
        d_bad_words[profile_offset + SLOTS_WORD] = 200
        d_bad = dump("dut_bad.txt", d_bad_words)
        r3, rc3 = build_report(args(), parse_profile(b), parse_profile(d_bad))
        expect("例3 verdict=UNVERIFIED", r3["verdict"] == "UNVERIFIED",
               r3["verdict"])
        expect("例3 speedup 为 null", r3["metrics"]["speedup"] is None)
        expect("例3 rc=1", rc3 == 1, str(rc3))

        # 例 4：结果区第 5 个 32 位字不一致 → UNVERIFIED，不产 speedup
        d_conf_words = result_block(flip_word=5)
        d_conf_words[profile_offset + CYCLE_WORD] = 100
        d_conf_words[profile_offset + SLOTS_WORD] = 200
        d_conf = dump("dut_conformance_bad.txt", d_conf_words)
        r4, rc4 = build_report(args(), parse_profile(b),
                               parse_profile(d_conf))
        conf4 = r4["metrics"]["conformance"]
        expect("例4 verdict=UNVERIFIED", r4["verdict"] == "UNVERIFIED",
               r4["verdict"])
        expect("例4 conformance.match=False", conf4["match"] is False)
        expect("例4 first_bad_index=5", conf4["first_bad_index"] == 5,
               str(conf4["first_bad_index"]))
        expect("例4 speedup 为 null（不产出 MEASURED 结论）",
               r4["metrics"]["speedup"] is None)
        expect("例4 rc=1", rc4 == 1, str(rc4))

    print("selftest: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description="wlbench 自参照性能报告（wlbench-perf/1）")
    parser.add_argument("--base-dump", help="base（CVA6-only）dump")
    parser.add_argument("--dut-dump", help="dut（CVA6+CGRA）dump")
    parser.add_argument("--profile-offset", type=int, default=0,
                        help="profile 区在 dump 中的 64 位字起始下标"
                             "（单 profile dump 为 0；大块 dump 传结果区字数，"
                             "如 65536）")
    parser.add_argument("--slots", type=int, default=None,
                        help="工作负载 slot 数（缺省取 dump word[profile-offset+14]，"
                             "否则 1）")
    parser.add_argument("--clock-hz", type=float, default=None,
                        help="base 频率（Hz）")
    parser.add_argument("--clock-mhz", type=float, default=None,
                        help="base 频率（MHz）")
    parser.add_argument("--fmax-base-hz", type=float, default=None)
    parser.add_argument("--fmax-dut-hz", type=float, default=None)
    parser.add_argument("--power-base-w", type=float, default=None)
    parser.add_argument("--power-dut-w", type=float, default=None)
    parser.add_argument("--pdk", default=None)
    parser.add_argument("--voltage-v", type=float, default=None)
    parser.add_argument("--temp-c", type=float, default=None)
    parser.add_argument("--activity-source", default=None)
    parser.add_argument("--tool", default=None)
    parser.add_argument("--bits", type=float, default=None,
                        help="delivered bits（用于 pJ/bit 与 Gbps/W）")
    parser.add_argument("--dut-name", default="cva6+cgra")
    parser.add_argument("--base-name", default="cva6-only-software")
    parser.add_argument("--workload-preset", default="default")
    parser.add_argument("--workload-seed", type=int, default=1)
    parser.add_argument("--out", default=None, help="JSON 输出路径（省略则打印）")
    parser.add_argument("--selftest", action="store_true", help="构造样例自测")
    args = parser.parse_args(argv)

    if args.selftest:
        return _selftest()
    if not args.base_dump or not args.dut_dump:
        parser.error("--base-dump 与 --dut-dump 必填（或用 --selftest）")

    report, rc = build_report(
        args, parse_profile(args.base_dump), parse_profile(args.dut_dump))
    _write(args.out, report)
    print(summarize(report))
    return rc


if __name__ == "__main__":
    sys.exit(main())