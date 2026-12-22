#!/usr/bin/env python3
"""check_stub_contract.py —— 生成桩的「硬件契约」静态检查（毫秒级，不跑仿真）。

背景：2026-11-26 在真机（CVA6+Verilator）上跑 wlbench，因为把「多段分别 run」
改成「整内核算一次 run」并且把内核搬到 IMEM bank 1，结果仿真跑到 90M 周期
仍未结束（基线 51.5M）。虚拟原型的数值对拍全绿，因为模型把 run 边界当成
零成本、把两个 IMEM bank 当成完全等价——这两条在真 RTL 上并不成立。

这个检查器盯着「调用序列是否落在已知安全的形状里」，而不是数值对不对。
它读的是**产物**（host_stubs.c + kernels.h），不依赖生成器的意图。

口径（两层微码，见 cgra_pkg 的 C-L1-PKG@1）：
    L2 每 bank 2048 行 = 32768 槽（16 PE × 64 bit 槽），两 bank 共 65536 槽，
    这就是 host 可见、本检查器校验的 IMEM 容量；新增的 L1（每 bank 512 行）
    只是阵列的取指缓存，不改变 host 可见 IMEM 容量/契约，因此下面的
    ROWS_PER_BANK 与 --imem-words 默认值保持不变。

用法：
    python3 tools/check_stub_contract.py <emit-build 目录> [选项]

选项：
    --spad N            spad 字数（默认 2048）
    --imem-words N      单个 IMEM bank 的字数（默认 32768 = 2048 行 × 16 PE）
    --imem-banks N      IMEM bank 数（默认 2）
    --allow-merged-run  允许「多段合并成一次 run」（真机未验证，默认禁止）
    --allow-bank1       允许使用 IMEM bank 1（真机未验证，默认禁止）
    --quiet             只报错误

退出码：0 = 通过，1 = 有错误，2 = 用法/解析错误
"""
from __future__ import annotations

import argparse
import os
import re
import sys

ROWS_PER_BANK = 2048         # L2 每 bank 2048 行 × 16 字 = 32768 字/ bank（两 bank 共 65536 槽）
                             # L1（512 行/bank）仅是取指缓存，不计入 host 可见容量
PES = 16


def _strip_u(t: str) -> str:
    return re.sub(r"\b(\d+)[uUlL]+\b", r"\1", t)


class Kernel:
    def __init__(self, name: str):
        self.name = name
        self.segments = 0
        self.pes = PES
        self.cycles: list[int] = []
        self.seg_rows: list[int] = []    # 每段微码行数（分支循环时 < cycles）
        self.offset: list[int] = []
        self.loads: list[dict] = []      # {words, word_offset, bank}
        self.runs: list[dict] = []       # {row, cycles, bank}
        self.uploads: list[dict] = []    # {spad_word, words}
        self.downloads: list[dict] = []
        self.prog_b: list[int] = []      # 紧凑微码（每行一条 64-bit 槽；tslice 核）
        self.has_owner_guard = False
        self.has_loaded_bit = False
        self.conflict_idx = None
        self.conflict_mask = None

    @property
    def rows(self) -> int:
        return sum(self.cycles)


