"""S4：描述符运行时 + 动态 shape（CB-11）。

把一组**同一内核、不同 shape**（多码长 / 多 Zc / 多 PRB）的运行参数收敛成
「**描述符注册表 + 运行期任务图调度器**」并生成 C 头：驱动/bench 不再为每个
shape 写专用代码或编不同镜像，运行期按 shape 键（码长 `n` / `Zc`）查表取
描述符与推导尺寸即可。

本模块（`cgracc.rtdesc`）：

- **规格**：`workloads/wifi_ldpc_shapes.json` —— 每个 shape 只给最小元数据
  （`z`、每层边数 `layer_deg`、基图/表头名），**推导量由编译器算**：
  ``chunk_rows = ceil(z/row_align)*row_align``、``groups = mb*ceil(z/row_align)``、
  ``msg_words = sum(layer_deg)*chunk_rows``、``e = sum(layer_deg)*z``、
  ``est_cycles_per_iter = groups*kernel_cycles``；`expect` 与已生成 lane 头里的
  宏交叉校验（防止规格与表脱节）。
- **校验**：`n == nb*z`、`len(layer_deg) == mb`、`deg <= kernel.lanes`、
  id/n/z 唯一、expect 一致；任何不合规抛 `ValueError`（带出全部原因）。
- **生成**：`emit_header(reg)` → 自包含 C 头：
  * `rd_shape_t` / `rd_shapes[]`（动态 shape 注册表；含描述符指针、基图指针、
    推导尺寸与调度估算）；
  * `rd_find_n(n)` / `rd_find_z(z)` 运行期查表（未知 shape 返回 0）；
  * `rd_decode(sh, ...)` 单一下发口（调 `run_symbol`：本环境为
    `wl_tiled_rg_decode(desc, llr, msg, max_iter, cw, n, syndrome_ok)`）；
  * **运行期任务图调度器**（`rd_job_t` / `rd_worker_t` / `rd_sched_t` +
    `rd_sched_init/plan/exec`）：job 以 `shape_n` 在运行期解析描述符；`deps`
    事件位图表达依赖；`plan` 用 worker 估时代价做「最早完成 + 最少负载」
    分配（负载均衡），`exec` 按规划顺序经 `worker->run` 同步执行。
- CLI：``python3 -m cgracc.rtdesc --spec ... --out ...``。

首例（S4）：WiFi LDPC 三码长 N648/N1296/N1944（Z=27/54/81）共用同一
`ldpcbig` 内核链与同一 IMEM 常驻，切换 shape 只换描述符（registry 生成到
`wlbench_cgra/core/rtdesc_wifi_ldpc.h`），单镜像多 shape bit-exact 门禁。
"""
from __future__ import annotations

import argparse
import json
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Sequence

from .ldpc_rg import post_burst_flags


@dataclass(frozen=True)
class KernelSpec:
    """跨 shape 共用的内核对齐/启动参数（生成描述符时原样落到 `desc_type`）。"""

    lanes: int = 8
    tdst: int = 128
    kernel_row: int = 0
    kernel_cycles: int = 353
    kernel_deg: int = 8
    msg_burst: int = 1


@dataclass(frozen=True)
class ShapeSpec:
    """一个具体 shape（码长/Zc）的原始元数据（其余字段由编译器推导）。"""

    id: str
    n: int
    z: int
    layer_deg: tuple[int, ...]
    tables_header: str
    table_prefix: str
    desc_symbol: str
    base_header: str
    base_symbol: str
    expect: tuple[tuple[str, int], ...] = ()

    def expect_dict(self) -> dict[str, int]:
        return dict(self.expect)


@dataclass(frozen=True)
class ResolvedShape:
    """校验 + 推导后的 shape（注册表里的最终一行）。"""

    spec: ShapeSpec
    mb: int
    nb: int
    chunk_rows: int
    groups: int
    msg_words: int
    e: int
    est_cycles_per_iter: int

    # 便捷视图
    @property
    def id(self) -> str:
        return self.spec.id

    @property
    def n(self) -> int:
        return self.spec.n

    @property
    def z(self) -> int:
        return self.spec.z

    @property
    def desc_expr(self) -> str:
        """运行期描述符指针表达式（指向生成的 desc 或外部 desc 符号）。"""
        if self.spec.desc_symbol:
            return f"&{self.spec.desc_symbol}"
        return f"&rd_desc_{self.spec.id}"


