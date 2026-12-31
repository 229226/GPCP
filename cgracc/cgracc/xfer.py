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
from typing import Dict, List, Mapping, Optional, Sequence, Tuple

# AGU CTRL 扩展位（与 GPCP_RTL/rtl/cgra/cgra_top_tiled.sv 一致）
CTRL_BURST = 1 << 13
CTRL_SPAIR = 1 << 19
CTRL_TBURST = 1 << 20

# 实测标定：见 docs/history/reports/P4.71-AGU-OCCUPANCY-BREAKDOWN.md、P4.70b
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
               cost: XferCost = DEFAULT_COST,
               modes: Optional[Sequence[str]] = None) -> XferPlan:
    """枚举 single / tburst / spair，取代价最小者；都不合法时回退 single。

    ``modes``（S5 DSE 用）：只允许给定模式集合（如 ``("single",)`` 模拟手写
    单拍基线）；缺省 ``None`` = 枚举全部合法模式。给定集合内无合法方案时
    抛 ``ValueError``（由 DSE 记为不可行配置）。
    """
    if not pairs:
        raise ValueError("empty access set")
    allowed = None if modes is None else {str(m) for m in modes}
    cands: List[XferPlan] = []
    if allowed is None or "single" in allowed:
        cands.append(_single_plan(pairs, direction, cost))
    for name, fn in (("tburst", _try_tburst), ("spair", _try_spair)):
        if allowed is not None and name not in allowed:
            continue
        p = fn(pairs, direction, cost)
        if p is not None:
            cands.append(p)
    if not cands:
        raise ValueError(f"无合法搬运模式（modes={sorted(allowed or ())}）")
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


# ---------------------------------------------------------------------------
# S1.3：FFT256 stage1 / W 常驻的访问描述 + AGU run 级代价模型（实测标定）
# ---------------------------------------------------------------------------

def fft256_stage1_data_pairs() -> List[PairAccess]:
    """FFT256 stage1 数据 gather（spair）：lane j（word j）读 TD_s1 block j
    （16 tile × 8B = 32 words），beat t 写 tile t 的 bank0/bank1 word j
    （fft4x2_b1 布局：re @ 0..7、im @ 64..71）。"""
    return [PairAccess(ram_word=32 * j + 2 * t, tile=t, word=j)
            for j in range(8) for t in range(16)]


def fft256_stage1_w_pairs() -> List[PairAccess]:
    """FFT256 stage1 W gather（spair）：lane j（word j）读 tw2 stage1 block j
    （每批 16 tile × 8B = 32 words，批间 +32），beat t 写 tile t 的
    bank0/bank1 word j（cmul16x8_b1：wr @ 0..7、wi @ 64..71）。"""
    return [PairAccess(ram_word=64 * j + 2 * t, tile=t, word=j)
            for j in range(8) for t in range(16)]


def fft256_stage1_scatter_lanes() -> List[Tuple[int, int]]:
    """FFT256 stage1 scatter（16 lane 单拍，TILES=16/TSTEP=4）：返回 (src_off, dst_off)。

    源：s_work 输出平面 —— l<4: A re（128*l）；4..7: B re（+2）；8..11: A im（+1）；
    12..15: B im（+3）。目的：tile l 的 fft4x2_b1/cmul16x8_b1 输出端 ——
    re → spad 8..15、im → 72..79（即 `cgracc.layout` C3 映射 `0-7:+8, 8-15:+64`）。
    """
    out: List[Tuple[int, int]] = []
    for l in range(16):
        if l < 4:
            off = 128 * l
        elif l < 8:
            off = 128 * (l - 4) + 2
        elif l < 12:
            off = 128 * (l - 8) + 1
        else:
            off = 128 * (l - 12) + 3
        out.append((off, 8 + l if l < 8 else 72 + (l - 8)))
    return out