def parse_kernels_h(path: str) -> dict[str, Kernel]:
    text = open(path, encoding="utf-8").read()
    out: dict[str, Kernel] = {}
    for m in re.finditer(r"^#define\s+(\w+)_SEGMENTS\s+(\d+)", text, re.M):
        sym, n = m.group(1), int(m.group(2))
        k = out.setdefault(sym.lower(), Kernel(sym.lower()))
        k.segments = n
    for m in re.finditer(r"^#define\s+(\w+)_PES\s+(\d+)", text, re.M):
        sym, n = m.group(1), int(m.group(2))
        k = out.setdefault(sym.lower(), Kernel(sym.lower()))
        k.pes = n
    for m in re.finditer(r"(\w+)_seg_cycles\[\d*\]\s*=\s*\{([^}]*)\}", text):
        sym = m.group(1).lower()
        k = out.setdefault(sym, Kernel(sym))
        k.cycles = [int(x) for x in re.findall(r"\d+", m.group(2))]
    for m in re.finditer(r"(\w+)_seg_rows\[\d*\]\s*=\s*\{([^}]*)\}", text):
        sym = m.group(1).lower()
        k = out.setdefault(sym, Kernel(sym))
        k.seg_rows = [int(x) for x in re.findall(r"\d+", m.group(2))]
    for m in re.finditer(r"(\w+)_seg_offset\[\d*\]\s*=\s*\{([^}]*)\}", text):
        sym = m.group(1).lower()
        k = out.setdefault(sym, Kernel(sym))
        k.offset = [int(x) for x in re.findall(r"\d+", m.group(2))]
    # 紧凑微码数组（tslice 核）：prog_b[rows]，每项一行 64-bit 槽（含 jmp 位）。
    for m in re.finditer(
            r"(\w+)_prog_b\[\d+\][^=]*=\s*\{(.*?)\};", text, re.S):
        sym = m.group(1).lower()
        k = out.setdefault(sym, Kernel(sym))
        k.prog_b = [int(x.rstrip("uUlL"), 16)
                    for x in re.findall(r"0x[0-9a-fA-F]+[uUlL]*", m.group(2))]
    return out


def _split_functions(text: str) -> list[tuple[str, str]]:
    """按列 0 的函数定义切块，返回 [(name, body)]。生成桩的格式很规整。"""
    heads = []
    for m in re.finditer(r"^(?:int|unsigned|double|float|void)\s+(\w+)\s*\(",
                         text, re.M):
        heads.append((m.start(), m.group(1)))
    blocks = []
    for i, (pos, name) in enumerate(heads):
        end = heads[i + 1][0] if i + 1 < len(heads) else len(text)
        blocks.append((name, text[pos:end]))
    return blocks


def _ev(expr: str, k: Kernel, s: int | None, t: int | None = None):
    """求值桩里的参数表达式（只含常量、<sym>_seg_*、<SYM>_PES、s、_t）。"""
    e = _strip_u(expr.strip())
    for nm in {k.name, k.name.upper()}:
        e = re.sub(r"\b%s_seg_offset\b" % nm, "OFF", e, flags=re.I)
        e = re.sub(r"\b%s_seg_cycles\b" % nm, "CYC", e, flags=re.I)
        e = re.sub(r"\b%s_seg_rows\b" % nm, "ROWS", e, flags=re.I)
        e = re.sub(r"\b%s_PES\b" % nm, "PES", e, flags=re.I)
    if s is not None:
        e = re.sub(r"\bs\b", str(s), e)
    if t is not None:
        e = re.sub(r"\b_t\b", str(t), e)
    return int(eval(e, {"__builtins__": {}},
                    {"OFF": k.offset, "CYC": k.cycles,
                     "ROWS": k.seg_rows or k.cycles, "PES": k.pes}))


def _iter_ev(expr: str, k: Kernel):
    """表达式含 [s] 时按段展开，否则单值。"""
    if re.search(r"\[\s*s\s*\]", expr):
        return [_ev(expr, k, i) for i in range(len(k.cycles))]
    return [_ev(expr, k, None)]


