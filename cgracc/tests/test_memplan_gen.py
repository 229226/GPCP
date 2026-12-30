"""S1.4：`memplan_gen`（MemPlan → C 表 + 分块/双缓冲搬运驱动）单测。

有两类验证：
1. 文本/结构断言（生成物里的宏、表项、块表、重叠表）；
2. **可执行验证**：把生成的 C 头与 mock HAL（记录每次 upload/download/async 调用的
   spad 偏移、字数、同步性 + 模拟 SPAD 内存）用 gcc 编译并运行，逐项核对
   「块序列 == MemPlan.chunks、页偏移 == page×MP_PAGE_STRIDE、数据逐字一致」。
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from cgracc.archreg import load_arch
from cgracc.ir.workload import Workload
from cgracc.memplan import plan_workload, split_chunks
from cgracc.memplan_gen import emit_header, generate_file, overlap_pairs

ROOT = Path(__file__).resolve().parents[1]
CHAIN = ROOT / "workloads" / "lte_pdsch_chain.json"
GP_TARGETS = ROOT.parent / "GPCP_RTL" / "compiler" / "targets"
GCC = shutil.which("gcc") or shutil.which("cc")

GEOM = dict(spad_words=64, tiles=2, beat_bits=64, max_burst_beats=32)


def _chain2():
    """两算子链：x(60 字) → a → y(60) → b → z(60)；spad 64×2 → 块 (30,30)、双页。"""
    data = {
        "name": "gen2",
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
    }
    return Workload.from_dict(data)


def test_emit_header_tables_and_chunks():
    plan = plan_workload(_chain2(), **GEOM)
    text = emit_header(plan)
    assert "#define MP_SPAD_PER_TILE 64u" in text
    assert "#define MP_TILES 2u" in text
    assert "#define MP_PAGE_STRIDE 32u" in text      # 双缓冲两页各占每 tile 容量一半（S3 修正）
    assert "#define MP_MAX_PAGES 2u" in text
    assert f"#define MP_DDR_ARENA_WORDS {plan.ddr_total_words}u" in text
    assert "#define MP_N_BUFS 3u" in text
    assert "#define MP_N_MOVES 4u" in text
    for a in plan.allocs:
        assert f'{{ "{a.tensor}", {a.addr}u, {a.words}u, 0u }}' in text

    mv = {(m.op, m.tensor, m.direction): m for m in plan.moves}
    ax = mv[("a", "x", "load")]
    # chunk_cap = min(24×2, 1024) = 48 → split_chunks(60, 48) = (30, 30)
    assert ax.chunks == split_chunks(60, 48) == (30, 30)
    assert max(ax.chunks) <= 48 and sum(ax.chunks) == 60
    for i, m in enumerate(plan.moves):
        vals = ", ".join(f"{c}u" for c in m.chunks)
        assert f"static const uint16_t mp_chunks_{i}[{len(m.chunks)}] = {{ {vals} }};" in text
    # move 行：a/x load → buf 0, dir 0, page 0；b/y load → 第二页（ping-pong）
    assert f'{{ "a", "x", 0u, 0u, 0u, {len(ax.chunks)}u, 0u, {int(round(ax.pred_cycles))}, mp_chunks_0 }}' in text
    idx_y = [i for i, a in enumerate(plan.allocs) if a.tensor == "y"][0]
    n_y = len(mv[("b", "y", "load")].chunks)
    assert f'{{ "b", "y", {idx_y}u, 0u, 1u, {n_y}u, 0u,' in text
    # 重叠表：b 可在 a 计算期间预取
    assert overlap_pairs(plan) == [("b", "a")]
    assert '{ "b", "a" }' in text
    assert "#define MP_N_OVERLAPS 1u" in text
    for fn in ("mp_load_move", "mp_store_move", "mp_prefetch_move",
               "mp_fetch_move", "mp_dma_wait", "mp_move_spad", "mp_move_src"):
        assert fn in text


def test_emit_header_no_moves_workload():
    wl = Workload.from_dict({"name": "empty", "tensors": [], "ops": []})
    plan = plan_workload(wl, **GEOM)
    text = emit_header(plan)
    assert "#define MP_N_BUFS 0u" in text and "#define MP_N_MOVES 0u" in text
    assert "#define MP_N_OVERLAPS 0u" in text
    assert "mp_moves[1]" in text and "mp_bufs[1]" in text


def test_manifest_workload_implicit_bufs_resolved():
    man = [
        {"name": "k1", "segments": [100], "input_words": {"%0": 1500},
         "output_words": {"%1": 80}, "scalars": {"%2": 0}},
        {"name": "k2", "segments": [50], "input_words": {"%0": 80},
         "output_words": {}, "scalars": {}},
    ]
    plan = plan_workload(Workload.from_manifest(man), **GEOM)
    names = {a.tensor for a in plan.allocs}
    assert names == {"k1:in", "k1:out", "k2:in"}
    # 隐式缓冲也是 ddr 动态区，且 k1:in / k2:in 存活区间不重叠 → 可复用
    A = {a.tensor: a for a in plan.allocs}
    assert A["k1:in"].space == "ddr" and A["k1:in"].words == 1500
    assert A["k1:in"].addr == A["k2:in"].addr
    text = emit_header(plan)
    moves_body = text.split("static const mp_move_t mp_moves[")[1].split("};")[0]
    assert "0xFF" not in moves_body
    # 无 spad_words → chunk_cap = DMA_MAX_WORDS(1024)：1500 字 → 2 块 (750,750)
    assert plan.moves[0].tensor == "k1:in" and plan.moves[0].chunks == (750, 750)


HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "plan.h"

#define SPAD_MAX 4096
static uint32_t g_spad[SPAD_MAX];
typedef struct { uint32_t spad, words; int async; } rec_t;
static rec_t g_log[256];
static int g_n, g_waits;

static void rec(uint32_t spad, uint32_t words, int async)
{
    if (g_n < 256) { g_log[g_n].spad = spad; g_log[g_n].words = words;
                     g_log[g_n].async = async; g_n++; }
}
int cgracc_target_upload(uintptr_t base, uint32_t spad, const void *src, uint32_t words)
{
    (void)base;
    if (spad + words > SPAD_MAX) return -1;
    rec(spad, words, 0);
    memcpy(&g_spad[spad], src, (size_t)words * 4u);
    return 0;
}
int cgracc_target_download(uintptr_t base, uint32_t spad, void *dst, uint32_t words)
{
    (void)base;
    rec(spad, words, 0);
    memcpy(dst, &g_spad[spad], (size_t)words * 4u);
    return 0;
}
int cgracc_target_upload_async(uintptr_t base, uint32_t spad, const void *src, uint32_t words)
{
    (void)base;
    if (spad + words > SPAD_MAX) return -1;
    rec(spad, words, 1);
    memcpy(&g_spad[spad], src, (size_t)words * 4u);
    return 0;
}
int cgracc_target_download_async(uintptr_t base, uint32_t spad, void *dst, uint32_t words)
{
    (void)base;
    rec(spad, words, 1);
    memcpy(dst, &g_spad[spad], (size_t)words * 4u);
    return 0;
}
int cgracc_target_dma_wait(uintptr_t base) { (void)base; g_waits++; return 0; }

static const mp_move_t *find_move(const char *op, const char *tensor, unsigned dir)
{
    unsigned i;
    for (i = 0; i < MP_N_MOVES; i++)
        if (mp_moves[i].op && strcmp(mp_moves[i].op, op) == 0
            && mp_moves[i].tensor && strcmp(mp_moves[i].tensor, tensor) == 0
            && mp_moves[i].dir == dir)
            return &mp_moves[i];
    return 0;
}

/* 核对一次搬运的调用序列：逐块落在同一窗口基址 page_base，字数 == chunks[i]，
 * 异步位一致，且块字数之和 == 张量字数 */
static int check_chunks(const mp_move_t *m, uint32_t page_base, int async)
{
    unsigned i;
    uint32_t off = 0u;
    if (g_n != (int)m->n_chunks) {
        printf("FAIL calls n=%d expect %u\n", g_n, (unsigned)m->n_chunks);
        return 1;
    }
    for (i = 0; i < m->n_chunks; i++) {
        uint32_t c = (uint32_t)m->chunks[i];
        if (g_log[i].spad != page_base || g_log[i].words != c || g_log[i].async != async) {
            printf("FAIL log[%u]=(%u,%u,%d) expect (%u,%u,%d)\n", i,
                   g_log[i].spad, g_log[i].words, g_log[i].async,
                   page_base, c, async);
            return 1;
        }
        if (mp_chunk_off(m, i) != off) {
            printf("FAIL mp_chunk_off(%u)=%u expect %u\n", i, mp_chunk_off(m, i), off);
            return 1;
        }
        off += c;
    }
    if (off != mp_bufs[m->buf].words) {
        printf("FAIL chunk sum %u != words %u\n", off, (unsigned)mp_bufs[m->buf].words);
        return 1;
    }
    return 0;
}

int main(void)
{
    uint32_t arena[MP_DDR_ARENA_WORDS > 0 ? MP_DDR_ARENA_WORDS : 1];
    uint32_t i, n, last_off;
    const mp_move_t *m_ax, *m_ay, *m_by, *m_bz;
    uint32_t nwx, off_x, *p;

    if (MP_N_BUFS != 3u || MP_N_MOVES != 4u || MP_N_OVERLAPS != 1u) {
        printf("FAIL counts bufs=%u moves=%u overlaps=%u\n",
               (unsigned)MP_N_BUFS, (unsigned)MP_N_MOVES, (unsigned)MP_N_OVERLAPS);
        return 1;
    }
    if (mp_overlaps[0].prefetch_op == 0 || mp_overlaps[0].during_op == 0
        || strcmp(mp_overlaps[0].prefetch_op, "b") != 0
        || strcmp(mp_overlaps[0].during_op, "a") != 0) {
        printf("FAIL overlap entry\n");
        return 1;
    }
    for (i = 0; i < MP_DDR_ARENA_WORDS; i++) arena[i] = 0xA0000000u + i;
    m_ax = find_move("a", "x", 0u); m_ay = find_move("a", "y", 1u);
    m_by = find_move("b", "y", 0u); m_bz = find_move("b", "z", 1u);
    if (!m_ax || !m_ay || !m_by || !m_bz) { printf("FAIL find_move\n"); return 1; }
    if (m_ax->n_chunks != 2u || m_ax->chunks[0] != 30u || m_ax->chunks[1] != 30u) {
        printf("FAIL chunk table\n");
        return 1;
    }
    if (m_ax->page != 0u || m_by->page != 1u) { printf("FAIL page assign\n"); return 1; }
    if (mp_move_spad(m_ax) != 0u || mp_move_spad(m_by) != MP_PAGE_STRIDE) {
        printf("FAIL page spad offset\n");
        return 1;
    }
    nwx = mp_bufs[m_ax->buf].words;
    off_x = mp_bufs[m_ax->buf].off;
    n = (uint32_t)m_ax->n_chunks;
    last_off = mp_chunk_off(m_ax, n - 1u);

    /* 1) a ← x：单块 load + 整张量流式 load（窗口复用：块都落 page0 基址） */
    if (mp_load_chunk(0u, m_ax, 0u, mp_move_src(m_ax, arena)) != 0) {
        printf("FAIL load_chunk\n"); return 1;
    }
    if (g_n != 1 || g_log[0].spad != 0u || g_log[0].words != 30u) {
        printf("FAIL chunk0 log\n"); return 1;
    }
    for (i = 0; i < 30u; i++)
        if (g_spad[i] != 0xA0000000u + off_x + i) { printf("FAIL chunk0 data\n"); return 1; }
    g_n = 0;
    if (mp_load_move(0u, m_ax, mp_move_src(m_ax, arena)) != 0) { printf("FAIL load\n"); return 1; }
    if (check_chunks(m_ax, 0u, 0)) return 1;
    for (i = 0; i < 30u; i++)
        if (g_spad[i] != 0xA0000000u + off_x + last_off + i) {
            printf("FAIL load last-chunk data at %u\n", i); return 1;
        }

    /* 2) a → y：同步流式 store（写 DDR y 区后 2 块均覆盖） */
    g_n = 0;
    p = arena + mp_bufs[m_ay->buf].off;
    for (i = 0; i < nwx; i++) p[i] = 0;
    /* 先在窗口放可区分数据：window[i] = 0xB0000000+i */
    for (i = 0; i < nwx; i++) g_spad[i] = 0xB0000000u + i;
    if (mp_store_move(0u, m_ay, p) != 0) { printf("FAIL store\n"); return 1; }
    if (check_chunks(m_ay, 0u, 0)) return 1;
    for (i = 0; i < nwx; i++) {
        uint32_t want = 0xB0000000u + (i >= last_off ? i - last_off : i);
        if (p[i] != want) { printf("FAIL store data at %u: %08x\n", i, p[i]); return 1; }
    }

    /* 3) 双缓冲预取 b ← y 到 page1（spad 偏移 MP_PAGE_STRIDE+），异步 + wait 收敛 */
    g_n = 0;
    if (mp_prefetch_move(0u, m_by, mp_move_src(m_by, arena)) != 0) {
        printf("FAIL prefetch\n"); return 1;
    }
    if (check_chunks(m_by, MP_PAGE_STRIDE, 1)) return 1;
    if (g_waits != 0) { printf("FAIL prefetch waited early\n"); return 1; }
    if (mp_dma_wait(0u) != 0 || g_waits != 1) { printf("FAIL wait\n"); return 1; }
    for (i = 0; i < 30u; i++)
        if (g_spad[MP_PAGE_STRIDE + i] != 0xB0000000u + i) {
            printf("FAIL prefetch data at %u\n", i); return 1;
        }

    /* 4) 异步回写 b → z 到 arena 的 z 区（复用 x 的地址） */
    if (mp_bufs[m_bz->buf].off != off_x) { printf("FAIL reuse addr\n"); return 1; }
    g_n = 0;
    p = arena + mp_bufs[m_bz->buf].off;
    for (i = 0; i < nwx; i++) p[i] = 0;
    if (mp_fetch_move(0u, m_bz, p) != 0) { printf("FAIL fetch\n"); return 1; }
    if (check_chunks(m_bz, MP_PAGE_STRIDE, 1)) return 1;
    for (i = 0; i < nwx; i++) {
        uint32_t want = 0xB0000000u + (i >= last_off ? i - last_off : i);
        if (p[i] != want) { printf("FAIL fetch data at %u\n", i); return 1; }
    }
    printf("ALL_OK\n");
    return 0;
}
"""


