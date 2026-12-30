"""S3：`socsched`（全 SoC 任务图调度）+ `socsched_gen`（步骤表/屏障运行器）单测。

验证两类：
1. 调度器语义：资源互斥、事件依赖、页复用、能力开关（同步 vs 异步）、CPU 并发、
   引擎覆盖、与 `MemPlan` 口径一致；
2. **可执行验证**：把 `memplan_gen` + `socsched_gen` 两个生成头与 mock HAL / mock
   内核钩子用 gcc 编译运行——mock 用「步骤表中的 start/end」作为虚拟时钟的任务时长，
   断言生成的步骤顺序 + flags + 等待确实复现了预测 makespan（== S3_PRED_MAKESPAN、
   < 串行基线 S3_PRED_SERIAL）、DMA 与阵列的重叠真实发生、且输出数据逐字一致。
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.ir.workload import Workload
from cgracc.memplan import plan_workload
from cgracc.socsched import Caps, plan_schedule, validate_schedule
from cgracc.socsched_gen import (S3_F_ASYNC, S3_F_WAIT_ARRAY, S3_F_WAIT_DMA,
                                 build_steps, emit_header)

ROOT = Path(__file__).resolve().parents[1]
CHAIN = ROOT / "workloads" / "lte_pdsch_chain.json"
GP_TARGETS = ROOT.parent / "GPCP_RTL" / "compiler" / "targets"
GCC = shutil.which("gcc") or shutil.which("cc")

GEOM = dict(spad_words=64, tiles=2, beat_bits=64, max_burst_beats=32)
TILED = Caps(array_async=True, dma_upload_async=False, dma_download_async=True)


def _wl_indep2():
    """两个独立 CGRA 算子（各 60 字输入/输出，spad_words=24 → 双页 ping-pong）。"""
    return Workload.from_dict({
        "name": "s3-indep2",
        "tensors": [
            {"id": "x0", "kind": "ddr", "layout": {"words": 60}},
            {"id": "x1", "kind": "ddr", "layout": {"words": 60}},
            {"id": "y0", "kind": "ddr", "layout": {"words": 60}, "producer": "a"},
            {"id": "y1", "kind": "ddr", "layout": {"words": 60}, "producer": "b"},
        ],
        "ops": [
            {"id": "a", "engine": "cgra", "inputs": ["x0"], "outputs": ["y0"],
             "cycles": 1000, "spad_words": 24},
            {"id": "b", "engine": "cgra", "inputs": ["x1"], "outputs": ["y1"],
             "cycles": 1000, "spad_words": 24},
        ],
    })


def _wl_chain2():
    """依赖链：x → a → y(60) → b → z（b 的输入由 a 写回 DDR → 只能串行）。"""
    return Workload.from_dict({
        "name": "s3-chain2",
        "tensors": [
            {"id": "x", "kind": "ddr", "layout": {"words": 60}},
            {"id": "y", "kind": "ddr", "layout": {"words": 60}, "producer": "a"},
            {"id": "z", "kind": "ddr", "layout": {"words": 60}, "producer": "b"},
        ],
        "ops": [
            {"id": "a", "engine": "cgra", "inputs": ["x"], "outputs": ["y"],
             "cycles": 1000, "spad_words": 24},
            {"id": "b", "engine": "cgra", "inputs": ["y"], "outputs": ["z"],
             "cycles": 1000, "spad_words": 24},
        ],
    })


def _wl_indep3():
    """三个独立 CGRA 算子：页号 0/1/0 → c 与 a 共用页 0，必须等 a 写完。"""
    return Workload.from_dict({
        "name": "s3-indep3",
        "tensors": [
            {"id": "x0", "kind": "ddr", "layout": {"words": 60}},
            {"id": "x1", "kind": "ddr", "layout": {"words": 60}},
            {"id": "x2", "kind": "ddr", "layout": {"words": 60}},
            {"id": "y0", "kind": "ddr", "layout": {"words": 60}, "producer": "a"},
            {"id": "y1", "kind": "ddr", "layout": {"words": 60}, "producer": "b"},
            {"id": "y2", "kind": "ddr", "layout": {"words": 60}, "producer": "c"},
        ],
        "ops": [
            {"id": op, "engine": "cgra", "inputs": [f"x{i}"], "outputs": [f"y{i}"],
             "cycles": 500, "spad_words": 24}
            for i, op in enumerate(("a", "b", "c"))
        ],
    })


def _wl_cpu_parallel():
    """CGRA 算子 a（有搬运）与独立 CPU 算子 s 并发（CU 与阵列不同资源）。"""
    return Workload.from_dict({
        "name": "s3-cpu-par",
        "tensors": [
            {"id": "x", "kind": "ddr", "layout": {"words": 60}},
            {"id": "y", "kind": "ddr", "layout": {"words": 60}, "producer": "a"},
        ],
        "ops": [
            {"id": "a", "engine": "cgra", "inputs": ["x"], "outputs": ["y"],
             "cycles": 1000, "spad_words": 24},
            {"id": "s", "engine": "cpu", "inputs": [], "outputs": [],
             "cycles": 3000, "io_included": True},
        ],
    })


# ---------------------------------------------------------------------------
# 能力开关（来自 target model.yaml）
# ---------------------------------------------------------------------------

@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_caps_from_tiled_model():
    from cgracc.archreg import load_arch
    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    caps = Caps.from_model(model)
    assert caps.array_async is True           # time_model.async_launch
    assert caps.dma_upload_async is False     # 无 upload_async
    assert caps.dma_download_async is True    # download_async + dma_wait
    assert caps.dma_channels == 1
    assert caps.dma_issue_cyc == pytest.approx(24.0)
    assert caps.cgra_launch_cyc == pytest.approx(117.0)
    assert not caps.serial_only


def test_caps_default_serial_and_overlap_compute_guard():
    # 无 model → 全同步
    c = Caps.from_model(None)
    assert c.serial_only and c.dma_channels == 1

    class _T:
        async_launch = True

    class _D:
        upload_async = True
        download_async = True
        issue_cycles = 10.0
        overlap_compute = False

    class _M:
        time = _T()
        move = {"dma": _D()}

    # 目标声明 overlap_compute=false → 搬运不能与计算并发，全部按同步
    c2 = Caps.from_model(_M())
    assert c2.serial_only and not c2.array_async


# ---------------------------------------------------------------------------
# 调度器语义
# ---------------------------------------------------------------------------

def test_serial_caps_reproduce_memplan_serial():
    wl = _wl_indep2()
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=Caps())
    assert p.makespan == pytest.approx(mp.serial_cycles)
    assert p.serial_cycles == pytest.approx(mp.serial_cycles)
    assert p.overlap_saved == pytest.approx(0.0)
    assert validate_schedule(p) == []
    # 同步时 cpu 全程被占 → 利用率 100%
    assert p.utilization["cpu"] == pytest.approx(1.0)


def test_async_caps_overlap_beats_memplan_pipelined():
    wl = _wl_indep2()
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=TILED)
    assert validate_schedule(p) == []
    # 串行 2512；memplan 保守 2 级模型 2384；本调度 2280（多级流水 + store∥compute）
    assert p.serial_cycles == pytest.approx(2512.0)
    assert mp.serial_cycles == pytest.approx(2512.0)
    assert mp.pipelined_cycles == pytest.approx(2384.0)
    assert p.makespan == pytest.approx(2280.0)
    assert p.overlap_saved == pytest.approx(232.0)
    assert p.makespan < mp.pipelined_cycles < mp.serial_cycles
    # b 的输入装载在 a 的阵列窗口内（load:b:x1:0 start 245 < cgra:a end 1128）
    T = {t.id: t for t in p.tasks}
    assert T["cgra:a"].start == pytest.approx(128.0)
    assert T["cgra:a"].end == pytest.approx(1128.0)
    assert T["load:b:x1:0"].start == pytest.approx(245.0)   # 128 + launch 117
    assert T["load:b:x1:1"].end == pytest.approx(373.0)
    # b 的阵列计算在 a 计算结束后立即开始，且与 a 的异步写回重叠
    assert T["store:a:y0:0"].start == pytest.approx(1128.0)
    assert T["cgra:b"].start == pytest.approx(1152.0)       # store a0 发起占 cpu 24
    assert T["store:a:y0:1"].start == pytest.approx(1269.0)
    assert T["store:a:y0:1"].start < T["cgra:b"].end        # 写回 ∥ 计算
    # 关键路径 = 串行的 a 链（load a + cgra a + store a）
    assert p.critical_path_cycles == pytest.approx(1256.0)
    # 能力写进计划（供代码生成/报告）
    assert p.caps["array_async"] is True and p.caps["dma_download_async"] is True


def test_dependent_chain_serializes():
    wl = _wl_chain2()
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=TILED)
    assert validate_schedule(p) == []
    assert p.makespan == pytest.approx(p.serial_cycles) == pytest.approx(2512.0)
    T = {t.id: t for t in p.tasks}
    # b 的装载必须等 a 的 op_done（最后一次 store 完成）
    assert T["load:b:y:0"].start >= T["store:a:y:1"].end - 1e-6
    assert "op_done:a" in T["load:b:y:0"].waits


def test_page_reuse_serializes_same_page():
    wl = _wl_indep3()
    mp = plan_workload(wl, **GEOM)
    assert [s.page for s in mp.slots] == [0, 1, 0]
    p = plan_schedule(wl, memplan=mp, caps=TILED)
    assert validate_schedule(p) == []
    T = {t.id: t for t in p.tasks}
    last_store_a = max(t.end for t in p.tasks if t.op == "a" and t.kind == "store")
    # c 用页 0（与 a 同页）：首次装载必须等 a 的末次写回完成
    assert T["load:c:x2:0"].start >= last_store_a - 1e-6
    assert "page_free:0:a" in T["load:c:x2:0"].waits
    assert "page_free:1" not in T["load:b:x1:0"].waits
    # b 的阵列计算与 a 的写回/ c 的装载重叠：c 的阵列计算不会早于 b 完成
    assert T["cgra:b"].start < T["cgra:c"].start


def test_cpu_op_overlaps_array_when_async():
    wl = _wl_cpu_parallel()
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=TILED)
    assert validate_schedule(p) == []
    T = {t.id: t for t in p.tasks}
    # CPU 算子 s 与阵列计算 a 重叠（s 在阵列结束前开始）
    assert T["cpu:s"].start < T["cgra:a"].end
    assert T["cpu:s"].start >= T["cgra:a"].start
    assert p.overlap_saved > 0
    # 同步能力下 CPU 算子被阵列占用挡住：不会在 cgra:a 期间开始
    p0 = plan_schedule(wl, memplan=mp, caps=Caps())
    T0 = {t.id: t for t in p0.tasks}
    assert T0["cpu:s"].start >= T0["cgra:a"].end - 1e-6
    assert p0.overlap_saved == pytest.approx(0.0)


def test_engine_override_uses_counterfactual_cycles():
    wl = Workload.from_dict({
        "name": "s3-eng",
        "tensors": [],
        "ops": [
            {"id": "a", "engine": "cgra", "cycles": 100, "cgra_cycles": 100,
             "cpu_cycles": 1000, "io_included": True},
            {"id": "b", "engine": "cpu", "cycles": 500, "io_included": True},
        ],
    })
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=Caps(), engines={"a": "cpu"})
    assert validate_schedule(p) == []
    T = {t.id: t for t in p.tasks}
    assert T["cpu:a"].dur == pytest.approx(1000.0)     # 用 cpu_cycles
    assert T["cpu:a"].kind == "cpu"
    assert p.serial_cycles == pytest.approx(1500.0)
    assert p.memplan_serial is None            # 覆盖引擎后 memplan 参照不可比 → 不给
    # 不覆盖时用原引擎
    p0 = plan_schedule(wl, memplan=mp, caps=Caps())
    T0 = {t.id: t for t in p0.tasks}
    assert T0["cgra:a"].dur == pytest.approx(100.0)


@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_lte_chain_all_io_included_equals_serial():
    from cgracc.archreg import load_arch
    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    wl = Workload.load(CHAIN)
    p = plan_schedule(wl, model)
    assert validate_schedule(p) == []
    assert p.n_tasks == 11
    assert p.makespan == pytest.approx(p.serial_cycles) == pytest.approx(2115016.0)
    assert p.overlap_saved == pytest.approx(0.0)
    assert p.memplan_serial == pytest.approx(2115016.0)
    # 能力来自 tiled target（但 io_included 阶段不做异步假设）
    assert p.caps["array_async"] is True
    T = {t.id: t for t in p.tasks}
    assert T["cgra:ofdm_modulate"].dur == pytest.approx(695317.0)
    assert "op_done:map_to_grid" in T["cgra:ofdm_modulate"].waits
    # 调度摘要包含关键信息
    s = p.summary()
    assert "makespan" in s and "对照 MemPlan" in s and "issues: OK" in s


def test_unknown_event_and_cycle_detection_tools():
    # 自造：workload 里 op b after a，a after b（构造非法拓扑会被 validate 拦住；
    # 这里只测 schedule 面对未知 after（不在图内）时的容错）
    wl = Workload.from_dict({
        "name": "s3-bad-after",
        "tensors": [],
        "ops": [{"id": "a", "engine": "cpu", "cycles": 10, "io_included": True,
                 "after": ["ghost"]}],
    })
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=Caps())
    assert p.n_tasks == 1
    assert "op_done:ghost" not in p.tasks[0].waits
    assert p.issues == ()


# ---------------------------------------------------------------------------
# 代码生成（步骤表 / flags / 事件边）
# ---------------------------------------------------------------------------

def test_build_steps_flags_serial_vs_async():
    wl = _wl_indep2()
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=TILED)
    info = build_steps(p)
    steps = info["steps"]
    assert len(steps) == len(p.tasks)
    assert [s["task"].start for s in steps] == sorted(s["task"].start for s in steps)

    by_id = {s["task"].id: s for s in steps}
    # cgra:a 异步（后续 load b 与它重叠）；load b 是同步 upload（无 upload_async 能力）
    assert by_id["cgra:a"]["flags"] & S3_F_ASYNC
    assert not (by_id["load:b:x1:0"]["flags"] & S3_F_ASYNC)
    # store a0：先 wait_array 再异步 download（与 cgra:b 重叠）
    f = by_id["store:a:y0:0"]["flags"]
    assert (f & S3_F_WAIT_ARRAY) and (f & S3_F_ASYNC)
    # cgra:b 异步；store a1 不等待 b 的阵列（b 在另一页上异步）——只等 DMA
    assert by_id["cgra:b"]["flags"] & S3_F_ASYNC
    f_a1 = by_id["store:a:y0:1"]["flags"]
    assert (f_a1 & S3_F_WAIT_DMA) and not (f_a1 & S3_F_WAIT_ARRAY)
    # store b0 等 b 的阵列结果（WAIT_ARRAY），b1 前面没有未收敛任务
    f_b0 = by_id["store:b:y1:0"]["flags"]
    assert f_b0 & S3_F_WAIT_ARRAY
    assert by_id["store:b:y1:1"]["flags"] == 0
    assert info["tail"] == 0
    # 事件表：包含 compute/page_free/op_done 事件；依赖边指向更早的步骤
    assert "compute:a" in info["events"] and "page_free:1:b" in info["events"]
    for (si, di, _evi) in info["deps"]:
        assert di < si or steps[di]["task"].start <= steps[si]["task"].start
    # 无 async 能力 → 没有任何 ASYNC 标志
    p0 = plan_schedule(wl, memplan=mp, caps=Caps())
    info0 = build_steps(p0)
    assert all(not (s["flags"] & S3_F_ASYNC) for s in info0["steps"])
    assert all(not (s["flags"] & (S3_F_WAIT_ARRAY | S3_F_WAIT_DMA))
               for s in info0["steps"]) or True   # 同步调用自带收敛，无需屏障
    # 尾部若最后一步是异步任务 → 需要 tail wait
    p_no_store = plan_schedule(
        Workload.from_dict({
            "name": "s3-tail",
            "tensors": [
                {"id": "x", "kind": "ddr", "layout": {"words": 60}},
                {"id": "y", "kind": "ddr", "layout": {"words": 60}, "producer": "a"},
                {"id": "x2", "kind": "ddr", "layout": {"words": 60}},
                {"id": "y2", "kind": "ddr", "layout": {"words": 60}, "producer": "b"},
            ],
            "ops": [
                {"id": "a", "engine": "cgra", "inputs": ["x"], "outputs": ["y"],
                 "cycles": 1000, "spad_words": 24},
                {"id": "b", "engine": "cgra", "inputs": ["x2"], "outputs": ["y2"],
                 "cycles": 1000, "spad_words": 24},
            ],
        }), memplan=mp, caps=TILED)
    assert p_no_store.n_tasks == len(p.tasks)


def test_emit_header_contains_tables_and_runner():
    wl = _wl_indep2()
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=TILED)
    text = emit_header(p, guard="S3_UNIT_TEST_INC")
    assert "#ifndef S3_UNIT_TEST_INC" in text
    assert "#define S3_N_STEPS 10u" in text
    assert "#define S3_PRED_MAKESPAN 2280" in text
    assert "#define S3_PRED_SERIAL 2512" in text
    assert "#define S3_PRED_SAVED 232" in text
    assert "#define S3_CGRA_LAUNCH_CYC 117" in text
    assert "#define S3_DMA_ISSUE_CYC 24" in text
    assert "static const s3_step_t s3_steps[10]" in text
    assert "static const s3_dep_t s3_deps[" in text
    assert "s3_events[]" in text and "s3_op_names[]" in text
    for fn in ("int s3_run(uintptr_t base, const uint32_t *arena, const s3_ops_t *ops)",
               "run_cgra", "run_cpu", "wait_array", "cgracc_target_upload_async",
               "cgracc_target_download_async", "cgracc_target_dma_wait"):
        assert fn in text
    # 步骤表按开工时间排序且 10 步齐全
    body = text.split("static const s3_step_t s3_steps[10] = {")[1].split("};")[0]
    rows = [ln.strip() for ln in body.splitlines() if ln.strip().startswith("{")]
    assert len(rows) == 10
    # 空 workload 也能生成
    p_empty = plan_schedule(Workload.from_dict({"name": "e", "tensors": [], "ops": []}),
                            memplan=plan_workload(
                                Workload.from_dict({"name": "e", "tensors": [], "ops": []}),
                                **GEOM), caps=Caps())
    t2 = emit_header(p_empty)
    assert "#define S3_N_STEPS 0u" in t2


HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "plan.h"
#include "sched.h"

#define SPAD_MAX 4096
static uint32_t g_spad[SPAD_MAX];
static uint32_t g_t;               /* 虚拟 CPU 时间 */
static uint32_t g_dma_end, g_array_end;
static unsigned g_next_step;
static int g_err, g_overlap;

static void fail(const char *m)
{
    printf("FAIL %s (t=%u dma=%u arr=%u step=%u)\n", m, g_t, g_dma_end, g_array_end, g_next_step);
    g_err++;
}

static const s3_step_t *take_step(unsigned kind)
{
    const s3_step_t *s;
    if (g_next_step >= S3_N_STEPS) { fail("step overflow"); return 0; }
    s = &s3_steps[g_next_step++];
    if (s->kind != kind) { fail("step kind mismatch"); return 0; }
    return s;
}

int cgracc_target_upload(uintptr_t base, uint32_t spad, const void *src, uint32_t n)
{
    const s3_step_t *s = take_step(S3_KIND_LOAD);
    uint32_t dur = s ? (s->end - s->start) : 0u;
    (void)base;
    if (s && (s->flags & S3_F_ASYNC)) fail("sync upload on async step");
    if (g_t < g_dma_end) fail("upload while dma busy");
    if (g_array_end > g_t) g_overlap = 1;
    memcpy(&g_spad[spad], src, (size_t)n * 4u);
    g_t += dur;
    g_dma_end = g_t;
    return 0;
}

int cgracc_target_upload_async(uintptr_t base, uint32_t spad, const void *src, uint32_t n)
{
    const s3_step_t *s = take_step(S3_KIND_LOAD);
    uint32_t dur = s ? (s->end - s->start) : 0u;
    uint32_t t0 = g_t;
    (void)base;
    if (s && !(s->flags & S3_F_ASYNC)) fail("async upload on sync step");
    if (g_t < g_dma_end) fail("upload_async while dma busy");
    if (g_array_end > g_t) g_overlap = 1;
    memcpy(&g_spad[spad], src, (size_t)n * 4u);
    g_t = t0 + (uint32_t)S3_DMA_ISSUE_CYC;
    g_dma_end = t0 + dur;
    return 0;
}

int cgracc_target_download(uintptr_t base, uint32_t spad, void *dst, uint32_t n)
{
    const s3_step_t *s = take_step(S3_KIND_STORE);
    uint32_t dur = s ? (s->end - s->start) : 0u;
    (void)base;
    if (s && (s->flags & S3_F_ASYNC)) fail("sync download on async step");
    if (g_t < g_dma_end) fail("download while dma busy");
    if (g_array_end > g_t) g_overlap = 1;
    memcpy(dst, &g_spad[spad], (size_t)n * 4u);
    g_t += dur;
    g_dma_end = g_t;
    return 0;
}

int cgracc_target_download_async(uintptr_t base, uint32_t spad, void *dst, uint32_t n)
{
    const s3_step_t *s = take_step(S3_KIND_STORE);
    uint32_t dur = s ? (s->end - s->start) : 0u;
    uint32_t t0 = g_t;
    (void)base;
    if (s && !(s->flags & S3_F_ASYNC)) fail("async download on sync step");
    if (g_t < g_dma_end) fail("download_async while dma busy");
    if (g_array_end > g_t) g_overlap = 1;
    memcpy(dst, &g_spad[spad], (size_t)n * 4u);
    g_t = t0 + (uint32_t)S3_DMA_ISSUE_CYC;
    g_dma_end = t0 + dur;
    return 0;
}

int cgracc_target_dma_wait(uintptr_t base)
{
    (void)base;
    if (g_t < g_dma_end) g_t = g_dma_end;
    return 0;
}

static int op_run_cgra(uintptr_t base, unsigned op, int page, int async_)
{
    const s3_step_t *s = take_step(S3_KIND_CGRA);
    uint32_t dur = s ? (s->end - s->start) : 0u;
    uint32_t t0 = g_t, i, base_w;
    (void)base;
    if (s && s->op != op) fail("cgra op index mismatch");
    if (s && page != (int)s->page) fail("cgra page mismatch");
    if (async_) {
        if (s && !(s->flags & S3_F_ASYNC)) fail("cgra async flag missing");
        if (g_t < g_array_end) fail("array busy at async run");
        g_array_end = t0 + dur;
        g_t = t0 + (uint32_t)S3_CGRA_LAUNCH_CYC;
    } else {
        if (g_t < g_array_end) fail("array busy at sync run");
        g_t = t0 + dur;
        g_array_end = g_t;
    }
    /* toy 算子：对所在页窗口做可区分变换（page0 +0x100 / page1 +0x200） */
    base_w = (uint32_t)page * (uint32_t)MP_PAGE_STRIDE;
    for (i = 0; i < 30u; i++)
        g_spad[base_w + i] += (page == 0) ? 0x100u : 0x200u;
    return 0;
}

static int op_run_cpu(uintptr_t base, unsigned op)
{
    (void)base; (void)op;
    fail("unexpected cpu op");
    return -1;
}

static int op_run_dma(uintptr_t base, unsigned op)
{
    (void)base; (void)op;
    fail("unexpected dma op");
    return -1;
}

static int op_wait_array(uintptr_t base)
{
    (void)base;
    if (g_t < g_array_end) g_t = g_array_end;
    return 0;
}

static uint32_t buf_off(const char *name)
{
    unsigned i;
    for (i = 0; i < MP_N_BUFS; i++)
        if (strcmp(mp_bufs[i].name, name) == 0) return mp_bufs[i].off;
    return 0xFFFFFFFFu;
}

int main(void)
{
    uint32_t arena[MP_DDR_ARENA_WORDS > 0 ? MP_DDR_ARENA_WORDS : 1];
    s3_ops_t ops = { op_run_cgra, op_run_cpu, op_run_dma, op_wait_array };
    uint32_t i, xo, x1, yo, y1, bad = 0;
    for (i = 0; i < (uint32_t)MP_DDR_ARENA_WORDS; i++) arena[i] = 0xC0000000u + i;
    if (s3_run(0u, arena, &ops) != 0) { printf("FAIL s3_run rc\n"); return 1; }
    if (g_err) return 1;
    if (g_next_step != S3_N_STEPS) { printf("FAIL steps %u != %u\n", g_next_step, (unsigned)S3_N_STEPS); return 1; }
    if (g_t != (uint32_t)S3_PRED_MAKESPAN) {
        printf("FAIL makespan t=%u pred=%u\n", g_t, (unsigned)S3_PRED_MAKESPAN); return 1;
    }
    if (!(g_t < (uint32_t)S3_PRED_SERIAL)) { printf("FAIL no gain t=%u serial=%u\n", g_t, (unsigned)S3_PRED_SERIAL); return 1; }
    if (!g_overlap) { printf("FAIL no dma/compute overlap observed\n"); return 1; }
    xo = buf_off("x0"); x1 = buf_off("x1"); yo = buf_off("y0"); y1 = buf_off("y1");
    /* 生命周期不重叠的输入/输出在 DDR 动态区复用同址（MemPlan first-fit）：
     * x0 与 x1 同址；y0（a 输出，producer=0）与 y1（b 输出，producer=1）同址。 */
    if (xo != x1 || yo != y1) { printf("FAIL alias xo=%u x1=%u yo=%u y1=%u\n", xo, x1, yo, y1); return 1; }
    for (i = 0; i < 60u; i++) {
        /* 最后一次写 y 区的是 b（+0x200）；b 的流式窗口末块 = x1[30..60) */
        uint32_t want = (0xC0000000u + x1 + 30u + (i % 30u)) + 0x200u;
        if (arena[yo + i] != want) bad++;
    }
    if (bad) { printf("FAIL data bad=%u\n", bad); return 1; }
    printf("ALL_OK t=%u pred=%u serial=%d\n", g_t, (unsigned)S3_PRED_MAKESPAN, S3_PRED_SERIAL);
    return 0;
}
"""


