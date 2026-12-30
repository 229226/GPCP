"""S3 代码生成：`SchedPlan` → C 步骤表（事件/屏障 + 异步发起/等待标志）+ 运行器。

生成物**依赖** `memplan_gen` 的生成头（`mp_moves` / `mp_move_t` / `mp_chunk_off` /
`mp_move_spad` / `mp_move_src` 与 HAL 原语声明，先 include 它再 include 本头），
不重复定义表，也不含任何 SoC 寄存器。

- **步骤表** `s3_steps[]`：按调度开工时间排序的任务（kind/flags/move/chunk/page/op +
  预测 start/end）。`flags` 由调度 Gantt 机械推出：
  - `S3_F_ASYNC`：该任务与后续任务在时间上重叠且目标有对应异步能力
    （cgra←`array_async`；load←`dma_upload_async`；store←`dma_download_async`）；
  - `S3_F_WAIT_ARRAY`：开工前先 `ops->wait_array()` 收敛尚未等待的异步阵列任务
    （该步需要阵列结果/阵列资源：cgra 或 store）；
  - `S3_F_WAIT_DMA`：开工前先 `cgracc_target_dma_wait()` 收敛尚未等待的异步 DMA。
- **事件/屏障**：`s3_event_names[]` + `s3_events`（每个事件名）+ 依赖边 `s3_deps[]`
  （step 等待 dep 步）——把调度任务的 waits/signals 事件显式落表，供追踪与校验；
  运行时行为由 flags 驱动。
- **运行器** `s3_run(base, arena, ops)`：顺序执行步骤表；`ops` 提供内核算子钩子
  （`run_cgra(base, op, page, async)` / `run_cpu(base, op)` / `run_dma(base, op)` /
  `wait_array(base)`）；末尾收敛尚未完成的异步阵列/DMA（`S3_TAIL_WAIT_*`）。
"""
from __future__ import annotations

import argparse
import json
from dataclasses import replace
from pathlib import Path
from typing import List, Sequence

from .memplan_gen import _cstr, _guard_for, _ident
from .socsched import SchedPlan

KIND_CODE = {"load": 0, "store": 1, "cgra": 2, "cpu": 3, "dma": 4}
KIND_NAMES = {v: k for k, v in KIND_CODE.items()}


def apply_op_overrides(wl, overrides: dict[str, float]):
    """S6 校准回灌：按 op id 覆盖 workload 算子的 cycles（返回新 Workload）。"""
    if not overrides:
        return wl
    known = {o.id for o in wl.ops}
    missing = sorted(set(overrides) - known)
    if missing:
        raise ValueError(f"校准 op_overrides 含未知算子: {missing}（可用 {sorted(known)}）")
    ops = tuple(
        replace(o, cycles=float(overrides[o.id])) if o.id in overrides else o
        for o in wl.ops)
    return replace(wl, ops=ops)


def match_socsched_calibration(calibration: str | Path | dict, spec_path: str | Path):
    """按 spec 文件名从校准表 socsched 段取条目；无匹配返回 None。"""
    if isinstance(calibration, (str, Path)):
        cal = json.loads(Path(calibration).read_text(encoding="utf-8"))
    else:
        cal = calibration
    for _k, entry in (cal.get("socsched") or {}).items():
        if Path(str(entry.get("spec", ""))).name == Path(spec_path).name:
            return entry
    return None

S3_F_ASYNC = 0x01
S3_F_WAIT_ARRAY = 0x02
S3_F_WAIT_DMA = 0x04


def _first_overlap(plan: SchedPlan, pos: int, order: list[int]) -> bool:
    """该任务之后（按开工序）是否有任务在它结束前开始。"""
    t = plan.tasks[order[pos]]
    for j in order[pos + 1:]:
        if plan.tasks[j].start < t.end - 1e-6:
            return True
    return False


