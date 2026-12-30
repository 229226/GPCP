"""全程序内存规划代码生成（S1.4 / CB-09）：`MemPlan` → C 表 + 分块/双缓冲搬运驱动。

`memplan.py` 给出全程序的 DDR 放置（const 常驻 + 动态区按存活区间复用）、SPAD 分块
（`chunks`）、双缓冲页（`page`）与预取重叠决策；本模块把这些**规划结果变成 C 代码**：

- **DDR 分配表** `mp_bufs[]`：每个张量 `{name, off, words, space}`（space 1=const 常驻 /
  0=ddr 动态复用区，复用体现为多个张量同 `off`）；
- **搬运表** `mp_moves[]` + 每 move 的块表 `mp_chunks_<i>[]`：块拆分/页号/预测拍数直接
  来自 `MemPlan`（`io_included` 算子标 1：只作预算，驱动不调用）；
- **双缓冲重叠表** `mp_overlaps[]`：由 `MemPlan` 的双缓冲规则推得的 (prefetch_op, during_op)；
- **分块/双缓冲搬运驱动**（static 内联，逐块调用 HAL）：
  - `mp_load_move / mp_store_move`：同步，按块表循环 `cgracc_target_upload/download`；
  - `mp_prefetch_move / mp_fetch_move`：异步（`*_async`）+ `mp_dma_wait` 收敛，供 ping-pong
    预取与计算重叠；
  - `mp_move_spad / mp_move_src`：页步长（`page*MP_PAGE_STRIDE`）与 DDR 源指针。

生成的 C 头只依赖 HAL 的 5 个原语（`cgracc_target_{upload,download,upload_async,
download_async,dma_wait}`），不含任何 SoC 寄存器；几何参数全部来自 target/规划。

CLI：``python3 -m cgracc.memplan_gen --spec workloads/lte_pdsch_chain.json \
        --arch gpcp_4x4_tiled --target-path ../GPCP_RTL/compiler/targets --out plan.h``
"""
from __future__ import annotations

import argparse
from pathlib import Path
from typing import List, Sequence

from .memplan import MemPlan, plan_workload
from .ir.workload import Workload

HAL_FUNCS = (
    "int cgracc_target_upload(uintptr_t base, uint32_t spad_word, const void *src, uint32_t words)",
    "int cgracc_target_download(uintptr_t base, uint32_t spad_word, void *dst, uint32_t words)",
    "int cgracc_target_upload_async(uintptr_t base, uint32_t spad_word, const void *src, uint32_t words)",
    "int cgracc_target_download_async(uintptr_t base, uint32_t spad_word, void *dst, uint32_t words)",
    "int cgracc_target_dma_wait(uintptr_t base)",
)


def _ident(s: str) -> str:
    out = "".join(c if (c.isalnum() or c == "_") else "_" for c in str(s))
    return out.upper() or "X"


def _cstr(s: str) -> str:
    return '"' + str(s).replace("\\", "\\\\").replace('"', '\\"') + '"'


def _guard_for(path: str | Path) -> str:
    stem = "".join(c if c.isalnum() else "_" for c in Path(path).stem).upper()
    return f"CGRA_MP_{stem}_INC"


def overlap_pairs(plan: MemPlan) -> list[tuple[str, str]]:
    """`MemPlan` 双缓冲规则给出的预取重叠对 (prefetch_op, during_op)。

    与 `plan_workload` 的 pipelined 模型同一条件（相邻两算子都能双缓冲且页号不同、
    下一算子有输入装载），并额外要求两者都不是 `io_included`（驱动才真正生成搬运）。
    """
    pairs: list[tuple[str, str]] = []
    for i in range(len(plan.slots) - 1):
        s, nxt = plan.slots[i], plan.slots[i + 1]
        if (not s.io_included and not nxt.io_included
                and s.pages == 2 and nxt.pages == 2 and s.page != nxt.page
                and nxt.load_cycles > 0):
            pairs.append((nxt.op, s.op))
    return pairs


