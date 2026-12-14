#!/usr/bin/env python3
# --- tools path bootstrap (subdirs import root modules) ---
import os as _os, sys as _sys
_T = _os.path.dirname(_os.path.abspath(__file__))
_TOOLS = _T if _os.path.basename(_T) == "tools" else _os.path.dirname(_T)
for _p in (_TOOLS, _os.path.join(_TOOLS, "models"), _os.path.join(_TOOLS, "checks"),
           _os.path.join(_os.path.dirname(_TOOLS), "cgra", "tools")):
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
_ROOT = _os.path.dirname(_TOOLS)
# --- end bootstrap ---
"""AGENTS.md 4.19：kernel YAML 与 C 代码都不得直接描述硬件坐标。

在每档 verify 的预检里执行（与 check_handprog.py 并列，指纹缓存跳过不了）。
硬件真相只允许出现在 cgra/target.yaml 与 cgra/tools/target.py；kernel YAML
只能引用命名区域、逻辑槽位与 parallelism；C 侧只能 include 编译器生成的
gpcp_layout.h / <name>_layout.h 并引用其中的宏。
"""
import glob
import os
import re
import sys

ROOT = _ROOT
sys.path.insert(0, os.path.join(ROOT, "cgra", "tools"))
import target as hw  # noqa: E402

T = hw.load()

# (正则, 违规说明)
FORBIDDEN = [
    (r"\baddr:\s*\{", "物理 flat 地址 addr（改用 at: {region, slot, pe_per_bank}）"),
    (r"(?m)^\s*instances:\s*\d", "写死并行度 instances（改用 parallelism: full / N）"),
    (r"\bbase_offset:", "物理地址平移 base_offset（改用 shift + slot 里的 SHIFT）"),
    (r"\bbank:\s*\d", "物理 bank 号（改用 target.regions 的命名区域）"),
    (r'\bbank:\s*"[0-9][0-9.]*"', "物理 bank 号字符串（改用命名区域）"),
]
DESC_PHYS = re.compile(r"flat\s|stride=|bank\s+\d|word\s+\d|汇\s+\d{3}", re.I)
BANNED_CODE = {
    "cgra/tools/bank_alloc.py": ["N_BANKS = 32"],
    "cgra/tools/rule_map.py": ["regs = [[0] * 8", "SPAD_WIN = 0xA000"],
    "cgra/tools/gen_kernel_prog.py": ["mc.cycles > 512", "maxbank > 31",
                                      "maxflat > 1023", "max_regs > 8"],
    "cgra/tools/image_spec.py": ["max_regs > 8"],
}

bad = []
n_yaml = n_at = n_parallel = n_spec_contract = 0

for p in sorted(glob.glob(os.path.join(ROOT, "cgra", "kernels", "*.yaml"))):
    rel = os.path.relpath(p, ROOT).replace("\\", "/")
    s = open(p, encoding="utf-8").read()
    n_yaml += 1
    n_at += len(re.findall(r"\bat:\s*\{", s))
    n_parallel += len(re.findall(r"(?m)^\s*parallelism:", s))
    n_spec_contract += len(re.findall(r"(?m)^\s*contract:", s))
    for pat, msg in FORBIDDEN:
        for m in re.finditer(pat, s):
            line = s.count("\n", 0, m.start()) + 1
            bad.append(f"{rel}:{line}  {msg}")
    # 逻辑地址表达式里若出现 > words_per_bank 的裸数字，多半是漏网的物理坐标
    for m in re.finditer(r'(?:region|slot):\s*"([^"]+)"', s):
        for num in re.findall(r"(?<![\w])\d+", m.group(1)):
            if int(num) > T.words:
                line = s.count("\n", 0, m.start()) + 1
                bad.append(f"{rel}:{line}  逻辑地址含物理常量 {num}（改用命名区域/符号）")
    # 说明文字也不该再教人写物理坐标
    for m in re.finditer(r'(?m)^desc:\s*"?([^\n]*)', s):
        if DESC_PHYS.search(m.group(1)):
            line = s.count("\n", 0, m.start()) + 1
            bad.append(f"{rel}:{line}  desc 仍描述物理坐标")

for rel, pats in BANNED_CODE.items():
    p = os.path.join(ROOT, rel)
    if not os.path.exists(p):
        bad.append(f"{rel}  缺失")
        continue
    s = open(p, encoding="utf-8").read()
    for pat in pats:
        if pat in s:
            bad.append(f"{rel}  仍硬编码硬件常量：{pat}")

# 正向检查：ISA/几何必须从 target 加载
p = os.path.join(ROOT, "tools", "cgra.py")
if "target.yaml" not in open(p, encoding="utf-8").read() and \
        "_T = _hw_mod.load()" not in open(p, encoding="utf-8").read():
    bad.append("tools/cgra.py 没有从 cgra/target.yaml 派生 ISA/几何")

