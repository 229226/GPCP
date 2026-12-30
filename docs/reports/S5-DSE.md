# S5 — 设计空间探索（DSE）/ auto-tuning：搜索框架 + 配置库 + 预测误差报告

> 路线图：`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md` §3 S5 / §8 第 13 条。
> 交付：`cgracc/cgracc/dse.py`（Knob/DesignSpace/EvalResult/search/ConfigLibrary/
> prediction_error + CLI）、`cgracc/configs/library.json`（配置库）、
> `cgracc/configs/anchors.json`（预测误差锚点）、`xfer.py` 的 `modes` 强制过滤与
> `w_resident` 对照 knob、`cgracc/tests/test_s5_dse.py`（11 项）。

## 0. 一句话

在 S1–S4 的可标定模型上建了**离散配置搜索框架**（grid/coordinate/random + Pareto +
配置库 + 预测误差报告），跑了两个真实场景：

- **WiFi 11be FFT256 子链**（搬运配置空间 128 组 / 54 可行）：手写全单拍基线预测
  **981,391** → DSE 找到 **210,933** 拍（**−78.5%，4.65×**），配置 = stage1/2
  `spair`、stage3 `tburst`、stage2 W 常驻（即 S1 最终生成的配置）；预测 vs 实测
  stageprof 211,080 误差 **−0.07%**，手写基线的预测误差 +1.5%~+1.8%。
- **LTE PDSCH 整链**（存储/搬运/调度 384 组配置穷举）：全部等于基线 **2,115,016**
  → 基线在配置空间内最优（`io_included` 快照 + S2 分区已判优）；链级上界分析：
  3 个 CGRA 阶段占 94.3%，8 个 CPU 阶段归零下界也差 5.70%，内存下界 22,258 拍（1.05%）→
  存储/调度配置无杠杆，进一步收益须改内核/算法。
- **预测误差报告**（21 条有效锚点）：**MAPE 1.59% / max 4.46%**；2 个离群项如实列出
  （Viterbi prep 估计 150 vs 实测 2 拍/步；S4 未校准 `est` 低估 ~36×）。S4 多码长
  LDPC 用实测 9 例拟合线性式 `groups×(2509.4 + 11245.8×iter)`，误差降到 ≤1.51%。

## 1. 框架：`cgracc/dse.py`

| 组件 | 内容 |
|---|---|
| `Knob` / `DesignSpace` | 离散候选值 + 可选约束过滤；`configs()` 确定性笛卡尔序、`size()`、`knob_dict()` |
| `EvalResult` | `objective`（越小越好）/ `feasible` / `metrics` / `issues` |
| `fft256_chain_evaluator(nsym)` | knob：`stage1_mode` / `stage2_mode` / `stage3_mode` ∈ `{auto, spair, tburst, single}` × `w_resident` ∈ `{True, False}`；调 S1.4 标定模型 `fft256_chain_model`（非法模式由 `xfer.plan_pairs(modes=…)` 抛错 → 记不可行） |
| `memplan_evaluator(wl, model)` | knob：`pipeline`（双缓冲）、`dma_max_words`（tiling 块）、`max_burst_beats`（burst 上限）、`dma_mode`（auto/single）；目标 `MemPlan.pipelined_cycles`（或 serial）；指标含 move_cycles / overlap_saved / DDR / SPAD |
| `schedule_evaluator(wl, model)` | 上述 + `async_array` / `async_dma` / `dma_channels`；执行 `plan_workload → socsched.plan_schedule`，目标 `SchedPlan.makespan` |
| `search(space, evaluator, baseline=…)` | `grid`（穷举，`budget` 小于空间数时报错防静默截断）、`coordinate`（从基线坐标下降到不动点）、`random`（种子采样）；同配置缓存；评估器异常 / 返回 `feasible=False` 记为不可行；目标并列时**基线优先**；`pareto_keys` 求非支配前沿（按 objective+指标去重） |
| `ConfigLibrary` | JSON 配置库（schema 1，按 id 记录 knobs/基线/最优/top/Pareto/域，支持覆盖重生成） |
| `prediction_error` + `anchors.json` | pred vs meas 每行误差、MAPE、max；`include=False` 的离群/校准项单独列出 |
| CLI | `python -m cgracc.dse fft256 [--library …]`、`chain --spec … --arch … --target-path … [--library …]`、`pred --anchors …` |

