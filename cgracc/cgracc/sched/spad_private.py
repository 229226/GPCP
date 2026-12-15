"""私有 SPAD（per-tile scratchpad）的布局重排与 DMA 计划。

背景
----

`gpcp_4x4` 的 SPAD 是 64 bank × 32 字的**全局**空间：一条 `LD imm` 在 16 个 PE
里指向同一个物理位置，靠 bank 广播共享数据。

`gpcp_4x4_tiled` 的 SPAD 是 16 个 tile 各自私有的 2 bank × 64 字（每 tile 128 字，
合计仍是 2048 字）。一个 PE 只能访问自己 tile 的那 128 字，`LD/ST` 的 imm 落在
别的 tile 上就是非法访问。

地址公式
--------

编译器统一用 `addr = base + stride * instance`（instance = PE 号）。要让第 i 个
实例落在第 i 个 tile，取 `stride = words_per_tile`（这里 128）且 `base < 128`：

    addr = offset + 128 * i   ->  tile = i, tile 内偏移 = offset

所以适配的核心是把每个数组的 `(base, stride)` 改写成 `(offset, 128)`，其中
`offset` 是该数组在**每个 tile 内**的排布偏移。

- `stride == 0`（广播系数，所有 PE 读同一个字）：私有后必须**复制**到每个 tile，
  即 offset 相同、16 份副本；访问语义不变。
- `stride > 0`：每个 tile 持有该数组的 `stride` 个字，源地址 `base + stride*i`
  到 `base + stride*i + stride - 1` 是连续的，正好一次 DMA 搬运。
"""

from __future__ import annotations

from dataclasses import dataclass

from ..ir.model import ModelError, Space


@dataclass(frozen=True)
class TileArray:
    """一个数组在私有 SPAD 中的落位。"""

    name: str
    offset: int          # tile 内字偏移
    words: int           # 每个 tile 占几个字（广播数组为 1）
    replicate: bool      # True：源只有 1 个字，要复制到所有 tile
    src_base: int
    src_stride: int


@dataclass(frozen=True)
class DmaOp:
    """一次 copy engine 搬运。"""

    name: str
    tile: int
    src_word: int        # SoC RAM 里的 32-bit 字下标
    dst_word: int        # 私有 SPAD 的平坦字下标（tile*128 + offset）
    words: int


def pack_private(
    addrs: dict[str, tuple[int, int]], space: Space
) -> tuple[dict[str, tuple[int, int]], list[TileArray]]:
    """把全局 `(base, stride)` 布局压进每 tile 的私有空间。

    返回 `(new_addrs, arrays)`：`new_addrs` 可直接替代原来的 `addrs` 交给
    emitter（stride 统一为 ``space.words_per_tile``）。
    """
    if not space.private:
        raise ValueError("pack_private 只适用于 private 空间")
    wpt = space.words_per_tile
    cursor = 0
    out: dict[str, tuple[int, int]] = {}
    arrays: list[TileArray] = []
    for name in sorted(addrs):
        base, stride = addrs[name]
        stride = int(stride)
        if stride < 0:
            raise ValueError(f"{name}: stride 不能为负（{stride}）")
        words = max(1, stride)
        if cursor + words > wpt:
            raise ModelError(
                f"私有 SPAD 放不下：{name} 需要 {words} 字/ tile，"
                f"已用到 {cursor}/{wpt}")
        out[name] = (cursor, wpt)
        arrays.append(TileArray(name, cursor, words, stride == 0, int(base), stride))
        cursor += words
    return out, arrays


def dma_plan(arrays: list[TileArray], space: Space) -> list[DmaOp]:
    """生成把 SoC RAM 里的全局布局搬进私有 SPAD 的 copy 列表。

    每 tile 一段连续区间，正好对应 RTL 的 (ram_addr, spad_word, words)。
    """
    wpt = space.words_per_tile
    ops: list[DmaOp] = []
    for a in arrays:
        if a.replicate:
            for tile in range(space.tiles):
                ops.append(DmaOp(a.name, tile, a.src_base, tile * wpt + a.offset, 1))
        else:
            for tile in range(space.tiles):
                ops.append(DmaOp(
                    a.name, tile,
                    a.src_base + a.src_stride * tile,
                    tile * wpt + a.offset,
                    a.words,
                ))
    return ops


def check_layout(
    addrs: dict[str, tuple[int, int]], space: Space
) -> list[str]:
    """校验每个实例的地址确实落在自己 tile 内。返回违规描述列表。"""
    if not space.private:
        return []
    bad: list[str] = []
    for name, (base, stride) in sorted(addrs.items()):
        for instance in range(space.tiles):
            addr = int(base) + int(stride) * instance
            if addr >= space.banks * space.words_per_bank:
                bad.append(f"{name}[{instance}] = {addr} 超出 SPAD 容量")
                continue
            if space.tile_of(addr) != instance:
                bad.append(
                    f"{name}[{instance}] = {addr} 落在 tile {space.tile_of(addr)}，"
                    f"但只有 PE{instance} 能访问自己的 tile")
    return bad
