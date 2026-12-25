"""M2 验证：在生成出来的 DFG 上直接求值（不依赖任何硬件）。

语义与 rtl/cgra/cgra_pe.sv 对齐：32 位寄存器（写回按 32 位回绕），乘法操作数
先做有符号 16 位截断（sx16），乘法结果、加减、移位都按 32 位回绕。定点的小数位
由编译器在 DFG 里显式用 shl/shr 表达，这里只做整数运算。
"""
from __future__ import annotations

M32 = (1 << 32) - 1


def _s32(x: int) -> int:
    x &= M32
    return x - (1 << 32) if x & 0x80000000 else x


def _sx16(x: int) -> int:
    x &= 0xFFFF
    return x - (1 << 16) if x & 0x8000 else x


def _topo(nodes):
    ids = {n["id"] for n in nodes}
    indeg = {n["id"]: sum(1 for s in n["inputs"] if s in ids) for n in nodes}
    succ = {n["id"]: [] for n in nodes}
    for n in nodes:
        for s in n["inputs"]:
            if s in ids:
                succ[s].append(n["id"])
    ready = [nid for nid, d in indeg.items() if d == 0]
    order = []
    while ready:
        nid = ready.pop(0)
        order.append(nid)
        for s in succ[nid]:
            indeg[s] -= 1
            if indeg[s] == 0:
                ready.append(s)
    if len(order) != len(nodes):
        raise ValueError("DFG 有环，无法求值")
    return order


def execute(nodes, spad, trace=None, trip_count=1):
    """在 spad 字典上执行整张图；原地写回，返回同一个 spad。

    `trip_count > 1` 表示单轮硬件循环图：整图迭代该次数，被 `loop_idx` 标记的
    ld/st 以第 0 轮地址 `(imm & ~0x4000)` 加上当前迭代号取 spad 槽。
    trace 若给出，会填入每个节点的整数值（M6 的 profile 定标要用）。
    """
    by_id = {n["id"]: n for n in nodes}
    order = _topo(nodes)
    for it in range(max(int(trip_count), 1)):
        vals = {}
        for nid in order:
            n = by_id[nid]
            op = n["op"]
            imm = n.get("imm")
            ins = [(_s32(imm or 0) if s == "imm" else vals[s])
                   for s in n["inputs"]]
            if n.get("loop_idx") and op in ("ld", "st"):
                imm = (imm & ~0x4000) + it
            if op == "ld":
                _a = (ins[0] if n.get("indirect") else imm)
                v = _s32(spad.get(int(_a) & 0xFFFF, 0))
            elif op == "st":
                if n.get("indirect"):
                    spad[int(ins[1]) & 0xFFFF] = _s32(ins[0])
                else:
                    spad[imm] = _s32(ins[0])
                v = 0
            elif op == "add":
                v = _s32(ins[0] + ins[1])
            elif op == "sub":
                v = _s32(ins[0] - ins[1])
            elif op == "mul":
                v = _s32(_sx16(ins[0]) * _sx16(ins[1]))
            elif op == "shr":
                v = _s32(_s32(ins[0]) >> imm)
            elif op == "shl":
                v = _s32(ins[0] << imm)
            elif op == "and":
                v = _s32(ins[0] & ins[1])
            elif op == "xor":
                v = _s32(ins[0] ^ ins[1])
            elif op == "max":
                v = _s32(ins[0]) if _s32(ins[0]) > _s32(ins[1]) else _s32(ins[1])
            elif op == "min":
                v = _s32(ins[0]) if _s32(ins[0]) < _s32(ins[1]) else _s32(ins[1])
            elif op == "mov":
                v = _s32(ins[0])
            elif op == "abs":
                v = abs(_s32(ins[0]))
            elif op == "shlv":
                v = _s32(ins[0] << (ins[1] & 31))
            elif op == "shrv":
                v = _s32(_s32(ins[0]) >> (ins[1] & 31))
            elif op == "clz":
                u = ins[0] & 0xFFFFFFFF
                v = 32 - u.bit_length()
            elif op == "popc":
                v = bin(ins[0] & 0xFFFFFFFF).count("1")
            elif op == "or":
                v = _s32(ins[0] | ins[1])
            elif op == "bswap":
                u = ins[0] & 0xFFFFFFFF
                v = int.from_bytes(u.to_bytes(4, "little"), "big")
            else:
                raise ValueError("解释器不支持算子 %s" % op)
            vals[nid] = v
            if trace is not None:
                trace[nid] = v
    return spad