@dataclass(frozen=True)
class ShapeRegistry:
    """编译期描述符注册表（动态 shape 的真相源）。"""

    name: str
    guard: str
    title: str
    run_symbol: str
    desc_type: str
    mb: int
    nb: int
    row_align: int
    kernel: KernelSpec
    base_undef: tuple[str, ...]
    shapes: tuple[ResolvedShape, ...]
    source: str = ""
    #: S6 校准回灌：调度估算校准式 `groups*(a_x10 + b_x10*iter)/10`（a/b 放大 10 倍，
    #: 由 `configs/calibration.json` 的 `rtdesc` 条目实测拟合）；None = 未校准（旧行为）。
    est_calibration: tuple[int, int] | None = None
    #: C12 起 per-shape 校准（H-07 后各码长每组拍数分叉）：n -> (a_x10, b_x10)；
    #: 非 None 时优先于 est_calibration（rd_shapes[] 按 shape.n 取各自的 a/b）。
    est_calibration_by_n: dict[int, tuple[int, int]] | None = None

    def by_id(self, sid: str) -> ResolvedShape:
        for s in self.shapes:
            if s.id == sid:
                return s
        raise KeyError(sid)

    @property
    def max_n(self) -> int:
        return max(s.n for s in self.shapes)

    @property
    def max_msg_words(self) -> int:
        return max(s.msg_words for s in self.shapes)

    @property
    def max_e(self) -> int:
        return max(s.e for s in self.shapes)

    def summary(self) -> str:
        lines = [f"rtdesc {self.name}: {len(self.shapes)} shape(s) "
                 f"mb={self.mb} nb={self.nb} align={self.row_align} "
                 f"kernel={self.kernel.kernel_cycles}cyc/{self.kernel.kernel_deg}deg"]
        for s in self.shapes:
            desc = s.spec.desc_symbol or f"(生成 rd_desc_{s.id})"
            lines.append(
                f"  {s.id:<6} n={s.n:<5} z={s.z:<3} groups={s.groups:<3} "
                f"chunk={s.chunk_rows:<3} msg_words={s.msg_words:<5} e={s.e:<5} "
                f"est={s.est_cycles_per_iter:<6} desc={desc}")
        return "\n".join(lines)


def _resolve_shape(spec: ShapeSpec, mb: int, nb: int, row_align: int,
                   kernel: KernelSpec) -> ResolvedShape:
    problems: list[str] = []
    if spec.n <= 0 or spec.z <= 0:
        problems.append(f"{spec.id}: n/z 必须为正（n={spec.n}, z={spec.z}）")
    if spec.n != nb * spec.z:
        problems.append(f"{spec.id}: n({spec.n}) != nb*z({nb}*{spec.z}={nb * spec.z})")
    if len(spec.layer_deg) != mb:
        problems.append(f"{spec.id}: layer_deg 长度 {len(spec.layer_deg)} != mb({mb})")
    if any(d < 0 for d in spec.layer_deg):
        problems.append(f"{spec.id}: layer_deg 不允许负值")
    if any(d > kernel.lanes for d in spec.layer_deg):
        problems.append(f"{spec.id}: layer_deg 超过内核对齐 lane 数（{kernel.lanes}）")
    if row_align <= 0 or (row_align & (row_align - 1)):
        problems.append(f"{spec.id}: row_align={row_align} 必须是 2 的幂")
    if kernel.kernel_cycles <= 0:
        problems.append("kernel.kernel_cycles 必须为正")

    z = spec.z
    chunks = (z + row_align - 1) // row_align if row_align > 0 else 0
    chunk_rows = chunks * row_align
    groups = mb * chunks
    deg_sum = sum(spec.layer_deg)
    msg_words = deg_sum * chunk_rows
    e = deg_sum * z
    est = groups * kernel.kernel_cycles

    expect = spec.expect_dict()
    for key, got in (("groups", groups), ("msg_words", msg_words), ("e", e),
                     ("chunk_rows", chunk_rows)):
        if key in expect and expect[key] != got:
            problems.append(
                f"{spec.id}: 推导 {key}={got} 与 expect {key}={expect[key]} 不一致"
                "（规格与生成表脱节？）")
    unknown = sorted(set(expect) - {"groups", "msg_words", "e", "chunk_rows"})
    if unknown:
        problems.append(f"{spec.id}: expect 含未知字段 {unknown}")

    if problems:
        raise ValueError("; ".join(problems))
    return ResolvedShape(spec=spec, mb=mb, nb=nb, chunk_rows=chunk_rows,
                         groups=groups, msg_words=msg_words, e=e,
                         est_cycles_per_iter=est)