def build_steps(plan: SchedPlan) -> dict:
    """由 `SchedPlan` 推出 C 步骤表所需数据（纯函数，供生成与单测复用）。"""
    caps = plan.caps
    tasks = plan.tasks
    order = sorted(range(len(tasks)), key=lambda i: (tasks[i].start, i))
    pos_of = {ti: pos for pos, ti in enumerate(order)}

    op_names: list[str] = []
    for t in tasks:
        if t.kind in ("cgra", "cpu", "dma") and t.op not in op_names:
            op_names.append(t.op)
    op_idx = {n: i for i, n in enumerate(op_names)}

    inflight = {"array": False, "dma": False}
    inflight_array_op = None            # 尚未收敛的异步阵列任务属于哪个算子
    steps = []
    for pos, ti in enumerate(order):
        t = tasks[ti]
        flags = 0
        # cgra 需要阵列空闲；store 只等「本算子」的阵列结果（别的算子在自己页上
        # 异步运行不构成阻塞——它的 compute 是排队在阵列上、由先前的 wait 保证的）
        if t.kind == "cgra" and inflight["array"]:
            flags |= S3_F_WAIT_ARRAY
            inflight["array"] = False
            inflight_array_op = None
        elif (t.kind == "store" and inflight["array"]
              and inflight_array_op == t.op):
            flags |= S3_F_WAIT_ARRAY
            inflight["array"] = False
            inflight_array_op = None
        if t.kind in ("load", "store") and inflight["dma"]:
            flags |= S3_F_WAIT_DMA
            inflight["dma"] = False
        if t.kind == "cgra":
            can_async = bool(caps.get("array_async", False))
        elif t.kind == "load":
            can_async = bool(caps.get("dma_upload_async", False))
        elif t.kind == "store":
            can_async = bool(caps.get("dma_download_async", False))
        else:
            can_async = False
        if can_async and _first_overlap(plan, pos, order):
            flags |= S3_F_ASYNC
        if flags & S3_F_ASYNC:
            if t.kind == "cgra":
                inflight["array"] = True
                inflight_array_op = t.op
            elif t.kind in ("load", "store"):
                inflight["dma"] = True
        has_move = t.kind in ("load", "store")
        has_op = t.kind in ("cgra", "cpu", "dma")
        steps.append({
            "task": t,
            "kind": KIND_CODE[t.kind],
            "flags": flags,
            "move": t.move if has_move else 0xFF,
            "chunk": t.chunk if has_move else 0,
            "page": t.page if t.page is not None else 0xFF,
            "op": op_idx[t.op] if has_op else 0xFF,
            "start": t.start,
            "end": t.end,
        })
    tail = (S3_F_WAIT_ARRAY if inflight["array"] else 0) | \
           (S3_F_WAIT_DMA if inflight["dma"] else 0)

    # 事件表 + 依赖边
    events: list[str] = []
    for t in tasks:
        for ev in list(t.signals) + list(t.waits):
            if ev not in events:
                events.append(ev)
    ev_id = {e: i for i, e in enumerate(events)}
    deps = []
    sig_idx: dict[str, list[int]] = {}
    for i, t in enumerate(tasks):
        for ev in t.signals:
            sig_idx.setdefault(ev, []).append(i)
    for i in order:                      # 按步骤序输出（稳定）
        t = tasks[i]
        for ev in t.waits:
            for j in sig_idx.get(ev, []):
                if j != i:
                    deps.append((pos_of[i], pos_of[j], ev_id[ev]))
    return {"steps": steps, "events": events, "deps": deps, "tail": tail,
            "op_names": op_names, "order": order, "pos_of": pos_of}