def fft256_stage2_w_lanes() -> List[Tuple[int, int]]:
    """FFT256 stage2 W 常驻 gather（16 lane 单拍，TILES=8/TSTEP=2）：返回 (src_off, dst_off)。

    wr lane m 读 tw 行 m（off=16m）写 spad word 16+m；wi lane m 读 off=128+16m 写 24+m
    （fft8_tw_b1 常驻 W 区 16..31）。"""
    out: List[Tuple[int, int]] = []
    for m in range(8):
        out.append((16 * m, 16 + m))
    for m in range(8):
        out.append((128 + 16 * m, 24 + m))
    return out


@dataclass(frozen=True)
class AguRunCost:
    """一次 AGU run 的实测标定代价（P4.74 + 2026-12-30 两次 stageprof dump，WiFi 11be）。

    `XferCost` 是「一笔事务 / 一笔 burst」的 DMA 视角预算；AGU run 的墙钟由两部分组成：

    - **AGU 忙**（`wall=False`）：
      - 单拍事务（single / `run_lb_ready`）：每笔 8B ~ ``single_cyc`` 拍
        （W 常驻 128 笔实测 5,554~5,874；stage1 scatter 256 笔实测 10,886 → 42.5~43.4）；
      - burst/spair 流水：``burst_issue_cyc × n_burst + burst_beat_cyc × beats``
        （多 dump 样本 → 最小二乘 9.6/burst + 1.4/beat：stage2 spair 8×8 预测 166.4
        （实测均值 166.3）；stage1 spair 8×16 预测 256（实测 234~281）；stage3 tburst
        16×8 预测 332.8（实测 330~366））；
    - **每次 run 的软件/MMIO/轮询墙钟开销** ``run_overhead_cyc``：
      (墙钟 − AGU 忙) 残差均摊：stage2 6,906/49 = 141、6,820/49 = 139；stage3 152/134 → 取 140。
    """
    single_cyc: float = 43.0
    burst_issue_cyc: float = 9.6
    burst_beat_cyc: float = 1.4
    run_overhead_cyc: float = 140.0

    def single_run(self, n_txn: int, *, wall: bool = True) -> float:
        c = float(n_txn) * self.single_cyc
        return c + (self.run_overhead_cyc if wall else 0.0)

    def burst_run(self, n_burst: int, beats: int, *, wall: bool = True) -> float:
        """``beats`` 为每笔 burst 的 beat 数（总 beat = n_burst × beats）。"""
        c = (float(n_burst) * self.burst_issue_cyc
             + float(n_burst * beats) * self.burst_beat_cyc)
        return c + (self.run_overhead_cyc if wall else 0.0)


DEFAULT_RUN_COST = AguRunCost()

FFT256_STAGE2_W_TXN = 128      # stage2 W 常驻 gather：16 lane × 8 beat 单拍事务数
FFT256_STAGE1_SCATTER_TXN = 256  # stage1 scatter：16 lane × 16 tile 单拍事务数
FFT256_STAGE2_GROUPS_PER_SYM = 4
FFT256_STAGE3_BATCHES_PER_SYM = 2


def run_wall_cycles(plan: XferPlan, cost: AguRunCost = DEFAULT_RUN_COST) -> float:
    """一次 AGU run（一个 XferPlan = 一个批次一个方向）的墙钟预测。"""
    if plan.mode == "single":
        return cost.single_run(plan.n_single)
    if plan.mode in ("tburst", "spair"):
        return cost.burst_run(plan.n_burst, plan.beats)
    raise ValueError(f"{plan.mode} 模式无法预测 run 墙钟")


