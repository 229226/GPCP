"""cgracc.ldpc_rg —— tiled LDPC 行组搬运规划 + lane 表生成（WiFi 802.11 R1/2）。

（C6，§1 编译器优先；原 `wlbench_cgra/tools/{ldpc_tiled_desc,gen_wifi_lanes}.py`
的 WiFi 分支迁入 cgracc，TD-10 收口。）

**输入**：基图（12×24, Z）+ 行组划分规则（每层 Z 行按 ≤16 行一组）。
**输出**：每组 8 条 AGU lane 表（post / msg）+ 描述符字段，包括
**每组 post 搬运模式**（element 单拍 vs `CTRL[13]` lane-major burst），
由 `xfer.AguRunCost`（实测标定）逐组比较代价 + 硬件前提后决定：

- 硬件前提（`cgra_top_tiled.sv` G_BURST 路径）：burst 按 lane 连续字打 8B
  beat（每拍写 tile 对的同一 SPAD 字，SPAD 字取 lane 表 `dst_off`，要求
  TDST 低 7 位 0），跨 mod 回绕自动分两段（`g_bend/g_seg2`），const lane 在
  B_AR 拍 16-tile 广播写 / scatter 跳过；但**分段按固定 16 tiles**（`g_bend_init`
  与 `g_t1c` 按常数 15/16 分段、不看 TILES）→ 仅 `tiles == 16` 且 `z >= 16` 的组可用。
 *   H-07（2026-12-31，RTL 分段按 TILES）：段末 tile = min(mod 回绕边界, tiles-1)
 *   → `tiles <= 16` 且 `z >= 16` 的组均可用（tiles=16 逐字兼容旧行为）。
- 代价：element = `lanes_valid * tiles` 笔单拍（`AguRunCost.single_run`）；
  burst = 每 lane 1–2 笔（跨 mod 回绕拆两段）`burst_issue + beats * burst_beat`
  + run 开销；`beats = Σ ceil((段长 + 起始字奇偶) / 2)`（8B beat，AXI 8B 对齐）。

生成物（勿手改）：
  `wlbench_cgra/core/wl_wifi_lanes.h`（N648, Z=27）
  `wlbench_cgra/core/wl_wifi_1296_lanes.h`（N1296, Z=54）
  `wlbench_cgra/core/wl_wifi_1944_lanes.h`（N1944, Z=81）

用法::

    python3 -m cgracc.ldpc_rg --code 648 --out wlbench_cgra/core/wl_wifi_lanes.h
    python3 -m cgracc.ldpc_rg --check        # 校验三份生成物与规划摘要
"""
from __future__ import annotations

import argparse
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

from .xfer import AguRunCost, DEFAULT_RUN_COST

REPO_ROOT = Path(__file__).resolve().parents[2]
CORE_DIR = REPO_ROOT / "wlbench_cgra" / "core"
GEN_DIR = REPO_ROOT / "GPCP_RTL" / "sw" / "soc" / "gen"

MB = 12
NB = 24
GROUP_SIZE = 16
LANES = 8

CODES: Dict[str, dict] = {
    "648": dict(
        z=27, src="wifi_ldpc_648_r12.h", sym="wifi_ldpc_base",
        out="wl_wifi_lanes.h", prefix="wl_wifi_", guard="WL_WIFI_LANES_H",
        desc=False),
    "1296": dict(
        z=54, src="wifi_ldpc_1296_r12.h", sym="wifi_ldpc_base_1296",
        out="wl_wifi_1296_lanes.h", prefix="wl_wifi1296_",
        guard="WL_WIFI_1296_LANES_H", desc=True),
    "1944": dict(
        z=81, src="wifi_ldpc_1944_r12.h", sym="wifi_ldpc_base_1944",
        out="wl_wifi_1944_lanes.h", prefix="wl_wifi1944_",
        guard="WL_WIFI_1944_LANES_H", desc=True),
}


# ---------------------------------------------------------------------------
# AGU lane 表基础（原 tools/ldpc_tiled_desc.py）
# ---------------------------------------------------------------------------
def pack(src_off: int, dst_off: int = 0, shift: int = 0,
         const: bool = False, cval: int = 0) -> int:
    """64-bit AGU lane entry：[15:0] src | [30:16] cval | [31] const |
    [47:32] shift | [63:48] dst_off。"""
    return ((src_off & 0xFFFF)
            | ((cval & 0xFFFF) << 16)
            | (0x80000000 if const else 0)
            | ((shift & 0xFFFF) << 32)
            | ((dst_off & 0xFFFF) << 48))