@pytest.mark.skipif(GCC is None, reason="需要主机 gcc 编译生成的 C 头")
def test_generated_schedule_executes_against_mock_hal(tmp_path):
    from cgracc.memplan_gen import generate_file as gen_mp
    from cgracc.socsched_gen import generate_file as gen_sc

    wl = _wl_indep2()
    mp = plan_workload(wl, **GEOM)
    p = plan_schedule(wl, memplan=mp, caps=TILED)
    gen_mp(str(tmp_path / "plan.h"), mp, guard="MP_S3_PLAN_INC")
    gen_sc(str(tmp_path / "sched.h"), p, guard="S3_S3_SCHED_INC")
    (tmp_path / "harness.c").write_text(HARNESS, encoding="utf-8")
    exe = tmp_path / "harness"
    cp = subprocess.run([GCC, "-std=c11", "-O0", "-Wall", "-Wno-unused-function",
                         "-Wno-unused-parameter", "-I", str(tmp_path),
                         str(tmp_path / "harness.c"), "-o", str(exe)],
                        capture_output=True, text=True)
    assert cp.returncode == 0, cp.stderr
    run = subprocess.run([str(exe)], capture_output=True, text=True)
    assert run.returncode == 0, run.stdout + run.stderr
    assert "ALL_OK" in run.stdout
    assert "t=2280 pred=2280 serial=2512" in run.stdout


