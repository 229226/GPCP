"""S4：`rtdesc`（描述符运行时 + 动态 shape）单测。

覆盖：
1. 规格推导/校验：多码长元数据（groups/chunk/msg_words/e）由基图元数据推导，
   expect 交叉校验、重复/越界/坏规格拒绝；
2. 生成物：提交的 `wlbench_cgra/core/rtdesc_wifi_ldpc.h` 与生成器逐字一致，
   CLI 可重生成；
3. 生成头的**可执行**验证（gcc host）：
   - 动态 shape 查表（rd_find_n / rd_find_z / 未知返回 0）与 `rd_decode` 下发接线；
   - 运行期任务图调度器：2 worker 负载均衡分配、deps 事件先后、估时代价
     （makespan/vfinish）、实执行序、时钟钩子记账；未知 shape / 缓冲不足 /
     依赖成环 / 超界 的拒绝；
4. 多 shape bench 由注册表驱动（无按码长分支/无 codec 专用头直引）。
"""
from __future__ import annotations

import copy
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.rtdesc import (emit_header, load_spec, registry_from_dict, validate)

ROOT = Path(__file__).resolve().parents[1]
SPEC = ROOT / "workloads" / "wifi_ldpc_shapes.json"
CAL = ROOT / "configs" / "calibration.json"    # S6 回灌（est 校准式）
WB = ROOT.parent / "wlbench_cgra"
GEN_HDR = WB / "core" / "rtdesc_wifi_ldpc.h"
CORE = WB / "core"
INC = WB / "include"
SOC_GEN = ROOT.parent / "GPCP_RTL" / "sw" / "soc" / "gen"
BENCH = ROOT.parent / "GPCP_RTL" / "sw" / "soc" / "bench" / "wlbench_wifi_ldpc_rtdesc.c"
GCC = shutil.which("gcc") or shutil.which("cc")


def _spec_dict() -> dict:
    return json.loads(SPEC.read_text(encoding="utf-8"))


# ---------------------------------------------------------------------------
# 规格与推导
# ---------------------------------------------------------------------------

def test_registry_derives_shape_metadata_from_base_graph():
    reg = load_spec(SPEC)
    assert len(reg.shapes) == 3
    s = reg.by_id("n648")
    assert (s.n, s.z, s.chunk_rows, s.groups, s.msg_words, s.e) == \
        (648, 27, 32, 24, 2816, 2376)
    assert s.est_cycles_per_iter == 24 * 353
    s2 = reg.by_id("n1296")
    assert (s2.chunk_rows, s2.groups, s2.msg_words, s2.e) == (64, 48, 5568, 4698)
    s3 = reg.by_id("n1944")
    assert (s3.chunk_rows, s3.groups, s3.msg_words, s3.e) == (96, 72, 8256, 6966)
    assert (reg.max_n, reg.max_msg_words, reg.max_e) == (1944, 8256, 6966)
    assert validate(reg) == []
    # 描述符表达式：648 表头不带 desc → 注册表生成；1296/1944 用表头自带 desc
    assert s.desc_expr == "&rd_desc_n648"
    assert s2.desc_expr == "&wl_wifi1296_desc"
    assert s3.desc_expr == "&wl_wifi1944_desc"
    assert "3 shape(s)" in reg.summary() and "n1944" in reg.summary()


