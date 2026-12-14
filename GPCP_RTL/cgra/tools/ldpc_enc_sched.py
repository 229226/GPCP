#!/usr/bin/env python3
"""kind: ldpc_enc —— 38.212 LDPC 编码的编译器专用调度器（A 类下沉第一批）。

与 rule_map 里的 schedule_cn / schedule_bn_split / fft_image 同类：这是一条
**有状态、按行串行**的算法，通用 DFG 调度器表达不了，所以把寄存器约定写进编译器。
所有指令字仍由 cgra.enc 产生，C 侧零手写微码。

数据表示（关键取舍）
--------------------
每个变量块（Zc 个码位）压成 nb = ceil(Zc/32) 个 32-bit 字：第 i 位放在字的
第 i 位（Zc<=31 时 1 字，Zc=64 时 2 字）。编码里的「循环移位 + 异或」于是变成

    ror(v, w)[i] = v[(i + w) % Zc]

Zc<=31：ror = ((v>>w) ^ (v<<(Zc-w))) & ((1<<Zc)-1)，mask 由 3 条定值指令构造并
常驻 r1；Zc=64：两个字之间的漏斗移位，右移是**算术**移位，所以高位符号扩展
要用 mask 表清掉（32 个表项随输入 DMA 一次搬入，1 条 LD 取用）。
整条编码因此不需要索引寻址、不需要旋转表，也不受 32 bank / 1024 字容量限制
（整码字只有 52~136 字）。

spad 读口冲突（1R1W，静态调度必须避开）
--------------------------------------
spad 的物理 bank = word ^ hash(bank)（rtl/cgra/cgra_array.sv 的 spad_swz），
同一拍两个 PE 读同一物理 bank 的不同字会被 RTL 断言抓住（硬件不能暂停）。
本调度器的每次 LD/ST 都过一层拍级占位检查：冲突就顺延该 PE 的后续指令。
哈希系数来自 cgra/target.yaml 的 spad.bank_hash。

算法分解（与 sw/soc/lib/ldpc_enc.inc / tools/ldpc_nr.py::encode 同构）
--------------------------------------------------------------------
  A. 4 个核心行的信息列累加 t0..t3；长行拆到 2 个 PE 再合并
  B. 核心解 p0..p3（PE0 串行，闭式）
  C. 其余行：acc = 信息列 + 早期奇偶列（**只依赖 p0..p3**，已静态校验），
     p_r = ror(acc, -s)，按贪心负载均衡分给 16 个 PE；随后读回 p_r 算 syndrome
  D. 核心 4 行的 syndrome：t_r ^ 本行奇偶列

自检是独立黄金：tools/ldpc_nr.py::encode（已与 ldpc5g.py 逐位交叉验证）。
"""
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
from cgra import NPES                  # noqa: E402
import rule_map as rm                        # noqa: E402
import target as hw                          # noqa: E402
import ldpc_nr as nr                         # noqa: E402

MASK_TAB_WORDS = 32


def dims(bg, zc):
    rows, cols, kb = nr.dims(bg)
    if zc == 64:
        nb = 2
    elif 2 <= zc <= 31:
        nb = 1
    else:
        raise SystemExit(f"ldpc_enc: 只支持 Zc=2..31 或 Zc=64（收到 {zc}）："
                         f"32..63 需要部分字掩码、>64 需要多字漏斗移位，暂未编译")
    if cols * nb + rows > hw.load().flat_max + 1:
        raise SystemExit(f"ldpc_enc: 码字 {cols * nb} 字 + syndrome {rows} 字超出 spad")
    return rows, cols, kb, nb


def shifts(bg, zc):
    """[[(col, sh)]]：每行的边表，sh 已按 Zc 取模（与 ldpc_nr.edges 同口径）。"""
    t = nr.table_for_zc(bg, zc)
    return [[(c, t[r][c] % zc) for c in range(len(t[0])) if t[r][c] >= 0]
            for r in range(len(t))]


def layout(bg, zc):
    """逻辑布局 -> flat spad 下标（区域名只来自 cgra/target.yaml）。"""
    T = hw.load()
    rows, cols, kb, nb = dims(bg, zc)
    cw_flat = T.regions["OUT"] * T.words
    tab = cw_flat - MASK_TAB_WORDS if nb == 2 else None
    return {
        "cw_flat": cw_flat,
        "syn_flat": cw_flat + cols * nb,
        "t_flat": T.regions["REF"] * T.words,
        "t2_flat": T.regions["REF"] * T.words + 4 * nb,
        "mask_tab": tab,
        "in_flat": tab if tab is not None else cw_flat,
        "in_words": (MASK_TAB_WORDS if tab is not None else 0) + kb * nb,
        "nb": nb, "rows": rows, "cols": cols, "kb": kb, "zc": zc, "bg": bg,
        "mask": (1 << zc) - 1 if nb == 1 else 0xFFFFFFFF,
    }