@pytest.mark.skipif(GCC is None, reason="需要主机 gcc 编译生成的 C 头")
def test_generated_driver_executes_against_mock_hal(tmp_path):
    plan = plan_workload(_chain2(), **GEOM)
    generate_file(str(tmp_path / "plan.h"), plan, guard="MP_TEST_PLAN_INC")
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


@pytest.mark.skipif(not (GP_TARGETS / "gpcp_4x4_tiled" / "model.yaml").is_file(),
                    reason="GPCP_RTL target 不在旁边（独立部署 cgracc 时跳过）")
def test_lte_chain_generated_header(tmp_path):
    model, _ = load_arch("gpcp_4x4_tiled", [GP_TARGETS])
    plan = plan_workload(Workload.load(CHAIN), model)
    text = emit_header(plan, guard="MP_LTE_INC")
    assert "#define MP_DDR_ARENA_WORDS 38335u" in text
    assert "#define MP_DDR_CONST_WORDS 18713u" in text
    assert "#define MP_N_BUFS 14u" in text
    assert "#define MP_N_MOVES 6u" in text
    assert "#define MP_PRED_SERIAL 2115016" in text
    assert "#define MP_N_OVERLAPS 0u" in text          # 全部 io_included → 不生成重叠
    assert '{ "ofdm_modulate", "td_wave"' in text
    assert "static const uint16_t mp_chunks_1[23] = {" in text   # td_wave 23 块
    body = text.split("static const mp_move_t mp_moves[6] = {")[1].split("};")[0]
    rows = [ln.strip() for ln in body.splitlines() if ln.strip().startswith("{")]
    assert len(rows) == 6
    assert all(r.split(",")[6].strip() == "1u" for r in rows)   # 6 条全标 io_included=1
    if GCC is not None:
        p = tmp_path / "lte_plan.h"
        p.write_text(text, encoding="utf-8")
        cp = subprocess.run([GCC, "-std=c11", "-fsyntax-only", "-x", "c", str(p)],
                            capture_output=True, text=True)
        assert cp.returncode == 0, cp.stderr


def test_cli_memplan_gen(tmp_path):
    spec = tmp_path / "wl.json"
    _chain2().save(str(spec))
    out = tmp_path / "plan.h"
    cp = subprocess.run(
        [sys.executable, "-m", "cgracc.memplan_gen", "--spec", str(spec),
         "--spad-words", "64", "--tiles", "2", "--beat-bits", "64",
         "--max-burst-beats", "32", "--out", str(out)],
        capture_output=True, text=True, cwd=str(ROOT))
    assert cp.returncode == 0, cp.stdout + cp.stderr
    assert out.is_file() and "MP_N_MOVES 4u" in out.read_text(encoding="utf-8")
    assert "4 moves" in cp.stdout