# ---------------------------------------------------------------- C 侧布局契约
C_FORBIDDEN = [
    (r"GPCP_SPAD_(?:IDX|ADDR)\(\s*\d+\s*,", "裸物理 spad 坐标（用契约宏）"),
    (r"(?m)^#define\s+(?:SENTINEL_BANK|Y_SPAD|REF_SPAD|PART_SPAD|"
     r"MASK_WORD|WMASK_WORD|GSPAD)\s+\d", "本地布局宏写死数字"),
    (r",\s*\d+\s*\*\s*32u?\s*,", "DMA 描述符写死 bank*words"),
    (r"\b(?:page|pg)\s*\*\s*32u\b", "硬编码每页 bank 数"),
]
c_files = sorted(glob.glob(os.path.join(ROOT, "sw", "soc", "bench", "*.c")) +
                 glob.glob(os.path.join(ROOT, "sw", "soc", "stages", "*.inc")) +
                 glob.glob(os.path.join(ROOT, "sw", "soc", "ops", "*.inc")) +
                 glob.glob(os.path.join(ROOT, "sw", "soc", "lib", "*.inc")))
n_contract = 0
for p in c_files:
    rel = os.path.relpath(p, ROOT).replace("\\", "/")
    s = open(p, encoding="utf-8").read()
    n_contract += len(re.findall(
        r"GPCP_LAYOUT_|GPCP_SPAD_FLAT_|_SPAD_(?:LEAF|SINK)_", s))
    for pat, msg in C_FORBIDDEN:
        for m in re.finditer(pat, s):
            line = s.count("\n", 0, m.start()) + 1
            bad.append(f"{rel}:{line}  {msg}")

abi = open(os.path.join(ROOT, "sw", "include", "gpcp_cgra.h"),
           encoding="utf-8").read()
if '#include "gpcp_layout.h"' not in abi:
    bad.append("sw/include/gpcp_cgra.h 未 include 编译器生成的 gpcp_layout.h")


def _blank_fn_body(src: str, fn_name: str) -> str:
    """把 fn_name 函数体（含签名到匹配的 '}'）替换成等长空白，便于豁免检查
    且不破坏行号。找不到函数时原样返回（此时检查仍覆盖全文，宁严勿松）。"""
    i = src.find(fn_name + "(")
    if i < 0:
        return src
    j = src.find("{", i)
    if j < 0:
        return src
    depth = 0
    for k in range(j, len(src)):
        if src[k] == "{":
            depth += 1
        elif src[k] == "}":
            depth -= 1
            if depth == 0:
                return src[:i] + " " * (k - i + 1) + src[k + 1:]
    return src


# gpcp_cgra_inst() 是 ISA 指令编码器：src_a/src_b 的 0x1Fu 是指令字（ISA40@1）
# 的 5-bit 源操作数掩码，与 spad 几何（bank<<5 / 每 bank 字数 / 128u 窗口步长）
# 无关。2026-12-12 起 verify.sh 预检被它误报阻断（errata-cgra-run-boundary.md
# 排查期间发现：头文件为 committed 状态仍被报，verify.sh 实际一直过不了预检），
# 故把该函数体从 0x1Fu 检查中豁免——函数体**之外**的 0x1Fu 仍然报，
# "<< 5)" 与 "128u" 两个真 spad 几何 pattern 保持全文检查不变。
abi_wo_inst = _blank_fn_body(abi, "gpcp_cgra_inst")
for pat in ("<< 5)", "0x1Fu", "128u"):
    haystack = abi_wo_inst if pat == "0x1Fu" else abi
    if pat in haystack:
        bad.append(f"sw/include/gpcp_cgra.h 仍硬编码 spad 几何：{pat}")

banner = "由 cgra/tools/layout_contract.py 生成"
layout_hdrs = [os.path.join(ROOT, "sw", "include", "gpcp_layout.h")] + \
              sorted(glob.glob(os.path.join(ROOT, "sw", "soc", "gen", "*_layout.h")))
for p in layout_hdrs:
    if not os.path.exists(p) or banner not in open(p, encoding="utf-8").read():
        bad.append(f"{os.path.relpath(p, ROOT)} 缺失或不是编译器生成的布局契约")

if bad:
    print(f"[FAIL] kernel YAML / C 侧与硬件耦合 {len(bad)} 处：")
    for b in bad[:40]:
        print("  -", b)
    if len(bad) > 40:
        print(f"  ... 另有 {len(bad) - 40} 处")
    sys.exit(1)

print(f"[ OK ] YAML 与硬件解耦：{n_yaml} 份 spec / {n_at} 处逻辑地址 / "
      f"{n_parallel} 处 parallelism / {n_spec_contract} 份数值契约 / 0 处物理坐标；"
      f"C 侧 {len(c_files)} 个文件 / {n_contract} 处契约引用 / 0 处裸坐标 / "
      f"{len(layout_hdrs)} 份布局契约；target={T.name}")