# ---------------------------------------------------------------- 拍级发射器
class Emit:
    """Microcode + 同拍 spad 读写口占位表（1R1W 物理 bank，冲突则顺延）。"""

    def __init__(self):
        T = hw.load()
        self.mc = rm.Microcode()
        self.words = T.words
        self.phys = T.phys
        self.rd = {}          # cycle -> {物理 bank: 物理 word}
        self.wr = {}

    def put(self, cyc, pe, op, a="zero", b="zero", dst=0, imm=0):
        if op in ("ld", "st"):
            bank, word = divmod(imm, self.words)
            pb, pw = self.phys(bank, word)
            tbl = self.rd if op == "ld" else self.wr
            while True:
                d = tbl.setdefault(cyc, {})
                if pb not in d or d[pb] == pw:
                    d[pb] = pw
                    break
                cyc += 1
        self.mc.put(cyc, pe, op, a=a, b=b, dst=dst, imm=imm)
        return cyc + 1

    @property
    def cycles(self):
        return self.mc.cycles

    def build(self):
        return self.mc.build()


# ---------------------------------------------------------------- 寄存器约定
# nb=1：r0=acc、r1=mask（常驻）、r2=源、r3/r4=移位临时、r5=移位结果
# nb=2：r0/r1=acc、r2/r3=源、r4=mask（每条边现取）、r5=临时、r6/r7=移位结果
def _regs(nb):
    if nb == 1:
        return {"acc": [0], "mask": 1, "src": [2], "dst": [5], "tmp": [3, 4]}
    return {"acc": [0, 1], "mask": 4, "src": [2, 3], "dst": [6, 7], "tmp": [5]}


def _rot(mc, cyc, pe, src, sh, dst, R, lay):
    """dst = ror(src, sh)；src/dst/tmp 不得互相重叠（nb=2）。"""
    zc, nb = lay["zc"], lay["nb"]
    tmp, mreg = R["tmp"], R["mask"]
    if nb == 1:
        w = sh % zc
        if w == 0:
            return mc.put(cyc, pe, "mov", a=src[0], dst=dst[0])
        cyc = mc.put(cyc, pe, "shr", a=src[0], dst=tmp[0], imm=w)
        cyc = mc.put(cyc, pe, "shl", a=src[0], dst=dst[0], imm=zc - w)
        cyc = mc.put(cyc, pe, "xor", a=tmp[0], b=dst[0], dst=tmp[0])
        return mc.put(cyc, pe, "and", a=tmp[0], b=mreg, dst=dst[0])
    if dst[0] in src or dst[1] in src:
        raise SystemExit("ldpc_enc: nb=2 的 ror 不允许原地写（先读后写会被覆盖）")
    if tmp[0] in src or mreg in src:
        raise SystemExit("ldpc_enc: nb=2 的 ror 临时/掩码寄存器不能与源重叠")
    w = sh % 64
    lo, hi = src
    dlo, dhi = dst
    if w == 0:
        cyc = mc.put(cyc, pe, "mov", a=lo, dst=dlo)
        return mc.put(cyc, pe, "mov", a=hi, dst=dhi)
    if w == 32:
        cyc = mc.put(cyc, pe, "mov", a=hi, dst=dlo)
        return mc.put(cyc, pe, "mov", a=lo, dst=dhi)
    r = w if w < 32 else w - 32
    a_lo, a_hi = (hi, lo) if w < 32 else (lo, hi)      # 左移来源
    b_lo, b_hi = (lo, hi) if w < 32 else (hi, lo)      # 右移来源
    # 算术右移的符号扩展：用 mask 表（tab[r] = (1<<(32-r))-1）清掉高 r 位
    cyc = mc.put(cyc, pe, "ld", dst=mreg, imm=lay["mask_tab"] + r)
    cyc = mc.put(cyc, pe, "shl", a=a_lo, dst=tmp[0], imm=32 - r)
    cyc = mc.put(cyc, pe, "shr", a=b_lo, dst=dlo, imm=r)
    cyc = mc.put(cyc, pe, "and", a=dlo, b=mreg, dst=dlo)
    cyc = mc.put(cyc, pe, "xor", a=tmp[0], b=dlo, dst=dlo)
    cyc = mc.put(cyc, pe, "shl", a=a_hi, dst=tmp[0], imm=32 - r)
    cyc = mc.put(cyc, pe, "shr", a=b_hi, dst=dhi, imm=r)
    cyc = mc.put(cyc, pe, "and", a=dhi, b=mreg, dst=dhi)
    return mc.put(cyc, pe, "xor", a=tmp[0], b=dhi, dst=dhi)


