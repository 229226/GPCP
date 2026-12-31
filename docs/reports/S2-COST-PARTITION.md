# S2：代价模型升级（带宽/容量/启动开销）+ 代价驱动全局 offload 划分 + Roofline

> 日期：2026-12-30　范围：S2（`SOC-LEVEL-COMPILER-ROADMAP.md` §8 第 9 条 / §3 S2）
> 目标：把「规则判 host（能编译就下沉）」升级为「**代价驱动划分 + Roofline**」：
> `cost.py` 扩展为含带宽/容量/启动开销的模型；新增 partition 搜索（CPU/CGRA 决策，含
> Amdahl、覆盖率、启动/首装开销、依赖与双缓冲重叠）；把 E0–E4 / coverage ledger / held-out
> 审计的数据回灌为标定参数。验收：对冻结 held-out 48 给出代价驱动建议，与 blocker 判定一致
> 或更优，且每个算子可解释（入选理由 + 代价 + Roofline）。

---

## 1. 代价模型升级（`cgracc/cost.py`）

保留旧 `estimate(schedule, dfg, model)`（搜索器排序用），新增 **算子/阶段级** 的 SoC 代价模型：

### 1.1 `SocCostModel`（几何 + 带宽 + 容量 + 启动开销）

| 维度 | 字段（默认值） | 来源 |
|---|---|---|
| 容量 | `spad_words=2048`、`tiles=1` | `from_target(model)`：`store.spad`（private 取 `words_per_tile`/`tiles`） |
| 带宽/事务 | `beat_bits=64`、`max_burst_beats=32`、`single_cyc=43.7`、`burst_base_cyc=19.0`、`burst_beat_cyc=3.0`、`ddr_bytes_per_cycle=8.0` | target `move.engines.dma` + C1 `XferCost`（DDR-M 实测）+ 峰值 8 B/拍口径（AGENTS §3.1） |
| 启动开销 | `install_cyc=1225.0`、`call_overhead_cyc=117.0`、`const_word_cyc=42.0`、`loop_overhead_cyc=92.0` | S1.4 `KernelLaunchCost`（FFT256 干净 dump + HAL stats 标定） |
| AGU run | `run_overhead_cyc=140.0` | S1.3 `AguRunCost` |
| 先验 | `speedup_prior` | `Calibration`（coverage ledger 实测加速比中位） |

方法：
- `bulk_cycles(words, direction)`：按 `dma_max_words=1024` 分块 + `xfer.plan_bulk`（burst/single 选型）
  —— 置换 `load/store → gather/scatter`；
- `cgra_op_cost(op)` → `{compute, transfer, call, install, total}`：
  `total = install(一次) + runs×(compute + transfer) + runs×(call_overhead + launch_cycles)`；
  `io_included=True` 时 `transfer=0`（阶段拍数已含自身 I/O）；`compute<=0`（无微码）时 `total=0`（不构成选项）；
- `cpu_op_cost(op)` → `(cycles_per_call, src)`：`cpu_cycles` 字段 > 原引擎 cpu 的 `cycles` >
  `speedup_prior × compute`（标 `prior`）；`allow_prior=False` 时缺数据返回 `none`（不瞎猜）；
- `roofline(compute, ddr_in_words, ddr_out_words, actual_cycles)` → `Roofline(compute_cycles,
  memory_cycles=bytes/8B, ideal=max, bottleneck, actual, efficiency)`。

### 1.2 `Calibration`（E0–E4 / coverage ledger / held-out 回灌）

`Calibration.load(root)` 读仓库证据文件（缺失时返回 `None`，不做假标定）：

| 来源 | 回灌参数 | 当前值 |
|---|---|---|
| `docs/coverage_ledger.json` | `speedups`（加速阶段实测 `cpu_baseline/current`）；`speedup_prior`=中位；`offload_coverage`、`amdahl_max` | 4 个实测：NR[2] 2.08×、NR[6a] 42.67×、NR[9] 2.95×、WiFi LDPC 7.14× → **prior 5.04×**；覆盖 NR 91.56%（Amdahl 11.85×）、WiFi 31.59%（1.46×） |
| `docs/history/data/P2.G4.json` | `heldout`（suite 48 / passed 35 / 72.9% / blocker_counts） | 与 S2 重采一致 |
| `docs/bench_ladder.yaml` | `evidence`（E0–E4 各组目标数 / 预算） | E0 12 组目标…（证据级别分布） |

