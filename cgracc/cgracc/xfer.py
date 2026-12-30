"""搬运代价模型 + AGU burst 规划器（P4.73 / 编译器优先 C1）。

把「一个批次内 (ram_word, tile, word) 的 8B 复合元素访问表」枚举成现有 RTL 支持的
三种搬运模式之一，并用 DDR-M 实测标定的代价模型选最优：

- ``single``：旧 G_GATH/G_SCAT 单拍路径（每个元素 re/im 各一笔 8B 事务）；
- ``tburst``（CTRL[13]|CTRL[20]）：tile-major，每 tile 一笔 INCR burst，
  lane = tile（lane 表 off = 该 tile 在 RAM 的块基址，word = beat）；
- ``spair``（CTRL[13]|CTRL[19]）：lane-major 同 tile 双 bank 定字，
  每 word 一笔 INCR burst（lane 表 off = 该 word 的 RAM 基址，dst_off = word，tile = beat）。

代价参数标定（DDR4-3200 快速模型 M 档，RTL 实测）：
- 单拍 8B 事务 ≈ 42.5–43.7 拍（LTE/WiFi 全链均 42.5；P4.70b stage3 旧路径
  268,518 / 6,144 笔 = 43.7）；
- 8-beat（64B）burst ≈ 43.0 拍（P4.70b stage3：16,517 / 384 笔 = 43.01）。
  模型 ``burst_base=19.0``、``burst_beat=3.0`` → 8 beat = 43.0。

注意：这是编译器侧的规划原型（C1），不改变任何生成物；接入 hostgen 在 C2。

S1 追加：`BulkPlan` / `plan_bulk()` —— **连续字块**搬运（DDR↔SPAD staging）的块级代价，
按同一份 `XferCost` 在 `burst`（8B INCR 突发，每笔 ≤ `max_burst_beats` 拍）与 `single`
（每 8B 一拍事务）之间选更便宜的。`cgracc.memplan` 用它做全程序 tiling 后的逐块搬运估算。
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Dict, List, Optional, Sequence, Tuple

# AGU CTRL 扩展位（与 GPCP_RTL/rtl/cgra/cgra_top_tiled.sv 一致）
CTRL_BURST = 1 << 13
CTRL_SPAIR = 1 << 19
CTRL_TBURST = 1 << 20

# 实测标定：见 docs/reports/P4.71-AGU-OCCUPANCY-BREAKDOWN.md、P4.70b
SINGLE_CYC = 43.7
BURST_BASE_CYC = 19.0
BURST_BEAT_CYC = 3.0


@dataclass(frozen=True)
class XferCost:
    """DDR-M 标定下的搬运代价模型（拍）。"""

    single_cyc: float = SINGLE_CYC
    burst_base_cyc: float = BURST_BASE_CYC
    burst_beat_cyc: float = BURST_BEAT_CYC

    def single(self, n_txn: int) -> float:
        return float(n_txn) * self.single_cyc

    def burst(self, n_burst: int, beats: int) -> float:
        if n_burst <= 0 or beats <= 0:
            return 0.0
        return float(n_burst) * (self.burst_base_cyc + self.burst_beat_cyc * float(beats))


DEFAULT_COST = XferCost()


@dataclass(frozen=True)
class PairAccess:
    """一个 8B 复合元素（re word + im word）的搬运访问。

    - ``ram_word``：RAM 中 re 的 32-bit 字地址（必须偶 = 8B 对齐；im 在 +1）；
    - ``tile``：目标/源 SPAD tile（0..15）；
    - ``word``：SPAD bank0 的字地址（0..63）；im 在 bank1 同 word（fft8_b1 布局）。
    """

    ram_word: int
    tile: int
    word: int


@dataclass
class XferPlan:
    """一个批次、一个方向（gather 或 scatter）的搬运方案。"""

    mode: str                  # single / tburst / spair
    direction: str             # gather / scatter
    n_burst: int               # burst 笔数（single 模式为 0）
    beats: int                 # 每笔 burst 的 8B beat 数
    n_single: int              # single 模式下的事务笔数（= 2 * 元素数）
    lanes: int                 # 参与的 lane 数
    tiles: int                 # 参与的 tile 数
    tstep: int                 # TSTEP 参数（tburst = beats；spair = 0）
    ctrl: int                  # run_lb_mode 的 ctrl_extra（含 CTRL[13] 等）
    lane_off: List[int]        # lane 表低 32 位：RAM 字偏移（相对 SRC）
    lane_dst: List[int]        # lane 表 dst_off：SPAD 字（spair = word；tburst 忽略）
    pred_cycles: float         # 代价模型预测（该批次该方向）

    def as_dict(self) -> dict:
        return {
            "mode": self.mode,
            "direction": self.direction,
            "n_burst": self.n_burst,
            "beats": self.beats,
            "n_single": self.n_single,
            "lanes": self.lanes,
            "tiles": self.tiles,
            "tstep": self.tstep,
            "ctrl": self.ctrl,
            "lane_off": list(self.lane_off),
            "lane_dst": list(self.lane_dst),
            "pred_cycles": self.pred_cycles,
        }

    def describe(self) -> str:
        if self.mode == "single":
            return (f"{self.direction}: single  {self.n_single} 笔 × {SINGLE_CYC} = "
                    f"{self.pred_cycles:,.0f} 拍")
        return (f"{self.direction}: {self.mode:6s} {self.lanes} lanes × {self.beats} beats "
                f"(ctrl=0x{self.ctrl:X}, {self.n_burst} 笔) = {self.pred_cycles:,.0f} 拍")


def _single_plan(pairs: Sequence[PairAccess], direction: str,
                 cost: XferCost) -> XferPlan:
    n = len(pairs)
    return XferPlan(
        mode="single", direction=direction,
        n_burst=0, beats=0, n_single=2 * n,
        lanes=2 * n, tiles=1, tstep=0, ctrl=0,
        lane_off=[0] * (2 * n), lane_dst=[0] * (2 * n),
        pred_cycles=cost.single(2 * n),
    )


def _try_tburst(pairs: Sequence[PairAccess], direction: str,
                cost: XferCost, max_bank_word: int = 64) -> Optional[XferPlan]:
    """tile-major：每 tile 的 word 必须 0..J-1 连续、ram_word = base + 2*word。"""
    by_tile: Dict[int, List[PairAccess]] = {}
    for p in pairs:
        if p.ram_word < 0 or p.ram_word % 2 != 0 or not (0 <= p.word < max_bank_word):
            return None
        by_tile.setdefault(p.tile, []).append(p)
    tiles = sorted(by_tile)
    if tiles != list(range(len(tiles))):
        return None
    j = None
    lane_off: List[int] = []
    lane_dst: List[int] = []
    for t in tiles:
        items = sorted(by_tile[t], key=lambda x: x.word)
        words = [x.word for x in items]
        if j is None:
            j = len(items)
            if j == 0:
                return None
        if len(items) != j or words != list(range(j)):
            return None
        base = items[0].ram_word
        for k, x in enumerate(items):
            if x.ram_word != base + 2 * k:
                return None
        lane_off.append(base)
        lane_dst.append(0)
    n_burst = len(tiles)
    beats = int(j)
    return XferPlan(
        mode="tburst", direction=direction,
        n_burst=n_burst, beats=beats, n_single=0,
        lanes=n_burst, tiles=beats, tstep=beats,
        ctrl=CTRL_BURST | CTRL_TBURST,
        lane_off=lane_off, lane_dst=lane_dst,
        pred_cycles=cost.burst(n_burst, beats),
    )


def _try_spair(pairs: Sequence[PairAccess], direction: str,
               cost: XferCost, max_bank_word: int = 64) -> Optional[XferPlan]:
    """lane-major：每 word 跨 tile 连续（ram_word = base + 2*tile），lane = word。"""
    by_word: Dict[int, List[PairAccess]] = {}
    for p in pairs:
        if p.ram_word < 0 or p.ram_word % 2 != 0 or not (0 <= p.word < max_bank_word):
            return None
        by_word.setdefault(p.word, []).append(p)
    words = sorted(by_word)
    tile_count = None
    lane_off: List[int] = []
    lane_dst: List[int] = []
    for w in words:
        items = sorted(by_word[w], key=lambda x: x.tile)
        tlist = [x.tile for x in items]
        if tile_count is None:
            tile_count = len(items)
            if tile_count == 0:
                return None
        if len(items) != tile_count or tlist != list(range(tile_count)):
            return None
        base = items[0].ram_word
        for k, x in enumerate(items):
            if x.ram_word != base + 2 * k:
                return None
        lane_off.append(base)
        lane_dst.append(int(w))
    n_burst = len(words)
    beats = int(tile_count)
    return XferPlan(
        mode="spair", direction=direction,
        n_burst=n_burst, beats=beats, n_single=0,
        lanes=n_burst, tiles=beats,
        tstep=0, ctrl=CTRL_BURST | CTRL_SPAIR,
        lane_off=lane_off, lane_dst=lane_dst,
        pred_cycles=cost.burst(n_burst, beats),
    )


def plan_pairs(pairs: Sequence[PairAccess], direction: str = "gather",
               cost: XferCost = DEFAULT_COST) -> XferPlan:
    """枚举 single / tburst / spair，取代价最小者；都不合法时回退 single。"""
    if not pairs:
        raise ValueError("empty access set")
    cands: List[XferPlan] = [_single_plan(pairs, direction, cost)]
    for fn in (_try_tburst, _try_spair):
        p = fn(pairs, direction, cost)
        if p is not None:
            cands.append(p)
    return min(cands, key=lambda p: (p.pred_cycles, 0 if p.mode != "single" else 1))


# ---------------------------------------------------------------------------
# S1：连续字块搬运（DDR↔SPAD staging）的块级规划
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class BulkPlan:
    """一块连续字的搬运方案（`plan_bulk` 的产物）。

    - ``words`` 是 32-bit 字数；``beats`` 是 8B 拍数（`beat_bits//32` 字/拍，向上取整）；
    - ``mode``：``burst``（8B INCR 突发，每笔最多 ``burst_beats`` 拍）或 ``single``
      （每 8B 一拍事务）或 ``none``（0 字）；
    - ``pred_cycles`` 与 ``single_cycles`` 都用同一份 `XferCost` 计算，差值即 ``saved_cycles``。
    """

    direction: str             # gather(load) / scatter(store)
    words: int
    beat_bits: int
    beats: int
    mode: str                  # burst / single / none
    burst_beats: int           # 每笔 burst 的最大 beats（实际使用值）
    n_burst: int               # burst 笔数（含最后一笔不足的）
    n_single: int              # single 事务数（mode=single 时为 beats）
    pred_cycles: float
    single_cycles: float

    @property
    def saved_cycles(self) -> float:
        return self.single_cycles - self.pred_cycles

    def to_dict(self) -> dict:
        return {
            "direction": self.direction, "words": self.words,
            "beat_bits": self.beat_bits, "beats": self.beats, "mode": self.mode,
            "burst_beats": self.burst_beats, "n_burst": self.n_burst,
            "n_single": self.n_single, "pred_cycles": self.pred_cycles,
            "single_cycles": self.single_cycles,
        }


def plan_bulk(words: int, direction: str = "gather", *,
              beat_bits: int = 64, max_burst_beats: int = 32,
              cost: XferCost = DEFAULT_COST) -> BulkPlan:
    """按 `XferCost` 在 burst / single 间选更便宜的连续字块搬运方案。

    代价：
      burst  = Σ_i (burst_base + burst_beat × beats_i)，按 ``max_burst_beats`` 切笔
      single = beats × single_cyc
    约束：``beat_bits`` 必须是 32 的倍数（每拍整数个 32-bit 字）；字数向上取整到整拍。
    """
    if direction not in ("gather", "scatter"):
        raise ValueError(f"direction 必须是 gather/scatter，当前 {direction!r}")
    if beat_bits < 32 or beat_bits % 32:
        raise ValueError(f"beat_bits={beat_bits} 必须是 32 的正倍数")
    if max_burst_beats < 1:
        raise ValueError(f"max_burst_beats={max_burst_beats} 必须 ≥1")
    if words < 0:
        raise ValueError(f"words={words} 不能为负")
    words_per_beat = beat_bits // 32
    beats = (words + words_per_beat - 1) // words_per_beat if words else 0
    single_cyc = cost.single(beats)
    if beats == 0:
        return BulkPlan(direction, words, beat_bits, 0, "none", max_burst_beats,
                        0, 0, 0.0, 0.0)
    b = min(int(max_burst_beats), beats)
    full, rem = divmod(beats, b)
    burst_cyc = full * (cost.burst_base_cyc + cost.burst_beat_cyc * b)
    if rem:
        burst_cyc += cost.burst_base_cyc + cost.burst_beat_cyc * rem
    if burst_cyc <= single_cyc:
        return BulkPlan(direction, words, beat_bits, beats, "burst", b,
                        full + (1 if rem else 0), 0, burst_cyc, single_cyc)
    return BulkPlan(direction, words, beat_bits, beats, "single", b,
                    0, beats, single_cyc, single_cyc)


# ---------------------------------------------------------------------------
# 两个已实测的 FFT256 模式（用于验证规划器与代价模型）
# ---------------------------------------------------------------------------

FFT256_STAGE3_BATCHES = 12   # 6 符号 × 2 批
FFT256_STAGE2_GROUPS = 24    # 6 符号 × 4 组（每组 8 tile）


def fft256_stage3_pairs() -> List[PairAccess]:
    """stage3 一个批次的 128 个复合元素（16 tile × 8 word）。

    s_work 布局（旧 stage3 gather 读法）：tile t 的复数 j 在 word 16*t + 2*j
    （im 在 +1）→ ``ram_word = 16*t + 2*j``；SPAD dst word = j。
    """
    return [PairAccess(ram_word=16 * t + 2 * j, tile=t, word=j)
            for t in range(16) for j in range(8)]


def fft256_stage2_pairs() -> List[PairAccess]:
    """stage2 一个组（8 tile）的 64 个复合元素（8 tile × 8 word）。

    s_work 布局（stage2 scatter 写法）：复数 j、tile t 在 word 16*j + 2*t
    （im 在 +1）→ ``ram_word = 16*j + 2*t``；SPAD dst word = j。
    """
    return [PairAccess(ram_word=16 * j + 2 * t, tile=t, word=j)
            for j in range(8) for t in range(8)]


def estimate_fft256_stage3(cost: XferCost = DEFAULT_COST) -> Dict[str, float]:
    """批次 × 12、双方向（gather+scatter）展开的预测。"""
    p = plan_pairs(fft256_stage3_pairs(), "gather", cost)
    mult = FFT256_STAGE3_BATCHES * 2
    return {
        "mode": p.mode,
        "new_cycles": p.pred_cycles * mult,
        "old_cycles": _single_plan(fft256_stage3_pairs(), "gather", cost).pred_cycles * mult,
        "n_burst_total": p.n_burst * mult,
    }


def estimate_fft256_stage2(cost: XferCost = DEFAULT_COST) -> Dict[str, float]:
    """组 × 24、双方向展开的预测（不含 W 常驻 gather 与 kernel 拍数）。"""
    p = plan_pairs(fft256_stage2_pairs(), "gather", cost)
    mult = FFT256_STAGE2_GROUPS * 2
    return {
        "mode": p.mode,
        "new_cycles": p.pred_cycles * mult,
        "old_cycles": _single_plan(fft256_stage2_pairs(), "gather", cost).pred_cycles * mult,
        "n_burst_total": p.n_burst * mult,
    }


def _main(argv: Sequence[str]) -> int:
    for name, pairs, batches in (
        ("FFT256 stage3 (16 tile × 8 word, 12 批)", fft256_stage3_pairs(), 12),
        ("FFT256 stage2 (8 tile × 8 word, 24 组)", fft256_stage2_pairs(), 24),
    ):
        plan = plan_pairs(pairs, "gather")
        old = _single_plan(pairs, "gather", DEFAULT_COST)
        print(f"== {name} ==")
        print(f"  pairs/batch = {len(pairs)}")
        print(f"  baseline    : {old.describe()}  (每批)")
        print(f"  planned     : {plan.describe()}  (每批, ctrl=0x{plan.ctrl:X})")
        if plan.mode != "single":
            print(f"  lane_off    : {plan.lane_off[:16]}")
            print(f"  lane_dst    : {plan.lane_dst[:16]}")
        print(f"  est 整段(×{batches}批×2方向): "
              f"{old.pred_cycles * batches * 2:,.0f} → {plan.pred_cycles * batches * 2:,.0f} 拍"
              f"（−{100.0 * (1.0 - plan.pred_cycles / old.pred_cycles):.1f}%）")
    return 0


if __name__ == "__main__":  # pragma: no cover
    import sys

    raise SystemExit(_main(sys.argv[1:]))