def test_registry_rejects_inconsistent_specs():
    # n != nb*z
    d = _spec_dict()
    d["shapes"][0]["n"] = 640
    with pytest.raises(ValueError, match="n\\(640\\) != nb\\*z"):
        registry_from_dict(d)
    # layer_deg 长度 != mb
    d = _spec_dict()
    d["shapes"][1]["layer_deg"] = d["shapes"][1]["layer_deg"][:-1]
    with pytest.raises(ValueError, match="layer_deg 长度"):
        registry_from_dict(d)
    # deg 超过内核对齐 lane 数
    d = _spec_dict()
    d["shapes"][0]["layer_deg"][0] = 9
    with pytest.raises(ValueError, match="超过内核对齐 lane 数"):
        registry_from_dict(d)
    # expect 与推导不一致（规格与生成表脱节）
    d = _spec_dict()
    d["shapes"][0]["expect"]["msg_words"] = 2817
    with pytest.raises(ValueError, match="expect"):
        registry_from_dict(d)
    # 重复 id / 重复 n / 重复表头
    d = _spec_dict()
    d["shapes"][1]["id"] = "n648"
    with pytest.raises(ValueError, match="id 重复"):
        registry_from_dict(d)
    d = _spec_dict()
    d["shapes"][1]["n"] = 648
    d["shapes"][1]["z"] = 27
    with pytest.raises(ValueError, match="n 重复"):
        registry_from_dict(d)
    d = _spec_dict()
    d["shapes"][1]["tables_header"] = d["shapes"][0]["tables_header"]
    with pytest.raises(ValueError, match="tables_header 重复"):
        registry_from_dict(d)
    # 缺字段
    d = _spec_dict()
    del d["shapes"][0]["layer_deg"]
    with pytest.raises(ValueError, match="规格字段"):
        registry_from_dict(d)


# ---------------------------------------------------------------------------
# 生成物
# ---------------------------------------------------------------------------

def test_emit_header_structure():
    reg = load_spec(SPEC)
    text = emit_header(reg, source=SPEC.name)
    assert "#ifndef WL_RTDESC_WIFI_LDPC_H" in text
    assert "#define RD_N_SHAPES 3u" in text
    assert "#define RD_MAX_N 1944u" in text
    assert "#define RD_MAX_MSG_WORDS 8256u" in text
    assert "#define RD_MAX_E 6966u" in text
    # 基图宏逐个清理（3 份头文件各自定义 WIFI_LDPC_*）
    lines = text.splitlines()
    assert lines.count("#undef WIFI_LDPC_Z") == 3
    assert lines.count("#undef WIFI_LDPC_N") == 3
    assert lines.count("#undef WIFI_LDPC_NB") == 3
    # 只有无 desc 符号的 648 由注册表生成描述符
    assert text.count("static const wl_tiled_rg_desc_t rd_desc_") == 1
    assert "static const wl_tiled_rg_desc_t rd_desc_n648 = {" in text
    assert "&wl_wifi1296_desc" in text and "&wl_wifi1944_desc" in text
    # 动态 shape 查表 + 下发口 + 运行期调度器
    for name in ("rd_find_n", "rd_find_z", "rd_decode", "rd_job_t",
                 "rd_worker_t", "rd_sched_t", "rd_sched_init",
                 "rd_sched_plan", "rd_sched_exec", "RD_SCHED_MAX_JOBS"):
        assert name in text
    # 648 描述符字段来自推导
    assert ".ngroups = 24u," in text and ".msg_words = 2816u," in text
    assert ".zc = 27u," in text and ".kernel_cycles = 353u," in text


def test_committed_header_matches_generator():
    reg = load_spec(SPEC, CAL)   # S6：提交的生成物含校准回灌（est 校准式）
    assert GEN_HDR.is_file(), "缺少提交的生成物 rtdesc_wifi_ldpc.h"
    assert GEN_HDR.read_text(encoding="utf-8") == emit_header(reg, source=SPEC.name)


def test_cli_generates_header(tmp_path):
    out = tmp_path / "rtdesc.h"
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.rtdesc", "--spec", str(SPEC),
         "--calibration", str(CAL), "--out", str(out)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert "3 shapes" in cp.stdout and "max n=1944" in cp.stdout
    assert "cal est" in cp.stdout
    assert out.read_text(encoding="utf-8") == emit_header(load_spec(SPEC, CAL),
                                                          source=SPEC.name)


def test_bench_is_registry_driven_no_per_shape_branch():
    raw = BENCH.read_text(encoding="utf-8")
    src = re.sub(r"/\*.*?\*/", "", raw, flags=re.S)   # 去掉注释（注释里会提到码长名）
    src = re.sub(r"//[^\n]*", "", src)
    assert '#include "rtdesc_wifi_ldpc.h"' in src
    assert "rd_find_n" in src and "rd_find_z" in src
    assert "rd_sched_init" in src and "rd_sched_plan" in src and "rd_sched_exec" in src
    assert "RD_N_SHAPES * RT_CASES" in src
    # 无按码长分支、无直引具体码长表/描述符
    for banned in ("#if", "WL_WIFI_1296", "WL_WIFI_1944", "wl_wifi1296_desc",
                   "wl_wifi1944_desc", "648", "1296", "1944"):
        assert banned not in src, f"bench 不应包含按 shape 特化内容: {banned}"