def parse_stub(path: str, kernels: dict[str, Kernel]) -> list[dict]:
    text = open(path, encoding="utf-8").read()
    chains: list[dict] = []
    known = {k: v for k, v in kernels.items()}
    # 固定基址分区的冲突掩码表（按内核序号）：
    #   static const unsigned long long cgracc_imem_conflict[N] = {...};
    conflicts: dict[int, int] = {}
    _mc = re.search(r"cgracc_imem_conflict\[\d+\]\s*=\s*\{([^}]*)\}", text)
    if _mc:
        _vals = [x.strip() for x in _mc.group(1).split(",") if x.strip()]
        for _i, _v in enumerate(_vals):
            conflicts[_i] = int(_v.rstrip("uUlL"), 0)

    for fname, body in _split_functions(text):
        # 流式批处理桩是实验特性（默认不生成，真实 runtime 也没有对应 HAL），
        # 里面用 page/spad 页寄存器，形状不同，不纳入本检查。
        if fname.endswith("_stream") or fname.endswith("_prime"):
            continue
        # 合并链桩（tiled LDPC 大层）：函数体带 CHAIN-ROOT 标记，单独校验。
        _mroot = re.search(
            r"/\*\s*CHAIN-ROOT\s+row=(\d+)\s+cycles=(\d+)\s+span=(\d+)"
            r"\s+members=([\w,]+)\s+bases=([\d,]+)"
            r"\s*\*/\s*(?:void|int)\s+%s\s*\(" % re.escape(fname), text)
        if _mroot:
            chains.append({
                "func": fname, "row": int(_mroot.group(1)),
                "cycles": int(_mroot.group(2)),
                "span": int(_mroot.group(3)),
                "members": _mroot.group(4).split(","),
                "bases": [int(x) for x in _mroot.group(5).split(",")],
                "body": body,
            })
            continue
        # 归属内核：函数名匹配，或者 body 里引用了某个内核的 <sym>_prog
        # 归属内核：先精确函数名（内核桩与内核同名），再按函数体里引用的
        # <sym>_prog。核名可能互为前缀（wl_tslice_ldpc6 / wl_tslice_ldpc6x3），
        # 不能只用 startswith 先到先得——那会把长名核的函数误挂到短名核上
        # （然后里面的 <长名>_seg_rows 求值 NameError）。
        k = known.get(fname)
        if k is None:
            for sym, kk in known.items():
                if re.search(r"\b%s_prog(?:_b)?\b" % sym, body):
                    k = kk
                    break
        if k is None:
            for sym, kk in known.items():
                if fname.startswith(sym):
                    k = kk
                    break
        if k is None:
            continue

        if "cgracc_imem_owner !=" in body:
            k.has_owner_guard = True
        if re.search(r"cgracc_imem_loaded\s*&", body):
            k.has_loaded_bit = True
        _mg = re.search(r"cgracc_imem_conflict\[(\d+)\]", body)
        if _mg:
            _cidx = int(_mg.group(1))
            k.conflict_idx = _cidx
            k.conflict_mask = conflicts.get(_cidx)

        for m in re.finditer(
                r"load_segment_bank\(\s*CGRA_TARGET_BASE,\s*([^,]+),\s*([^,]+),"
                r"\s*([^,]+),\s*([^)]+)\)", body, re.S):
            for w, off in zip(_iter_ev(m.group(2), k), _iter_ev(m.group(3), k)):
                k.loads.append({"words": w, "word_offset": off,
                                "bank": _ev(m.group(4), k, None)})
        for m in re.finditer(
                r"load_segment_bcast\(\s*CGRA_TARGET_BASE,\s*([^,]+),\s*([^,]+),"
                r"\s*([^)]+)\)", body, re.S):
            for r, off in zip(_iter_ev(m.group(2), k), _iter_ev(m.group(3), k)):
                k.loads.append({"words": r * 16, "word_offset": off, "bank": 0})
        for m in re.finditer(
                r"load_segment\(\s*CGRA_TARGET_BASE,\s*([^,]+),\s*([^,]+),"
                r"\s*([^)]+)\)", body, re.S):
            for w, off in zip(_iter_ev(m.group(2), k), _iter_ev(m.group(3), k)):
                k.loads.append({"words": w, "word_offset": off, "bank": 0})

        for m in re.finditer(
                r"run_row_bank\(\s*CGRA_TARGET_BASE,\s*([^,]+),\s*([^,]+),"
                r"\s*([^)]+)\)", body, re.S):
            rs = _iter_ev(m.group(1), k)
            cs = _iter_ev(m.group(2), k)
            if len(cs) == 1 and len(rs) > 1:
                cs = cs * len(rs)
            for r, c in zip(rs, cs):
                k.runs.append({"row": r, "cycles": c,
                               "bank": _ev(m.group(3), k, None), "api": "bank"})
        for m in re.finditer(
                r"run_row_page\(\s*CGRA_TARGET_BASE,\s*([^,]+),\s*([^,]+),"
                r"\s*([^)]+)\)", body, re.S):
            for r, c in zip(_iter_ev(m.group(1), k), _iter_ev(m.group(2), k)):
                k.runs.append({"row": r, "cycles": c, "bank": 0, "api": "page"})
        for m in re.finditer(
                r"run_row\(\s*CGRA_TARGET_BASE,\s*([^,]+),\s*([^)]+)\)", body, re.S):
            for r, c in zip(_iter_ev(m.group(1), k), _iter_ev(m.group(2), k)):
                k.runs.append({"row": r, "cycles": c, "bank": 0, "api": "row"})

        for m in re.finditer(
                r"upload\(\s*CGRA_TARGET_BASE,\s*([^,]+),\s*[^,]+,\s*([^)]+)\)",
                body, re.S):
            if re.search(r"\b_t\b", m.group(1)):
                # tiled 私有 SPAD：逐 tile 的循环上传（_t in 0..15）
                for ti in range(k.pes):
                    k.uploads.append({"spad_word": _ev(m.group(1), k, None, ti),
                                      "words": _ev(m.group(2), k, None)})
            else:
                k.uploads.append({"spad_word": _ev(m.group(1), k, None),
                                  "words": _ev(m.group(2), k, None)})
        for m in re.finditer(
                r"download\(\s*CGRA_TARGET_BASE,\s*([^,]+),\s*[^,]+,\s*([^)]+)\)",
                body, re.S):
            if re.search(r"\b_t\b", m.group(1)):
                for ti in range(k.pes):
                    k.downloads.append({"spad_word": _ev(m.group(1), k, None, ti),
                                        "words": _ev(m.group(2), k, None)})
            else:
                k.downloads.append({"spad_word": _ev(m.group(1), k, None),
                                    "words": _ev(m.group(2), k, None)})
    return chains