def _ld(mc, cyc, pe, flat, dst, nb):
    for i in range(nb):
        cyc = mc.put(cyc, pe, "ld", dst=dst[i], imm=flat + i)
    return cyc


def _st(mc, cyc, pe, flat, src, nb):
    for i in range(nb):
        cyc = mc.put(cyc, pe, "st", a=src[i], imm=flat + i)
    return cyc


def _xor(mc, cyc, pe, acc, src, nb):
    for i in range(nb):
        cyc = mc.put(cyc, pe, "xor", a=acc[i], b=src[i], dst=acc[i])
    return cyc


def _zero(mc, cyc, pe, acc):
    for i in range(len(acc)):
        cyc = mc.put(cyc, pe, "mov", a="zero", dst=acc[i])
    return cyc


def _xor_rot_into(mc, cyc, pe, acc, edges, lay, R):
    """acc ^= XOR over edges of ror(block[col], sh)。"""
    nb, cw = lay["nb"], lay["cw_flat"]
    for col, sh in edges:
        cyc = _ld(mc, cyc, pe, cw + col * nb, R["src"], nb)
        if sh % lay["zc"] == 0:
            cyc = _xor(mc, cyc, pe, acc, R["src"], nb)
        else:
            cyc = _rot(mc, cyc, pe, R["src"], sh, R["dst"], R, lay)
            cyc = _xor(mc, cyc, pe, acc, R["dst"], nb)
    return cyc


def _mask_const(mc, cyc, pe, zc, r=1):
    """r = (1<<zc)-1（zc<=31），用定值指令构造（不占 spad、不占输入带宽）。"""
    cyc = mc.put(cyc, pe, "mov", a="imm", dst=r, imm=1)
    cyc = mc.put(cyc, pe, "shl", a=r, dst=r, imm=zc)
    return mc.put(cyc, pe, "sub", a=r, b="imm", dst=r, imm=1)


def _edge_cost(sh, zc, nb):
    if sh % zc == 0:
        return 1
    return 2 if nb == 1 else 3