`Calibration.summary()`/`to_dict()` 可打印/落盘；`SocCostModel` 在 `plan_partition` 里自动挂 `speedup_prior`。

---

## 2. 代价驱动全局划分（`cgracc/partition.py`）

### 2.1 决策规则（每算子 `reason` 可解释）

1. **blocker / 容量门**：`op.blockers` 非空，或 `spad_words > 每 tile 容量` → 留主机；
2. **缺数据**：没有 CPU 侧代价（`cpu_src=none`）或没有 CGRA 微码拍数 → 保留原引擎，不瞎猜；
3. **净收益门**（AGENTS §2 ④）：`savings = cpu_total − cgra_total > 0` → 下沉 CGRA；
   否则留主机（净亏），并给**临界调用次数** `breakeven_runs = floor(install / (cpu − compute − transfer − call)) + 1`
   （单次调用开销已吃掉全部增收时 `None`＝跑多少次都不赚）。

### 2.2 搜索（耦合目标：makespan + 双缓冲重叠）

- 目标函数 = DAG **makespan**（按选定引擎代价重算关键路径，依赖由张量/`after` 给出）；
- 相邻两个 CGRA 算子满足双页规则（`spad_words>0` 且 `2·spad_words ≤ 每 tile 容量`、非
  `io_included`、有输入装载）时，后继输入预取可与前驱计算重叠：
  `bonus = min(前驱计算总拍, 后继输入装载总拍)`；
- 邻域 =「单算子翻转」+「相邻成对转 CGRA」，坐标下降（≤4 轮），`search_steps` 记录每步
  翻转的算子与收益 —— 可找出**单个净亏、成对可赚**的组合。

### 2.3 全局指标（`PartitionPlan`）

`cpu_baseline` / `cpu_measured` / `cpu_prior`、`planned_serial`、`planned_makespan` vs
`cpu_makespan`、`speedup_serial` / `speedup_makespan`、`amdahl_coverage`、`amdahl_max_speedup`、
`counts{cgra, host_blocked, host_netloss, kept_original}`、`evaluable/unknown_cpu`、`issues`；
`summary()` 逐算子给 `engine_in→out | cpu | cgra(compute+transfer+overhead) | Roofline | reason`；
`to_dict()`/`save()` 落盘。输出含先验估计时摘要显式标「含先验（estimate）」，不冒充实测。

### 2.4 IR / CLI 改动

- `OpNode` 增 `cpu_cycles` / `cgra_cycles`（单次调用反事实代价，默认 0=未知；schema 向后兼容）；
- `python -m cgracc workload --spec ... --arch ... --target-path ... --offload [--offload-json OUT] [--no-prior]`。

---

## 3. 冻结 held-out 48 的代价驱动划分（验收）

### 3.1 数据采集（`tools/s2_heldout_costs.py`）

对冻结 48 函数重跑与 P2.G0/G4 审计相同的 `compile-c --auto --arch gpcp_4x4_tiled
--spad-addressing replicate --route`，额外采集 `partition.json` 的 `nodes/segments/stub` 与
emit `manifest.json` 的 `input_words/output_words/n_scalars`：

- 输出 `docs/reports/data/S2-heldout-48-costs.json`（**35/48=72.9% 可编译**，blocker 分布与
  P2.G4 完全一致：CONTROL 6 / ANALYSIS-Q区间未知 2 / SHAPE 1 / MEMORY-全局指针 1 /
  RESOURCE-路由中转区 1 / OTHER 1 / ANALYSIS-Q格式 1）；
- 冻结为 S0 workload：`cgracc/workloads/heldout_48.json`（48 ops：`engine=cgra` + `cgra_cycles`
  = segments 和，或 `engine=cpu` + `blockers`/`reason`；`ddr_in/out_words` 来自 manifest）。

### 3.2 结果（`workload ... --offload`，先验 5.04×）