def emit_header(plan: MemPlan, *, guard: str = "CGRA_MEMPLAN_GEN_INC",
                source: str = "") -> str:
    """把一个 `MemPlan` 渲染成自包含 C 头文本（表 + 分块/双缓冲搬运驱动）。"""
    buf_idx = {a.tensor: i for i, a in enumerate(plan.allocs)}
    slot_of = {s.op: s for s in plan.slots}
    max_pages = 2 if any(s.pages == 2 for s in plan.slots) else 1
    # 双缓冲两页各占每 tile 容量的一半：page0 [0, stride) / page1 [stride, 2*stride)。
    # （S1.4 原值取了完整 spad_per_tile，会让页 1 落到每 tile 容量之外；S3 修正。）
    page_stride = plan.spad_per_tile // 2 if max_pages == 2 else plan.spad_per_tile

    lines: List[str] = [
        "/* 生成物：cgracc.memplan_gen —— MemPlan（全程序内存/搬运规划）→ C 表 + 分块/双缓冲驱动。",
        " * 勿手改；重生成：",
        " *   python3 -m cgracc.memplan_gen --spec <workload.json> --arch <target> \\",
        " *       --target-path <dir> --out <此文件>",
    ]
    if source:
        lines.append(f" * 来源：{source}")
    lines.append(f" * workload={plan.workload}  target={plan.target or '-'}")
    lines.append(f" * spad={plan.spad_per_tile}/tile x {plan.tiles}  "
                 f"dma={plan.beat_bits}bit x {plan.max_burst_beats}beats  "
                 f"pipeline={1 if plan.pipeline else 0}")
    lines.append(f" * 预测：stage={plan.stage_cycles:.0f} move={plan.move_cycles:.0f} "
                 f"modeled_extra={plan.modeled_extra_cycles:.0f} "
                 f"serial={plan.serial_cycles:.0f} pipelined={plan.pipelined_cycles:.0f} "
                 f"overlap_saved={plan.overlap_saved:.0f}")
    lines.append(" * 约定：块拆分/页分配直接来自 MemPlan；页 p 的 SPAD 起始字 = p*MP_PAGE_STRIDE；")
    lines.append(" *      io_included=1 的搬运只入表作预算，驱动不生成调用（I/O 已含在阶段拍数里）。")
    lines.append(" */")
    lines.append(f"#ifndef {guard}")
    lines.append(f"#define {guard}")
    lines.append("")
    lines.append("#include <stdint.h>")
    lines.append("")

    # ---- 几何与预测常量 ----
    lines += [
        f"#define MP_WORKLOAD {_cstr(plan.workload)}",
        f"#define MP_SPAD_PER_TILE {plan.spad_per_tile}u",
        f"#define MP_TILES {plan.tiles}u",
        f"#define MP_SPAD_WORDS {plan.spad_per_tile * plan.tiles}u",
        f"#define MP_PAGE_STRIDE {page_stride}u",
        f"#define MP_DDR_ARENA_WORDS {plan.ddr_total_words}u",
        f"#define MP_DDR_CONST_WORDS {plan.const_words}u",
        f"#define MP_MAX_PAGES {max_pages}u",
        f"#define MP_PRED_STAGE_CYCLES {int(round(plan.stage_cycles))}",
        f"#define MP_PRED_MOVE_CYCLES {int(round(plan.move_cycles))}",
        f"#define MP_PRED_MODELED_EXTRA {int(round(plan.modeled_extra_cycles))}",
        f"#define MP_PRED_SERIAL {int(round(plan.serial_cycles))}",
        f"#define MP_PRED_PIPELINED {int(round(plan.pipelined_cycles))}",
        f"#define MP_PRED_OVERLAP_SAVED {int(round(plan.overlap_saved))}",
        "",
    ]

    # ---- DDR 分配表 ----
    lines.append("typedef struct { const char *name; uint32_t off; uint32_t words; uint8_t space; } mp_buf_t;")
    lines.append("/* space: 0 = ddr（动态复用区；复用张量共享同一 off） 1 = const（常驻区） */")
    nb = len(plan.allocs)
    if nb:
        lines.append(f"static const mp_buf_t mp_bufs[{nb}] = {{")
        for a in plan.allocs:
            sp = 1 if a.space == "const" else 0
            lines.append(f"    {{ {_cstr(a.tensor)}, {a.addr}u, {a.words}u, {sp}u }},"
                         f"   /* live [{a.first},{a.last}] */")
        lines.append("};")
    else:
        lines.append("static const mp_buf_t mp_bufs[1] = { { 0, 0u, 0u, 0u } };")
    lines.append(f"#define MP_N_BUFS {nb}u")
    lines.append("")

    # ---- 搬运表 + 块表 ----
    lines.append("typedef struct {")
    lines.append("    const char *op;")
    lines.append("    const char *tensor;")
    lines.append("    uint8_t buf;          /* mp_bufs 下标；0xFF = 无分配（仅预算） */")
    lines.append("    uint8_t dir;          /* 0 = load DDR→SPAD；1 = store SPAD→DDR */")
    lines.append("    uint8_t page;         /* 0/1 双缓冲页；0xFF = 单页（偏移 0） */")
    lines.append("    uint8_t n_chunks;")
    lines.append("    uint8_t io_included;  /* 1 = 仅预算条目，驱动不调用 */")
    lines.append("    int32_t pred_cycles;")
    lines.append("    const uint16_t *chunks;")
    lines.append("} mp_move_t;")
    lines.append("")

    for i, m in enumerate(plan.moves):
        n = len(m.chunks)
        vals = ", ".join(f"{c}u" for c in m.chunks) if n else "0u"
        lines.append(f"static const uint16_t mp_chunks_{i}[{max(n, 1)}] = {{ {vals} }};")
    lines.append("")

    nm = len(plan.moves)
    if nm:
        lines.append(f"static const mp_move_t mp_moves[{nm}] = {{")
        for i, m in enumerate(plan.moves):
            bi = buf_idx.get(m.tensor, 0xFF)
            d = 0 if m.direction == "load" else 1
            pg = 0xFF if m.page is None else int(m.page)
            io = 1 if (slot_of.get(m.op) is not None
                       and slot_of[m.op].io_included) else 0
            lines.append(
                f"    {{ {_cstr(m.op)}, {_cstr(m.tensor)}, {bi}u, {d}u, {pg}u, "
                f"{len(m.chunks)}u, {io}u, {int(round(m.pred_cycles))}, mp_chunks_{i} }},")
        lines.append("};")
    else:
        lines.append("static const mp_move_t mp_moves[1] = { { 0, 0, 0u, 0u, 0xFFu, 0u, 1u, 0, 0 } };")
    lines.append(f"#define MP_N_MOVES {nm}u")
    lines.append("")

    # ---- 双缓冲重叠表 ----
    pairs = overlap_pairs(plan)
    lines.append("typedef struct { const char *prefetch_op; const char *during_op; } mp_overlap_t;")
    if pairs:
        lines.append(f"static const mp_overlap_t mp_overlaps[{len(pairs)}] = {{")
        for pf, du in pairs:
            lines.append(f"    {{ {_cstr(pf)}, {_cstr(du)} }},")
        lines.append("};")
    else:
        lines.append("static const mp_overlap_t mp_overlaps[1] = { { 0, 0 } };")
    lines.append(f"#define MP_N_OVERLAPS {len(pairs)}u")
    lines.append("")

    # ---- HAL 原语与搬运驱动 ----
    lines.append("/* ---- HAL 原语（目标 runtime 提供；测试可 mock）---- */")
    for f in HAL_FUNCS:
        lines.append(f"extern {f};")
    lines.append("")
    lines.append("""/* 页 p 的 SPAD 窗口基址（page=0xFF 单页 → 0）：双缓冲两页各占 [0, stride) /
 * [stride, 2*stride)，stride = 每 tile 容量的一半（单页时该值无意义） */
static inline uint32_t mp_move_spad(const mp_move_t *m)
{
    return (m->page == 0xFFu) ? 0u : (uint32_t)m->page * MP_PAGE_STRIDE;
}

/* 第 i 块在张量内的 DDR 字偏移（前 i 块字数之和） */
static inline uint32_t mp_chunk_off(const mp_move_t *m, unsigned i)
{
    uint32_t off = 0u;
    unsigned k;
    for (k = 0; k < i && k < m->n_chunks; k++)
        off += (uint32_t)m->chunks[k];
    return off;
}

/* 张量数据在 DDR arena 里的源指针（buf=0xFF 时返回 0） */
static inline const uint32_t *mp_move_src(const mp_move_t *m, const uint32_t *arena)
{
    return (m->buf == 0xFFu) ? (const uint32_t *)0 : arena + mp_bufs[m->buf].off;
}

/* 单块 DDR→SPAD（同步）：第 i 块（chunks[i] 字，DDR 偏移 mp_chunk_off）
 * 落到该 move 的 SPAD 窗口基址（流式：块间由计算消费，窗口复用）。 */
static int mp_load_chunk(uintptr_t base, const mp_move_t *m, unsigned i,
                         const uint32_t *src)
{
    if (i >= m->n_chunks)
        return -1;
    return cgracc_target_upload(base, mp_move_spad(m),
                                src + mp_chunk_off(m, i),
                                (uint32_t)m->chunks[i]);
}

/* 逐块 DDR→SPAD（同步）：按规划的块表把整个张量流式搬入窗口 */
static int mp_load_move(uintptr_t base, const mp_move_t *m, const uint32_t *src)
{
    unsigned i;
    for (i = 0; i < m->n_chunks; i++)
        if (mp_load_chunk(base, m, i, src))
            return -1;
    return 0;
}

/* 单块 SPAD→DDR（同步） */
static int mp_store_chunk(uintptr_t base, const mp_move_t *m, unsigned i,
                          uint32_t *dst)
{
    if (i >= m->n_chunks)
        return -1;
    return cgracc_target_download(base, mp_move_spad(m),
                                  dst + mp_chunk_off(m, i),
                                  (uint32_t)m->chunks[i]);
}

/* 逐块 SPAD→DDR（同步） */
static int mp_store_move(uintptr_t base, const mp_move_t *m, uint32_t *dst)
{
    unsigned i;
    for (i = 0; i < m->n_chunks; i++)
        if (mp_store_chunk(base, m, i, dst))
            return -1;
    return 0;
}

/* 双缓冲预取（异步）：逐块 upload_async 后立即返回，与另一页上的计算重叠；
 * 用 mp_dma_wait 收敛。 */
static int mp_prefetch_move(uintptr_t base, const mp_move_t *m, const uint32_t *src)
{
    unsigned i;
    for (i = 0; i < m->n_chunks; i++)
        if (cgracc_target_upload_async(base, mp_move_spad(m),
                                       src + mp_chunk_off(m, i),
                                       (uint32_t)m->chunks[i]))
            return -1;
    return 0;
}

/* 异步回写：逐块 download_async；用 mp_dma_wait 收敛。 */
static int mp_fetch_move(uintptr_t base, const mp_move_t *m, uint32_t *dst)
{
    unsigned i;
    for (i = 0; i < m->n_chunks; i++)
        if (cgracc_target_download_async(base, mp_move_spad(m),
                                         dst + mp_chunk_off(m, i),
                                         (uint32_t)m->chunks[i]))
            return -1;
    return 0;
}

static int mp_dma_wait(uintptr_t base)
{
    return cgracc_target_dma_wait(base);
}
""")
    lines.append(f"#endif /* {guard} */")
    return "\n".join(lines) + "\n"


