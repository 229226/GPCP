"""Viterbi step 级搬运规划与生成（编译器优先 C5，CB-06 非 pair 分支）。

把 `wl_tiled_viterbi.c` 里手写的 `vit_setup` lane 表 / 每 step 的 shape/CTRL
常量，改为由访问描述自动规划并生成：

- **gather（pm，tburst）**：RAM 布局与原驱动完全一致（pm state 平坦 0..63、
  llr 128+8t、flags 384+8t、判决槽 512+64n+4t）；tile t 读 block (t mod 8) 的
  4 对 8B → bank0/bank1 word 0..3；16 lanes × 4 beats，由 `xfer.plan_pairs`
  规划并断言选到 tburst。**块宽必须 = 8 字**：npm scatter 按 state 索引
  （pm[4m..4m+3]，tile=SPAD tile=迭代维三者耦合）写回，只有 8 字块布局
  能让「gather 读块」与「npm 写 state」是同一种布局。
- **gather（llr，single）**：2 lanes × 16 tiles 单拍（l0→bank0 word 4、
  l1→bank1 word 4；tburst 无 word 起始偏移不能落 word 4，属 H-06 范畴）。
- **scatter（npm，single）**：4 lanes × 16 tiles 单拍（SPAD bank0 word 6..9
  独立槽，与 pm/llr/flags 零 WAR）；H-06 后可升级 tburst。
- **scatter（dec，single）**：每拍判决字 1 lane × 16 tiles（SPAD bank1 word 5，
  lane_off 每拍 patch 到判决槽基址）。
- **flags**：每帧一次 1 lane × 16 tiles 单拍 gather（bank0 word 5，时间不变）。

kernel 侧布局变体 `wl_tslice_viterbi_acs_b1` 由 `cgracc.layout` 逐点映射生成
（data[2k]→bank0 k、data[2k+1]→bank1 k、l0/l1→bank0/bank1 4、flags→5、
npm→6..9、dec→bank1 5）。

生成物：`wlbench_cgra/core/wl_viterbi_xfer_gen.inc`（勿手改）。

用法::

    python3 -m cgracc.viterbi_xfer --out wlbench_cgra/core/wl_viterbi_xfer_gen.inc
    python3 -m cgracc.viterbi_xfer --check
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
from typing import List, Sequence, Tuple

from .xfer import (
    AguRunCost,
    PairAccess,
    XferPlan,
    plan_pairs,
)

NSTATES = 64
NTILES = 16
BLK_WORDS = 8           # 每 block 字数 = 8（必须：npm state 平坦写回 ↔ 块读一致）
N_BLOCKS = 8            # tiles 8..15 与 0..7 共读同块（原 pm2 镜像不再需要）
GATHER_BEATS = 4        # gather pm 对数（bank0/bank1 word 0..3）
NPM_BEATS = 2           # npm 两对（若升级 tburst）
FLAGS_WORD = 5          # bank0 word 5（flags 常驻 / kernel 读）
DEC_WORD = 69           # bank1 word 5（kernel 写 dec / scatter 读）
NPM_WORD0 = 6           # bank0 word 6..9（npm 4 字，独立槽零 WAR）
CTRL_TBURST = 0x102000  # CTRL[13]|CTRL[20]
LLR_SPAIR_WORD = 4      # bank0/bank1 word 4（l0/l1）
LLR_SPAIR_CTRL = 0x82000  # CTRL[13]|CTRL[19]（spair：1 lane × 16 beats）
MAX_STEPS = 48

# RAM 区基址（word）：pm 平坦 [0,64)、llr 128+8t、flags 384+8t、判决槽 512+64n
# （与原驱动完全一致——npm 写回 state 索引决定了 pm 必须平坦）
LLR_BASE = 128
FLAGS_BASE = 384
DEC_BASE = 512


@dataclass(frozen=True)
class GatherPlan:
    """pm+llr tburst gather：lane t 读 block (t mod 8) 的 5 对 8B。"""

    plan: XferPlan
    lane_off: Tuple[int, ...]     # 16 项（tile 序）

    @property
    def pred_cycles(self) -> float:
        return self.plan.pred_cycles


@dataclass(frozen=True)
class SingleGroup:
    """单拍搬运组（lanes × tiles 笔）。"""

    name: str
    lanes: int
    tiles: int
    tstep: int                    # RAM 步进（tile 维）
    src_off: Tuple[int, ...]      # 每 lane RAM 字偏移（相对 SRC）
    dst_off: Tuple[int, ...]      # 每 lane SPAD 字（bank0 0..63 / bank1 64..）

    @property
    def n_txn(self) -> int:
        return self.lanes * self.tiles

    def pred_cycles(self, cost: AguRunCost) -> float:
        return cost.single_run(self.n_txn)


DEFAULT_AGU = AguRunCost()


def block_word(state: int) -> int:
    """state（0..63）→ RAM 字（平坦：state 即字索引；tile t 读块 (t mod 8)）。"""
    return state


def gather_pairs() -> List[PairAccess]:
    """gather 的 8B 对访问表：(ram_word, tile=t, word=j)。

    tile t 读 block (t mod 8) 的 pm 对 j=0..3（states 8(t mod 8)+2j, +2j+1）。
    """
    out: List[PairAccess] = []
    for t in range(NTILES):
        b = t % N_BLOCKS
        for j in range(GATHER_BEATS):
            out.append(PairAccess(ram_word=BLK_WORDS * b + 2 * j, tile=t, word=j))
    return out


def llr_group() -> SingleGroup:
    """llr gather：2 lanes × 16 tiles 单拍（tile t 读 128+8t / 129+8t）。"""
    return SingleGroup(
        name="llr", lanes=2, tiles=NTILES, tstep=8,
        src_off=(LLR_BASE, LLR_BASE + 1),
        dst_off=(4, 68))   # bank0 word 4 (l0) / bank1 word 4 (l1)


def plan_gather(cost: AguRunCost = DEFAULT_AGU) -> GatherPlan:
    """用通用规划器规划 gather，断言选到 tburst（16 lanes × 5 beats）。"""
    plan = plan_pairs(gather_pairs(), "gather")
    if plan.mode != "tburst" or plan.lanes != NTILES or plan.beats != GATHER_BEATS:
        raise AssertionError(
            f"gather: planner chose {plan.mode} {plan.lanes}x{plan.beats}, "
            f"want tburst {NTILES}x{GATHER_BEATS}")
    return GatherPlan(plan=plan, lane_off=tuple(plan.lane_off))


def npm_group() -> SingleGroup:
    """npm scatter：tile m 写 RAM pm[4m..4m+3]（state 连续，跨块）。"""
    return SingleGroup(
        name="npm", lanes=4, tiles=NTILES, tstep=4,
        src_off=(0, 1, 2, 3),
        dst_off=tuple(NPM_WORD0 + k for k in range(4)))


def dec_group() -> SingleGroup:
    """dec scatter：每拍 1 lane × 16 tiles，lane_off 每拍 patch 判决槽基址。"""
    return SingleGroup(
        name="dec", lanes=1, tiles=NTILES, tstep=4,
        src_off=(0,),
        dst_off=(DEC_WORD,))


def flags_group() -> SingleGroup:
    """flags gather：每帧一次，tile t 读 flags[t]（RAM 384+8t）→ bank0 word 5。"""
    return SingleGroup(
        name="flags", lanes=1, tiles=NTILES, tstep=8,
        src_off=(0,),
        dst_off=(FLAGS_WORD,))


def step_cycles(cost: AguRunCost = DEFAULT_AGU) -> dict:
    """每拍 AGU 墙钟估算（旧单拍 vs 生成规划，含 run 启动开销）。"""
    g = plan_gather()
    llr, npm, dec = llr_group(), npm_group(), dec_group()
    gather_wall = cost.burst_run(NTILES, GATHER_BEATS)
    llr_sp = cost.burst_run(1, NTILES)   # H-06：llr spair 1 lane × 16 beats
    new = (gather_wall + llr_sp + npm.pred_cycles(cost)
           + dec.pred_cycles(cost))
    # 旧：gather 10 lanes×16 + scatter 9 lanes×16（npm4+mirror4+dec1）单拍 + 2 run
    old = cost.single_run(10 * NTILES) + cost.single_run(9 * NTILES)
    return {"old": old, "new": new, "gather_burst": gather_wall,
            "llr_single": llr.pred_cycles(cost), "llr_spair": llr_sp,
            "npm_single": npm.pred_cycles(cost), "dec_single": dec.pred_cycles(cost),
            "saved_per_step": old - new}


_HEAD = """/* 生成物：cgracc.viterbi_xfer 从块布局 spec 自动生成，勿手改。
 * 重生成：
 *   python3 -m cgracc.viterbi_xfer --out wlbench_cgra/core/wl_viterbi_xfer_gen.inc
 *
 * RAM 布局（s_vwork，word；与原驱动完全一致）：
 *   [0..64)             pm state 平坦（tile t 读 8(t mod 8)..+7，无镜像半区）
 *   [128+8t)            本拍 llr 对（l0/l1 相邻；CPU 每拍写 16 个 uint64）
 *   [384+8t)            flags[t]（每帧 gather 一次，时间不变）
 *   [512+64n+4t)        step n / tile t 判决字（traceback 布局不变）
 * SPAD（kernel = wl_tslice_viterbi_acs_b1）：
 *   pm 对 → bank0/bank1 word 0..3；l0/l1 → bank0/bank1 word 4；
 *   flags → bank0 word 5；npm → bank0 word 6..9；dec → bank1 word 5。
 */