# ---------------------------------------------------------------- 调度
def schedule(bg, zc):
    """生成整条编码的微码（含 syndrome）。返回 (Emit, layout)。"""
    lay = layout(bg, zc)
    rows, cols, kb, nb = lay["rows"], lay["cols"], lay["kb"], lay["nb"]
    sh = shifts(bg, zc)
    zc_ = lay["zc"]
    R = _regs(nb)
    acc, tmp, dst, src = R["acc"], R["tmp"], R["dst"], R["src"]

    # ---- 依赖合法性：其余行只能依赖 p0..p3 --------------------------------
    for r in range(4, rows):
        unknown = kb + r
        for col, _s in sh[r]:
            if kb + 4 <= col < unknown:
                raise SystemExit(f"BG{bg} 行 {r} 依赖 p{col - kb}（晚于核心 4 块）；"
                                 f"当前并行调度需要串行回代")
    diag_sh = {}
    for r in range(4, rows):
        unknown = kb + r
        d = [s for c, s in sh[r] if c == unknown]
        if len(d) != 1:
            raise SystemExit(f"BG{bg} 行 {r} 缺少对角块 {unknown}")
        diag_sh[r] = d[0]

    a, b, rb = nr._core_form(bg, zc)
    a, b = a % zc_, b % zc_

    mc = Emit()

    # mask 在所有 PE 的 0..2 拍构造并常驻 r1（nb=2 用 mask 表，不需要）
    start = 0
    if nb == 1:
        for pe in range(NPES):
            _mask_const(mc, 0, pe, zc_)
        start = 3

    # ---- A. 核心 4 行的信息列累加 t_r（长行拆 2 个 PE 再合并） -------------
    end_a = 0
    for r in range(4):
        edges = sh[r]
        half = (len(edges) + 1) // 2
        for j, part in enumerate((edges[:half], edges[half:])):
            pe = 2 * r + j
            cyc = start
            cyc = _zero(mc, cyc, pe, acc)
            if part:
                cyc = _xor_rot_into(mc, cyc, pe, acc, part, lay, R)
            base = lay["t_flat"] if j == 0 else lay["t2_flat"]
            cyc = _st(mc, cyc, pe, base + r * nb, acc, nb)
            end_a = max(end_a, cyc)
    # 合并：t_r = t_r ^ t2_r
    end_a2 = end_a
    for r in range(4):
        pe = 2 * r
        cyc = end_a
        cyc = _ld(mc, cyc, pe, lay["t_flat"] + r * nb, acc, nb)
        cyc = _ld(mc, cyc, pe, lay["t2_flat"] + r * nb, dst, nb)
        cyc = _xor(mc, cyc, pe, acc, dst, nb)
        cyc = _st(mc, cyc, pe, lay["t_flat"] + r * nb, acc, nb)
        end_a2 = max(end_a2, cyc)
    end_a = end_a2

    # ---- B. 核心解（PE0） -------------------------------------------------
    cyc = end_a
    pe = 0
    cyc = _zero(mc, cyc, pe, acc)
    for r in range(4):
        cyc = _ld(mc, cyc, pe, lay["t_flat"] + r * nb, dst, nb)
        cyc = _xor(mc, cyc, pe, acc, dst, nb)
    # p0 = ror(u, -b)
    cyc = _rot(mc, cyc, pe, acc, (zc_ - b) % zc_, dst, R, lay)
    cyc = _st(mc, cyc, pe, lay["cw_flat"] + (kb + 0) * nb, dst, nb)
    # rp0a = ror(p0, a)
    cyc = _rot(mc, cyc, pe, dst, a % zc_, acc, R, lay)
    # p1 = t0 ^ rp0a
    cyc = _ld(mc, cyc, pe, lay["t_flat"], dst, nb)
    cyc = _xor(mc, cyc, pe, dst, acc, nb)
    cyc = _st(mc, cyc, pe, lay["cw_flat"] + (kb + 1) * nb, dst, nb)
    # p3 = t3 ^ rp0a
    cyc = _ld(mc, cyc, pe, lay["t_flat"] + 3 * nb, dst, nb)
    cyc = _xor(mc, cyc, pe, dst, acc, nb)
    cyc = _st(mc, cyc, pe, lay["cw_flat"] + (kb + 3) * nb, dst, nb)
    # p2 = t1 ^ p1 [^ ror(p0, b)]
    cyc = _ld(mc, cyc, pe, lay["cw_flat"] + (kb + 1) * nb, dst, nb)
    cyc = _ld(mc, cyc, pe, lay["t_flat"] + 1 * nb, acc, nb)
    cyc = _xor(mc, cyc, pe, dst, acc, nb)
    if rb == 1:
        cyc = _ld(mc, cyc, pe, lay["cw_flat"] + (kb + 0) * nb, src, nb)
        cyc = _rot(mc, cyc, pe, src, b % zc_, acc, R, lay)
        cyc = _xor(mc, cyc, pe, dst, acc, nb)
    cyc = _st(mc, cyc, pe, lay["cw_flat"] + (kb + 2) * nb, dst, nb)
    end_b = cyc

    # ---- C. 其余行：贪心负载均衡到 16 个 PE ------------------------------
    def row_cost(r):
        return 8 + sum(_edge_cost(s, zc_, nb) for _c, s in sh[r])

    load = [0] * NPES
    assign = {}
    for r in sorted(range(4, rows), key=lambda x: -row_cost(x)):
        pe = min(range(NPES), key=lambda p: load[p])
        assign.setdefault(pe, []).append(r)
        load[pe] += row_cost(r)
    for pe in assign:
        assign[pe].sort()

    end_c = end_b
    for pe in range(NPES):
        if pe not in assign:
            continue
        cyc = end_b
        for r in assign[pe]:
            unknown = kb + r
            cyc = _zero(mc, cyc, pe, acc)
            cyc = _xor_rot_into(mc, cyc, pe, acc, sh[r], lay, R)
            # p_r = ror(acc, -s)
            cyc = _rot(mc, cyc, pe, acc, (zc_ - diag_sh[r]) % zc_, dst, R, lay)
            cyc = _st(mc, cyc, pe, lay["cw_flat"] + unknown * nb, dst, nb)
            # syndrome 行 = acc ^ ror(从 spad 读回的 p_r, s)（覆盖写回通路）
            cyc = _ld(mc, cyc, pe, lay["cw_flat"] + unknown * nb, src, nb)
            cyc = _rot(mc, cyc, pe, src, diag_sh[r] % zc_, dst, R, lay)
            cyc = _xor(mc, cyc, pe, acc, dst, nb)
            cyc = _st(mc, cyc, pe, lay["syn_flat"] + r, acc, nb)
        end_c = max(end_c, cyc)

    # ---- D. 核心 4 行的 syndrome（PE0..3）：t_r ^ 本行奇偶列 ---------------
    end_d = end_c
    for r in range(4):
        pe = r
        cyc = end_c
        cyc = _ld(mc, cyc, pe, lay["t_flat"] + r * nb, acc, nb)
        cyc = _xor_rot_into(mc, cyc, pe, acc,
                            [(c, s) for c, s in sh[r] if c >= kb], lay, R)
        if nb == 1:
            cyc = _st(mc, cyc, pe, lay["syn_flat"] + r, acc, 1)
        else:
            cyc = mc.put(cyc, pe, "xor", a=acc[0], b=acc[1], dst=acc[0])
            cyc = _st(mc, cyc, pe, lay["syn_flat"] + r, acc, 1)
        end_d = max(end_d, cyc)

    return mc, lay


