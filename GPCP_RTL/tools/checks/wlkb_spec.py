#!/usr/bin/env python3
"""WLKB@1 结果字契约的**唯一定义**（194 字，SoC 块核通道）。

为什么需要这个文件
------------------
结果区布局同时出现在两处：C 侧（`sw/soc/bench/wl_cgra_kbm.c` 的 `enum`，决定
写哪个下标）和 Python 侧（`tools/checks/check_wl_cgra_kb.py`，决定读哪个下标）。
两处手写下标必然漂移，而漂移的表现是"判定器读错字段却不报错"——最坏的一种
静默失真（本仓库已有先例：309 字口径改 schema 时差点静默错位）。

因此：
  * Python 侧只认本文件；
  * 本文件在 import 时**正则解析** C 侧的 `enum` 并与内部常量逐项比对，
    不一致直接 `exit 2`（不是 FAIL，是"契约本身坏了"）；
  * `--selfcheck` 给出人类可读的自检，供 make 目标与 CI 调用。

布局（`NWORDS = 194`，基址 `0x81E00000`，tb 侧 `--nwords 97` 因为 tb 按 64-bit 数）
--------------------------------------------------------------------------------
  0..15    header（MAGIC/SCHEMA/NWORDS/SEL/K_N/A_N/A_CRC/B_N/B_CRC/
           A_STIM/B_STIM/STUB_ERR/STUB_SAT/RSVD/RSVD/EPI）
  16..127  payload（112 字；M1 只用前 12 个槽存 10 个内核返回值 + A/B 终值）
  128..191 PERF[64]（CGRA 性能计数器快照，硬件相关，**不参与 golden 逐字比对**）
  192..193 MINSTRET lo/hi（rdinstret，算 CPI）

用法：
    python3 tools/checks/wlkb_spec.py --selfcheck
    from wlkb_spec import S          # S.MAGIC / S.PAYLOAD_END / S.PERF ...
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

#: 契约版本（golden 首行会记它；改了布局必须 +1）
SCHEMA = 1
#: "WLK1"
MAGIC = 0x574C4B31
#: 退出魔数（沿用 tb 约定）
EPI = 0x600D

#: 总字数（= 结果区 uint32 个数；tb 的 --nwords 是它的 1/2）
NWORDS = 194

# ---- header 字段下标（0..15）----
H_MAGIC = 0
H_SCHEMA = 1
H_NWORDS = 2
H_SEL = 3
H_K_N = 4
H_A_N = 5
H_A_CRC = 6
H_B_N = 7
H_B_CRC = 8
H_A_STIM = 9
H_B_STIM = 10
H_STUB_ERR = 11
H_STUB_SAT = 12
H_RSVD0 = 13
H_RSVD1 = 14
H_EPI = 15
HEADER_WORDS = 16

# ---- payload 区（16..127）----
PAYLOAD = 16
PAYLOAD_WORDS = 112
PAYLOAD_END = PAYLOAD + PAYLOAD_WORDS      # 128

#: payload 槽语义（M1）。内核返回值按调用顺序 0..9，然后两个组终值。
PL_KERNEL_RET0 = 0     # +0  .. +9：10 个内核返回值（parity,parity,step,step,
PL_KERNEL_RETS = 10    #          tail,tail,b_step,b_step,b_tail,b_tail）
PL_A_CRC = 10          # +10：CRC24A 组终值（低 24 位有效）
PL_B_CRC = 11          # +11：CRC24B 组终值

# ---- perf / minstret ----
PERF = PAYLOAD_END                          # 128
PERF_N = 64
PERF_END = PERF + PERF_N                    # 192
MINSTRET = PERF_END                         # 192
MINSTRET_WORDS = 2
TOTAL = MINSTRET + MINSTRET_WORDS           # 194

#: 参与 golden 逐字比对的字数（header + payload）；perf/minstret 是硬件相关的
COMPARED_WORDS = PAYLOAD_END                # 128

#: perf 计数器索引（与 `sw/include/perf.h` 一致；判定器只用到这两个做"阵列真忙过"）
PERF_ARRAY_BUSY = 1
PERF_ARRAY_RUNS = 2
PERF_INST_ISSUED = 3
PERF_DMA_BEATS = 15

#: C 侧源文件（相对仓库根 GPCP_RTL/）
DEFAULT_C_SOURCE = Path(__file__).resolve().parents[2] / "sw" / "soc" / "bench" / "wl_cgra_kbm.c"

#: Python 侧期望的 C enum 名字 -> **下标**（不是字段取值）。
#: C 侧 enum 统一带 `W_` 前缀（`WLKB_W_MAGIC`），原因很实际：编译期开关叫
#: `WLKB_SEL`，如果 enum 也叫 `WLKB_SEL`，`-DWLKB_SEL=1` 会把枚举项替换成
#: `1 = 1` 而编译不过（2026-12 实际踩到）。`W_` 前缀把"下标"与"口径宏"
#: 彻底分开，也顺带避免了"下标 vs 取值"这类混淆。
_EXPECTED = {
    "W_MAGIC": H_MAGIC,
    "W_SCHEMA": H_SCHEMA,
    "W_NWORDS": H_NWORDS,
    "W_SEL": H_SEL,
    "W_K_N": H_K_N,
    "W_A_N": H_A_N,
    "W_A_CRC": H_A_CRC,
    "W_B_N": H_B_N,
    "W_B_CRC": H_B_CRC,
    "W_A_STIM": H_A_STIM,
    "W_B_STIM": H_B_STIM,
    "W_STUB_ERR": H_STUB_ERR,
    "W_STUB_SAT": H_STUB_SAT,
    "W_RSVD0": H_RSVD0,
    "W_RSVD1": H_RSVD1,
    "W_EPI": H_EPI,
    "W_PAYLOAD": PAYLOAD,
    "W_PAYLOAD_WORDS": PAYLOAD_WORDS,
    "W_PERF": PERF,
    "W_PERF_N": PERF_N,
    "W_MINSTRET": MINSTRET,
    "W_TOTAL_WORDS": TOTAL,
}

_ENUM_RE = re.compile(r"^\s*WLKB_([A-Z0-9_]+)\s*=\s*(\d+)\s*[,;]", re.MULTILINE)


class ContractError(RuntimeError):
    """C 侧与 Python 侧的契约不一致（契约本身坏了）。"""


def parse_c_enum(path: str | Path | None = None) -> dict[str, int]:
    """从 C 侧源文件里正则解析 `enum { WLKB_X = n, ... }`。

    只解析带显式 `= <数字>` 的枚举项——契约里的下标全部是显式的，隐式递增值
    会让两侧比对失去意义，所以缺项就是错误而不是"默认下一个"。
    """
    src = Path(path) if path else DEFAULT_C_SOURCE
    if not src.is_file():
        raise ContractError("找不到 C 侧源文件：%s" % src)
    text = src.read_text(encoding="utf-8", errors="replace")
    out: dict[str, int] = {}
    for name, val in _ENUM_RE.findall(text):
        if name in out and out[name] != int(val):
            raise ContractError("C 侧 enum 里 WLKB_%s 重复且取值不同" % name)
        out[name] = int(val)
    if not out:
        raise ContractError("在 %s 里没解析到任何 `WLKB_X = n` 枚举项" % src)
    return out


def verify(c_path: str | Path | None = None) -> list[str]:
    """比对 C 侧 enum 与 Python 常量；返回人类可读的成功明细。

    任何不一致都抛 :class:`ContractError`（调用方按 exit 2 处理）。
    """
    got = parse_c_enum(c_path)
    problems: list[str] = []
    for name, want in _EXPECTED.items():
        if name not in got:
            problems.append("C 侧缺少 WLKB_%s（期望 %d）" % (name, want))
        elif got[name] != want:
            problems.append("WLKB_%s：C=%d, Python=%d" % (name, got[name], want))
    for name in got:
        if name not in _EXPECTED:
            problems.append("C 侧多出 WLKB_%s=%d（Python 侧无此项）"
                            % (name, got[name]))
    # 结构自洽（不依赖 C 侧）
    if PAYLOAD + PAYLOAD_WORDS != PAYLOAD_END:
        problems.append("payload 区不自洽")
    if PERF + PERF_N != PERF_END:
        problems.append("perf 区不自洽")
    if TOTAL != NWORDS:
        problems.append("TOTAL_WORDS(%d) != NWORDS(%d)" % (TOTAL, NWORDS))
    if TOTAL % 2 != 0:
        problems.append("NWORDS 必须是偶数（tb 按 64-bit 数）")
    if problems:
        raise ContractError("WLKB@1 契约漂移：\n  " + "\n  ".join(problems))
    return [
        "MAGIC=0x%08X SCHEMA=%d NWORDS=%d (tb --nwords %d)"
        % (MAGIC, SCHEMA, NWORDS, NWORDS // 2),
        "header 0..%d / payload %d..%d / perf %d..%d / minstret %d..%d"
        % (HEADER_WORDS - 1, PAYLOAD, PAYLOAD_END - 1, PERF, PERF_END - 1,
           MINSTRET, MINSTRET + MINSTRET_WORDS - 1),
        "参与 golden 逐字比对：前 %d 字（perf/minstret 不比）" % COMPARED_WORDS,
        "C 侧 enum（%s）与 Python 常量 %d 项逐项一致"
        % (Path(c_path or DEFAULT_C_SOURCE).name, len(_EXPECTED)),
    ]


class _Spec:
    """按属性访问的常量包（`S.MAGIC` / `S.PAYLOAD_END` ...），供判定器 import。"""

    def __init__(self) -> None:
        for k, v in globals().items():
            if k.isupper():
                setattr(self, k, v)


S = _Spec()


def golden_sel(path: str | Path) -> int:
    """读 golden 里的 SEL 字段（下标 3）。"""
    for ln in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
        s = ln.strip()
        if not s or s.startswith("#"):
            continue
        t = s.split()
        if len(t) >= 2 and int(t[0], 0) == H_SEL:
            return int(t[1], 0) & 0xFFFFFFFF
    raise ContractError("golden 里没有 SEL 字（下标 3）：%s" % path)


def main() -> int:
    ap = argparse.ArgumentParser(description="WLKB@1 契约自检 / golden 校验")
    ap.add_argument("--selfcheck", action="store_true",
                    help="比对 C 侧 enum 与 Python 常量并打印布局")
    ap.add_argument("--c-source", default="", help="覆盖 C 侧源文件路径")
    ap.add_argument("--golden-check", default="",
                    help="校验 golden 的 SEL 字是否等于 --sel（防 golden 由错配置的 host 二进制生成）")
    ap.add_argument("--sel", type=int, default=-1)
    args = ap.parse_args()

    if args.golden_check:
        try:
            got = golden_sel(args.golden_check)
        except ContractError as exc:
            print("[FAIL] %s" % exc)
            return 2
        if got != args.sel:
            print("[FAIL] golden SEL 字=%d，期望 %d（很可能是 host 参考用错的 "
                  "-DWLKB_SEL 编出来的）" % (got, args.sel))
            return 2
        print("[OK] golden SEL=%d 与构建口径一致" % got)
        return 0

    if not args.selfcheck:
        ap.print_help()
        return 2
    try:
        lines = verify(args.c_source or None)
    except ContractError as exc:
        print("[FAIL] %s" % exc)
        return 2
    print("WLKB@1 契约自检")
    for ln in lines:
        print("  " + ln)
    print("PASS: 194 字契约两侧一致")
    return 0


if __name__ == "__main__":
    sys.exit(main())