`xfer.py` 增量（向后兼容，默认行为不变）：`plan_pairs(..., modes=None)` 支持只允许给定
模式集合（如 `("single",)` 模拟手写单拍；集合内无合法方案抛 `ValueError`）；
`fft256_stage{1,2,3}_transfer` / `fft256_stage_model` / `fft256_chain_model` 增加
`modes` 与 stage2 `w_resident` 参数。

## 2. 场景 A：WiFi 11be FFT256 子链搬运配置（DSE 找到更优配置）

- **空间**：4 knob × 候选 → 128 组；合法性约束（stage1/2 只有 `single`/`spair` 合法，
  stage3 只有 `single`/`tburst` 合法）→ **54 组可行**，74 组被记为不可行（issue：无合法搬运模式）。
- **基线**（手写单拍）= `{"stage1_mode":"single","stage2_mode":"single","stage3_mode":"single","w_resident":true}`。
- **最优** = `{"stage1_mode":"auto","stage2_mode":"auto","stage3_mode":"auto","w_resident":true}`
  （等价显式配置 `spair/spair/tburst` 与 `auto` 同分，共 54 可行中 8 组并列最优；配置库里
  `top` 列出）。

| 项（nsym=6，预测拍数） | 手写单拍基线 | DSE 最优 | Δ |
|---|---:|---:|---:|
| stage1（data/W spair + scatter 单拍） | 416,642 | 158,594 | −258,048 |
| stage2（W 常驻 + 数据 spair） | 291,149 | 34,944 | −256,205 |
| stage3（tburst） | 273,385 | 17,180 | −256,205 |
| 搬运小计（transfer） | 945,436 | 174,978 | −770,458 |
| 内核 + 框架（不变） | 31,324 + 4,416 | 31,324 + 4,416 | 0 |
| **整链预测** | **981,391** | **210,933** | **−770,458（−78.5%，4.65×）** |

- **W 常驻 knob**：`w_resident=False`（每 run 重装 W，48 次单拍 gather）在 auto 模式下
  预测 **476,201** 拍（+265,268）→ 确认 stage2 W 常驻是必要配置。
- **实测对照（同配置的锚点）**：
  - 最优配置：S1.4 预测 210,933 vs 干净 stageprof dump 实测 211,080 → **−0.07%**
    （stage1 +0.88% / stage2 −0.81% / stage3 −3.01%）；
  - 手写单拍基线：模型预测 416,642 / 291,149 / 273,385 vs 三个 stage 各自**改动前**的
    实测 410,368（P4.75 前）/ 286,306（P4.74 前）/ 268,518（P4.70b 前）→ **+1.53% /
    +1.69% / +1.81%**（模型对「未优化基线」同样准）。
  - 配置落地后的历史整链门禁（同一配置逐步进入生成物）：stage3 tburst −252,824
    （P4.70b：1,993,455→1,740,631）、stage2 spair −245,771（P4.74：1,729,763→1,483,992）、
    stage1 spair 410,368→157,399（P4.75）；到 S3.1 整链 1,218,248（另含 Viterbi 异步 −1,355）。

## 3. 场景 B：LTE PDSCH 整链（配置空间穷举：基线最优）

- **空间**（`SCHED_KNOBS`，7 knob）：`pipeline` 2 × `dma_max_words` 4（128/256/512/1024）×
  `max_burst_beats` 3（8/16/32）× `dma_mode` 2 × `async_array` 2 × `async_dma` 2 ×
  `dma_channels` 2 = **384 组**；评估器 `schedule_evaluator(lte_chain, gpcp_4x4_tiled)`。