#ifndef WL_VITERBI_XFER_GEN_INC
#define WL_VITERBI_XFER_GEN_INC

#include <stdint.h>

#define VITX_BLK_WORDS   8u
#define VITX_N_BLOCKS    8u
#define VITX_GATHER_BEATS 4u
#define VITX_CTRL_TBURST 0x{ctrl:05x}u
#define VITX_FLAGS_WORD  {flags}u
#define VITX_DEC_WORD    {dec}u
#define VITX_NPM_WORD0   {npm0}u
"""


def _emit_entries(entries: Sequence[int], per_line: int = 4) -> str:
    lines = []
    for i in range(0, len(entries), per_line):
        chunk = ", ".join(f"0x{e:016x}ULL" for e in entries[i:i + per_line])
        lines.append("    " + chunk + ("," if i + per_line < len(entries) else ""))
    return "\n".join(lines)


def generate_text() -> str:
    g = plan_gather()
    llr, npm, dec, flags = llr_group(), npm_group(), dec_group(), flags_group()
    st = step_cycles()
    parts: List[str] = [_HEAD.format(ctrl=CTRL_TBURST, flags=FLAGS_WORD,
                                     dec=DEC_WORD, npm0=NPM_WORD0).rstrip("\n")]
    parts.append(f"\n/* 每 step 预测（xfer 代价模型）：old={st['old']:.0f} "
                 f"new={st['new']:.0f} 拍（gather tburst {st['gather_burst']:.0f} + "
                 f"llr {st['llr_single']:.0f} + npm {st['npm_single']:.0f} + "
                 f"dec {st['dec_single']:.0f}） */")
    parts.append("\n/* gather lane 表：lane t 读 block (t mod 8)，5 beats（tstep 承载）；\n"
                 " * tburst 下 dst_off 忽略（word=beat、tile=lane），置 0。 */")
    parts.append(f"static const uint64_t vitx_gather_tab[{NTILES}] = {{")
    parts.append(_emit_entries(list(g.lane_off)))
    parts.append("};")
    parts.append("\n/* npm scatter lane 表：4 lanes × 16 tiles 单拍，"
                 "dst = bank0 word 6..9（独立槽，零 WAR）。 */")
    parts.append(f"static const uint64_t vitx_npm_tab[{npm.lanes}] = {{")
    parts.append(_emit_entries([(d << 48) | s
                                for d, s in zip(npm.dst_off, npm.src_off)]))
    parts.append("};")
    parts.append("\n/* llr gather 旧单拍 lane 表（2 lanes × 16 tiles；WL_VIT_LLR_SP=0 回退用）。 */")
    parts.append(f"static const uint64_t vitx_llr_tab[{llr.lanes}] = {{")
    parts.append(_emit_entries([(d << 48) | s
                                for d, s in zip(llr.dst_off, llr.src_off)]))
    parts.append("};")
    parts.append("\n/* llr gather spair 表（H-06）：1 lane × 16 beats 8B INCR —— RAM 128..159\n"
                 " * 连续 32 字（每 tile 一对 l0/l1 相邻）；beat t 低/高 32 位写 tile t 的\n"
                 " * bank0/bank1 word 4（l0/l1）。CPU 写 s_vwork[64+t]（uint64）连续 16 个。 */")
    parts.append(f"static const uint64_t vitx_llr_sp_tab[1] = {{")
    parts.append(f"    0x{(LLR_SPAIR_WORD << 48) | LLR_BASE:016x}ULL")
    parts.append("};")
    parts.append("\n/* dec scatter lane 表：1 lane，src_off 每拍 patch 到判决槽基址。 */")
    parts.append(f"static const uint64_t vitx_dec_tab[{dec.lanes}] = {{")
    parts.append(_emit_entries([DEC_WORD << 48]))
    parts.append("};")
    parts.append("\n/* flags gather lane 表：每帧一次，tile t 读 384+8t → bank0 word 5。 */")
    parts.append(f"static const uint64_t vitx_flags_tab[{flags.lanes}] = {{")
    parts.append(_emit_entries([(FLAGS_WORD << 48) | FLAGS_BASE]))
    parts.append("};")
    llr_ctrl = LLR_SPAIR_CTRL
    parts.append(f"""