| 项 | 结果 |
|---|---|
| **与 blocker 判定一致性** | 13 个不可编译函数 **13/13** 判 host（`eligible=False`，reason=主 blocker）；35 个可编译函数全部进入代价比较（`eligible=True`）—— 判定集合与 P2.G4 审计**逐函数一致** |
| **代价驱动refinement（更优）** | 35 个候选中：**1 个** 单次调用净收益 → 下沉 CGRA（`h_crc24_step`：微码 375、首装 1,225+调用 117 → cgra 1,739 vs CPU 先验 1,892，**净收益 +153 拍 / 1.09×**）；**34 个** 单次调用净亏 → 留主机（微码仅 4–139 拍，被首装 1,225 + 调用 117 主导），其中 8 个给出临界 `runs`（4–48 次：`h_branchy16` 4、`wl_mmse_sc_blk` 6、`h_dot16_q15` 16、`h_pack16_bits` 16、`h_scale16_var` 17、`h_fir8_q15` 39、`wl_fft8_blk` 41、`h_matvec8x8_q15` 48） |
| 全局（35 个可评估算子，先验基线） | CPU 基线 7,683 拍 → 规划 7,530（1.02×）；makespan 1,892 → 1,739（1.09×）；Amdahl 覆盖 24.6%（上限 1.33×） |
| 可解释性 | 每算子带 `cpu_total/cgra_total(compute+transfer+overhead)/savings/breakeven_runs/roofline/reason`；如 `h_crc24_step`：`净收益 +153 拍（1.09×；cpu_src=prior）`，`h_matvec8x8_q15`：`净亏 1,199 拍（cgra 含首装 1,225 + 搬运 177；cpu_src=prior，临界 runs=48）` |

> 结论：**与现有 blocker 判定一致（13/13 + 35/35 集合相等），且补上了规则划分缺失的「净收益门」**
> —— 单次调用的单元核（held-out 集）多数不该下沉；若在链内被复用（runs ≥ 临界值）则翻转。
> 这正是 AGENTS §2 ④「预计 run 固定开销 > 被下沉计算量时不下沉，除非可重叠」的自动化。

### 3.3 局限（如实说明）

- held-out 48 没有 CPU 侧实测拍数，`cpu_cycles` 由 coverage ledger 先验（5.04×）估计（`cpu_src=prior`）：
  决策对先验敏感（若先验更大则更多核过净收益门）。可在 `heldout_48.json` 填实测 `cpu_cycles` 覆盖；
  `--no-prior` 时缺数据的核**保留原引擎**而不猜。
- 先验来自 4 个**阶段级**实测加速比（2.08–42.67×），中位 5.04× 只是数量级先验，不代表逐核精度。
- `bench_ladder` 的 E0–E4 目前只回灌为证据分布（`Calibration.evidence`），尚未反向约束单核代价参数。
- 搜索目标是 makespan + 成对预取重叠（1 跳）；跨多级流水/多引擎（DMA/CPU 并发）留给 S3。

---

## 4. 真实整链：LTE PDSCH 链的划分输出（`workload --spec workloads/lte_pdsch_chain.json --offload`）

- 3 个 CGRA 阶段（ofdm_modulate / ofdm_demodulate / decode）保留 CGRA（`io_included` → 搬运 0，
  cgra 代价 = 阶段实测 + 首装 1,225 + 调用 117），CPU 侧为 ledger 先验 → 净收益巨大；
- 8 个 CPU 阶段无 `cgra_cycles` → **保留原引擎**（reason「无 CGRA 微码代价（cgra_cycles=0）」），
  不硬凑；
- 指标：`可评估 11`（CPU 实测 120,602 + 先验 10,061,468）→ 规划串行 2,119,042（4.81×，标
  **含先验/estimate**）；Amdahl 覆盖 98.8%（先验口径）。`--no-prior`：仅 8 个 CPU 阶段可评估、
  3 个 CGRA 阶段保留原引擎。

---

## 5. 验证与证据

- 新增单测 `cgracc/tests/test_s2_partition.py` **15 passed**（`SocCostModel` 几何/`bulk_cycles`
  分块与选型/`roofline`/`cgra_op_cost`/`cpu_op_cost` 三种来源、`Calibration.load` 从真实
  ledger+heldout+ladder 回灌、blocker/SPAD 门、净收益+临界 runs、先验/`allow_prior=False`、
  CPU-only 保留原引擎、搜索找成对重叠、LTE 链划分、冻结 held-out 48 一致性+可解释性、CLI）；
- 全量 `pytest tests -q`：**318 passed / 11 failed / 98 subtests**（11 项为 master 既有失败）；
- 契约 `python3 tools/check_contracts.py`：**PASS**；
- 数据归档：`docs/reports/data/S2-heldout-48-costs.json`、`cgracc/workloads/heldout_48.json`。

## 6. 下一步（S3）

S3 全 SoC 调度与并发/重叠：把 `partition` 的划分结果 + `memplan` 的双缓冲/预取计划接到
跨 kernel 软件流水（DMA/AGU/CGRA/CPU 重叠、异步 HAL 主线化），用 RTL 同二进制 A/B 验证。