- **结果**：384/384 可行，`objective` **全部 = 2,115,016**（`best == baseline`，tie 基线优先，
  `improvement = 0`，Pareto 去重后 1 点）。
- **原因（模型口径）**：`lte_pdsch_chain.json` 11 阶段全部 `io_included=true`（阶段快照已含
  自身 I/O）→ `memplan` 不叠加搬运、`socsched` 无 load/store 任务；阶段间全为数据依赖的
  串行链（S3 已得 11 任务 == 2,115,016）；S2 分区已判 3 个 CGRA 保留、8 个 CPU 阶段因无
  CGRA 代价保留原引擎 → 存储/搬运/调度/kbox 均无杠杆。
- **链级上界 / Roofline 口径**：

| 量 | 值 | 占比 |
|---|---:|---:|
| 整链（基线 = 配置最优） | 2,115,016 | 100% |
| 3 个 CGRA 阶段（ofdm_mod 695,317 + ofdm_demod 501,635 + decode 797,462） | 1,994,414 | 94.30% |
| 8 个 CPU 阶段合计 | 120,602 | 5.70% |
| 「CPU 阶段归零」下界（1,994,414）距当前差距 | 120,602 | **5.70%** |
| 内存下界（44,516 字×4 B ÷ 8 B/拍） | 22,258 | 1.05% |

  → 配置空间内无更优配置；链已由 3 个 CGRA 阶段主导（距「CPU 归零」下界 5.70%），内存
  下界仅 1.05%（远非 memory-bound）。要再降需内核/算法级改动（或为 CPU 阶段补 CGRA 实现），
  不在配置层；按 §1.3 口径记为**配置空间内到顶（穷举无更优）**，严格 `L*` 需跨内核改写。

## 4. 预测误差报告（`configs/anchors.json` → `python -m cgracc.dse pred`）

**有效锚点 21 条：MAPE 1.59%、max 4.46%**（阈值 5%）：

| 组 | 行数 | 代表 | 误差 |
|---|---:|---|---:|
| FFT256 链模型（S1.4，最优配置） | 4 | 整链 210,933 vs 211,080 | −0.07% |
| FFT256 手写基线（模型 vs 改动前实测） | 3 | stage1/2/3 | +1.53% / +1.69% / +1.81% |
| FFT256 搬运/AGU 分量（S1.3 AguRunCost） | 5 | stage3 AGU 7,987 vs 8,360 | −4.46%（最大） |
| WiFi LDPC 多码长（S4 门禁 9 例，校准线性式） | 9 | `groups×(2509.4+11245.8×iter)` | −1.51% ~ +1.48%（MAPE 0.97%） |

**离群 / 待校准（`include=false`，不计入 MAPE）**：

| 项 | 预测 | 实测 | 说明 |
|---|---:|---:|---|
| Viterbi 单拍异步节省/步（S3.1 调度模型） | 150 拍/步 | 2.0 拍/步 | `prep` 时长粗估 150、实测 C 展开后 ~几十拍且 `s3_run` 派发吃掉大半 → 预测方向对、量级差 75×（S6 校准项） |
| WiFi LDPC 9-job `makespan_est`（S4 未校准 `est`） | 304,992 | 10,756,441 | `est=groups×kernel_cycles` 是算力下界（低估 ~36×）；改用校准线性式后 9 例 ≤1.51%（见上）；本轮机 S5 只出模型/报告，**未回写** S4 生成物（留 S6 回灌） |

## 5. 配置库与复现

- `cgracc/configs/library.json`：schema 1，两条条目
  - `wifi_fft256_chain`：space 128 / evaluated 128 / feasible 54 / baseline 981,391 /
    best 210,933.4 / improvement 770,457.6 / top 8 / knobs 域；
  - `lte_pdsch_rx_chain`：space 384 / evaluated 384 / feasible 384 / baseline = best =
    2,115,016 / improvement 0 / pareto 1 / top 8。
- 重生成：`python -m cgracc.dse fft256 --library configs/library.json` +
  `python -m cgracc.dse chain --spec workloads/lte_pdsch_chain.json --arch gpcp_4x4_tiled
  --target-path ../GPCP_RTL/compiler/targets --library configs/library.json`
  （`test_s5_dse.py` 锁定重生成结果与提交逐字一致）。