/* 形状常量：gather tburst（tiles=16 lanes=16 tstep=4）、llr（spair 1 lane×16 beats；
 * 旧单拍 2/16/8 仅供回退）、npm（4/16/4）、dec（1/16/4）、flags（1/16/8，每帧一次）。 */
#define VITX_G_TILES {NTILES}u
#define VITX_G_LANES {NTILES}u
#define VITX_G_TSTEP {GATHER_BEATS}u
#define VITX_LLR_TILES {llr.tiles}u
#define VITX_LLR_LANES {llr.lanes}u
#define VITX_LLR_TSTEP {llr.tstep}u
#define VITX_LLR_SP_TILES {NTILES}u
#define VITX_LLR_SP_LANES 1u
#define VITX_LLR_SP_TSTEP 0u
#define VITX_LLR_SP_CTRL 0x{llr_ctrl:05x}u
#define VITX_NPM_TILES {npm.tiles}u
#define VITX_NPM_LANES {npm.lanes}u
#define VITX_NPM_TSTEP {npm.tstep}u
#define VITX_DEC_TILES {dec.tiles}u
#define VITX_DEC_LANES {dec.lanes}u
#define VITX_DEC_TSTEP {dec.tstep}u
#define VITX_FLAGS_TILES {flags.tiles}u
#define VITX_FLAGS_LANES {flags.lanes}u
#define VITX_FLAGS_TSTEP {flags.tstep}u