def fft256_stage1_transfer(nsym: int = 6, cost: AguRunCost = DEFAULT_RUN_COST,
                           item_cost: XferCost = DEFAULT_COST,
                           modes: Optional[Sequence[str]] = None) -> Dict[str, float]:
    """FFT256 stage1 三搬预算（nsym×2 批）：data spair + W spair + scatter 单拍。

    ``modes``（S5 DSE）：传给 data/W 两次 pair 规划的允许模式（None=自动择优）；
    scatter 为布局派生单拍，不受该开关影响。
    """
    d = plan_pairs(fft256_stage1_data_pairs(), "gather", item_cost, modes=modes)
    w = plan_pairs(fft256_stage1_w_pairs(), "gather", item_cost, modes=modes)
    runs = max(int(nsym), 0) * 2
    data_run = run_wall_cycles(d, cost)
    w_run = run_wall_cycles(w, cost)
    sc_run = cost.single_run(FFT256_STAGE1_SCATTER_TXN)
    return {"mode": f"{d.mode}+{w.mode}+single", "runs": float(runs),
            "data_run": data_run, "w_run": w_run, "scatter_run": sc_run,
            "per_batch": data_run + w_run + sc_run,
            "total": (data_run + w_run + sc_run) * runs}


def fft256_stage2_transfer(nsym: int = 6, cost: AguRunCost = DEFAULT_RUN_COST,
                           item_cost: XferCost = DEFAULT_COST,
                           modes: Optional[Sequence[str]] = None,
                           w_resident: bool = True) -> Dict[str, float]:
    """FFT256 stage2 搬运预算：W 常驻单拍 gather（1 次）+ 数据 spair（nsym×4 组×2 方向）。

    ``modes``（S5 DSE）：传给数据 pair 规划的允许模式（None=自动择优）；
    ``w_resident=False`` 时 W 不常驻，按每次 run 重装（``runs`` 次 W gather）
    作为 DSE 的对照配置。
    """
    plan = plan_pairs(fft256_stage2_pairs(), "gather", item_cost, modes=modes)
    runs = max(int(nsym), 0) * FFT256_STAGE2_GROUPS_PER_SYM * 2
    if runs:
        w = cost.single_run(FFT256_STAGE2_W_TXN) * (1 if w_resident else runs)
    else:
        w = 0.0   # 无迭代不常驻 W
    run = run_wall_cycles(plan, cost)
    return {"mode": plan.mode, "w_resident": w, "w_mode":
            ("resident" if w_resident else "per_run"), "runs": float(runs),
            "per_run": run, "data": run * runs, "total": w + run * runs}


def fft256_stage3_transfer(nsym: int = 6, cost: AguRunCost = DEFAULT_RUN_COST,
                           item_cost: XferCost = DEFAULT_COST,
                           modes: Optional[Sequence[str]] = None) -> Dict[str, float]:
    """FFT256 stage3 tburst 搬运预算（nsym×2 批 ×2 方向；每 run 16 burst × 8 beat）。

    ``modes``（S5 DSE）：传给 pair 规划的允许模式（None=自动择优）。
    """
    plan = plan_pairs(fft256_stage3_pairs(), "gather", item_cost, modes=modes)
    run = run_wall_cycles(plan, cost)
    runs = max(int(nsym), 0) * FFT256_STAGE3_BATCHES_PER_SYM * 2
    return {"mode": plan.mode, "runs": float(runs), "per_run": run,
            "total": run * runs}