def _sim_chain_exec_rows(imem: list[int], start_row: int, cycles: int):
    """按 cgra_top_tiled 的取指时序模拟一次 run，返回实际执行到的 IMEM 行集合。

    与 RTL 一致：start 沿装入 pc=start_row / inst=NOP；busy 期间每拍
    inst<=imem[pc]，pc<= (inst.jmp ? jtgt : (tile_run ? pc+1 : pc))；
    cycle_cnt>=cycles 后 busy 落 0。jmp 会多花 1 拍取指（跳转行执行完
    下一拍才取目标行），所以 N 核链需要 sum(rows)+N 拍，少给会截断末核。
    """
    pc = start_row
    inst = 0
    tile_run = 0
    cnt = 0
    fetched: list[int] = []
    while True:
        jmp = (inst >> 34) & 1
        jt = (inst >> 35) & 0x7FF
        fetched.append(pc)
        ni = imem[pc] if 0 <= pc < len(imem) else 0
        npc = jt if jmp else (pc + 1 if tile_run else pc)
        tile_run = 1
        pc = npc
        inst = ni
        if cnt >= cycles:
            break
        cnt += 1
    # 某拍取到的指令在下一拍进 ID 执行；最后一拍取到的还没执行。
    return set(fetched[:-1])


def _chain_min_cycles(imem: list[int], start_row: int, member_rows: set[int],
                      cycles_hint: int) -> int:
    """求让链内所有成员行都执行到的最小 cycles（按集合包含判断）。"""
    lo = max(1, cycles_hint - 64)
    hi = cycles_hint + 64
    for c in range(lo, hi + 1):
        if member_rows <= _sim_chain_exec_rows(imem, start_row, c):
            return c
    return hi


