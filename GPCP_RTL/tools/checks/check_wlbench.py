#!/usr/bin/env python3
"""wlbench 混合构建的硬件闭环检查。

判据：
  1. exit code 0x600D、无 timeout；
  2. 结果区尾部 marker / slots / seed / epilogue 正确；
  3. 前 WL_RESULT_WORDS 个字与纯 CPU `wlbench_host` 的结果逐字一致
     （CPU 用 dump 里的 slots/seed/ues 重跑，保证同一配置）。

用法：
    check_wlbench.py <dump.txt> [--cpu /path/to/wlbench_host] [--lite] [--smoke]
"""
from __future__ import annotations

import argparse
import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from checklib import parse_dump, words32            # noqa: E402


def _load_contract():
    """加载主仓权威契约 wlbench/testbench/contract.gen.py。

    RESULT_WORDS / LAYOUT 只认这一份定义，禁止在本脚本里硬编码，
    否则布局一改（schema 2 -> 3）这里就静默漂移。
    """
    env_path = os.environ.get("WLBENCH_CONTRACT", "")
    path = Path(env_path) if env_path else (
        Path(__file__).resolve().parents[3] / "wlbench" / "testbench"
        / "contract.gen.py")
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
    return module


C = _load_contract()
RESULT_WORDS = C.RESULT_WORDS   # wlbench.h: WL_RESULT_WORDS（含 PHY 块）
RESULT_MAGIC = 0x574C4243   # "WLBC"
EXIT_MAGIC = 0x600D
UES = 8

# 混合构建的 cfg 由 CGRA 用定点算（Q13..Q30），与主机 double 差 ~1e-6。
# OLLA/功控这类量累加后可能正好压在 0.5 mdB 的舍入边界上，差 1 个 mdB。
# 只给这两个"由 cfg 驱动"的 dB 量 ±2 mdB 容差，其余全部逐字比对。
# 下标按字段名从契约取（LAYOUT 即 32 位字下标，与 words32 展开一致）。
TOL_ABS = {
    C.LAYOUT["olla_mean_mdb"]: 2,      # olla_mean_mdb
    C.LAYOUT["ul_power_mean_mdb"]: 2,  # ul_power_mean_mdb
}

FMA_OPS = ("fmadd", "fnmadd", "fmsub", "fnmsub")


def check_no_fma(dump: Path, check) -> None:
    """产物级 FP 契约检查：反汇编里不许出现融合乘加（fmadd.*）。

    根因（2026-11-25）：SoC 交叉编译缺 -ffp-contract=off，RV64 的 fmadd.d
    把浮点乘加融合成单次舍入，与 x86 宿主（-std=c11 + 显式 off）差 1 ULP，
    ACK 判决翻转后级联出几十个差异字——差点被误诊成 CGRA bug。旗标以后
    再怎么漂移，产物里有 fmadd 就直接失败。
    """
    dis = dump.parents[3] / "build" / "sw" / "wlbench_bm.dis"
    if not dis.is_file():
        print("[SKIP] 未找到 %s（产物 FP 契约检查跳过）" % dis)
        return
    hits = []
    for ln in dis.read_text(errors="ignore").splitlines():
        mn = ln.split()[-1] if ln.split() else ""
        if mn.startswith(FMA_OPS):
            hits.append(ln.strip())
    check("产物无融合乘加（FP 契约）", not hits,
          "%d 条 fmadd.*" % len(hits) if hits else "dis 全扫 0 条")


def _s32(v: int) -> int:
    v &= 0xFFFFFFFF
    return v - 0x100000000 if v & 0x80000000 else v