# ---------------------------------------------------------------------------
# S1.4：内核启停 / 常量上传 / 驱动框架项（整段级模型闭合）
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class KernelLaunchCost:
    """tiled 内核的启停/常量/框架代价（S1.4 标定：FFT256 干净 stageprof dump + HAL stats）。

    搬运模型（`AguRunCost`）只覆盖 AGU run；一个 stage 剩下的时间由四部分组成：

    - ``call_overhead_cyc``：一次 ``cgracc_target_run_row`` 除微码拍数外的 HAL + 调用开销。
      HAL stats 交叉验算：``cyc_run`` 19,765 − 60 次微码 12,768 = 6,997 / 60 = 116.6 → 117；
    - ``install_cyc``：内核**首装**（``_spad()`` 的 owner 检查/常量区/IMEM 装载；每内核每次
      stage 一次）。HAL stats ``cyc_imem`` 4,554 / 4 个内核 ≈ 1,139，与三 stage 墙钟闭合取 1,225；
    - ``const_word_cyc``：常量区广播上传**每字**（MMIO SEL + 写 + fence；stage1 每批 owner
      失效重传 2×6 字，HAL stats ``cyc_up`` 9,444 / 158 字 ≈ 60 含调用固定，按 per-word 取 42
      并与 stage2/3 单次上传闭合）；
    - ``loop_overhead_cyc``：每个 (AGU run / 内核 / 写回) 轮次的驱动框架（tiles/tstep 配置写、
      同步、循环与插桩）——stage2 残差 2,142/24 = 89、stage3 1,181/12 = 98 → 92。
    """
    call_overhead_cyc: float = 117.0
    install_cyc: float = 1225.0
    const_word_cyc: float = 42.0
    loop_overhead_cyc: float = 92.0


DEFAULT_KERNEL_COST = KernelLaunchCost()

#: FFT256 链的固定项（干净 stageprof dump 实测：init 120 / flush(rt_dcache_flush) 95 拍）
FFT256_CHAIN_INIT_CYC = 120.0
FFT256_CHAIN_FLUSH_CYC = 95.0
#: FFT256 微码拍数（生成器 `_spad()` 的 run_row 周期参数）
FFT256_MICRO_FFT4X2 = 113
FFT256_MICRO_CMUL16X8 = 129
FFT256_MICRO_FFT8_TW = 334
FFT256_MICRO_FFT8 = 154
#: 各 kernel 常量区字数（hostgen 生成物：fft4x2/cmul 6、fft8_tw 8、fft8 6）
FFT256_CONST_FFT4X2 = 6
FFT256_CONST_CMUL16X8 = 6
FFT256_CONST_FFT8_TW = 8
FFT256_CONST_FFT8 = 6


def kernel_stage_cycles(micro_total: float, n_calls: int, iterations: int, *,
                        installs: int = 0, const_words: int = 0,
                        cost: KernelLaunchCost = DEFAULT_KERNEL_COST) -> Dict[str, float]:
    """一个 stage 的**内核侧**墙钟预测（微码 + 调用开销 + 首装 + 常量上传 + 框架）。

    ``micro_total`` 是该 stage 所有内核调用的微码拍数之和；``installs`` 是内核首装次数
    （每个内核每 stage 一次）；``const_words`` 是常量广播上传的总字数；``iterations`` 是
    驱动主循环轮次（框架开销按轮次计）。
    """
    call = float(n_calls) * cost.call_overhead_cyc
    install = float(installs) * cost.install_cyc
    up = float(const_words) * cost.const_word_cyc
    loop = float(iterations) * cost.loop_overhead_cyc
    kernel = float(micro_total) + call + install + up
    return {"micro": float(micro_total), "call_overhead": call, "install": install,
            "const": up, "kernel": kernel, "framework": loop,
            "total": kernel + loop}