# ---------------------------------------------------------------------------
# 生成头可执行验证（gcc host）
# ---------------------------------------------------------------------------

LOOKUP_HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include "rtdesc_wifi_ldpc.h"

static int g_calls, g_syn_calls, g_max_iter;
static const wl_tiled_rg_desc_t *g_desc;
static uint32_t g_n;

int wl_tiled_rg_decode(const wl_tiled_rg_desc_t *d, int32_t *llr, int32_t *msg,
                       int max_iter, uint8_t *cw, uint32_t n,
                       int (*syndrome_ok)(const uint8_t *))
{
    (void)llr;
    (void)msg;
    (void)cw;
    g_calls++;
    g_desc = d;
    g_n = n;
    g_max_iter = max_iter;
    if (syndrome_ok)
        g_syn_calls += syndrome_ok((const uint8_t *)0) ? 1 : 0;
    return max_iter;
}

static int dummy_syn(const uint8_t *cw)
{
    (void)cw;
    return 1;
}

int main(void)
{
    const rd_shape_t *s;
    if (RD_N_SHAPES != 3u) { printf("FAIL shapes\n"); return 1; }
    s = rd_find_n(648u);
    if (!s || s->z != 27u || s->groups != 24u || s->msg_words != 2816u
        || s->desc != &rd_desc_n648 || s->base == 0) {
        printf("FAIL n648\n"); return 1;
    }
    s = rd_find_n(1296u);
    if (!s || s->z != 54u || s->groups != 48u || s->msg_words != 5568u
        || s->desc != &wl_wifi1296_desc || s->e != 4698u) {
        printf("FAIL n1296\n"); return 1;
    }
    s = rd_find_n(1944u);
    if (!s || s->z != 81u || s->groups != 72u || s->msg_words != 8256u
        || s->desc != &wl_wifi1944_desc || s->e != 6966u) {
        printf("FAIL n1944\n"); return 1;
    }
    if (rd_find_n(1234u) != 0 || rd_find_n(0u) != 0) {
        printf("FAIL unknown n\n"); return 1;
    }
    if (rd_find_z(54u) != rd_find_n(1296u) || rd_find_z(7u) != 0) {
        printf("FAIL find_z\n"); return 1;
    }
    if (rd_desc_n648.ngroups != 24u || rd_desc_n648.zc != 27u
        || rd_desc_n648.msg_words != 2816u || rd_desc_n648.kernel_cycles != 353u) {
        printf("FAIL desc fields\n"); return 1;
    }
    /* rd_decode：把 n / desc 原样交给 runner */
    s = rd_find_n(1296u);
    if (rd_decode(s, (int32_t *)0, (int32_t *)0, 3, (uint8_t *)0, dummy_syn) != 3) {
        printf("FAIL rd_decode rc\n"); return 1;
    }
    if (g_calls != 1 || g_desc != &wl_wifi1296_desc || g_n != 1296u
        || g_max_iter != 3 || g_syn_calls != 1) {
        printf("FAIL rd_decode wiring\n"); return 1;
    }
    if (rd_decode((const rd_shape_t *)0, 0, 0, 1, 0, dummy_syn) != 0
        || g_calls != 1) {
        printf("FAIL rd_decode null\n"); return 1;
    }
    printf("RTDESC_LOOKUP_OK\n");
    return 0;
}
"""

SCHED_HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include "rtdesc_wifi_ldpc.h"

static int g_order[16];
static int g_norder;
static int g_clock;
static int g_use_clock;

static uint32_t est_fixed100(const rd_shape_t *s, int it)
{
    (void)s;
    return 100u * (uint32_t)(it > 0 ? it : 1);
}

static int mock_run(void *ctx, const rd_shape_t *sh, rd_job_t *job)
{
    (void)ctx;
    (void)sh;
    if (g_norder >= 16)
        return -1;
    g_order[g_norder++] = (int)(uintptr_t)job->arg;
    if (g_use_clock)
        g_clock += 50;
    else
        job->cycles = 100u * (uint32_t)job->max_iter;
    return 0;
}

static uint32_t mock_now(void *ctx)
{
    (void)ctx;
    return (uint32_t)g_clock;
}

static rd_worker_t g_w[2];

static void setup_workers(int with_clock)
{
    g_w[0].name = "w0";
    g_w[0].est = est_fixed100;
    g_w[0].run = mock_run;
    g_w[0].now = with_clock ? mock_now : 0;
    g_w[0].ctx = 0;
    g_w[1] = g_w[0];
    g_w[1].name = "w1";
}

static int test_load_balance(void)
{
    rd_job_t j[4] = {0};
    rd_sched_t s;
    uint32_t i;
    int expect_w[4] = {0, 1, 0, 1};
    for (i = 0; i < 4; i++) {
        j[i].name = "j";
        j[i].shape_n = (i % 2) ? 1296u : 648u;
        j[i].max_iter = 1;
        j[i].deps = 0;
        j[i].arg = (void *)(uintptr_t)i;
    }
    if (rd_sched_init(&s, j, 4u, g_w, 2u) != 0) return 1;
    if (rd_sched_plan(&s) != 0) return 1;
    if (s.makespan_est != 200u) { printf("lb makespan %u\n", s.makespan_est); return 1; }
    for (i = 0; i < 4; i++) {
        if (j[i].worker != (uint32_t)expect_w[i]) {
            printf("lb worker[%u]=%u\n", i, j[i].worker); return 1;
        }
        if (j[i].vfinish != 100u * (1u + i / 2u)) {
            printf("lb vfinish[%u]=%u\n", i, j[i].vfinish); return 1;
        }
    }
    g_norder = 0;
    if (rd_sched_exec(&s) != 0) return 1;
    if (g_norder != 4) return 1;
    for (i = 0; i < 4; i++) {
        if (g_order[i] != (int)s.plan[i]) return 1;
        if (!j[i].done || j[i].cycles != 100u) return 1;
    }
    return 0;
}

static int test_events_and_order(void)
{
    rd_job_t j[4] = {0};
    rd_sched_t s;
    int pos0 = -1, pos1 = -1, pos2 = -1, i;
    for (i = 0; i < 4; i++) {
        j[i].name = "j";
        j[i].shape_n = 648u;
        j[i].max_iter = (i == 3) ? 2 : 1;
        j[i].deps = 0;
        j[i].arg = (void *)(uintptr_t)i;
    }
    j[1].deps = 1u << 0;
    j[2].deps = 1u << 0;
    if (rd_sched_init(&s, j, 4u, g_w, 2u) != 0) return 1;
    if (rd_sched_plan(&s) != 0) return 1;
    if (s.makespan_est != 400u) { printf("ev makespan %u\n", s.makespan_est); return 1; }
    if (j[0].worker != 0u || j[1].worker != 0u || j[2].worker != 1u
        || j[3].worker != 0u) {
        printf("ev workers %u %u %u %u\n", j[0].worker, j[1].worker,
               j[2].worker, j[3].worker);
        return 1;
    }
    if (j[1].vfinish < j[0].vfinish + 100u || j[2].vfinish < j[0].vfinish + 100u)
        return 1;
    g_norder = 0;
    if (rd_sched_exec(&s) != 0) return 1;
    for (i = 0; i < 4; i++) {
        if (g_order[i] == 0) pos0 = i;
        if (g_order[i] == 1) pos1 = i;
        if (g_order[i] == 2) pos2 = i;
    }
    if (pos0 < 0 || pos1 < 0 || pos2 < 0 || pos0 > pos1 || pos0 > pos2)
        return 1;
    return 0;
}

static int test_clock_hook(void)
{
    rd_job_t j = {0};
    rd_sched_t s;
    setup_workers(1);
    g_use_clock = 1;
    g_clock = 0;
    g_norder = 0;
    j.name = "j";
    j.shape_n = 1944u;
    j.max_iter = 1;
    j.deps = 0;
    j.arg = 0;
    if (rd_sched_init(&s, &j, 1u, g_w, 1u) != 0) return 1;
    if (rd_sched_plan(&s) != 0) return 1;
    if (rd_sched_exec(&s) != 0) return 1;
    if (j.cycles != 50u) { printf("clock cycles=%u\n", j.cycles); return 1; }
    g_use_clock = 0;
    return 0;
}

static int test_rejections(void)
{
    rd_job_t j[17] = {0};
    rd_sched_t s;
    uint32_t i;
    for (i = 0; i < 17; i++) {
        j[i].name = "j";
        j[i].shape_n = 648u;
        j[i].max_iter = 1;
        j[i].deps = 0;
        j[i].arg = 0;
        j[i].llr = 0;
        j[i].msg = 0;
        j[i].msg_cap_words = 0u;
        j[i].cw = 0;
        j[i].shape = 0;
    }
    /* 未知 shape */
    j[0].shape_n = 999u;
    if (rd_sched_init(&s, j, 1u, g_w, 1u) != -1) return 1;
    j[0].shape_n = 648u;
    /* msg 容量不足（1944 需 8256 字） */
    j[0].shape_n = 1944u;
    j[0].msg = (int32_t *)1;
    j[0].msg_cap_words = 100u;
    if (rd_sched_init(&s, j, 1u, g_w, 1u) != -1) return 1;
    j[0].shape_n = 648u;
    j[0].msg_cap_words = 2816u;      /* 刚好够 */
    if (rd_sched_init(&s, j, 1u, g_w, 1u) != 0) return 1;
    j[0].msg = 0;
    j[0].msg_cap_words = 0u;
    /* 超 job 上限 */
    if (rd_sched_init(&s, j, 17u, g_w, 1u) != -1) return 1;
    /* 无 worker */
    if (rd_sched_init(&s, j, 1u, g_w, 0u) != -1) return 1;
    /* 依赖越界 */
    j[0].deps = 1u << 5;
    if (rd_sched_init(&s, j, 1u, g_w, 1u) != -1) return 1;
    j[0].deps = 0u;
    /* 依赖成环：plan 失败 */
    j[0].deps = 1u << 1;
    j[1].deps = 1u << 0;
    if (rd_sched_init(&s, j, 2u, g_w, 1u) != 0) return 1;
    if (rd_sched_plan(&s) != -1) return 1;
    return 0;
}

int main(void)
{
    setup_workers(0);
    if (test_load_balance() != 0) { printf("FAIL load_balance\n"); return 1; }
    if (test_events_and_order() != 0) { printf("FAIL events\n"); return 1; }
    if (test_clock_hook() != 0) { printf("FAIL clock\n"); return 1; }
    setup_workers(0);
    if (test_rejections() != 0) { printf("FAIL rejections\n"); return 1; }
    printf("RTDESC_SCHED_OK\n");
    return 0;
}
"""