def emit_header(plan: SchedPlan, *, guard: str = "CGRA_S3_SCHED_INC",
                source: str = "", cal_note: str = "") -> str:
    """把 `SchedPlan` 渲染成 C 头（步骤表 + 事件/依赖表 + `s3_run()`）。"""
    info = build_steps(plan)
    steps = info["steps"]
    events = info["events"]
    deps = info["deps"]
    caps = plan.caps
    n = len(steps)

    lines: List[str] = [
        "/* 生成物：cgracc.socsched_gen —— SchedPlan（全 SoC 任务图调度）→ C 步骤表 + 运行器。",
        " * 勿手改；重生成：",
        " *   python3 -m cgracc.socsched_gen --spec <workload.json> --arch <target> \\",
        " *       --target-path <dir> --out <此文件>",
    ]
    if source:
        lines.append(f" * 来源：{source}")
    lines.append(f" * workload={plan.workload}  target={plan.target or '-'}")
    lines.append(f" * caps: array_async={int(caps.get('array_async', 0))} "
                 f"upload_async={int(caps.get('dma_upload_async', 0))} "
                 f"download_async={int(caps.get('dma_download_async', 0))} "
                 f"dma_channels={caps.get('dma_channels', 1)} "
                 f"cgra_launch={caps.get('cgra_launch_cyc', 0):.0f} "
                 f"dma_issue={caps.get('dma_issue_cyc', 0):.0f}")
    lines.append(f" * 预测：makespan={plan.makespan:.0f} serial={plan.serial_cycles:.0f} "
                 f"overlap_saved={plan.overlap_saved:.0f}")
    if cal_note:
        lines.append(f" * 校准回灌（S6 configs/calibration.json）：{cal_note}")
    has_moves = any(s["kind"] in (KIND_CODE["load"], KIND_CODE["store"])
                    for s in steps)
    if has_moves:
        lines.append(" * 依赖：先 include memplan_gen 生成头（mp_moves / mp_chunk_off / "
                     "mp_move_spad / mp_move_src / HAL 声明），再 include 本头。")
    else:
        lines.append(" * 自包含：本调度不含搬运步骤（load/store），不依赖 memplan_gen 头。")
    lines.append(" * 约定：s3_steps[] 按调度开工时间排序；S3_F_ASYNC 非阻塞发起，"
                 "S3_F_WAIT_ARRAY/WAIT_DMA 为事件屏障。")
    lines.append(" */")
    lines.append(f"#ifndef {guard}")
    lines.append(f"#define {guard}")
    lines.append("")
    lines.append("#include <stdint.h>")
    lines.append("")
    lines += [
        f"#define S3_WORKLOAD {_cstr(plan.workload)}",
        f"#define S3_N_STEPS {n}u",
        f"#define S3_N_EVENTS {len(events)}u",
        f"#define S3_N_DEPS {len(deps)}u",
        f"#define S3_PRED_MAKESPAN {int(round(plan.makespan))}",
        f"#define S3_PRED_SERIAL {int(round(plan.serial_cycles))}",
        f"#define S3_PRED_SAVED {int(round(plan.overlap_saved))}",
        f"#define S3_CGRA_LAUNCH_CYC {int(round(float(caps.get('cgra_launch_cyc', 0.0))))}",
        f"#define S3_DMA_ISSUE_CYC {int(round(float(caps.get('dma_issue_cyc', 0.0))))}",
        f"#define S3_TAIL_WAIT_ARRAY {1 if (info['tail'] & S3_F_WAIT_ARRAY) else 0}",
        f"#define S3_TAIL_WAIT_DMA {1 if (info['tail'] & S3_F_WAIT_DMA) else 0}",
        "",
        f"#define S3_KIND_LOAD {KIND_CODE['load']}u",
        f"#define S3_KIND_STORE {KIND_CODE['store']}u",
        f"#define S3_KIND_CGRA {KIND_CODE['cgra']}u",
        f"#define S3_KIND_CPU {KIND_CODE['cpu']}u",
        f"#define S3_KIND_DMA {KIND_CODE['dma']}u",
        "",
        f"#define S3_F_ASYNC 0x{S3_F_ASYNC:02X}u       /* 非阻塞发起（阵列 run_async / DMA async） */",
        f"#define S3_F_WAIT_ARRAY 0x{S3_F_WAIT_ARRAY:02X}u  /* 开工前先 wait_array() */",
        f"#define S3_F_WAIT_DMA 0x{S3_F_WAIT_DMA:02X}u    /* 开工前先 dma_wait() */",
        "",
    ]

    # ---- 事件名表 ----
    used_ident: set[str] = set()
    for i, ev in enumerate(events):
        ident = "S3_EV_" + _ident(ev)
        if ident in used_ident:
            ident = f"{ident}__{i}"
        used_ident.add(ident)
        lines.append(f"#define {ident} {i}u   /* {ev} */")
    if events:
        lines.append("static const char *const s3_events[] = {")
        for ev in events:
            lines.append(f"    {_cstr(ev)},")
        lines.append("};")
    else:
        lines.append('static const char *const s3_events[1] = { "" };')
    lines.append("")

    # ---- 算子名表 ----
    ops = info["op_names"]
    if ops:
        lines.append(f"#define S3_N_OPS {len(ops)}u")
        lines.append("static const char *const s3_op_names[] = {")
        for nm in ops:
            lines.append(f"    {_cstr(nm)},")
        lines.append("};")
    else:
        lines.append("#define S3_N_OPS 0u")
        lines.append('static const char *const s3_op_names[1] = { "" };')
    lines.append("")

    # ---- 步骤表 ----
    lines += [
        "typedef struct {",
        "    uint8_t kind;      /* S3_KIND_* */",
        "    uint8_t flags;     /* S3_F_* */",
        "    uint8_t move;      /* load/store: mp_moves 下标；否则 0xFF */",
        "    uint8_t chunk;     /* load/store: 块号 */",
        "    uint8_t page;      /* 双缓冲页 0/1；0xFF = 无 */",
        "    uint8_t op;        /* cgra/cpu/dma: s3_op_names 下标；否则 0xFF */",
        "    uint16_t pad;",
        "    uint32_t start;    /* 调度预测开始拍 */",
        "    uint32_t end;      /* 调度预测结束拍 */",
        "} s3_step_t;",
        "",
    ]
    if n:
        lines.append(f"static const s3_step_t s3_steps[{n}] = {{")
        for s in steps:
            lines.append(
                f"    {{ {s['kind']}u, 0x{s['flags']:02X}u, {s['move']}u, {s['chunk']}u, "
                f"{s['page']}u, {s['op']}u, 0u, {int(round(s['start']))}u, "
                f"{int(round(s['end']))}u }},")
        lines.append("};")
    else:
        lines.append("static const s3_step_t s3_steps[1] = "
                     "{ { 0u, 0u, 0xFFu, 0u, 0xFFu, 0xFFu, 0u, 0u, 0u } };")
    lines.append("")

    # ---- 依赖（事件）边表 ----
    lines += [
        "typedef struct { uint16_t step; uint16_t dep; uint16_t ev; } s3_dep_t;",
    ]
    if deps:
        lines.append(f"static const s3_dep_t s3_deps[{len(deps)}] = {{")
        for (si, dj, evi) in deps:
            lines.append(f"    {{ {si}, {dj}, {evi} }},")
        lines.append("};")
    else:
        lines.append("static const s3_dep_t s3_deps[1] = { { 0u, 0u, 0u } };")
    lines.append("")

    # ---- 运行器 ----
    need_dma_wait = (has_moves
                     or any(s["flags"] & S3_F_WAIT_DMA for s in steps)
                     or bool(info["tail"] & S3_F_WAIT_DMA))
    lines.append("""/* 目标侧内核钩子（整合方实现；测试可 mock）：
 *   run_cgra(base, op, page, async)：async=1 非阻塞启动（如 run_row_async），async=0 同步跑完；
 *   run_cpu(base, op) / run_dma(base, op)：CPU / DMA 算子（engine=dma）；
 *   wait_array(base)：收敛异步阵列（array_wait）。 */
typedef struct {
    int (*run_cgra)(uintptr_t base, unsigned op, int page, int async);
    int (*run_cpu)(uintptr_t base, unsigned op);
    int (*run_dma)(uintptr_t base, unsigned op);
    int (*wait_array)(uintptr_t base);
} s3_ops_t;
""")
    if need_dma_wait and not has_moves:
        lines.append("extern int cgracc_target_dma_wait(uintptr_t base);")
        lines.append("")
    lines.append("int s3_run(uintptr_t base, const uint32_t *arena, const s3_ops_t *ops)")
    lines.append("{")
    lines.append("    unsigned i;")
    lines.append("    (void)arena;")
    lines.append("    (void)ops;")
    lines.append("    for (i = 0; i < S3_N_STEPS; i++) {")
    lines.append("        const s3_step_t *s = &s3_steps[i];")
    lines.append("        if (s->flags & S3_F_WAIT_ARRAY) {")
    lines.append("            if (!ops || !ops->wait_array || ops->wait_array(base))")
    lines.append("                return -1;")
    lines.append("        }")
    if need_dma_wait:
        lines.append("        if (s->flags & S3_F_WAIT_DMA) {")
        lines.append("            if (cgracc_target_dma_wait(base))")
        lines.append("                return -1;")
        lines.append("        }")
    lines.append("        switch (s->kind) {")
    if has_moves:
        lines.append("""        case S3_KIND_LOAD: {
            const mp_move_t *m = &mp_moves[s->move];
            uint32_t off = mp_chunk_off(m, s->chunk);
            uint32_t nw = (uint32_t)m->chunks[s->chunk];
            uint32_t spad = mp_move_spad(m);
            const uint32_t *src = mp_move_src(m, arena) + off;
            int rc;
            if (s->flags & S3_F_ASYNC)
                rc = cgracc_target_upload_async(base, spad, src, nw);
            else
                rc = cgracc_target_upload(base, spad, src, nw);
            if (rc)
                return -1;
            break;
        }
        case S3_KIND_STORE: {
            const mp_move_t *m = &mp_moves[s->move];
            uint32_t off = mp_chunk_off(m, s->chunk);
            uint32_t nw = (uint32_t)m->chunks[s->chunk];
            uint32_t spad = mp_move_spad(m);
            uint32_t *dst = (uint32_t *)arena + mp_bufs[m->buf].off + off;
            int rc;
            if (s->flags & S3_F_ASYNC)
                rc = cgracc_target_download_async(base, spad, dst, nw);
            else
                rc = cgracc_target_download(base, spad, dst, nw);
            if (rc)
                return -1;
            break;
        }
""")
    lines.append("""        case S3_KIND_CGRA:
            if (!ops || !ops->run_cgra
                || ops->run_cgra(base, s->op, (int)s->page,
                                 (s->flags & S3_F_ASYNC) ? 1 : 0))
                return -1;
            break;
        case S3_KIND_CPU:
            if (!ops || !ops->run_cpu || ops->run_cpu(base, s->op))
                return -1;
            break;
        case S3_KIND_DMA:
            if (!ops || !ops->run_dma || ops->run_dma(base, s->op))
                return -1;
            break;
        default:
            return -1;
        }
    }
    if (S3_TAIL_WAIT_ARRAY) {
        if (!ops || !ops->wait_array || ops->wait_array(base))
            return -1;
    }
""")
    if need_dma_wait:
        lines.append("""    if (S3_TAIL_WAIT_DMA) {
        if (cgracc_target_dma_wait(base))
            return -1;
    }
""")
    lines.append("    return 0;")
    lines.append("}")
    lines.append("")
    lines.append(f"#endif /* {guard} */")
    return "\n".join(lines) + "\n"


