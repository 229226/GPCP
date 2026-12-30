# S1 — 全程序内存/搬运规划器（DDR 生命周期复用 + SPAD 分块 staging + 双缓冲预取）

> 日期：2026-12-30；承接 `docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md` §3「S1 统一内存层次 +
> 全局数据放置/搬运规划」。在 S0（`S0-WORKLOAD-GRAPH-IR.md`）之上落地**首增量 S1.1**：
> `cgracc/memplan.py` + `xfer.plan_bulk` + `python -m cgracc workload ... --plan`。
> **不改任何生成物**；`xfer`/`memplan`/`workload` 三组单测 42 passed（WSL py3.10）。

## 1. 做了什么（规划三件事）

| 能力 | 实现 | 说明 |
|---|---|---|
| **buffer 生命周期 + DDR 放置/复用** | `plan_workload` 步骤 1–2 | 按拓扑序算每个张量存活区间 `[first,last]`（闭区间）；`const` 钉在常驻区（从 `ddr_base` 起、不复用）；`ddr` 张量在动态区按区间复用做 **first-fit**（释放 `last < first_new` 的块后填洞），输出 arena 峰值、无复用总量、复用节省 |
| **SPAD 分块 staging（tiling）** | `split_chunks` + `Move` | `cgra` 算子工作区 `spad_words`/tile，单次可驻留数据 `chunk = min(spad_words × tiles, DMA_MAX_WORDS)` 字；张量按该上限切块（块长按拍对齐、最后一块可短），每块用 **`xfer.plan_bulk`** 在 `burst`/`single` 间按同一份 `XferCost` 选便宜的，累加预测拍数；`const` 常驻不计搬运 |
| **双缓冲 / 预取** | `MemPlan` 步骤 4 + `OpSlot` | `2 × spad_words ≤ 每 tile 容量` 才能分 ping-pong 两页（交替 page 0/1）；`pipeline=True` 按拓扑序线性化，用「当前算子计算 ‖ 下一算子输入预取」的保守 2 级模型给 `pipelined_cycles`/`overlap_saved`（写回不建模重叠） |

**`io_included` 语义**（S0 的 `OpNode` 加法：新增可选字段，默认 `False`）：
整段 profile 快照的 `cycles` 已包含自身 I/O → 不叠加搬运、不建模重叠，模型搬运只作对照预算；
`manifest.json` 反填的纯计算内核为 `False` → 搬运叠加、可做预取重叠。LTE 链 11 个阶段全为
`io_included=true`（拍数来自 P4.10 prof 的整段计时）。

**几何参数全部来自 target**：SPAD 容量/tiles、DMA 拍宽/突发上限取自 `model.yaml`
（`store.spad`、`move.engines.dma`）；没有 model 时必须显式传
`spad_words/tiles/beat_bits/max_burst_beats`——编译器不内置芯片参数。
LTE 链用 `gpcp_4x4_tiled` → `spad=128/tile ×16 tiles`（私有）、`dma=64bit×32beats`。

**`xfer.plan_bulk`（新增，连续字块版）**：
`burst = Σ_i (burst_base + burst_beat × beats_i)`（按 `max_burst_beats` 切笔，最后一笔不足）、
`single = beats × single_cyc`，取小者；`beats = ceil(words / (beat_bits/32))`；
方向参数沿用 `gather/scatter`；非法几何（`beat_bits` 非 32 倍数、`max_burst_beats<1`）报错。

## 2. API / CLI

```python
from cgracc.memplan import plan_workload
plan = plan_workload(wl, model, pipeline=True)   # 或显式几何 kwargs
plan.allocs / plan.moves / plan.slots
plan.ddr_total_words / ddr_sum_words / const_words / spad_peak_per_tile
plan.stage_cycles / move_cycles / modeled_extra_cycles / serial_cycles / pipelined_cycles
plan.save("build/plan.json"); plan.summary(); plan.issues
```

```bash
python -m cgracc workload --spec cgracc/workloads/lte_pdsch_chain.json \
    --arch gpcp_4x4_tiled --target-path GPCP_RTL/compiler/targets \
    --plan --plan-json build/lte_plan.json
```

`--plan` 需要 `--arch`（几何取自 target）；`--plan-json` 落盘 `MemPlan.to_dict()`。

## 3. LTE PDSCH 整链规划结果（`gpcp_4x4_tiled`）

**DDR 分配**（const 0..18,713 常驻；动态区 first-fit 复用）

| 张量 | space | addr | words | live |
|---|---|---:|---:|---|
| `twiddle` | const | 0 | 18,688 | [5,6] |
| `scr_table` | const | 18,688 | 25 | [3,9] |
| `td_wave` | ddr | 20,799 | 17,536 | [5,6] |
| `rx_grid` | ddr | 18,839 | 960 | [6,8] |
| `llr_tuple` | ddr | 18,713 | 324 | [9,10] |
| …（共 14 项） | | | | |

- arena 峰值 **38,335** words（const 18,713 + 动态峰值 19,622）；无复用总量 40,449 → **复用省 2,114**；
- 复用示例：`rx_grid` 复用 `coded_bits` 释放的洞（18,839）；`llr_tuple` 复用动态区头部（18,713）。