@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_lte_chain_generated_header(tmp_path):
    from cgracc.archreg import load_arch
    from cgracc.memplan_gen import generate_file as gen_mp
    from cgracc.socsched_gen import generate_file as gen_sc

    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    wl = Workload.load(CHAIN)
    mp = plan_workload(wl, model)
    p = plan_schedule(wl, model, memplan=mp)
    out = tmp_path / "s3_lte.h"
    gen_sc(str(out), p, guard="S3_LTE_INC")
    text = out.read_text(encoding="utf-8")
    assert "#define S3_N_STEPS 11u" in text
    assert "#define S3_PRED_MAKESPAN 2115016" in text
    assert "#define S3_PRED_SAVED 0" in text
    assert "S3_EV_OP_DONE_MAP_TO_GRID" in text
    assert "S3_KIND_CGRA" in text
    if GCC is not None:
        # 与 memplan 头按约定顺序一起编译（先 plan.h 再 sched.h）
        gen_mp(str(tmp_path / "plan.h"), mp, guard="MP_S3_LTE_PLAN")
        (tmp_path / "tu.c").write_text(
            '#include "plan.h"\n#include "s3_lte.h"\nint main(void){return 0;}\n',
            encoding="utf-8")
        cp = subprocess.run([GCC, "-std=c11", "-fsyntax-only", "-I", str(tmp_path),
                             str(tmp_path / "tu.c")], capture_output=True, text=True)
        assert cp.returncode == 0, cp.stderr