def load_cpu_result(path: Path) -> list[int]:
    out: list[int] = []
    for line in path.read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        t = line.split()
        if len(t) >= 2:
            out.append(int(t[1]) & 0xFFFFFFFF)
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    ap.add_argument("--cpu", default="", help="纯 CPU 的 wlbench_host")
    ap.add_argument("--against", default="",
                    help="另一份 dump（如 base 镜像），对前 RESULT_WORDS 字逐字对账")
    ap.add_argument("--lite", action="store_true",
                    help="dump 来自 lite 镜像：CPU 参考重跑时也追加 --lite（同参比对）")
    ap.add_argument("--smoke", action="store_true",
                    help="dump 来自 smoke 镜像：CPU 参考重跑时也追加 --smoke（同参比对）")
    args = ap.parse_args()

    st = parse_dump(args.dump)
    w = words32(st)
    ok = True
    print(f"contract: schema={C.SCHEMA} RESULT_WORDS={RESULT_WORDS}")

    def check(name: str, cond: bool, got: str) -> None:
        nonlocal ok
        print(f"[{'OK' if cond else 'FAIL'}] {name}: {got}")
        ok = ok and cond

    check("exit code 0x600D", st.get("exit_code", 0) == EXIT_MAGIC,
          hex(st.get("exit_code", 0)))
    check("no timeout", st.get("timeout", 0) == 0, str(st.get("timeout", 0)))
    check_no_fma(Path(args.dump), check)
    if len(w) < RESULT_WORDS + 4:
        print(f"[FAIL] dump 太短：{len(w)} words（需要 {RESULT_WORDS + 4}）")
        return 2

    slots = w[RESULT_WORDS + 1]
    seed = w[RESULT_WORDS + 2]
    check("schema version", w[1] == C.SCHEMA, str(w[1]))
    check("result length", w[2] == RESULT_WORDS, str(w[2]))
    check("result marker", w[RESULT_WORDS] == RESULT_MAGIC,
          hex(w[RESULT_WORDS]))
    check("slots > 0", slots > 0, str(slots))
    check("epilogue 0x600D", w[RESULT_WORDS + 3] == EXIT_MAGIC,
          hex(w[RESULT_WORDS + 3]))

    if args.against:
        ref_path = Path(args.against)
        if not ref_path.is_file():
            print(f"[FAIL] 找不到对账 dump：{ref_path}")
            return 1
        ref_w = words32(parse_dump(str(ref_path)))
        if len(ref_w) < RESULT_WORDS:
            print(f"[FAIL] 对账 dump 太短：{len(ref_w)} < {RESULT_WORDS}")
            return 1
        bad = [(i, w[i], ref_w[i]) for i in range(RESULT_WORDS)
               if w[i] != ref_w[i]]
        check("结果与 --against 逐字一致", not bad,
              "%d/%d 相同" % (RESULT_WORDS - len(bad), RESULT_WORDS))
        for i, got, exp in bad[:8]:
            print(f"       word[{i}] got=0x{got:08x} exp=0x{exp:08x}")

    if args.cpu:
        cpu = Path(args.cpu)
        if not cpu.is_file():
            print(f"[FAIL] 找不到 CPU 参考：{cpu}")
            return 1
        with tempfile.TemporaryDirectory() as td:
            ref = Path(td) / "base.txt"
            cmd = [str(cpu), "--scenario", "mixed", "--slots", str(slots),
                   "--seed", str(seed), "--ues", str(UES)]
            if args.lite:
                # lite 镜像的小参数由 --lite 覆盖（PRB/UE/cell/信道），
                # 保证 CPU 参考与 SoC 跑的是同一套配置。
                cmd.append("--lite")
            if args.smoke:
                # smoke 镜像的 1 PRB / 1 UE / 1 slot / 1 迭代由 --smoke 覆盖，
                # 保证 CPU 参考与 SoC 跑的是同一套配置。
                cmd.append("--smoke")
            cmd += ["--quiet", "--result", str(ref)]
            r = subprocess.run(cmd, capture_output=True, text=True)
            if r.returncode != 0 or not ref.exists():
                print(f"[FAIL] CPU 参考运行失败：rc={r.returncode}\n{r.stderr}")
                return 1
            base = load_cpu_result(ref)
        if len(base) != RESULT_WORDS:
            print(f"[FAIL] CPU 结果长度 {len(base)} != {RESULT_WORDS}")
            return 1
        bad = []
        tol_hits = []
        for i in range(RESULT_WORDS):
            if w[i] == base[i]:
                continue
            d = abs(_s32(w[i]) - _s32(base[i]))
            if d <= TOL_ABS.get(i, 0):
                tol_hits.append((i, w[i], base[i], d))
            else:
                bad.append((i, w[i], base[i]))
        exact = RESULT_WORDS - len(bad) - len(tol_hits)
        check("结果一致", not bad,
              "%d/%d 逐字相同，%d 字在容差内" % (exact, RESULT_WORDS, len(tol_hits)))
        for i, got, exp in bad[:8]:
            print(f"       word[{i}] got=0x{got:08x} exp=0x{exp:08x}")
        for i, got, exp, d in tol_hits:
            print(f"       word[{i}] 容差内: got={_s32(got)} exp={_s32(exp)} |d|={d}")
    else:
        print("[SKIP] 未给 --cpu：只检查结构，不比对结果")

    print(f"wlbench hardware loopback: {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
