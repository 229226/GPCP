"""IMEM 模拟器：按拍执行发射出来的 40-bit 指令流（存 64-bit 槽低 40 位）。

语义对齐 rtl/cgra/cgra_pe.sv：写寄存器的指令同时写 link，邻居的 n/e/s/w
读的是对方上一拍的 link；ld 组合读 spad，st 下一拍可见。
用于验证"编译出来的微码"与"DFG 解释器"数值一致。

imm[13]=1（IND）：LD 的 spad 读地址取操作数 A 的低 11 位、ST 的写地址取
操作数 B 的低 11 位（C-ISA-IND@1），此时忽略 imm[10:0]（IND 优先于 loop-idx）。
"""
from __future__ import annotations

OP_NOP, OP_MOV, OP_ADD, OP_SUB, OP_MUL, OP_MAC, OP_LACC = 0, 1, 2, 3, 4, 5, 6
OP_SHR, OP_SHL, OP_AND, OP_XOR, OP_MAX, OP_MIN, OP_MACL = 7, 8, 9, 10, 11, 12, 13
OP_LD, OP_ST = 14, 15
# ISA v2（5-bit op 扩展半区；bit46 = op[4]）
OP_ABS, OP_SHLV, OP_SHRV, OP_CLZ, OP_POPC, OP_BSWAP, OP_OR = 16, 17, 18, 19, 20, 21, 22

M32 = (1 << 32) - 1
IND_IMM_FLAG = 0x2000          # imm[13]：间接寻址


def _s32(x: int) -> int:
    x &= M32
    return x - (1 << 32) if x & 0x80000000 else x


def _sx16(x: int) -> int:
    """与 cgra_pe.sv 的 sx16 一致：乘法操作数只取低 16 位有符号。"""
    x &= 0xFFFF
    return x - (1 << 16) if x & 0x8000 else x


def _decode(w: int) -> tuple[int, int, int, int, int]:
    """C-ISA40@1 + ISA v2：op=[46]|[33:30]（5-bit）其余字段不变。"""
    op = ((w >> 30) & 0xF) | (((w >> 46) & 1) << 4)
    return op, (w >> 25) & 0x1F, (w >> 20) & 0x1F, (w >> 16) & 0xF, w & 0xFFFF


def run_prog(grid: list[list[int]], spad: dict[int, int], sonam: int = 0,
             regs_n: int = 16, cols: int = 4) -> dict[int, int]:
    units = len(grid[0]) if grid else 0
    regs = [[0] * regs_n for _ in range(units)]
    link = [0] * units
    acc = [0] * units

    for row in grid:
        nregs = [r[:] for r in regs]
        nlink = link[:]
        for u in range(units):
            w = row[u]
            if w == 0:
                continue
            op, sa, sb, dst, imm = _decode(w)

            def src(sel: int) -> int:
                if sel < 16:                   # 0..15 = r0..r15
                    return regs[u][sel]
                if sel == 16:                  # SRC_N
                    return link[u - cols] if u >= cols else 0
                if sel == 17:                  # SRC_E
                    return link[u + 1] if u % cols < cols - 1 else 0
                if sel == 18:                  # SRC_S
                    return link[u + cols] if u + cols < units else 0
                if sel == 19:                  # SRC_W
                    return link[u - 1] if u % cols > 0 else 0
                if sel == 20:                  # SRC_ZERO
                    return 0
                if sel == 21:                  # SRC_IMM：imm 按 16 位有符号扩展
                    return _sx16(imm)
                if sel == 22:                  # SRC_ACC
                    return acc[u]
                return link[u]                 # 23 = SRC_LINK

            a = src(sa)
            b = src(sb)
            v = None
            if op == OP_MOV:
                v = a
            elif op == OP_ADD:
                v = a + b
            elif op == OP_SUB:
                v = a - b
            elif op == OP_MUL:
                v = _sx16(a) * _sx16(b)
            elif op == OP_SHR:
                v = _s32(a) >> (imm & 0x1F)     # $signed >>> ：算术右移
            elif op == OP_SHL:
                v = a << (imm & 0x1F)
            elif op == OP_AND:
                v = a & b
            elif op == OP_XOR:
                v = a ^ b
            elif op == OP_MAX:
                v = a if _s32(a) > _s32(b) else b
            elif op == OP_MIN:
                v = a if _s32(a) < _s32(b) else b
            elif op == OP_MAC:
                acc[u] = _s32(acc[u] + _sx16(a) * _sx16(b))
            elif op == OP_MACL:
                acc[u] = _s32(acc[u] + _sx16(a) * _sx16(b))
                nlink[u] = acc[u]
            elif op == OP_LACC:
                acc[u] = _s32(a)
                nlink[u] = acc[u]
            elif op == OP_LD:
                ea = (a & 0x7FF) if imm & IND_IMM_FLAG else imm
                v = spad.get(ea, 0)
            elif op == OP_ST:
                ea = (b & 0x7FF) if imm & IND_IMM_FLAG else imm
                spad[ea] = a
            elif op == OP_ABS:
                v = abs(_s32(a))
            elif op == OP_SHLV:
                v = a << (b & 0x1F)
            elif op == OP_SHRV:
                v = _s32(a) >> (b & 0x1F)
            elif op == OP_CLZ:
                u = a & 0xFFFFFFFF
                v = 32 - u.bit_length()
            elif op == OP_POPC:
                v = bin(a & 0xFFFFFFFF).count("1")
            elif op == OP_OR:
                v = a | b
            elif op == OP_BSWAP:
                u = a & 0xFFFFFFFF
                v = int.from_bytes(u.to_bytes(4, "little"), "big")
            if v is not None:
                v = _s32(v)
                nregs[u][dst] = v
                nlink[u] = v
        regs, link = nregs, nlink
    return spad
