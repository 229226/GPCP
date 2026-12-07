"""spad 物理 bank 模型与逐拍 × 全轮冲突检测。

复刻 rtl/cgra/cgra_array.sv 的物理映射（spad_swz / spad_hash）：

    逻辑地址 addr = {page, lb[4:0], lw[4:0]}（11 位）
    物理 bank     = page*32 + (lw ^ M(lb))     —— M 为 5x5 GF(2) 双射
    物理字        = lb

每个物理 bank 是 1R1W：每拍 ≤1 个 distinct 读字 + ≤1 个 distinct 写字，
同字的多读/多写共享端口（广播）。

硬件循环里 loop_idx 对 imm[14] 标记的 LD/ST 做 addr' = (addr + r) & 0x7FF
平移（见 cgra_pe.sv），所以「无 bank 冲突」必须对每个 r ∈ [0, trip) 都成立，
只保证 r=0 那拍是不够的。
"""
from __future__ import annotations

# cgra_array.sv 的 spad_hash 五行：bit0→14, bit1→25, bit2→1, bit3→20, bit4→11
HASH_ROWS = (14, 25, 1, 20, 11)
ADDR_MASK = 0x7FF


def spad_hash(lb: int) -> int:
    """5 位逻辑 bank → 物理 bank 旋转量（与 cgra_array.sv spad_hash 逐位一致）。"""
    h = 0
    for i, row in enumerate(HASH_ROWS):
        if (lb >> i) & 1:
            h ^= row
    return h & 0x1F


def phys_bank(addr: int) -> int:
    """逻辑地址 → 物理 bank（0..63）。"""
    page = (addr >> 10) & 1
    lb = (addr >> 5) & 0x1F
    lw = addr & 0x1F
    return page * 32 + ((lw ^ spad_hash(lb)) & 0x1F)


def phys_word(addr: int) -> int:
    """逻辑地址 → 物理 bank 内的字索引（转置布局下即逻辑 bank）。"""
    return (addr >> 5) & 0x1F


def _slot_kind(slot, model) -> str | None:
    """按算子描述判定该 slot 是 spad 读('rd')、写('wr') 还是无关。"""
    try:
        op = model.compute.op(slot.op)
    except Exception:
        return None
    if "mem" in op.writes:
        return "wr"
    if "mem" in op.reads:
        return "rd"
    return None


def cycle_conflicts(schedule, model, trip: int) -> list[dict]:
    """逐 (cycle, r, kind) 检测同一物理 bank 上的多字冲突。

    对每个 cycle 收集 LD/ST 的逻辑地址；对每个循环轮次 r ∈ [0, trip)，
    以 (addr + r) & 0x7FF 求物理 bank/字，若同一 bank 出现 >1 个不同物理字，
    记一条冲突。

    返回 list[dict]，每项：``{cycle, r, kind: 'rd'|'wr', bank, words}``，
    ``words`` 为该 bank 上出现过的物理字（升序）。空列表表示无冲突。
    """
    trip = max(int(trip), 1)
    by_cycle: dict[int, dict[str, list[int]]] = {}
    for slot in schedule.slots:
        if slot.addr is None:
            continue
        kind = _slot_kind(slot, model)
        if kind is None:
            continue
        by_cycle.setdefault(slot.cycle, {"rd": [], "wr": []})[kind].append(slot.addr)

    conflicts: list[dict] = []
    for cycle in sorted(by_cycle):
        groups = by_cycle[cycle]
        for kind in ("rd", "wr"):
            addrs = groups[kind]
            if not addrs:
                continue
            for r in range(trip):
                words_by_bank: dict[int, set[int]] = {}
                for addr in addrs:
                    eff = (addr + r) & ADDR_MASK
                    words_by_bank.setdefault(phys_bank(eff), set()).add(phys_word(eff))
                for bank in sorted(words_by_bank):
                    words = words_by_bank[bank]
                    if len(words) > 1:
                        conflicts.append({
                            "cycle": cycle, "r": r, "kind": kind,
                            "bank": bank, "words": sorted(words),
                        })
    return conflicts