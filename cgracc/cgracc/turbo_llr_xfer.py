"""LTE Turbo LLR 批处理核的搬运规划与生成（编译器优先 C13）。

C12c/C12d 定性：bwd 阶段 CPU llr_range 788k 与阵列/DMA 未重叠（阵列忙 1.8%）。
本模块把「bwd 全部完成后分批批处理 LLR（k∈[3,N-1]；k<3 DEAD 路径留 CPU）」的
搬运编成 AGU 表；kernel `wl_tslice_turbo_llr`（gen_turbo_tslice.py 生成，走
cgracc emit，int32 通路 + 三目 max → 硬件 OP_MAX）。

布局（**bank word 基址**；tburst 8B beat 低字→bank0 word w（逻辑 w）、
高字→bank1 同 word（逻辑 64+w），与 gen_turbo_tslice.py 的 pair 索引一致）：

    alpha  0..(4K-1)      K 行 × 4 beat（行 j 状态 s → bank word 4j+s//2，s 奇 +64）
    beta   4K..8K-1       镜像行 i=K-1-j（RAM r=N-1-k 升序）
    sys/apr/par 8K/8K+SB/8K+2SB（对齐窗口 [even(k0), +3]，k0 奇 → 槽 +1）
    post   8K+3SB         ceil(K/2) beat（槽 j 偶→bank0、奇→bank1）

每批最多 16 tile × K 个 k；k∈[3,N-1] 按批切分，余量交 CPU。

生成物：`wlbench_cgra/core/wl_turbo_llr_xfer_gen.inc`（勿手改）。

用法::

    python3 -m cgracc.turbo_llr_xfer --emit-inc ../wlbench_cgra/core/wl_turbo_llr_xfer_gen.inc
    python3 -m cgracc.turbo_llr_xfer --check
"""
from __future__ import annotations

import argparse
from pathlib import Path
from typing import List, Sequence, Tuple

from .xfer import (
    CTRL_BURST,
    CTRL_TBURST,
    PairAccess,
    XferCost,
    XferPlan,
    plan_pairs,
)

NTILES = 16
K_PER_TILE = 2           # 与 gen_turbo_tslice.py 的 LLR_K 一致
N_TURBO = 107            # = 驱动 N（WL_TURBO_K + 3）：beta 行 r = N-1-k = 106-k

# ---- 每 tile SPAD 布局（bank word 基址；bank1 逻辑地址 = 64 + word）----
ALPHA_W = 0
BETA_W = 4 * K_PER_TILE
SYS_W = 8 * K_PER_TILE
SCAL_BEATS = (1 + K_PER_TILE + 1) // 2     # KODD=1（k0 奇）→ ceil((1+K)/2)
APR_W = SYS_W + SCAL_BEATS
PAR_W = APR_W + SCAL_BEATS
POST_W = PAR_W + SCAL_BEATS
POST_BEATS = (K_PER_TILE + 1) // 2
SPAN_WORDS = 64 + POST_W + POST_BEATS      # 最高逻辑字 +1

CTRL_TBURST_LL = CTRL_BURST | CTRL_TBURST  # 0x102000


def plan_batches() -> Tuple[List[dict], List[int]]:
    """把 k∈[3,N-1] 按每批 ≤16 tile × K 切成批次；非整数余量留 CPU。"""
    ks = list(range(3, N_TURBO))
    per = NTILES * K_PER_TILE
    batches: List[dict] = []
    i = 0
    while i < len(ks):
        rem = len(ks) - i
        if rem < per and (rem % K_PER_TILE) != 0:
            break                      # 余量不足一批且不能整除 → 交 CPU
        chunk = ks[i:i + per]
        batches.append({
            "id": len(batches) + 1,
            "lo": chunk[0],
            "hi": chunk[-1],
            "tiles": len(chunk) // K_PER_TILE,
        })
        i += per
    cpu_ks = [0, 1, 2] + ks[i:]
    return batches, cpu_ks


def tile_k(tile: int, batch: dict) -> List[int]:
    lo = batch["lo"] + tile * K_PER_TILE
    return list(range(lo, lo + K_PER_TILE))


def _row_pairs(r0: int, tile: int) -> List[PairAccess]:
    """一 tile 的 K 行 × 4 个 8B beat；行号线性（32-bit 字 = r*8）。"""
    pairs: List[PairAccess] = []
    for w in range(K_PER_TILE * 4):
        pairs.append(PairAccess(ram_word=(r0 * 4 + w) * 2,
                                tile=tile, word=w))
    return pairs


def _tburst_pairs(batch: dict, which: str) -> List[PairAccess]:
    lo = batch["lo"]
    tiles = batch["tiles"]
    pairs: List[PairAccess] = []
    for t in range(tiles):
        if which == "alpha":
            r0 = lo + t * K_PER_TILE
        else:
            r0 = N_TURBO - 1 - (lo + (t + 1) * K_PER_TILE - 1)
        pairs.extend(_row_pairs(r0, t))
    return pairs