/* pm 平坦布局 inline：state → RAM 字（= state）；tile t 读块 (t mod 8)。 */
static inline uint32_t vitx_blk_word(uint32_t state)
{{
    return state;
}}
#define VITX_LLR_U64(t) (64u + (t))       /* H-06 连续布局：s_vwork[128+2t] = l0/l1 */
#define VITX_LLR_U64_OLD(t) (64u + 4u * (t))

#endif /* WL_VITERBI_XFER_GEN_INC */
""")
    return "\n".join(parts) + "\n"


def generate_file(out_path: str) -> int:
    from pathlib import Path
    text = generate_text()
    p = Path(out_path)
    if str(p.parent) not in ("", "."):
        p.parent.mkdir(parents=True, exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(text.splitlines())


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default="", help="生成物路径（C 头）")
    ap.add_argument("--check", action="store_true", help="只打印计划摘要不写文件")
    a = ap.parse_args(argv)
    g = plan_gather()
    st = step_cycles()
    if a.check or not a.out:
        print(f"gather: {g.plan.describe()}")
        print(f"每拍 AGU 预测: old={st['old']:.0f} new={st['new']:.0f} "
              f"(−{100 * st['saved_per_step'] / st['old']:.1f}%)")
        return 0
    n = generate_file(a.out)
    print(f"[cgracc.viterbi_xfer] gather {g.plan.lanes}x{g.plan.beats} tburst → "
          f"{a.out} ({n} 行)")
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