def _fft256_stage_model(nsym: int, stage: int, *,
                        agu: AguRunCost = DEFAULT_RUN_COST,
                        kcost: KernelLaunchCost = DEFAULT_KERNEL_COST,
                        item_cost: XferCost = DEFAULT_COST,
                        modes: Optional[Sequence[str]] = None,
                        w_resident: bool = True) -> Dict[str, float]:
    n = max(int(nsym), 0)
    if stage == 1:
        iters = n * 2
        tr = fft256_stage1_transfer(n, agu, item_cost, modes=modes)
        micro = iters * (FFT256_MICRO_FFT4X2 + FFT256_MICRO_CMUL16X8)
        k = kernel_stage_cycles(
            micro, n_calls=2 * iters, iterations=iters,
            installs=2 if iters else 0,
            const_words=iters * (FFT256_CONST_FFT4X2 + FFT256_CONST_CMUL16X8), cost=kcost)
        k["mode"] = tr["mode"]
        k["runs"] = tr["runs"]
    elif stage == 2:
        iters = n * FFT256_STAGE2_GROUPS_PER_SYM
        tr = fft256_stage2_transfer(n, agu, item_cost, modes=modes,
                                    w_resident=w_resident)
        micro = iters * FFT256_MICRO_FFT8_TW
        k = kernel_stage_cycles(
            micro, n_calls=iters, iterations=iters,
            installs=1 if iters else 0, const_words=FFT256_CONST_FFT8_TW if iters else 0,
            cost=kcost)
        k["mode"] = tr["mode"]
        k["runs"] = tr["runs"]
    elif stage == 3:
        iters = n * FFT256_STAGE3_BATCHES_PER_SYM
        tr = fft256_stage3_transfer(n, agu, item_cost, modes=modes)
        micro = iters * FFT256_MICRO_FFT8
        k = kernel_stage_cycles(
            micro, n_calls=iters, iterations=iters,
            installs=1 if iters else 0, const_words=FFT256_CONST_FFT8 if iters else 0,
            cost=kcost)
        k["mode"] = tr["mode"]
        k["runs"] = tr["runs"]
    else:
        raise ValueError(f"unknown FFT256 stage {stage}")
    tr_total = tr["total"]
    k["iterations"] = float(iters)
    k["transfer"] = float(tr_total)
    k["total"] = float(tr_total) + k["total"]
    return k


def fft256_stage_model(stage: int, nsym: int = 6, *,
                       agu: AguRunCost = DEFAULT_RUN_COST,
                       kcost: KernelLaunchCost = DEFAULT_KERNEL_COST,
                       item_cost: XferCost = DEFAULT_COST,
                       modes: Optional[Sequence[str]] = None,
                       w_resident: bool = True) -> Dict[str, float]:
    """FFT256 单个 stage（1/2/3）的整段预测：搬运 + 内核 + 框架（键见返回字典）。"""
    return _fft256_stage_model(nsym, stage, agu=agu, kcost=kcost, item_cost=item_cost,
                               modes=modes, w_resident=w_resident)


def fft256_chain_model(nsym: int = 6, *,
                       agu: AguRunCost = DEFAULT_RUN_COST,
                       kcost: KernelLaunchCost = DEFAULT_KERNEL_COST,
                       item_cost: XferCost = DEFAULT_COST,
                       init_cyc: float = FFT256_CHAIN_INIT_CYC,
                       flush_cyc: float = FFT256_CHAIN_FLUSH_CYC,
                       modes: Optional[Mapping[int, Optional[Sequence[str]]]] = None,
                       w_resident: bool = True) -> Dict[str, object]:
    """FFT256 链（init + stage1 + stage2 + stage3 + flush）整段预测。

    返回 ``{"init", "stage1", "stage2", "stage3", "flush", "total", "transfer",
    "kernel", "framework"}``；stage 子字典见 `fft256_stage_model`。
    ``modes``（S5 DSE）：``{stage: 允许模式集合}``（缺省 stage = 自动择优）；
    ``w_resident=False`` 时 stage2 W 按 run 重装（对照配置）。
    """
    md = dict(modes or {})
    st = {i: _fft256_stage_model(nsym, i, agu=agu, kcost=kcost, item_cost=item_cost,
                                 modes=md.get(i) or md.get(str(i)),
                                 w_resident=w_resident)
          for i in (1, 2, 3)}
    total = float(init_cyc) + float(flush_cyc) + sum(s["total"] for s in st.values())
    return {
        "init": float(init_cyc),
        "stage1": st[1], "stage2": st[2], "stage3": st[3],
        "flush": float(flush_cyc),
        "transfer": sum(s["transfer"] for s in st.values()),
        "kernel": sum(s["kernel"] for s in st.values()),
        "framework": sum(s["framework"] for s in st.values()),
        "total": total,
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