def _scalar_lanes(batch: dict) -> List[int]:
    """标量（sys/apr/par 共用）tburst lane_off（32-bit word，相对数组 SRC）。"""
    lo = batch["lo"]
    lanes: List[int] = []
    for t in range(batch["tiles"]):
        k0 = lo + t * K_PER_TILE
        lanes.append(k0 - (k0 & 1))            # k0 奇 → k0-1（8B 对齐）
    return lanes


def _post_pairs(batch: dict) -> List[PairAccess]:
    """post tburst scatter：tile t 写 RAM 缓冲槽 t*K .. t*K+K-1（32-bit 字）。"""
    tiles = batch["tiles"]
    return [PairAccess(ram_word=t * K_PER_TILE + v * 2, tile=t, word=v)
            for t in range(tiles) for v in range(POST_BEATS)]


def _scalar_pairs(batch: dict) -> List[PairAccess]:
    pairs: List[PairAccess] = []
    for t, off in enumerate(_scalar_lanes(batch)):
        for v in range(SCAL_BEATS):
            pairs.append(PairAccess(ram_word=off + 2 * v, tile=t, word=v))
    return pairs


def batch_plans(batch: dict, cost: XferCost = XferCost()) -> dict:
    """一个批次的全部搬运方案（断言 alpha/beta/scalar/post 都选到 tburst）。"""
    plans: dict = {}
    for name in ("alpha", "beta"):
        plan = plan_pairs(_tburst_pairs(batch, name), "gather", cost,
                          modes=("tburst",))
        if plan.mode != "tburst":
            raise ValueError("LLR %s 必须选到 tburst" % name)
        plans[name] = plan
    scal_plan = plan_pairs(_scalar_pairs(batch), "gather", cost,
                           modes=("tburst",))
    if scal_plan.mode != "tburst":
        raise ValueError("LLR scalar 必须选到 tburst")
    plans["scalar"] = scal_plan
    post_plan = plan_pairs(_post_pairs(batch), "scatter", cost,
                           modes=("tburst",))
    if post_plan.mode != "tburst":
        raise ValueError("LLR post scatter 必须选到 tburst")
    plans["post"] = post_plan
    plans["pred_cycles"] = sum(plans[k].pred_cycles
                               for k in ("alpha", "beta", "scalar", "post"))
    return plans


def _lane_entries64(offs: Sequence[int]) -> List[str]:
    return ["%dull" % (o & 0xFFFFFFFF) for o in offs]