def parse_base_graph(path: Path, symbol: str, mb: int = MB, nb: int = NB):
    text = Path(path).read_text(encoding="utf-8")
    pat = (r"\b" + re.escape(symbol) + r"\[" + str(mb) + r"\]\[" + str(nb)
           + r"\]\s*=\s*\{(.*?)\n\};")
    m = re.search(pat, text, re.S)
    if m is None:
        raise ValueError(f"base graph {symbol}[{mb}][{nb}] not found in {path}")
    rows = re.findall(r"\{([^}]*)\}", m.group(1))
    base = [[int(x) for x in r.split(",")] for r in rows]
    if len(base) != mb or any(len(r) != nb for r in base):
        raise ValueError("base graph shape mismatch")
    return base


def build_layers(base_rows, z: int, lbase0: int = 0):
    layers = []
    lbase = lbase0
    for row in base_rows:
        edges = [(c, s) for c, s in enumerate(row) if s >= 0]
        layers.append({
            "deg": len(edges),
            "lbase": lbase,
            "cols": [c for c, _ in edges],
            "shifts": [s for _, s in edges],
        })
        lbase += len(edges) * z
    return layers, lbase


def row_groups(layers, z: int, group_size: int = GROUP_SIZE):
    groups = []
    for li, _lay in enumerate(layers):
        row0 = 0
        while row0 < z:
            tiles = min(group_size, z - row0)
            groups.append((li, row0, tiles))
            row0 += tiles
    return groups