**SPAD / 搬运计划**

| 算子 | engine | spad/tile | pages | load 拍 | store 拍 | stage 拍 | io 含 |
|---|---|---:|---|---:|---:|---:|---|
| `ofdm_modulate` | cgra | 48 | 2 (p0) | 1,744 | 31,548 | 695,317 | yes |
| `ofdm_demodulate` | cgra | 48 | 2 (p1) | 31,548 | 1,744 | 501,635 | yes |
| `decode` | cgra | 100 | 1 | 600 | 58 | 797,462 | yes |
| 其余 8 个 | cpu | 0 | 1 | 0 | 0 | 120,602 | yes |

| op | tensor | dir | words | chunks | beats | mode | bursts | pred 拍 |
|---|---|---|---:|---:|---:|---|---:|---:|
| `ofdm_modulate` | `grid` | load | 960 | 2 (480+480) | 480 | burst | 16 | 1,744 |
| `ofdm_modulate` | `td_wave` | store | 17,536 | 23 (22×764+728) | 8,768 | burst | 276 | 31,548 |
| `ofdm_demodulate` | `td_wave` | load | 17,536 | 23 | 8,768 | burst | 276 | 31,548 |
| `ofdm_demodulate` | `rx_grid` | store | 960 | 2 | 480 | burst | 16 | 1,744 |
| `decode` | `llr_tuple` | load | 324 | 1 | 162 | burst | 6 | 600 |
| `decode` | `rx_info` | store | 26 | 1 | 13 | burst | 1 | 58 |

- 模型搬运合计 **67,242 拍**（对照预算）；因 `io_included=true` → **不叠加**：
  `串行 2,115,016 = 流水 2,115,016`（预取重叠 0）；
- 双缓冲页：FFT 两阶段 `2×48=96 ≤ 128` → `pages=2`、p0/p1；`decode` `2×100=200 > 128`
  → 只能单页（Turbo 译码无法再叠一层预取）；
- 峰值 SPAD **100 / 128 每 tile**；`issues: OK`。

**读法**：`decode` 的 100/128 与 `td_wave` 的 17,536 字 → 23 块流式，是这条链的两个结构性瓶颈；
若未来把 `cycles` 拆成 compute-only（`io_included=false`），S1 的预取模型即可量化重叠收益
（见下节合成用例）。

**合成 2 算子链（`io_included=false`）**：2×(1000 拍计算, 64 字 load/store→各 115 拍 burst)：
`serial 2,460 → pipelined 2,345`（下一算子输入预取 115 拍被当前计算掩盖），DDR 复用
`x@0, y@64, z@0`（128 vs 192）。

## 4. 验证

- 单测（WSL py3.10）：`pytest tests/test_xfer_plan.py tests/test_memplan.py tests/test_workload_graph.py -q`
  → **42 passed**（xfer 原 10 + 新增 `plan_bulk` 5；memplan 13；workload 14 中新增 `io_included` 断言）；
  覆盖：`split_chunks`（偶对齐/上界/整块/零）、DDR 生命周期复用（地址/峰值/无复用）、双缓冲与
  预取重叠（启用/禁用/放不下两页/io_included 不叠加）、tiling 块与 burst 代价、SPAD 超限告警、
  manifest 反填合成的 `op:in`/`op:out` 搬运、LTE 链全量数值与 DDR 地址不重叠不变式、JSON 落盘、
  CLI（缺 `--arch` 报错 / 带 target 规划并落盘）。
- 无生成物变化：只新增 `xfer.plan_bulk`/`memplan.py`/`--plan` 选项；`kernels.h`/`host_stubs.c`/
  `manifest.json` 生成路径未动。

## 5. 局限与下一步（S1.2）

1. **尚未接到生成端**：`MemPlan`/`XferPlan` 还没写进 hostgen / wlbench 驱动（CB-01/CB-02 的
   C2b）。下一步做「`plan_bulk` → 分块 ‑ burst 参数/ lane 表代码生成」，先以 FFT256 stage3
   tburst 为对照点（C1 已复现其表）验证生成物与手写表一致，再切驱动并跑 RTL 门禁。
2. **预测 vs 实测误差尚未闭环**：`XferCost` 只在 8-beat burst / 单拍 8B 上标定；`plan_bulk`
   外推到 32-beat（19+3×32=115）是模型假设，需 RTL A/B 校准（S2/S6）。
3. **SPAD 只到「算子槽位」级**：每算子 `spad_words×pages` 预算 + 页分配；未做跨算子 SPAD
   slot 复用与 SPAD↔SPAD 段间 ping-pong（`segments.py` 的 `BASE_CUT` 区）。
4. **流水模型简化**：按拓扑序线性化（不含 DAG 并行分支）、只建模输入预取、不建模写回重叠；
   分块算子的逐块计算时间按整段 `cycles` 未拆分。
5. **DDR 复用是启发式 first-fit**：不是最优区间着色（可按收益再优化）；`ddr_capacity_words`
   仅做告警。