def registry_from_dict(d: dict[str, Any], source: str = "") -> ShapeRegistry:
    """从规格 dict 构建并校验注册表（错误汇总为 ValueError）。"""
    try:
        name = str(d["name"])
        guard = str(d["guard"])
        title = str(d.get("title", name))
        run_symbol = str(d["run_symbol"])
        desc_type = str(d.get("desc_type", "wl_tiled_rg_desc_t"))
        mb = int(d["mb"])
        nb = int(d["nb"])
        row_align = int(d.get("row_align", 16))
        kd = d.get("kernel", {})
        kernel = KernelSpec(
            lanes=int(kd.get("lanes", 8)), tdst=int(kd.get("tdst", 128)),
            kernel_row=int(kd.get("kernel_row", 0)),
            kernel_cycles=int(kd.get("kernel_cycles", 353)),
            kernel_deg=int(kd.get("kernel_deg", 8)),
            msg_burst=int(kd.get("msg_burst", 1)))
        base_undef = tuple(str(x) for x in d.get("base_undef", ()))
        shapes = [
            ShapeSpec(
                id=str(s["id"]), n=int(s["n"]), z=int(s["z"]),
                layer_deg=tuple(int(x) for x in s["layer_deg"]),
                tables_header=str(s["tables_header"]),
                table_prefix=str(s["table_prefix"]),
                desc_symbol=str(s.get("desc_symbol", "") or ""),
                base_header=str(s["base_header"]),
                base_symbol=str(s["base_symbol"]),
                expect=tuple(sorted((str(k), int(v))
                                    for k, v in (s.get("expect") or {}).items())))
            for s in d["shapes"]
        ]
    except (KeyError, TypeError, ValueError) as e:
        raise ValueError(f"规格字段缺失/类型错误: {e}") from e

    problems: list[str] = []
    if mb <= 0 or nb <= 0:
        problems.append(f"mb/nb 必须为正（mb={mb}, nb={nb}）")
    if not shapes:
        problems.append("shapes 不能为空")
    for field, vals in (("id", [s.id for s in shapes]),
                        ("n", [s.n for s in shapes]),
                        ("z", [s.z for s in shapes])):
        dup = sorted({v for v in vals if vals.count(v) > 1}, key=str)
        if dup:
            problems.append(f"shapes 的 {field} 重复: {dup}")

    resolved: list[ResolvedShape] = []
    for spec in shapes:
        try:
            resolved.append(_resolve_shape(spec, mb, nb, row_align, kernel))
        except ValueError as e:
            problems.append(str(e))
    if problems:
        raise ValueError(" | ".join(problems))

    shapes_t = tuple(resolved)
    # 表/描述符符号不得冲突（同一 TU include 所有 lane 头）
    for field in ("tables_header", "base_header", "desc_symbol", "table_prefix"):
        vals = [getattr(s.spec, field) for s in shapes_t if getattr(s.spec, field)]
        dup = sorted({v for v in vals if vals.count(v) > 1})
        if dup:
            raise ValueError(f"shapes 的 {field} 重复: {dup}")
    return ShapeRegistry(name=name, guard=guard, title=title, run_symbol=run_symbol,
                         desc_type=desc_type, mb=mb, nb=nb, row_align=row_align,
                         kernel=kernel, base_undef=base_undef, shapes=shapes_t,
                         source=source)


def _match_calibration(calibration: Any, spec_name: str) -> dict | None:
    """从校准表（dict 或路径）里取与 spec 文件名匹配的 rtdesc 条目。"""
    if calibration is None:
        return None
    if isinstance(calibration, (str, Path)):
        calibration = json.loads(Path(calibration).read_text(encoding="utf-8"))
    for _key, entry in (calibration.get("rtdesc") or {}).items():
        if Path(str(entry.get("spec", ""))).name == spec_name:
            return entry
    return None