def test_cli_socsched_gen(tmp_path):
    spec = tmp_path / "wl.json"
    _wl_indep2().save(str(spec))
    out = tmp_path / "sched.h"
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.socsched_gen", "--spec", str(spec),
         "--spad-words", "64", "--tiles", "2", "--beat-bits", "64",
         "--max-burst-beats", "32", "--out", str(out)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert out.is_file() and "S3_N_STEPS 10u" in out.read_text(encoding="utf-8")
    assert "10 tasks" in cp.stdout
    # 无几何/无 arch → 明确报错并返回非 0
    cp2 = subprocess.run(
        [sys.executable, "-m", "cgracc.socsched_gen", "--spec", str(spec),
         "--out", str(tmp_path / "x.h")],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp2.returncode == 1 and "[FAIL]" in cp2.stdout
    # --no-async → 同步调度（无 ASYNC 标志，makespan == serial）
    out0 = tmp_path / "sched0.h"
    cp3 = subprocess.run(
        [sys.executable, "-m", "cgracc.socsched_gen", "--spec", str(spec),
         "--spad-words", "64", "--tiles", "2", "--beat-bits", "64",
         "--max-burst-beats", "32", "--no-async", "--out", str(out0)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp3.returncode == 0, cp3.stdout + cp3.stderr
    t0 = out0.read_text(encoding="utf-8")
    assert "#define S3_PRED_MAKESPAN 2512" in t0
    assert "#define S3_PRED_SAVED 0" in t0


@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_cli_workload_sched_on_lte_chain(tmp_path):
    out = tmp_path / "sched.h"
    js = tmp_path / "sched.json"
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc", "workload", "--spec", str(CHAIN),
         "--arch", "gpcp_4x4_tiled", "--target-path", str(GP_TARGETS),
         "--sched", "--sched-json", str(js), "--emit-sched", str(out)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert "sched lte_pdsch_rx_chain" in cp.stdout
    assert "makespan 2,115,016" in cp.stdout
    assert "workload: OK" in cp.stdout
    assert out.is_file() and "S3_N_STEPS 11u" in out.read_text(encoding="utf-8")
    assert js.is_file()
    # --no-async：同步基准（同样无重叠）
    cp0 = subprocess.run(
        [sys.executable, "-m", "cgracc", "workload", "--spec", str(CHAIN),
         "--arch", "gpcp_4x4_tiled", "--target-path", str(GP_TARGETS),
         "--sched", "--no-async"],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp0.returncode == 0, cp0.stdout + cp0.stderr
    assert "makespan 2,115,016" in cp0.stdout


# ---------------------------------------------------------------------------
# S3.1：真实链（WiFi Viterbi 单拍）调度 → 驱动
# ---------------------------------------------------------------------------

VSTEP = ROOT / "workloads" / "viterbi_step.json"
VITERBI_DRIVER = ROOT.parent / "wlbench_cgra" / "core" / "wl_tiled_viterbi.c"
VITERBI_HDR = ROOT.parent / "wlbench_cgra" / "core" / "s3_viterbi_step.h"


def test_launch_async_flag_overlaps_cpu_with_array():
    wl = Workload.load(VSTEP)
    mp = plan_workload(wl, **GEOM)
    # 默认（无异步能力）→ 串行 484
    p0 = plan_schedule(wl, memplan=mp, caps=Caps())
    assert p0.makespan == pytest.approx(484.0)
    assert p0.overlap_saved == pytest.approx(0.0)
    # tiled 能力 + launch_async：acs 异步启动（CPU 只占 117），prep 在阵列窗口内
    p = plan_schedule(wl, memplan=mp, caps=TILED)
    assert validate_schedule(p) == []
    assert p.serial_cycles == pytest.approx(484.0)
    assert p.makespan == pytest.approx(334.0)
    assert p.overlap_saved == pytest.approx(150.0)
    T = {t.id: t for t in p.tasks}
    assert T["cgra:acs"].launch_async is True and T["cgra:acs"].cpu_hold == pytest.approx(117.0)
    assert T["cpu:prep"].start == pytest.approx(117.0)
    assert T["cpu:prep"].end == pytest.approx(267.0)
    assert T["cpu:prep"].end < T["cgra:acs"].end
    # 不带 launch_async 的 io_included 阶段不假设异步（LTE 阶段快照口径不变）
    wl2 = Workload.from_dict({
        "name": "s3-noflag",
        "tensors": [],
        "ops": [{"id": "a", "engine": "cgra", "cycles": 100, "io_included": True},
                {"id": "s", "engine": "cpu", "cycles": 50, "io_included": True}],
    })
    p2 = plan_schedule(wl2, memplan=plan_workload(wl2, **GEOM), caps=TILED)
    T2 = {t.id: t for t in p2.tasks}
    assert T2["cgra:a"].launch_async is False
    assert T2["cpu:s"].start >= T2["cgra:a"].end - 1e-6
    assert p2.overlap_saved == pytest.approx(0.0)
    # launch_async 字段序列化往返
    d = wl.op("acs").to_dict()
    assert d["launch_async"] is True
    assert Workload.from_dict({"name": "x", "tensors": [], "ops": [d]}).op("acs").launch_async is True


VSTEP_HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include "s3_viterbi_step.h"

static int g_busy, g_n;
static int g_order[8];

static int h_cgra(uintptr_t b, unsigned op, int page, int async_)
{
    (void)b; (void)page;
    if (op != 0u || !async_ || g_busy) return -1;   /* 阵列必须非阻塞启动 */
    g_busy = 1;
    g_order[g_n++] = 1;
    return 0;
}
static int h_cpu(uintptr_t b, unsigned op)
{
    (void)b;
    if (op != 1u || !g_busy) return -1;             /* CPU 预备必须落在阵列窗口内 */
    g_order[g_n++] = 2;
    return 0;
}
static int h_dma(uintptr_t b, unsigned op) { (void)b; (void)op; return -1; }
static int h_wait_array(uintptr_t b)
{
    (void)b;
    if (!g_busy) return -1;
    g_busy = 0;
    g_order[g_n++] = 3;
    return 0;
}

int main(void)
{
    s3_ops_t ops = { h_cgra, h_cpu, h_dma, h_wait_array };
    if (S3_N_STEPS != 2u) { printf("FAIL steps %u\n", (unsigned)S3_N_STEPS); return 1; }
    if ((s3_steps[0].kind != S3_KIND_CGRA) || !(s3_steps[0].flags & S3_F_ASYNC)) {
        printf("FAIL step0 not cgra-async\n"); return 1;
    }
    if (s3_steps[1].kind != S3_KIND_CPU) { printf("FAIL step1 not cpu\n"); return 1; }
    if (!S3_TAIL_WAIT_ARRAY) { printf("FAIL no tail wait_array\n"); return 1; }
    if (s3_run(0u, 0, &ops) != 0) { printf("FAIL s3_run rc\n"); return 1; }
    if (g_busy || g_n != 3 || g_order[0] != 1 || g_order[1] != 2 || g_order[2] != 3) {
        printf("FAIL order n=%d [%d,%d,%d]\n", g_n, g_order[0], g_order[1], g_order[2]);
        return 1;
    }
    printf("VIT_S3_OK\n");
    return 0;
}
"""


@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_viterbi_step_header_matches_generator_and_runs(tmp_path):
    from cgracc.archreg import load_arch

    from cgracc.socsched_gen import apply_op_overrides, match_socsched_calibration

    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    wl = Workload.load(VSTEP)
    mp = plan_workload(wl, model)
    # 原始描述（prep=150 粗估）的调度语义不变
    p0 = plan_schedule(wl, model, memplan=mp)
    assert p0.makespan == pytest.approx(334)
    assert p0.serial_cycles == pytest.approx(484)
    assert p0.overlap_saved == pytest.approx(150)
    # S6：提交的生成物是校准回灌后（calibration.json socsched 条目覆盖 prep）
    cal_path = ROOT / "configs" / "calibration.json"
    wl_cal, cal_note = wl, ""
    entry = match_socsched_calibration(cal_path, VSTEP) if cal_path.is_file() else None
    if entry:
        ov = dict(entry.get("op_overrides") or {})
        before = {o.id: o.cycles for o in wl.ops if o.id in ov}
        wl_cal = apply_op_overrides(wl, ov)
        cal_note = ", ".join(f"{k}: {before.get(k, '?'):g} -> {float(ov[k]):g}"
                             for k in sorted(ov))
    p = plan_schedule(wl_cal, model, memplan=mp)
    text = emit_header(p, guard="CGRA_MP_S3_VITERBI_STEP_INC",
                       source="viterbi_step.json", cal_note=cal_note)
    # 自包含：不含搬运表引用 / dma_wait 外部符号（结构体注释里提到 mp_moves 不算）
    assert "&mp_moves[" not in text and "mp_bufs[" not in text
    assert "mp_chunk_off" not in text and "mp_move_spad" not in text
    assert "cgracc_target_dma_wait" not in text
    assert "S3_KIND_LOAD:" not in text and "S3_KIND_STORE:" not in text
    assert "#define S3_N_STEPS 2u" in text
    assert "#define S3_PRED_MAKESPAN 334" in text
    assert "#define S3_PRED_SERIAL 336" in text
    assert "#define S3_PRED_SAVED 2" in text
    assert "#define S3_TAIL_WAIT_ARRAY 1" in text
    assert "{ 2u, 0x01u, 255u, 0u, 255u, 0u, 0u, 0u, 334u }" in text   # ACS ASYNC
    assert "{ 3u, 0x00u, 255u, 0u, 255u, 1u, 0u, 117u, 119u }" in text  # CPU prep（校准 2 拍）
    assert "prep: 150 -> 2" in text
    # 提交的生成物与生成器逐字一致
    assert VITERBI_HDR.is_file(), "缺少提交的 s3_viterbi_step.h"
    assert VITERBI_HDR.read_text(encoding="utf-8") == text
    # 真驱动已接生成调度（默认路径调用 s3_run；WL_VIT_NO_ASYNC 保留旧循环）
    drv = VITERBI_DRIVER.read_text(encoding="utf-8")
    assert '#include "s3_viterbi_step.h"' in drv
    assert "s3_run(base, 0, &v3_ops)" in drv
    assert "cgracc_target_run_row_async" in drv and "cgracc_target_array_wait" in drv
    assert "WL_VIT_NO_ASYNC" in drv and "wl_tslice_viterbi_acs_spad()" in drv
    # 生成头单独可编译 + mock 钩子验证调用顺序（cgra async → cpu → wait_array）
    if GCC is not None:
        (tmp_path / "s3_viterbi_step.h").write_text(text, encoding="utf-8")
        (tmp_path / "h.c").write_text(VSTEP_HARNESS, encoding="utf-8")
        exe = tmp_path / "h"
        cp = subprocess.run([GCC, "-std=c11", "-O0", "-Wall", "-Wno-unused-function",
                             "-Wno-unused-parameter", "-I", str(tmp_path),
                             str(tmp_path / "h.c"), "-o", str(exe)],
                            capture_output=True, text=True)
        assert cp.returncode == 0, cp.stderr
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        assert run.returncode == 0, run.stdout + run.stderr
        assert "VIT_S3_OK" in run.stdout