def _compile_run_harness(tmp_path: Path, src: str, expect: str) -> None:
    (tmp_path / "rtdesc_wifi_ldpc.h").write_text(
        GEN_HDR.read_text(encoding="utf-8"), encoding="utf-8")
    cfile = tmp_path / "h.c"
    cfile.write_text(src, encoding="utf-8")
    exe = tmp_path / "h"
    cp = subprocess.run(
        [GCC, "-std=c11", "-O0", "-Wall", "-Wextra", "-Wpedantic",
         "-I", str(tmp_path), "-I", str(CORE), "-I", str(INC), "-I", str(SOC_GEN),
         str(cfile), "-o", str(exe)],
        capture_output=True, text=True)
    assert cp.returncode == 0, cp.stderr
    run = subprocess.run([str(exe)], capture_output=True, text=True)
    assert run.returncode == 0, run.stdout + run.stderr
    assert expect in run.stdout


@pytest.mark.skipif(GCC is None, reason="需要 host gcc 编译生成头做可执行验证")
def test_generated_header_lookup_and_decode_wiring(tmp_path):
    _compile_run_harness(tmp_path, LOOKUP_HARNESS, "RTDESC_LOOKUP_OK")


@pytest.mark.skipif(GCC is None, reason="需要 host gcc 编译生成头做可执行验证")
def test_runtime_scheduler_load_balance_events_and_rejections(tmp_path):
    _compile_run_harness(tmp_path, SCHED_HARNESS, "RTDESC_SCHED_OK")