def apply_rtdesc_calibration(reg: ShapeRegistry, entry: dict) -> ShapeRegistry:
    """把校准表条目注入注册表（S6 回灌；不改推导字段）。

    entry 带 ``per_shape``（C12 起按码长拟合，n 字符串键 → a_x10/b_x10）时按
    shape.n 注入 ``est_calibration_by_n``；否则旧全局 ``a_x10/b_x10``。
    """
    from dataclasses import replace

    ps = entry.get("per_shape")
    if ps:
        by_n: dict[int, tuple[int, int]] = {}
        for k, row in ps.items():
            a, b = int(row["a_x10"]), int(row["b_x10"])
            if a < 0 or b <= 0:
                raise ValueError(f"rtdesc 校准参数非法（n={k}）: a_x10={a}, b_x10={b}")
            by_n[int(k)] = (a, b)
        return replace(reg, est_calibration_by_n=by_n)
    if "a_x10" not in entry or "b_x10" not in entry:
        raise ValueError("rtdesc 校准条目缺 a_x10/b_x10")
    a, b = int(entry["a_x10"]), int(entry["b_x10"])
    if a < 0 or b <= 0:
        raise ValueError(f"rtdesc 校准参数非法: a_x10={a}, b_x10={b}")
    return replace(reg, est_calibration=(a, b))


def load_spec(path: str | Path, calibration: Any = None) -> ShapeRegistry:
    p = Path(path)
    d = json.loads(p.read_text(encoding="utf-8"))
    reg = registry_from_dict(d, source=p.name)
    if calibration is not None:
        entry = _match_calibration(calibration, p.name)
        if entry is None:
            raise ValueError(f"校准表无匹配 spec={p.name} 的 rtdesc 条目")
        reg = apply_rtdesc_calibration(reg, entry)
    return reg


def validate(reg: ShapeRegistry) -> list[str]:
    """已构建注册表的二次检查（通常为空；供 CLI/测试断言用）。"""
    issues: list[str] = []
    seen: set[int] = set()
    for s in reg.shapes:
        if s.n in seen:
            issues.append(f"shape n={s.n} 重复")
        seen.add(s.n)
        if not s.spec.tables_header or not s.spec.base_header:
            issues.append(f"{s.id}: 缺 tables_header/base_header")
    return issues


# ---------------------------------------------------------------------------
# C 代码生成
# ---------------------------------------------------------------------------