- 预测误差：`python -m cgracc.dse pred --anchors configs/anchors.json`。

## 6. 测试与验证

- `cgracc/tests/test_s5_dse.py` **11 passed**：空间/约束/顺序；grid/coordinate/random 与
  budget 报错；不可行与异常处理；tie 基线优先 + Pareto 去重与支配；FFT256 DSE
  （128/54 可行、981,391→210,933、非法模式不可行、W 非常驻 476,201）；`xfer` 强制模式
  （stage3 spair 非法、single 256 笔）与 W 模型；memplan 评估器 knob 方向性
  （pipeline / burst 上限 / dma_mode）+ 保守基线可被搜优；schedule 评估器；LTE 整链
  384 组全等价/基线最优/Pareto 单点；配置库往返 + 提交条目数值；CLI 重生成库与提交一致；
  anchors 预测误差（n=21、MAPE 1.59%、max 4.46%、2 离群）+ CLI `pred`。
- 全量 `pytest tests -q`：**355 passed / 11 failed / 98 subtests**（11 项为 master 既有
  基线失败，与 S5 无关；xfer 默认路径未变，原有 xfer 测试全过）。
- 无 RTL 生成物改动：仅新增 `dse.py` / `configs/*.json` / 单测，`xfer.py` 默认行为不变
  → 无需重跑 RTL 门禁；契约校验 `tools/check_contracts.py` **PASS**。

## 7. 局限与下一步

1. **搜索规模/算法**：grid 穷举（≤384 组）、coordinate、random；无代理模型/贝叶斯优化；
   每评估一次模型调用（毫秒级），不做编译/仿真在环（in-the-loop）实测搜索。
2. **II / 内核级并行度未纳入**：`II` 属微码级调度（`sched/*` + `cost.estimate`），
   需要编译级代价与耗时；本框架的评估器只用了 S1–S4 的 SoC 级模型。前置工具
   `tools/resource_sweep.py`（`compute.registers` 单 knob 编译级扫描）是其雏形。
3. **LTE 链的存储/调度无杠杆**：阶段快照 `io_included=true` 使存储/调度 knob 不改变预测；
   要把存储 DSE 用到 LTE 需先把阶段 I/O 拆出独立建模（缺逐阶段实测拆分）。
4. **校准未回灌**：`anchors.json` 的校准式（LDPC groups×(2509.4+11245.8×iter)、
   Viterbi prep）尚未写回 `rtdesc` / `socsched` 生成物 → S6 自动回灌闭环。
5. **场景覆盖**：两条场景（WiFi FFT256 子链、LTE 整链）满足 ≥2 条验收；NR 链与 S4 多码长
   调度未做配置搜索（其模型调到 1% 误差已在本轮报告）。

## 8. 文件清单

| 文件 | 变更 |
|---|---|
| `cgracc/cgracc/dse.py` | 新增：DSE 框架（DesignSpace/search/Pareto）+ 3 评估器 + `ConfigLibrary` + `prediction_error` + CLI（`fft256`/`chain`/`pred`） |
| `cgracc/cgracc/xfer.py` | `plan_pairs(modes=…)` 强制模式过滤；stage transfer / model / `fft256_chain_model` 增 `modes`/`w_resident`（默认行为不变） |
| `cgracc/configs/library.json` | 新增配置库（`wifi_fft256_chain`、`lte_pdsch_rx_chain` 两条 DSE 结果） |
| `cgracc/configs/anchors.json` | 新增预测误差锚点（21 有效 + 2 离群） |
| `cgracc/tests/test_s5_dse.py` | 新增 11 项单测 |
| `cgracc/README.md`、`docs/contracts/compiler.md`、`docs/INDEX.md`、`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`、`docs/reports/COMPILER-BACKLOG.md`（CB-12）、`docs/reports/COMPILER-ROADMAP.md` | 文档与账本 |