def transposed_msg_layout(layers, z: int, align: int = GROUP_SIZE):
    row_pad = ((z + align - 1) // align) * align
    bases = []
    total = 0
    for lay in layers:
        bases.append(total)
        total += lay["deg"] * row_pad
    return bases, total, row_pad


def emit_u64_rows(name: str, rows, static: bool = True,
                  decl: str = "") -> str:
    dims = ""
    for d in decl:
        dims += f"[{d}]"
    kw = "static const" if static else "const"
    out = [f"{kw} uint64_t {name}{dims} = {{"]
    for row in rows:
        out.append("    {" + ", ".join(f"0x{v:016x}ULL" for v in row) + "},")
    out.append("};")
    return "\n".join(out)


def post_dst(k: int) -> int:
    return k if k < 4 else k + 7          # A 0..3, B 11..14


def msg_dst(k: int) -> int:
    return 4 + k if k < 4 else k + 11     # A 4..7, B 15..18


# ---------------------------------------------------------------------------
# post 搬运模式规划（§1 编译器能力：element 单拍 vs CTRL[13] lane-major burst）
# ---------------------------------------------------------------------------
@dataclass(frozen=True)
class LaneShift:
    """一条非 const post lane 的源布局：列基址 word（col*Z）+ 行起点模 Z。"""

    src_base: int
    shift: int


@dataclass(frozen=True)
class PostPlan:
    """一个行组的 post 单方向 run 规划结果。"""

    tiles: int
    z: int
    hw_burst_ok: bool       # 硬件前提：tiles<=16 且 z>=16（H-07：RTL 分段按 TILES）
    mode: str               # "burst" | "element"
    n_txn: int              # element：单拍事务笔数（有效 lane × tiles）
    n_burst: int            # burst：AXI 事务笔数（每段一笔）
    beats: int              # burst：8B beat 总数
    pred_element: float     # 单方向 run 墙钟预测（AguRunCost，含 run_overhead）
    pred_burst: float       # 同上（不满足硬件前提 = inf）

    @property
    def pred(self) -> float:
        return self.pred_burst if self.mode == "burst" else self.pred_element


def _burst_counts(lanes: Sequence[Optional[LaneShift]], tiles: int,
                  z: int) -> Tuple[int, int]:
    """burst 的 (AXI 笔数, 8B beats 总数)：每 lane 按 mod 回绕最多拆两段。"""
    n_burst = 0
    beats = 0
    for ls in lanes:
        if ls is None:
            continue
        first = min(tiles, z - ls.shift)
        segs = [(ls.src_base + ls.shift, first)]
        if tiles > first:
            segs.append((ls.src_base, tiles - first))
        for start_word, ln in segs:
            beats += (ln + (start_word & 1) + 1) // 2
            n_burst += 1
    return n_burst, beats


def plan_post(tiles: int, z: int,
              lanes: Sequence[Optional[LaneShift]],
              cost: AguRunCost = DEFAULT_RUN_COST) -> PostPlan:
    """规划一个行组的 post 搬运（单方向：gather 或 scatter 同构）。

    判定：硬件前提（H-07：2<=tiles<=16 && z>=16，RTL 分段按 TILES）成立且 burst
    预测墙钟 < element 预测墙钟 → ``"burst"``；否则 ``"element"``。1-tile 组
    实测 burst 反亏（C12 rtdesc N1944 +6k/迭代：burst 固定 AR/R/B 握手 > 单拍
    1 笔），硬件前提收紧为 tiles>=2。
    """
    n_valid = sum(1 for ls in lanes if ls is not None)
    n_txn = n_valid * tiles
    pred_el = cost.single_run(n_txn)
    hw_ok = (2 <= tiles <= GROUP_SIZE and z >= GROUP_SIZE)
    if hw_ok:
        nb, beats = _burst_counts(lanes, tiles, z)
        pred_bu = (nb * cost.burst_issue_cyc
                   + beats * cost.burst_beat_cyc
                   + cost.run_overhead_cyc)
    else:
        nb, beats, pred_bu = 0, 0, float("inf")
    mode = "burst" if (hw_ok and pred_bu < pred_el) else "element"
    return PostPlan(tiles=tiles, z=z, hw_burst_ok=hw_ok, mode=mode,
                    n_txn=n_txn, n_burst=nb, beats=beats,
                    pred_element=pred_el, pred_burst=pred_bu)


def post_burst_flags(z: int, mb: int = MB, align: int = GROUP_SIZE) -> List[int]:
    """按几何（z/mb/align）推导 row-group 的 post burst 表（1=burst，0=element）。

    与 `build_code()` 逐组规划同一规则（2<=tiles<=align 且 z>=align；H-07；1-tile
    组实测 burst 亏，保持 element），供
    `cgracc.rtdesc` 生成外部描述符（无 desc 的 shape）时使用。
    C 侧描述符用 `const uint8_t *grp_post_burst`（[ngroups]，无 32/64 位上限：
    N1944 有 72 组）。
    """
    per_layer: List[int] = []
    row0 = 0
    while row0 < z:
        tiles = min(align, z - row0)
        per_layer.append(1 if (2 <= tiles <= align and z >= align) else 0)
        row0 += tiles
    return per_layer * mb


def post_burst_mask(z: int, mb: int = MB, align: int = GROUP_SIZE) -> int:
    """`post_burst_flags` 的位图形式（测试/摘要用；C 侧不用位图）。"""
    mask = 0
    for g, bit in enumerate(post_burst_flags(z, mb, align)):
        if bit:
            mask |= 1 << g
    return mask


# ---------------------------------------------------------------------------
# 行组派发计划（C7）：每组 4 个 32-bit 控制字（lane 表双 bank）
# ---------------------------------------------------------------------------
BANK_LANES = 16          # 每 bank 16 条 lane 槽：post 0..7 + msg 8..15
MSG_LANE = 8             # bank 内 msg 表相对偏移（槽 8..15）
CTRL_START = 0x0001      # bit0 start
CTRL_DIR = 0x0002        # bit1 dir（1 = scatter）
CTRL_BURST = 0x2000      # bit13 lane-major burst
TSTEP1_WORD = 1 << 16    # 0x0520/0x0530 打包字 [31:16] = tstep 1


def dispatch_steps(plan: CodePlan) -> List[Tuple[int, int, int, int]]:
    """行组派发计划：每组 4 个 32-bit 控制字 (pg, mg, ps, ms)。

    lane 表双缓冲：偶数组用 bank0（lane 0..15：post 0..7 / msg 8..15），奇数
    组用 bank1（lane 16..31：post 16..23 / msg 24..31）——配合「kernel 异步
    发射、等待期间预装下一组 lane 表」的重叠发射（`wl_ldpc_tiled_rg.c` 的
    `rg_iter_plan`）。字内位域与 RTL 一致：
      bit0 start、bit1 dir、[11:6] lane 基址、bit13 burst；
      0x0520/0x0530 打包字另有 [31:16] tstep=1（msg 走 burst + 无 mod）。
    - pg：post gather  → 0x0400 64-bit 打包写（高 32 位 SRC；tstep/mod 由 0x0410 给）
    - mg：msg  gather  → 0x0520 打包写（tstep=1 / mod=0 内嵌）
    - ps：post scatter → 0x0400 打包写（dir=1）
    - ms：msg  scatter → 0x0520 打包写（dir=1）
    """
    out: List[Tuple[int, int, int, int]] = []
    for g, p in enumerate(plan.post_plans):
        base = BANK_LANES if (g & 1) else 0
        pbase = base
        mbase = base + MSG_LANE
        burst = CTRL_BURST if p.mode == "burst" else 0
        pg = CTRL_START | burst | (pbase << 6)
        ps = CTRL_START | CTRL_DIR | burst | (pbase << 6)
        mg = CTRL_START | TSTEP1_WORD | CTRL_BURST | (mbase << 6)
        ms = CTRL_START | CTRL_DIR | TSTEP1_WORD | CTRL_BURST | (mbase << 6)
        out.append((pg, mg, ps, ms))
    return out


# ---------------------------------------------------------------------------
# 代码规划（表 + 每组 post 模式）
# ---------------------------------------------------------------------------
@dataclass
class CodePlan:
    code: str
    z: int
    groups: List[Tuple[int, int, int]]        # (layer, row0, tiles)
    layers: List[dict]
    post_tabs: List[List[int]]
    msg_tabs: List[List[int]]
    post_lanes: List[List[Optional[LaneShift]]]
    post_plans: List[PostPlan]
    lbase_t: List[int]
    lbase_nat: List[int]
    msg_words: int

    @property
    def burst_flags(self) -> List[int]:
        return [1 if p.mode == "burst" else 0 for p in self.post_plans]

    @property
    def burst_mask(self) -> int:
        m = 0
        for g, p in enumerate(self.post_plans):
            if p.mode == "burst":
                m |= 1 << g
        return m

    @property
    def n_burst_groups(self) -> int:
        return sum(1 for p in self.post_plans if p.mode == "burst")

    def post_wall(self, both_dirs: bool = True) -> Tuple[float, float]:
        """(element 基线墙钟, 采用规划后的墙钟)，单位拍；默认 gather+scatter。"""
        k = 2.0 if both_dirs else 1.0
        el = k * sum(p.pred_element for p in self.post_plans)
        bk = k * sum(p.pred for p in self.post_plans)
        return el, bk


def build_code(code: str, gen_dir: Path = GEN_DIR) -> CodePlan:
    cfg = CODES[code]
    z = cfg["z"]
    base = parse_base_graph(gen_dir / cfg["src"], cfg["sym"])
    layers, _total = build_layers(base, z)
    assert max(l["deg"] for l in layers) <= LANES, "DEG8 chain supports deg<=8"
    groups = row_groups(layers, z, GROUP_SIZE)
    lbase_t, msg_words, _row_pad = transposed_msg_layout(layers, z, GROUP_SIZE)
    lbase_nat = []
    acc = 0
    for lay in layers:
        lbase_nat.append(acc)
        acc += lay["deg"] * z

    post_tabs: List[List[int]] = []
    msg_tabs: List[List[int]] = []
    post_lanes: List[List[Optional[LaneShift]]] = []
    plans: List[PostPlan] = []
    for (li, row0, tiles) in groups:
        lay = layers[li]
        deg = lay["deg"]
        assert row0 % GROUP_SIZE == 0
        chunk = row0 // GROUP_SIZE
        pt, mt, lanes = [], [], []
        for k in range(LANES):
            pd, md = post_dst(k), msg_dst(k)
            if k < deg:
                c = lay["cols"][k]
                s = lay["shifts"][k]
                sh = (row0 + s) % z
                pt.append(pack(c * z, dst_off=pd, shift=sh))
                mt.append(pack(lbase_t[li] + chunk * GROUP_SIZE * deg
                               + k * GROUP_SIZE, dst_off=md))
                lanes.append(LaneShift(src_base=c * z, shift=sh))
            else:
                pt.append(pack(0, dst_off=pd, const=True, cval=32000))
                mt.append(pack(0, dst_off=md, const=True))
                lanes.append(None)
        post_tabs.append(pt)
        msg_tabs.append(mt)
        post_lanes.append(lanes)
        plans.append(plan_post(tiles, z, lanes))
    return CodePlan(code=code, z=z, groups=groups, layers=layers,
                    post_tabs=post_tabs, msg_tabs=msg_tabs,
                    post_lanes=post_lanes, post_plans=plans,
                    lbase_t=lbase_t, lbase_nat=lbase_nat, msg_words=msg_words)


def generate_text(code: str, gen_dir: Path = GEN_DIR) -> str:
    cfg = CODES[code]
    plan = build_code(code, gen_dir)
    pre = cfg["prefix"]
    z = plan.z
    lines: List[str] = []
    lines.append("/* generated by cgracc.ldpc_rg; do not edit. */")
    lines.append(f"#ifndef {cfg['guard']}")
    lines.append(f"#define {cfg['guard']}")
    lines.append("#include <stdint.h>")
    if cfg["desc"]:
        lines.append('#include "wl_ldpc_tiled_rg.h"')
    lines.append("")
    if cfg["desc"]:
        lines.append(f"#define WL_WIFI{code}_Z {z}")
        lines.append(f"#define WL_WIFI{code}_MB {MB}")
        lines.append(f"#define WL_WIFI{code}_GROUPS {len(plan.groups)}")
        lines.append(f"#define WL_WIFI{code}_MSG_WORDS {plan.msg_words}")
    else:
        lines.append(f"#define WL_WIFI_LANES_Z {z}")
        lines.append(f"#define WL_WIFI_LANES_MB {MB}")
        lines.append(f"#define WL_WIFI_LANES_GROUPS {len(plan.groups)}")
        lines.append(f"#define WL_WIFI_LANES_ROW_ALIGN {GROUP_SIZE}")
        lines.append(f"#define WL_WIFI_MSG_WORDS {plan.msg_words}")
    lines.append("")
    lines.append("/* post 搬运模式表（cgracc.ldpc_rg 规划）：1 → 第 g 组 post gather/scatter")
    lines.append(" * 走 AGU CTRL[13] lane-major burst（硬件前提 tiles<=16 && z>=16，H-07）；0 → element")
    lines.append(" * 单拍。cost 依据见 cgracc/cgracc/ldpc_rg.py。 */")
    lines.append(f"static const uint8_t {pre}grp_post_burst[{len(plan.groups)}] = {{")
    lines.append("    " + ", ".join(str(b) for b in plan.burst_flags))
    lines.append("};")
    lines.append("")
    lines.append("/* 层元数据（由基图生成，驱动/差分台共用）。 */")
    lines.append(f"static const uint8_t {pre}layer_deg[{MB}] = {{")
    lines.append("    " + ", ".join(str(l["deg"]) for l in plan.layers))
    lines.append("};")
    lines.append(f"static const uint16_t {pre}layer_lbase[{MB}] = {{")
    lines.append("    " + ", ".join(str(b) for b in plan.lbase_t))
    lines.append("};")
    lines.append(f"static const uint16_t {pre}layer_lbase_nat[{MB}] = {{")
    lines.append("    " + ", ".join(str(b) for b in plan.lbase_nat))
    lines.append("};")
    lines.append("")
    lines.append("/* 每组的 (layer, row0, tiles)。 */")
    for suffix, idx in (("grp_layer", 0), ("grp_row0", 1), ("grp_tiles", 2)):
        lines.append(f"static const uint8_t {pre}{suffix}[{len(plan.groups)}] = {{")
        lines.append("    " + ", ".join(str(g[idx]) for g in plan.groups))
        lines.append("};")
    lines.append("")
    lines.append("/* post lane 表（8 条/组）：标准 AGU 64-bit 布局（pack 于 cgracc.ldpc_rg）。 */")
    lines.append(emit_u64_rows(f"{pre}post0", plan.post_tabs,
                              decl=(len(plan.groups), 8)))
    lines.append("")
    lines.append("/* msg lane 表（8 条/组）：转置布局 [layer][chunk][k][i]，burst 16 字/lane。 */")
    lines.append(emit_u64_rows(f"{pre}msg0", plan.msg_tabs,
                              decl=(len(plan.groups), 8)))
    lines.append("")
    steps = dispatch_steps(plan)
    lines.append("/* 行组派发计划（cgracc.ldpc_rg 生成，C7）：每组 4 个 32-bit 控制字")
    lines.append(" * (pg, mg, ps, ms) —— post gather / msg gather / post scatter / msg scatter；")
    lines.append(" * lane 表双 bank：偶数组 bank0（lane 0..15）、奇数组 bank1（lane 16..31），")
    lines.append(" * 配合 kernel 异步发射时预装下一组表（见 wl_ldpc_tiled_rg.c rg_iter_plan）。")
    lines.append(" * 位域：bit0 start | bit1 dir | [11:6] lane 基址 | bit13 burst | [31:16] tstep。 */")
    lines.append(f"static const uint32_t {pre}rg_step[{len(steps)}][4] = {{")
    for row in steps:
        lines.append("    { " + ", ".join(f"0x{w:08x}u" for w in row) + " },")
    lines.append("};")
    lines.append("")
    lines.append(f"/* 首迭代 msg 零源（{plan.msg_words} 字，静态零初始化）：iter0 的 msg gather 从它读，")
    lines.append(" * 与入口把 msg 工作区逐字清零语义等价（省掉 4B store 风暴）。 */")
    lines.append(f"static int32_t {pre}msg_zero[{plan.msg_words}] __attribute__((unused));")
    lines.append("")
    if cfg["desc"]:
        lines.append("/* 可直接交给通用行组调度器（wl_ldpc_tiled_rg.c）的描述符。 */")
        lines.append(f"static const wl_tiled_rg_desc_t wl_wifi{code}_desc = {{")
        lines.append(f"    .grp_layer = {pre}grp_layer,")
        lines.append(f"    .grp_row0 = {pre}grp_row0,")
        lines.append(f"    .grp_tiles = {pre}grp_tiles,")
        lines.append(f"    .layer_deg = {pre}layer_deg,")
        lines.append(f"    .post_tabs = {pre}post0,")
        lines.append(f"    .msg_tabs = {pre}msg0,")
        lines.append(f"    .ngroups = {len(plan.groups)}u,")
        lines.append(f"    .zc = {z}u,")
        lines.append("    .lanes = 8u,")
        lines.append("    .tdst = 128u,")
        lines.append("    .kernel_row = 0u,")
        lines.append("    .kernel_cycles = 353u,")
        lines.append("    .kernel_deg = 8u,")
        lines.append("    .msg_burst = 1u,")
        lines.append(f"    .msg_words = {plan.msg_words}u,")
        lines.append(f"    .grp_post_burst = {pre}grp_post_burst,")
        lines.append(f"    .grp_plan = {pre}rg_step,")
        lines.append(f"    .msg_zero = {pre}msg_zero,")
        lines.append("};")
        lines.append("")
    lines.append("/* 每组 8 条 lane 的 TILES/LANES 固定：TILES=grp_tiles[g]、LANES=8。 */")
    lines.append(f"#endif /* {cfg['guard']} */")
    lines.append("")
    return "\n".join(lines)


def generate_file(code: str, out_path: str | Path, gen_dir: Path = GEN_DIR) -> int:
    text = generate_text(code, gen_dir)
    p = Path(out_path)
    if str(p.parent) not in ("", "."):
        p.parent.mkdir(parents=True, exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(text.splitlines())


def summary_text(code: str) -> str:
    plan = build_code(code)
    el, bk = plan.post_wall()
    n = len(plan.post_plans)
    L = [f"[cgracc.ldpc_rg] code {code} (Z={plan.z}): {n} 组，"
         f"burst {plan.n_burst_groups}/{n}（mask 0x{plan.burst_mask:x}）"]
    for g, p in enumerate(plan.post_plans):
        L.append(f"  g{g:02d} tiles={p.tiles:2d} {p.mode:7s} "
                 f"element {p.n_txn:3d}t×{DEFAULT_RUN_COST.single_cyc:.0f}"
                 f"={p.pred_element:6.0f} / burst {p.n_burst:2d}b·{p.beats:3d}bt"
                 f"={p.pred_burst:6.0f}")
    L.append(f"  post run 墙钟（gather+scatter，AguRunCost 模型）："
             f"{el:,.0f} → {bk:,.0f}（{100.0 * (bk - el) / el:+.1f}%）")
    return "\n".join(L)


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--code", default="648", choices=sorted(CODES),
                    help="WiFi LDPC 码长（Z=27/54/81）")
    ap.add_argument("--out", default="", help="生成物路径（C 头）")
    ap.add_argument("--check", action="store_true",
                    help="校验三份提交的生成物与发生器逐字一致 + 打印规划摘要")
    a = ap.parse_args(argv)
    if a.check:
        bad = 0
        for code, cfg in CODES.items():
            plan = build_code(code)
            assert plan.burst_flags == post_burst_flags(cfg["z"])
            want = generate_text(code)
            got_p = CORE_DIR / cfg["out"]
            got = got_p.read_text(encoding="utf-8") if got_p.is_file() else ""
            ok = got == want
            bad += 0 if ok else 1
            print(summary_text(code))
            print(f"  {cfg['out']}: {'OK' if ok else 'MISMATCH'}")
        return 1 if bad else 0
    if not a.out:
        print(summary_text(a.code))
        return 0
    n = generate_file(a.code, a.out)
    print(f"[cgracc.ldpc_rg] code {a.code}: → {a.out} ({n} 行)")
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