_SCHED_RUNTIME = r"""
/* ===== 运行期任务图调度器（动态 shape；单线程协同模型） =====
 *
 * rd_sched_plan：按 job 的 deps 事件位图做依赖就绪判定，再按 worker 的
 *   估时代价 ``est(shape, max_iter)`` 做「最早完成 + 最少负载」分配
 *   （worker_finish 模拟各 worker 虚拟时间），产出执行顺序与各 job 虚拟完成时间；
 *   deps 成环/坏依赖返回 -1。
 * rd_sched_exec：按规划顺序经 ``worker->run(ctx, shape, job)`` 同步执行；
 *   worker 提供 now 钩子时记录实测拍数。
 * 该运行时只依赖 <stdint.h>（无 libc），可在裸机/仿真/host 测试复用。 */
#define RD_SCHED_MAX_JOBS 16u
#define RD_SCHED_MAX_WORKERS 4u

typedef struct rd_job {
    const char *name;            /* 调试名（可空） */
    uint32_t shape_n;            /* 动态 shape 键：运行期按码长选描述符 */
    const rd_shape_t *shape;     /* 解析结果（init 时填；也可预先直给） */
    int32_t *llr;
    int32_t *msg;
    uint32_t msg_cap_words;      /* msg 缓冲容量（字；0=不检查），< msg_words 拒绝 */
    uint8_t *cw;
    int max_iter;
    uint32_t deps;               /* 事件位图：bit i = 等 job i 完成 */
    void *arg;                   /* worker/整合方私有（如 golden 描述） */
    /* 调度/执行输出 */
    uint32_t worker;             /* 分配的 worker 号 */
    uint32_t vfinish;            /* 规划虚拟完成时间（拍） */
    uint32_t cycles;             /* 实测拍数（worker 或 now 钩子填） */
    int n_iter;
    int done;
} rd_job_t;

typedef struct rd_worker {
    const char *name;
    uint32_t (*est)(const rd_shape_t *shape, int max_iter);
    int (*run)(void *ctx, const rd_shape_t *shape, rd_job_t *job);
    uint32_t (*now)(void *ctx);
    void *ctx;
} rd_worker_t;

typedef struct rd_sched {
    rd_job_t *jobs;
    uint32_t n_jobs;
    const rd_worker_t *workers;
    uint32_t n_workers;
    uint32_t plan[RD_SCHED_MAX_JOBS];
    uint32_t worker_finish[RD_SCHED_MAX_WORKERS];
    uint32_t makespan_est;
} rd_sched_t;

@@RD_JOB_EST@@

static inline int rd_sched_init(rd_sched_t *s, rd_job_t *jobs, uint32_t n_jobs,
                                const rd_worker_t *workers, uint32_t n_workers)
{
    uint32_t i;
    if (!s || !jobs || n_jobs == 0u || n_jobs > RD_SCHED_MAX_JOBS)
        return -1;
    if (!workers || n_workers == 0u || n_workers > RD_SCHED_MAX_WORKERS)
        return -1;
    s->jobs = jobs;
    s->n_jobs = n_jobs;
    s->workers = workers;
    s->n_workers = n_workers;
    s->makespan_est = 0u;
    for (i = 0; i < n_jobs; i++) {
        rd_job_t *j = &jobs[i];
        if (j->shape_n) {
            j->shape = rd_find_n(j->shape_n);   /* shape_n 为运行期权威键 */
            if (!j->shape)
                return -1;           /* 未知 shape：运行期拒绝（无对应描述符） */
        }
        if (!j->shape || !j->shape->desc)
            return -1;
        if (j->max_iter < 1)
            j->max_iter = 1;
        if (j->msg && j->msg_cap_words && j->msg_cap_words < j->shape->msg_words)
            return -1;               /* 缓冲小于描述符要求（动态 shape 边界） */
        if (j->deps & ~((1u << n_jobs) - 1u))
            return -1;               /* 依赖越界 */
        j->worker = 0u;
        j->vfinish = 0u;
        j->cycles = 0u;
        j->n_iter = 0;
        j->done = 0;
    }
    return 0;
}

static inline int rd_sched_plan(rd_sched_t *s)
{
    uint32_t i, w, step;
    uint32_t scheduled[RD_SCHED_MAX_JOBS];
    uint32_t finish[RD_SCHED_MAX_JOBS];
    if (!s || !s->jobs)
        return -1;
    for (i = 0; i < s->n_jobs; i++) {
        scheduled[i] = 0u;
        finish[i] = 0u;
    }
    for (w = 0; w < s->n_workers; w++)
        s->worker_finish[w] = 0u;
    s->makespan_est = 0u;
    for (step = 0; step < s->n_jobs; step++) {
        int best = -1;
        uint32_t best_w = 0u;
        uint32_t best_finish = 0xFFFFFFFFu;
        for (i = 0; i < s->n_jobs; i++) {
            uint32_t ready_at = 0u;
            uint32_t d, blocked = 0u;
            if (scheduled[i])
                continue;
            for (d = 0; d < s->n_jobs; d++) {
                if (s->jobs[i].deps & (1u << d)) {
                    if (!scheduled[d]) { blocked = 1u; break; }
                    if (finish[d] > ready_at)
                        ready_at = finish[d];
                }
            }
            if (blocked)
                continue;
            for (w = 0; w < s->n_workers; w++) {
                uint32_t start = s->worker_finish[w];
                uint32_t f;
                if (ready_at > start)
                    start = ready_at;
                f = start + rd_job_est(&s->workers[w], &s->jobs[i]);
                if (f < best_finish) {       /* 最早完成者；并列保留更小 worker/job 号 */
                    best_finish = f;
                    best_w = w;
                    best = (int)i;
                }
            }
        }
        if (best < 0)
            return -1;                        /* 依赖成环 / 坏依赖 */
        s->plan[step] = (uint32_t)best;
        scheduled[best] = 1u;
        finish[best] = best_finish;
        s->jobs[best].worker = best_w;
        s->jobs[best].vfinish = best_finish;
        s->worker_finish[best_w] = best_finish;
        if (best_finish > s->makespan_est)
            s->makespan_est = best_finish;
    }
    return 0;
}

static inline int rd_sched_exec(rd_sched_t *s)
{
    uint32_t i;
    if (!s || !s->jobs)
        return -1;
    for (i = 0; i < s->n_jobs; i++) {
        rd_job_t *j = &s->jobs[s->plan[i]];
        const rd_worker_t *w = &s->workers[j->worker];
        uint32_t t0;
        int rc;
        if (!w->run)
            return -1;
        t0 = w->now ? w->now(w->ctx) : 0u;
        rc = w->run(w->ctx, j->shape, j);
        if (rc)
            return rc;
        if (w->now) {
            uint32_t dt = w->now(w->ctx) - t0;
            if (dt)
                j->cycles = dt;
        }
        j->done = 1;
    }
    return 0;
}
"""