# ---------------------------------------------------------------- 黄金自检
def pack_info(bg, zc, info_bits):
    """信息位（kb_used*Zc 个 0/1）-> 输入字（block-major、位 i = 字的第 i 位）。"""
    _rows, cols, _kb, nb = dims(bg, zc)
    words = [0] * (cols * nb)
    for i, bit in enumerate(info_bits):
        col, off = divmod(i, zc)
        words[col * nb + off // 32] |= (bit & 1) << (off % 32)
    return words


def mask_table():
    tab = [0] * MASK_TAB_WORDS
    for r in range(1, 32):
        tab[r] = (1 << (32 - r)) - 1
    return tab


def unpack_cw(bg, zc, spad, lay):
    bits = []
    for col in range(lay["cols"]):
        for i in range(zc):
            w = spad.get(lay["cw_flat"] + col * lay["nb"] + i // 32, 0)
            bits.append((w >> (i % 32)) & 1)
    return bits


def check(mc, bg, zc, seeds=(1, 2, 3), kbu_list=None):
    """随机 + 全 0/全 1 信息位 -> ISA 仿真 -> 与 ldpc_nr.encode 逐位对账。"""
    lay = layout(bg, zc)
    rows, cols, kb, nb = lay["rows"], lay["cols"], lay["kb"], lay["nb"]
    kbu_list = kbu_list or [kb, min(kb, 6)]
    errs, nvals = [], 0
    cases = []
    for kbu in kbu_list:
        for seed in seeds:
            rnd = random.Random(seed * 131 + kbu)
            cases.append((f"seed {seed} kbu {kbu}",
                          [rnd.getrandbits(1) for _ in range(kbu * zc)]))
        cases.append((f"zero kbu {kbu}", [0] * (kbu * zc)))
        cases.append((f"ones kbu {kbu}", [1] * (kbu * zc)))
    for label, info in cases:
        kbu = len(info) // zc
        spad = {}
        if nb == 2:
            for i, w in enumerate(mask_table()):
                spad[lay["mask_tab"] + i] = w
        for i, w in enumerate(pack_info(bg, zc, info)):
            spad[lay["cw_flat"] + i] = w
        rm.simulate(mc.mc, spad)
        want = nr.encode(bg, info, kbu, zc)
        got = unpack_cw(bg, zc, spad, lay)
        nvals += len(want)
        bad = [i for i in range(len(want)) if got[i] != want[i]]
        if bad:
            errs.append(f"{label}: {len(bad)} 位不同（首个 {bad[0]}）")
        syn = [spad.get(lay["syn_flat"] + r, 0) for r in range(rows)]
        nvals += rows
        nz = [r for r, v in enumerate(syn) if v]
        if nz:
            errs.append(f"{label}: syndrome 行 {nz[:4]} 非零")
    return errs, nvals


# ---------------------------------------------------------------- 头文件
def _fmt_words(words):
    # 指令 > 32 位（LD/ST 的 op 在 bit33:30），必须 64 位字面量 + unsigned long long：
    # 用 unsigned int 会静默截断高 4 位（实测 -Woverflow：0x203410014 -> 0x03410014）。
    out = []
    for i, w in enumerate(words):
        out.append(f"0x{w:08x}ull,")
        if (i + 1) % 8 == 0:
            out.append("\n")
    return "".join(out)


def sym(name):
    import re
    return re.sub(r"[^A-Za-z0-9]+", "_", name).upper()


def write_header(path, name, mc, lay):
    S = sym(name)
    rows, cols, kb, nb = lay["rows"], lay["cols"], lay["kb"], lay["nb"]
    tab_words = MASK_TAB_WORDS if nb == 2 else 0
    with open(path, "w", newline="\n") as f:
        f.write("/* 由 cgra/tools/gen_kernel_prog.py 生成（kind: ldpc_enc，"
                "调度器 cgra/tools/ldpc_enc_sched.py），勿手改。\n"
                f" * kind: ldpc_enc —— BG{lay['bg']} / Zc={lay['zc']} 整条编码"
                f"（{rows} 行 × {cols} 块，1 块 = {nb} 字），{mc.cycles} 拍 × {NPES} PE。\n"
                f" * 输入布局（DMA 一次搬入，{lay['in_words']} 字，落 flat {lay['in_flat']}）："
                f"{tab_words} 字 mask 表 + 信息块 {kb}×{nb} 字。\n"
                f" * 输出布局（DMA 一次搬出，{cols * nb + rows} 字，自 flat {lay['cw_flat']}）：\n"
                f" *   码字 {cols}×{nb} 字 + syndrome {rows} 字（必须全 0）。\n"
                f" * 自检：tools/ldpc_nr.encode 逐位 + syndrome 全 0（Python ISA 仿真）。 */\n")
        f.write(f"#ifndef {S}_PROG_H\n#define {S}_PROG_H\n\n")
        f.write(f"#define {S}_PROG_CYCLES {mc.cycles}\n")
        f.write(f"#define {S}_PROG_PES    {NPES}\n")
        f.write(f"#define {S}_BG  {lay['bg']}\n")
        f.write(f"#define {S}_ZC  {lay['zc']}\n")
        f.write(f"#define {S}_ROWS {rows}\n")
        f.write(f"#define {S}_COLS {cols}\n")
        f.write(f"#define {S}_KB   {kb}\n")
        f.write(f"#define {S}_NB   {nb}\n")
        f.write(f"#define {S}_IN_FLAT   {lay['in_flat']}u\n")
        f.write(f"#define {S}_IN_WORDS  {lay['in_words']}u\n")
        f.write(f"#define {S}_MASK_TAB_WORDS {tab_words}u\n")
        f.write(f"#define {S}_MASK_TAB_FLAT  {lay['in_flat']}u\n")
        f.write(f"#define {S}_CW_FLAT   {lay['cw_flat']}u\n")
        f.write(f"#define {S}_CW_WORDS  {cols * nb}u\n")
        f.write(f"#define {S}_SYN_FLAT  {lay['syn_flat']}u\n")
        f.write(f"#define {S}_SYN_WORDS {rows}u\n")
        f.write(f"#define {S}_OUT_WORDS {cols * nb + rows}u\n")
        f.write(f"#define {S}_MASK      0x{lay['mask']:08x}u\n\n")
        f.write(f"static const unsigned long long {S.lower()}_prog[{mc.cycles * NPES}]\n"
                f"    __attribute__((aligned(8))) = {{\n")
        f.write(_fmt_words(mc.build()))
        f.write("\n};\n\n#endif\n")
    return path


# ---------------------------------------------------------------- CLI
def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--bg", type=int, default=2)
    ap.add_argument("--zc", type=int, default=20)
    ap.add_argument("--out", help="输出头文件路径")
    a = ap.parse_args()
    mc, lay = schedule(a.bg, a.zc)
    errs, nvals = check(mc, a.bg, a.zc)
    print(f"ldpc_enc BG{a.bg}/Zc={a.zc}: {mc.cycles} 拍 × {NPES} PE，"
          f"码字 {lay['cols'] * lay['nb']} 字 + syndrome {lay['rows']} 字，"
          f"输入 {lay['in_words']} 字")
    print(f"  自检：{nvals} 个值，差异 {len(errs)} 个")
    for e in errs[:6]:
        print("    " + e)
    if a.out and not errs:
        write_header(a.out, f"ldpc_enc_bg{a.bg}_zc{a.zc}", mc, lay)
        print(f"  wrote {a.out}")
    return 0 if not errs else 1


if __name__ == "__main__":
    sys.exit(main())