def generate_file(out_path: str, plan: MemPlan, *, guard: str = "",
                  source: str = "") -> int:
    text = emit_header(plan, guard=guard or _guard_for(out_path), source=source)
    p = Path(out_path)
    if str(p.parent) not in ("", "."):
        p.parent.mkdir(parents=True, exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(text.splitlines())


def main(argv: Sequence[str] | None = None) -> int:
    from .archreg import load_arch

    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--spec", required=True, help="workload 描述符 JSON")
    ap.add_argument("--arch", default="", help="target 名（几何取自 target model.yaml）")
    ap.add_argument("--target-path", default="", help="target 插件搜索路径（冒号分隔）")
    ap.add_argument("--out", required=True, help="生成物路径（C 头）")
    ap.add_argument("--spad-words", type=int, default=None)
    ap.add_argument("--tiles", type=int, default=None)
    ap.add_argument("--beat-bits", type=int, default=None)
    ap.add_argument("--max-burst-beats", type=int, default=None)
    ap.add_argument("--no-pipeline", action="store_true", help="关闭双缓冲/预取规划")
    ap.add_argument("--plan-json", default="", help="可选：规划结果 JSON 落盘")
    a = ap.parse_args(argv)

    wl = Workload.load(a.spec)
    model = None
    if a.arch:
        roots = [Path(p) for p in a.target_path.split(":") if p] if a.target_path else None
        model, _ = load_arch(a.arch, roots)
    plan = plan_workload(wl, model, spad_words=a.spad_words, tiles=a.tiles,
                         beat_bits=a.beat_bits, max_burst_beats=a.max_burst_beats,
                         pipeline=not a.no_pipeline)
    n = generate_file(a.out, plan, source=Path(a.spec).name)
    if a.plan_json:
        plan.save(a.plan_json)
    print(f"[cgracc.memplan_gen] {plan.workload}: {len(plan.moves)} moves / "
          f"{len(plan.allocs)} bufs ({n} 行) → {a.out}")
    for msg in plan.issues:
        print(f"[FAIL] {msg}")
    return 1 if plan.issues else 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