def emit_header(reg: ShapeRegistry, source: str = "") -> str:
    """注册表 → 自包含 C 头（描述符表 + 运行期查表/解码口 + 任务图调度器）。"""
    src = source or reg.source or "(spec)"
    k = reg.kernel
    est_cal = reg.est_calibration
    est_by_n = reg.est_calibration_by_n
    L: list[str] = []
    L.append(f"/* generated by cgracc.rtdesc; do not edit. source: {src}")
    L.append(f" * {reg.title}")
    L.append(" * 动态 shape（多码长/Zc 不重编译）：运行期按 n / z 查 rd_shapes[] 取描述符；")
    L.append(" * 推导量：chunk_rows=ceil(z/align)*align, groups=mb*ceil(z/align),")
    L.append(" *         msg_words=sum(layer_deg)*chunk_rows, e=sum(layer_deg)*z。")
    if est_by_n is not None:
        L.append(" * 调度估算校准（S6 回灌 configs/calibration.json；C12 起按码长）：")
        for n in sorted(est_by_n):
            a, b = est_by_n[n]
            L.append(f" *   n={n}: est = groups * ({a}/10 + {b}/10 * max_iter)（见 rd_job_est）")
    elif est_cal is not None:
        L.append(" * 调度估算校准（S6 回灌 configs/calibration.json）：")
        L.append(f" *   est(shape, max_iter) = groups * ({est_cal[0]}/10 + "
                 f"{est_cal[1]}/10 * max_iter)（见 rd_job_est）")
    L.append(" */")
    L.append(f"#ifndef {reg.guard}")
    L.append(f"#define {reg.guard}")
    L.append("#include <stdint.h>")
    L.append('#include "wl_ldpc_tiled_rg.h"')
    # 基图头（各自定义同名宏 WIFI_LDPC_Z/N/... → include 后按表 undef）
    if reg.base_undef:
        L.append("/* 基图头各自定义 WIFI_LDPC_* 宏：同一 TU 里逐个 include 并清理 */")
        for s in reg.shapes:
            L.append(f'#include "{s.spec.base_header}"')
            for m in reg.base_undef:
                L.append(f"#undef {m}")
    else:
        for s in reg.shapes:
            L.append(f'#include "{s.spec.base_header}"')
    # lane 表头（含 desc）
    for s in reg.shapes:
        L.append(f'#include "{s.spec.tables_header}"')
    L.append("")

    # 缺 desc 的 shape：由注册表生成描述符
    gen_descs = [s for s in reg.shapes if not s.spec.desc_symbol]
    if gen_descs:
        L.append("/* 表头未随附描述符的 shape：按 kernel 参数生成 */")
        for s in gen_descs:
            pre = s.spec.table_prefix
            flags = post_burst_flags(s.z, mb=reg.mb, align=reg.row_align)
            L.append(f"static const uint8_t rd_post_burst_{s.id}[{len(flags)}] = {{")
            L.append("    " + ", ".join(str(b) for b in flags))
            L.append("};")
            L.append(f"static const {reg.desc_type} rd_desc_{s.id} = {{")
            L.append(f"    .grp_layer = {pre}_grp_layer,")
            L.append(f"    .grp_row0 = {pre}_grp_row0,")
            L.append(f"    .grp_tiles = {pre}_grp_tiles,")
            L.append(f"    .layer_deg = {pre}_layer_deg,")
            L.append(f"    .post_tabs = {pre}_post0,")
            L.append(f"    .msg_tabs = {pre}_msg0,")
            L.append(f"    .ngroups = {s.groups}u,")
            L.append(f"    .zc = {s.z}u,")
            L.append(f"    .lanes = {k.lanes}u,")
            L.append(f"    .tdst = {k.tdst}u,")
            L.append(f"    .kernel_row = {k.kernel_row}u,")
            L.append(f"    .kernel_cycles = {k.kernel_cycles}u,")
            L.append(f"    .kernel_deg = {k.kernel_deg}u,")
            L.append(f"    .msg_burst = {k.msg_burst}u,")
            L.append(f"    .msg_words = {s.msg_words}u,")
            L.append(f"    .grp_post_burst = rd_post_burst_{s.id},")
            L.append(f"    .grp_plan = {pre}_rg_step,")
            L.append(f"    .msg_zero = {pre}_msg_zero,")
            L.append("};")
            L.append("")

    shape_fields = [
        "typedef struct rd_shape {",
        "    const char *id;                  /* \"n648\" / \"n1296\" / ... */",
        "    uint32_t n;                      /* 码长（运行期 shape 键） */",
        "    uint32_t z;                      /* 提升因子 Zc（运行期 shape 键） */",
        "    uint32_t mb;",
        "    uint32_t nb;",
        "    uint32_t e;                      /* 边数 = sum(deg)*z */",
        "    uint32_t groups;                 /* 每迭代行组数 = mb*ceil(z/align) */",
        "    uint32_t chunk_rows;             /* ceil(z/align)*align */",
        "    uint32_t msg_words;              /* msg 工作区字数 */",
        "    const int8_t *base;              /* 基图 [mb][nb]（golden/伴随式） */",
        f"    const {reg.desc_type} *desc; /* 运行期描述符 */",
        "    uint32_t est_cycles_per_iter;    /* 算力下界参考 = groups*kernel_cycles */",
    ]
    if est_cal is not None or est_by_n is not None:
        shape_fields += [
            "    uint32_t est_base_x10;           /* 校准式每组基准（×10，实测回灌） */",
            "    uint32_t est_per_iter_x10;       /* 校准式每组每迭代增量（×10） */",
        ]
    shape_fields += [
        "} rd_shape_t;",
        "",
        f"#define RD_N_SHAPES {len(reg.shapes)}u",
        f"#define RD_MAX_N {reg.max_n}u",
        f"#define RD_MAX_MSG_WORDS {reg.max_msg_words}u",
        f"#define RD_MAX_E {reg.max_e}u",
        "",
        f"static const rd_shape_t rd_shapes[{len(reg.shapes)}] = {{",
    ]
    L += shape_fields
    for s in reg.shapes:
        L.append(
            f'    {{ "{s.id}", {s.n}u, {s.z}u, {s.mb}u, {s.nb}u, {s.e}u, '
            f"{s.groups}u, {s.chunk_rows}u, {s.msg_words}u,")
        tail = f"{s.est_cycles_per_iter}u"
        if est_by_n is not None and s.n in est_by_n:
            a, b = est_by_n[s.n]
            tail += f", {a}u, {b}u"
        elif est_cal is not None:
            tail += f", {est_cal[0]}u, {est_cal[1]}u"
        L.append(
            f"      &{s.spec.base_symbol}[0][0], {s.desc_expr}, {tail} }},")
    L.append("};")
    L.append("")
    L.append("/* 动态 shape 查表：按码长 n / 按 Zc z；未知返回 0（运行期校验用） */")
    L.append("static inline const rd_shape_t *rd_find_n(uint32_t n)")
    L.append("{")
    L.append("    unsigned i;")
    L.append("    for (i = 0; i < RD_N_SHAPES; i++)")
    L.append("        if (rd_shapes[i].n == n)")
    L.append("            return &rd_shapes[i];")
    L.append("    return 0;")
    L.append("}")
    L.append("")
    L.append("static inline const rd_shape_t *rd_find_z(uint32_t z)")
    L.append("{")
    L.append("    unsigned i;")
    L.append("    for (i = 0; i < RD_N_SHAPES; i++)")
    L.append("        if (rd_shapes[i].z == z)")
    L.append("            return &rd_shapes[i];")
    L.append("    return 0;")
    L.append("}")
    L.append("")
    L.append("/* 按描述符下发到通用 runner（动态 shape 的唯一入口；空描述符返回 0） */")
    L.append("static inline int rd_decode(const rd_shape_t *sh, int32_t *llr,")
    L.append("                            int32_t *msg, int max_iter, uint8_t *cw,")
    L.append("                            int (*syndrome_ok)(const uint8_t *))")
    L.append("{")
    L.append("    if (!sh || !sh->desc)")
    L.append("        return 0;")
    L.append(f"    return {reg.run_symbol}(sh->desc, llr, msg, max_iter, cw, sh->n,")
    L.append(" " * (4 + len("return ")) + "syndrome_ok);")
    L.append("}")
    L.append("")
    if est_cal is not None or est_by_n is not None:
        job_est = "\n".join([
            "/* 任务估时代价（worker 未提供 est 时的缺省值；缺省走 S6 校准式） */",
            "static inline uint32_t rd_job_est(const rd_worker_t *w, const rd_job_t *j)",
            "{",
            "    if (w && w->est)",
            "        return w->est(j->shape, j->max_iter);",
            "    {",
            "        int it = j->max_iter > 0 ? j->max_iter : 1;",
            "        uint32_t g = (j->shape && j->shape->groups)",
            "                     ? j->shape->groups : 1u;",
            "        if (j->shape && (j->shape->est_base_x10",
            "                         || j->shape->est_per_iter_x10))",
            "            return (g * (j->shape->est_base_x10",
            "                         + j->shape->est_per_iter_x10 * (uint32_t)it)) / 10u;",
            "        {",
            "            uint32_t per = (j->shape && j->shape->est_cycles_per_iter)",
            "                           ? j->shape->est_cycles_per_iter : 1u;",
            "            return per * (uint32_t)it;",
            "        }",
            "    }",
            "}",
        ])
    else:
        job_est = "\n".join([
            "/* 任务估时代价（worker 未提供 est 时的缺省值） */",
            "static inline uint32_t rd_job_est(const rd_worker_t *w, const rd_job_t *j)",
            "{",
            "    if (w && w->est)",
            "        return w->est(j->shape, j->max_iter);",
            "    {",
            "        uint32_t per = (j->shape && j->shape->est_cycles_per_iter)",
            "                       ? j->shape->est_cycles_per_iter : 1u;",
            "        int it = j->max_iter > 0 ? j->max_iter : 1;",
            "        return per * (uint32_t)it;",
            "    }",
            "}",
        ])
    L.append(_SCHED_RUNTIME.replace("@@RD_JOB_EST@@", job_est))
    L.append(f"#endif /* {reg.guard} */")
    return "\n".join(L) + "\n"