def emit_inc_text() -> str:
    """生成 `wl_turbo_llr_xfer_gen.inc`（lane 表 + 批描述结构，供驱动 include）。"""
    batches, cpu_ks = plan_batches()
    total_slots = sum(b["tiles"] * K_PER_TILE for b in batches)
    out: List[str] = [
        "/* 由 cgracc.turbo_llr_xfer 生成，勿手改。",
        " * LTE Turbo LLR 批处理核的 AGU 搬运表（C13）。",
        " * 单位：DSTB/TSTEP/lane_off 均为 8B word（每 tile 64 word = 128 字）；",
        " * tburst 单笔 beat <=16（RTL g_dp_beat_q[3:0]）、DSTB <=63。",
        " * 布局对应 tburst 8B beat 低字->bank0 / 高字->bank1（逻辑 +64），",
        " * kernel 侧见 gen_turbo_tslice.py 的 pair 索引。",
        " */",
        "#ifndef WL_TURBO_LLR_XFER_GEN_H",
        "#define WL_TURBO_LLR_XFER_GEN_H",
        "",
        "#include <stdint.h>",
        "",
        "#define WL_LLR_NTILES       %du" % NTILES,
        "#define WL_LLR_K_PER_TILE   %du" % K_PER_TILE,
        "#define WL_LLR_K_BASE       3u",
        "#define WL_LLR_POST_SLOTS   %du" % total_slots,
        "#define WL_LLR_SPAN_WORDS   %du" % SPAN_WORDS,
        "#define WL_LLR_ALPHA_W      %du" % ALPHA_W,
        "#define WL_LLR_BETA_W       %du" % BETA_W,
        "#define WL_LLR_SYS_W        %du" % SYS_W,
        "#define WL_LLR_APR_W        %du" % APR_W,
        "#define WL_LLR_PAR_W        %du" % PAR_W,
        "#define WL_LLR_POST_W       %du" % POST_W,
        "#define WL_LLR_CTRL_TBURST  0x%06Xu" % CTRL_TBURST_LL,
        "#define WL_LLR_SCAL_TSTEP   %du" % SCAL_BEATS,
        "#define WL_LLR_POST_TSTEP   %du" % POST_BEATS,
        "",
        "typedef struct {",
        "    uint32_t tiles;",
        "    const uint64_t *alpha, *beta, *scal, *post;",
        "    uint32_t alpha_n, beta_n, scal_n, post_n;",
        "    uint32_t alpha_tstep, beta_tstep, scal_tstep, post_tstep;",
        "    uint32_t post_base;   /* s_llr_post 槽基址 */",
        "} wl_llr_batch_t;",
        "",
    ]
    for b in batches:
        bi = b["id"]
        tag = "B%d" % bi
        p = batch_plans(b)
        tiles = b["tiles"]
        for name in ("alpha", "beta"):
            plan = p[name]
            out.append("/* batch%d %s tburst（%d lane x %d beat，DSTB=%d word）*/"
                       % (bi, name, len(plan.lane_off), plan.tstep,
                          ALPHA_W if name == "alpha" else BETA_W))
            out.append("static const uint64_t wl_llr_%s_%s[%d] = {"
                       % (name, tag, len(plan.lane_off)))
            out.append("    " + ", ".join(_lane_entries64(plan.lane_off)) + ",")
            out.append("};")
            out.append("")
        out.append("/* batch%d scalar（sys/apr/par 共用表 x %d beat）*/"
                   % (bi, SCAL_BEATS))
        out.append("static const uint64_t wl_llr_scal_%s[%d] = {" % (tag, tiles))
        out.append("    " + ", ".join(_lane_entries64(_scalar_lanes(b))) + ",")
        out.append("};")
        out.append("")
        out.append("/* batch%d post tburst scatter（DSTB=POST_W；RAM=SRC+beat）*/" % bi)
        out.append("static const uint64_t wl_llr_post_%s[%d] = {" % (tag, tiles))
        out.append("    " + ", ".join(_lane_entries64(p["post"].lane_off)) + ",")
        out.append("};")
        out.append("")

    out.append("#define WL_LLR_NBATCH %du" % len(batches))
    out.append("static const wl_llr_batch_t wl_llr_batches[%d] = {" % len(batches))
    pb = 0
    for b in batches:
        tag = "B%d" % b["id"]
        tiles = b["tiles"]
        p = batch_plans(b)
        out.append("    {%du, wl_llr_alpha_%s, wl_llr_beta_%s, wl_llr_scal_%s, "
                   "wl_llr_post_%s, %du, %du, %du, %du, %du, %du, %du, %du, %du},"
                   % (tiles, tag, tag, tag, tag,
                      tiles, tiles, tiles, tiles,
                      p["alpha"].tstep, p["beta"].tstep, SCAL_BEATS, POST_BEATS,
                      pb))
        pb += tiles * K_PER_TILE
    out.append("};")
    out.append("")
    out.append("/* CPU 兜底 k（k<3 DEAD 路径 + 批次余量）*/")
    out.append("#define WL_LLR_CPU_N %du" % len(cpu_ks))
    out.append("static const uint8_t wl_llr_cpu_ks[%d] = {" % len(cpu_ks))
    out.append("    " + ", ".join("%du" % k for k in cpu_ks) + ",")
    out.append("};")
    out.append("")
    out.append("#endif /* WL_TURBO_LLR_XFER_GEN_H */")
    out.append("")
    return "\n".join(out)


def describe(cost: XferCost = XferCost()) -> str:
    batches, cpu_ks = plan_batches()
    lines = ["K_PER_TILE=%d N_TURBO=%d span=%d words" %
             (K_PER_TILE, N_TURBO, SPAN_WORDS)]
    for b in batches:
        p = batch_plans(b, cost)
        lines.append("batch%d k∈[%d,%d] (%d k, %d tiles): pred=%.0f 拍" %
                     (b["id"], b["lo"], b["hi"], b["hi"] - b["lo"] + 1,
                      b["tiles"], p["pred_cycles"]))
        for k in ("alpha", "beta", "scalar", "post"):
            lines.append("    %-8s %s" % (k, p[k].describe()))
    lines.append("cpu_ks=%s" % cpu_ks)
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--emit-inc", metavar="PATH", help="生成 .inc 到指定路径")
    ap.add_argument("--check", action="store_true", help="校验模式选择与代价")
    args = ap.parse_args()
    if args.check:
        print(describe())
        batches, _ = plan_batches()
        for b in batches:
            p = batch_plans(b)
            for k in ("alpha", "beta", "scalar", "post"):
                assert p[k].mode == "tburst", (b["id"], k, p[k].mode)
                assert p[k].tstep <= 16, (b["id"], k, p[k].tstep)
                assert len(p[k].lane_off) <= NTILES
            assert p["alpha"].tstep == 4 * K_PER_TILE
        print("[llr-xfer] check OK")
        return 0
    if args.emit_inc:
        Path(args.emit_inc).write_text(emit_inc_text(), encoding="utf-8")
        print("wrote %s" % args.emit_inc)
        return 0
    print(describe())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