def generate_file(out_path: str, plan: SchedPlan, *, guard: str = "",
                  source: str = "", cal_note: str = "") -> int:
    text = emit_header(plan, guard=guard or _guard_for(out_path), source=source,
                       cal_note=cal_note)
    p = Path(out_path)
    if str(p.parent) not in ("", "."):
        p.parent.mkdir(parents=True, exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(text.splitlines())


def main(argv: Sequence[str] | None = None) -> int:
    from .archreg import load_arch
    from .ir.workload import Workload
    from .socsched import plan_schedule

    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--spec", required=True, help="workload 描述符 JSON")
    ap.add_argument("--arch", default="", help="target 名（能力/几何取自 target model.yaml）")
    ap.add_argument("--target-path", default="", help="target 插件搜索路径（冒号分隔）")
    ap.add_argument("--out", required=True, help="生成物路径（C 头）")
    ap.add_argument("--spad-words", type=int, default=None)
    ap.add_argument("--tiles", type=int, default=None)
    ap.add_argument("--beat-bits", type=int, default=None)
    ap.add_argument("--max-burst-beats", type=int, default=None)
    ap.add_argument("--no-async", action="store_true", help="关闭全部异步能力（同步调度）")
    ap.add_argument("--sched-json", default="", help="可选：调度结果 JSON 落盘")
    ap.add_argument("--calibration", default="",
                    help="可选：S6 校准表 JSON（按 spec 匹配 socsched 条目覆盖算子 cycles）")
    a = ap.parse_args(argv)

    wl = Workload.load(a.spec)
    cal_note = ""
    if a.calibration:
        entry = match_socsched_calibration(a.calibration, a.spec)
        if entry is None:
            print(f"[FAIL] 校准表无匹配 spec={Path(a.spec).name} 的 socsched 条目")
            return 1
        ov = dict(entry.get("op_overrides") or {})
        before = {o.id: o.cycles for o in wl.ops if o.id in ov}
        try:
            wl = apply_op_overrides(wl, ov)
        except ValueError as e:
            print(f"[FAIL] {e}")
            return 1
        cal_note = ", ".join(
            f"{k}: {before.get(k, '?'):g} -> {float(ov[k]):g}" for k in sorted(ov))
    model = None
    if a.arch:
        roots = [Path(p) for p in a.target_path.split(":") if p] if a.target_path else None
        model, _ = load_arch(a.arch, roots)
    cap_over: dict = {}
    if a.no_async:
        cap_over = dict(array_async=False, dma_upload_async=False,
                        dma_download_async=False, dma_channels=1)
    geom = (a.spad_words is not None or a.tiles is not None
            or a.beat_bits is not None or a.max_burst_beats is not None)
    try:
        if geom or model is None:
            from .memplan import plan_workload
            mp = plan_workload(wl, model, spad_words=a.spad_words, tiles=a.tiles,
                               beat_bits=a.beat_bits,
                               max_burst_beats=a.max_burst_beats)
            plan = plan_schedule(wl, model, memplan=mp, **cap_over)
        else:
            plan = plan_schedule(wl, model, **cap_over)
    except ValueError as e:
        print(f"[FAIL] {e}")
        return 1
    n = generate_file(a.out, plan, source=Path(a.spec).name, cal_note=cal_note)
    if a.sched_json:
        plan.save(a.sched_json)
    print(f"[cgracc.socsched_gen] {plan.workload}: {plan.n_tasks} tasks / "
          f"makespan {plan.makespan:,.0f} (serial {plan.serial_cycles:,.0f}) "
          f"({n} 行) → {a.out}"
          + (f"  [cal: {cal_note}]" if cal_note else ""))
    for msg in plan.issues:
        print(f"[FAIL] {msg}")
    return 1 if plan.issues else 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