def generate_file(out_path: str | Path, spec_path: str | Path,
                  calibration: Any = None) -> int:
    reg = load_spec(spec_path, calibration)
    text = emit_header(reg, source=Path(spec_path).name)
    p = Path(out_path)
    if str(p.parent) not in ("", "."):
        p.parent.mkdir(parents=True, exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(text.splitlines())


def main(argv: Sequence[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--spec", required=True, help="shape 规格 JSON")
    ap.add_argument("--out", required=True, help="生成物路径（C 头）")
    ap.add_argument("--calibration", default="",
                    help="可选：S6 校准表 JSON（按 spec 文件名匹配 rtdesc 条目回灌 est 校准式）")
    a = ap.parse_args(argv)
    reg = load_spec(a.spec, a.calibration or None)
    issues = validate(reg)
    if issues:
        for msg in issues:
            print(f"[FAIL] {msg}")
        return 1
    n = generate_file(a.out, a.spec, a.calibration or None)
    cal_note = ""
    if reg.est_calibration_by_n is not None:
        parts = "+".join(f"n={n}:{v[1]}/10"
                         for n, v in sorted(reg.est_calibration_by_n.items()))
        cal_note = f"  [cal est per-shape: {parts}]"
    elif reg.est_calibration is not None:
        cal_note = (f"  [cal est: groups*({reg.est_calibration[0]}/10"
                    f"+{reg.est_calibration[1]}/10*iter)]")
    print(f"[cgracc.rtdesc] {reg.name}: {len(reg.shapes)} shapes "
          f"(max n={reg.max_n}, max msg_words={reg.max_msg_words}) → {a.out} ({n} 行){cal_note}")
    return 0


if __name__ == "__main__":  # pragma: no cover
    raise SystemExit(main())