def _dedupe_kernel_events(kernels: dict[str, Kernel]) -> None:
    """同一内核的多个入口（完整桩 + 精简 `*_spad` 直通桩）会各自包含一份
    相同的段装载/run_row 文本；契约校验按“内核占用的 IMEM/运行形状”计，
    重复的完全相同条目只保留一份。"""
    for k in kernels.values():
        seen = set()
        uniq = []
        for ld in k.loads:
            key = (ld["words"], ld["word_offset"], ld["bank"])
            if key not in seen:
                seen.add(key)
                uniq.append(ld)
        k.loads = uniq
        seen = set()
        uniq = []
        for r in k.runs:
            key = (r["row"], r["cycles"], r["bank"], r["api"])
            if key not in seen:
                seen.add(key)
                uniq.append(r)
        k.runs = uniq


def check(kernels: dict[str, Kernel], args,
          chains: list[dict] | None = None) -> tuple[list[str], list[str], list[str]]:
    errs, warns, infos = [], [], []
    imem_total = args.imem_words
    rows_per_bank = imem_total // PES
    _dedupe_kernel_events(kernels)
    for ch in (chains or []):
        _f = ch["func"]
        _members = ch["members"]
        _miss = [m for m in _members if m not in kernels]
        if _miss:
            errs.append("链桩 %s 引用了未知内核 %s" % (_f, _miss))
            continue
        _sum = sum(kernels[m].rows for m in _members)
        # 链里每条核间 jmp 在阵列里多花 1 拍取指（跳转行执行完再取目标行），
        # 所以合法周期 = 成员行数之和 + 跳转气泡数（len(members)）。旧的
        # == _sum 契约会逼链桩少给 8 拍，把最后一个核尾部指令截断。
        _ok_cycles = (_sum, _sum + len(_members))
        if ch["cycles"] not in _ok_cycles:
            errs.append("链桩 %s 标记 cycles=%d 与成员总拍数 %d（或含跳转气泡 %d）不一致"
                        % (_f, ch["cycles"], _sum, _sum + len(_members)))
        _runs = re.findall(
            r"run_row\(\s*CGRA_TARGET_BASE,\s*(\d+)\s*,\s*(\d+)[uUlL]*\)",
            ch["body"])
        if len(_runs) != 1:
            errs.append("链桩 %s 应恰好 1 次 run_row，实际 %d 次"
                        % (_f, len(_runs)))
        else:
            _r, _c = int(_runs[0][0]), int(_runs[0][1])
            if (_r, _c) != (ch["row"], ch["cycles"]):
                errs.append("链桩 %s run_row(%d,%d) 与标记 (%d,%d) 不一致"
                            % (_f, _r, _c, ch["row"], ch["cycles"]))
            if _r < 0 or _r + _c > rows_per_bank:
                errs.append("链桩 %s run_row 越界 row=%d cycles=%d"
                            % (_f, _r, _c))
        _bases = {}
        _cspan = ch.get("span")
        _cbase_list = ch.get("bases")
        if _cspan is not None and _cbase_list is not None:
            if len(_cbase_list) != len(_members):
                errs.append("链桩 %s bases 数量 %d != members %d"
                            % (_f, len(_cbase_list), len(_members)))
            for m, _base in zip(_members, _cbase_list):
                _bases[m] = _base
                if _base < 0 or _base + kernels[m].rows > rows_per_bank:
                    errs.append("链桩 %s 成员 %s 装载行越界 base=%d rows=%d"
                                % (_f, m, _base, kernels[m].rows))
            _mload = re.search(
                r"load_segment_bcast\(\s*CGRA_TARGET_BASE,\s*(\w+)_prog_b,"
                r"\s*(\d+)[uUlL]*\s*,\s*(\d+)[uUlL]*\s*\)", ch["body"], re.S)
            if not _mload:
                errs.append("链桩 %s 缺少合并 load_segment_bcast(..._prog_b,"
                            " span, row*16)" % _f)
            else:
                _cn, _rows, _woff = (_mload.group(1),
                                     int(_mload.group(2)),
                                     int(_mload.group(3)))
                _ck = kernels.get(_cn)
                if _ck is None or not _ck.prog_b:
                    errs.append("链桩 %s 引用的合并微码数组 %s_prog_b 未找到"
                                % (_f, _cn))
                else:
                    if len(_ck.prog_b) != _cspan or _rows != _cspan:
                        errs.append("链桩 %s 合并微码长度 len=%d/load=%d "
                                    "与 span=%d 不一致"
                                    % (_f, len(_ck.prog_b), _rows, _cspan))
                    if _woff != ch["row"] * 16:
                        errs.append("链桩 %s 合并装载 offset=%d 应为 row*16=%d"
                                    % (_f, _woff, ch["row"] * 16))
                    for m in _members:
                        _b = _bases.get(m, 0) - ch["row"]
                        _exp = kernels[m].prog_b
                        _got = _ck.prog_b[_b:_b + len(_exp)]
                        if _got != _exp:
                            errs.append("链桩 %s 合并微码在成员 %s base=%d 处"
                                        "与 %s_prog_b 不一致"
                                        % (_f, m, _bases.get(m, 0), m))
        else:
            for m in _members:
                _b = re.search(
                    r"(\d+)\s*\*\s*%s_PES\s*\+\s*%s_seg_offset\[s\]"
                    % (m.upper(), m), ch["body"])
                if not _b:
                    errs.append("链桩 %s 缺少成员 %s 的微码装载" % (_f, m))
                    continue
                _base = int(_b.group(1))
                _bases[m] = _base
                if _base < 0 or _base + kernels[m].rows > rows_per_bank:
                    errs.append("链桩 %s 成员 %s 装载行越界 base=%d rows=%d"
                                % (_f, m, _base, kernels[m].rows))
                if not re.search(r"load_segment(?:_bcast)?\(\s*CGRA_TARGET_BASE,"
                                 r"\s*%s_prog" % m, ch["body"], re.S):
                    errs.append("链桩 %s 缺少成员 %s 的 load_segment" % (_f, m))
        if _members and _members[0] in _bases and _bases[_members[0]] != ch["row"]:
            errs.append("链桩 %s 起始行 %d 不是首成员 %s 的装载行 %d"
                        % (_f, ch["row"], _members[0],
                           _bases[_members[0]]))
        # 取指模拟：链里每条成员核的每一行都必须在 cycles 内执行到。
        # 只校验「cycles >= 成员行数之和」不够——jmp 每跳一次多 1 拍气泡，
        # 少给会在最后一个核尾部截断指令（2026-12-21 大层链 454 vs 462 的
        # bug：ap2_c 尾部 8 条 ST 没执行，大层最后一列静默不写回）。
        if all(m in _bases and kernels[m].prog_b for m in _members):
            _max_row = max(_bases[m] + kernels[m].rows for m in _members)
            _imem = [0] * (_max_row + 1)
            _member_rows: set[int] = set()
            for m in _members:
                _b = _bases[m]
                for i, w in enumerate(kernels[m].prog_b):
                    if _b + i < len(_imem):
                        _imem[_b + i] = w
                        _member_rows.add(_b + i)
            _need = _chain_min_cycles(_imem, ch["row"], _member_rows, ch["cycles"])
            _ran = _sim_chain_exec_rows(_imem, ch["row"], ch["cycles"])
            _miss_rows = []
            for m in _members:
                _b = _bases[m]
                _miss_rows += [(_b + i) for i in range(kernels[m].rows)
                               if (_b + i) not in _ran]
            if _miss_rows:
                errs.append(
                    "链桩 %s cycles=%d 不足：%d 行未执行（至少需 %d 拍），"
                    "例如成员 %s 的行 %s"
                    % (_f, ch["cycles"], len(_miss_rows), _need,
                       _members[-1], _miss_rows[:8]))
        if _members:
            infos.append("%-18s 链桩：%d 核 %d 拍（首行 %d）"
                         % (_f, len(_members), ch["cycles"], ch["row"]))

    for k in kernels.values():
        if not k.cycles:
            continue
        # 1. 段表自洽
        for i in range(len(k.cycles) - 1):
            want = k.offset[i] + k.cycles[i] * k.pes
            if k.offset[i + 1] != want:
                errs.append("%s: 段表不连续 seg_offset[%d]=%d，应为 %d"
                            % (k.name, i + 1, k.offset[i + 1], want))
        # 2. 单个内核装得下。
        #    静态分区（常驻位图）模式允许一个内核的各段分居不同 bank，此时
        #    不再要求「整内核总行数 ≤ 单 bank」，改由 #4（每段 run 落在
        #    1..rows_per_bank）与 #9（跨内核按 bank 分组查区间重叠）覆盖。
        if k.rows > rows_per_bank and not k.has_loaded_bit:
            errs.append("%s: 总行数 %d 超过单 bank 的 %d 行"
                        % (k.name, k.rows, rows_per_bank))
        elif k.rows > rows_per_bank:
            infos.append("%s: 总行数 %d 跨 bank（静态分区，逐段校验）"
                         % (k.name, k.rows))
        # 3. 装载范围
        for ld in k.loads:
            if ld["words"] <= 0:
                errs.append("%s: load 长度非法 %d" % (k.name, ld["words"]))
            if ld["word_offset"] + ld["words"] > imem_total:
                errs.append("%s: load 越界 offset=%d words=%d > %d"
                            % (k.name, ld["word_offset"], ld["words"], imem_total))
            if ld["bank"] < 0 or ld["bank"] >= args.imem_banks:
                errs.append("%s: load bank=%d 超出 0..%d"
                            % (k.name, ld["bank"], args.imem_banks - 1))
        # 4. run 合法性
        for r in k.runs:
            if r["cycles"] < 1 or r["cycles"] > rows_per_bank:
                errs.append("%s: run cycles=%d 超出 1..%d"
                            % (k.name, r["cycles"], rows_per_bank))
            if r["row"] < 0 or r["row"] + r["cycles"] > rows_per_bank:
                errs.append("%s: run row=%d cycles=%d 超出单 bank 的 %d 行"
                            % (k.name, r["row"], r["cycles"], rows_per_bank))
            if r["api"] == "page" and len(k.runs) > 1:
                warns.append("%s: 流式桩按段 run（page 版），请确认与普通桩一致"
                             % k.name)
        # 5. 「多段合并成一次 run」——真机未验证
        if len(k.cycles) > 1 and len(k.runs) == 1:
            total = k.rows
            if k.runs[0]["cycles"] != total:
                errs.append("%s: 单次 run 只覆盖 %d 拍，但内核共 %d 拍（疑似截断）"
                            % (k.name, k.runs[0]["cycles"], total))
            if not args.allow_merged_run:
                errs.append(
                    "%s: 把 %d 段合并成一次 run（%d 拍）——真机未验证，"
                    "段边界可能与 RTL sequencer 的取指流水不符；"
                    "确认后加 --allow-merged-run" % (k.name, len(k.cycles), total))
        # 6. 只用 bank 0 —— 现行固件（与 Verilator 对过账的那版）从没在 bank 1
        #    上跑过内核；bank 切换在真机上的取指行为未验证。
        for ld in k.loads:
            if ld["bank"] != 0 and not args.allow_bank1:
                errs.append(
                    "%s: 微码装到 IMEM bank %d（非 0）——真机未验证；"
                    "确认后加 --allow-bank1" % (k.name, ld["bank"]))
        for r in k.runs:
            if r["bank"] != 0 and not args.allow_bank1:
                errs.append(
                    "%s: 在 IMEM bank %d 上 run（非 0）——真机未验证；"
                    "确认后加 --allow-bank1" % (k.name, r["bank"]))
        # 7. 默认模式必须保留「换内核重装」
        if not k.has_owner_guard and not k.has_loaded_bit and k.loads:
            errs.append("%s: 有 IMEM 装载但既无 owner 守卫也无常驻位图，"
                        "换内核时可能跑到别的内核微码上" % k.name)
        # 8. spad 范围
        for u in k.uploads + k.downloads:
            if u["spad_word"] < 0 or u["spad_word"] + u["words"] > args.spad:
                errs.append("%s: spad 访问 [%d, %d) 超出 0..%d"
                            % (k.name, u["spad_word"],
                               u["spad_word"] + u["words"], args.spad))
        infos.append("%-18s 段=%d 行=%d run=%d 装载=%d"
                     % (k.name, len(k.cycles), k.rows, len(k.runs), len(k.loads)))

    # 9. 跨内核 IMEM 区间重叠（只对「常驻位图」的静态分区模式有意义）；
    #    按 bank 分组，不同 bank 不冲突。
    placed = [k for k in kernels.values() if k.has_loaded_bit and k.loads]
    if placed:
        by_bank: dict[int, list] = {}
        for k in placed:
            for ld in k.loads:
                by_bank.setdefault(ld["bank"], []).append(
                    (ld["word_offset"], ld["word_offset"] + ld["words"], k.name))
        for bank, spans in by_bank.items():
            spans.sort()
            for (lo1, hi1, n1), (lo2, hi2, n2) in zip(spans, spans[1:]):
                if lo2 < hi1:
                    k1 = kernels.get(n1)
                    k2 = kernels.get(n2)
                    ok = False
                    if (k1 is not None and k2 is not None
                            and k1.conflict_idx is not None
                            and k2.conflict_idx is not None
                            and k1.conflict_mask is not None
                            and k2.conflict_mask is not None):
                        # 固定基址 + 冲突驱逐模式：重叠的一对内核必须在
                        # 各自的冲突掩码里互相登记（装载时才能互相驱逐）。
                        ok = bool((k1.conflict_mask >> k2.conflict_idx) & 1) and \
                             bool((k2.conflict_mask >> k1.conflict_idx) & 1)
                    if not ok:
                        errs.append("静态分区重叠（bank %d）：%s[%d,%d) 与 %s[%d,%d)"
                                    % (bank, n1, lo1, hi1, n2, lo2, hi2))
    return errs, warns, infos


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("dir", help="emit-build 目录（含 host_stubs.c / kernels.h）")
    ap.add_argument("--spad", type=int, default=2048)
    ap.add_argument("--imem-words", type=int, default=32768)
    ap.add_argument("--imem-banks", type=int, default=2)
    ap.add_argument("--allow-merged-run", action="store_true")
    ap.add_argument("--allow-bank1", action="store_true")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    kpath = os.path.join(args.dir, "kernels.h")
    spath = os.path.join(args.dir, "host_stubs.c")
    for p in (kpath, spath):
        if not os.path.exists(p):
            print("找不到 %s" % p, file=sys.stderr)
            return 2

    kernels = parse_kernels_h(kpath)
    if not kernels:
        print("kernels.h 里没有解析到任何内核", file=sys.stderr)
        return 2
    try:
        chains = parse_stub(spath, kernels)
    except Exception as e:                      # noqa: BLE001
        print("解析 host_stubs.c 失败：%r（可能是新写法，需要扩展检查器）" % e,
              file=sys.stderr)
        return 2

    errs, warns, infos = check(kernels, args, chains)

    if not args.quiet:
        print("== 内核概览 ==")
        for line in infos:
            print("  " + line)
        for w in warns:
            print("  [WARN] " + w)
    if errs:
        print("\n== 契约违规 %d 项 ==" % len(errs))
        for e in errs:
            print("  [ERR ] " + e)
        return 1
    print("\nPASS: 调用序列满足硬件契约（%d 个内核）" % len(kernels))
    return 0


if __name__ == "__main__":
    sys.exit(main())
