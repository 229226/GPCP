# SoC 级规划能力编译器路线图（SOC-LEVEL-COMPILER-ROADMAP）

> 定位：`COMPILER-ROADMAP.md`（C0–C4）解决的是「把**单个算子/单核**的搬运、布局、burst 由编译器生成」，
> 是**窄腰**方向的首波。本文件是它的**上一层**：让 `cgracc` 从「单核微码编译器」升级为
> 「**全程序数据流 + 全 SoC 资源编排器**」，即具备 SoC 级规划能力。
> 二者不冲突：C 系列是 S 系列在「搬运」方向上的具体落地，S 系列负责把决策扩展到整个 workload 与整颗 SoC。
>
> 依据：2026-12-30 用户「为了让编译器有 SoC 级别的规划能力，现代/CGRA 编译器需要具备哪些核心功能」讨论。

---

## 0. 一句话目标

把优化的**粒度**从「一个 kernel 怎么映射到阵列 + 单核 I/O 怎么进出 SPAD」，
升级到「**对整个 workload 做全局的 划分→放置与搬运→并发调度→描述符化运行时**」，
并用**可标定的代价模型**贯穿始终、用**端到端验证**闭环。

---

## 1. 现状基线（诚实盘点，决定差距）

| 维度 | cgracc 现状 | 证据 | SoC 级要求 |
|---|---|---|---|
| IR 层级 | DFG → Schedule（单核），核间靠手写驱动串联 | `cgracc/ir/dfg.py`、`ir/schedule.py` | 全 workload 算子图 + 内存足迹 + stage 依赖 |
| 调度 | list/modulo/mesh、候选择优（局部贪心） | `sched/*.py`、`search.py` | 跨 kernel 流水 + 多引擎并发 |
| 搬运 | 单核 I/O 分块/对齐/burst（xfer C1 原型未全面接入） | `xfer.py`、`fft4096_xfer.py`、`hostgen.py` | 全程序 buffer/生命周期 + DDR↔SPAD 全局编排 + 预取流水 |
| 代价模型 | 只估单核周期 | `cost.py` | 含带宽/容量/启动开销的 Roofline 级模型 |
| 划分 | 规则式判 host（blocker 分类） | `frontend/irscan.py`、`compile-c --auto` | 代价驱动的全局 offload 划分 |
| 运行时 | 主机桩同步串行 `run_row` | `hostgen.py` | 描述符运行时 + 动态 shape + 异步调度 |
| 硬件抽象 | `model.yaml` target 插件，不内置芯片 | `targets.py`、`docs/contracts/compiler.md` | 保持并扩展为全 SoC 资源模型 |
| 验证 | **强项**：E0–E4 阶梯、TRUTH、同二进制 A/B、blocker 分类 | `docs/BENCH-LADDER.md`、`docs/TRUTH.md` | 复用，并把 profile 回灌代价模型 |
| 当前主指标 | samebin **3.714×**（841,827 vs 3,126,268）；held-out **35/48=72.9%** | `docs/STATUS.md` | 以「端到端整链拍数 + 覆盖 + 手写行数下降」为主指标 |

**结论**：微码/调度/验证底座已扎实；真正缺的是 **跨 kernel 全局 IR、全局搬运/缓冲规划、代价驱动的划分与流水** 三块。

---

## 2. 核心能力模型（6 大模块）

```mermaid
flowchart TB
  W["Workload 算子图<br/>(多制式 PHY)"] --> P["① 全局划分 Partition<br/>CPU / CGRA / 引擎"]
  P --> C["② 代价模型 / Roofline<br/>(cycles·带宽·容量·启动)"]
  C --> M["③ 内存层次 & 搬运规划<br/>放置·tiling·双缓冲·lifetime"]
  M --> S["④ 全 SoC 调度<br/>kernel流水·DMA/CGRA/CPU 重叠"]
  S --> G["⑤ 生成：微码 + DMA描述符 + 驱动/运行时"]
  G --> V["⑥ 验证：E0–E4 / 同二进制A/B / profile回灌"]
  V -. 反馈 .-> C
```

- ① **全局 IR**：算子图/数据流 → 循环平铺 → kernel 微码 → SoC 资源，四层贯通（MLIR 多 dialect 思路）。
- ② **代价模型**：可标定的 cycles + 带宽 + 容量 + 启动开销，驱动所有全局决策。
- ③ **内存层次与搬运规划**：统一建模 DDR/HBM ↔ L2/SRAM ↔ SPAD ↔ 寄存器；全局做放置、tiling、双缓冲、buffer 生命周期/复用。
- ④ **全 SoC 调度**：kernel 级软件流水、DMA 与 compute 重叠、CPU-CGRA 协同与多引擎任务图调度。
- ⑤ **描述符运行时**：descriptor-driven、动态 shape、HAL/驱动生成、同步与一致性。
- ⑥ **DSE + 验证可观测**：自动搜配置、端到端对账、逐段 profile、预测 vs 实测校准。

---

## 3. 阶段路线（S0–S6）

> 每阶段都遵循 `AGENTS.md` §4.2「编译器优先」与 §4 验收清单；纯软件/编译器改动不改 RTL 时无需重综合。
> 依赖关系：S0→S1→S2 为主线，S3/S4 可并行，S5/S6 收口。

### S0 全 workload 全局 IR（地基，P0）
- **目标**：在现有 DFG/Schedule 之上，新增「workload 算子图 + 每算子内存足迹 + stage 依赖 + 并发域」的全局 IR。
- **交付**：`cgracc/ir/` 新增 workload graph（算子节点带 DDR/SPAD 足迹、输入输出、可并行/串行域）；从现有 `partition.json`/`manifest.json` 反填；最小布局描述符（对应 CB-03）。
- **验收**：能把一条真实整链（如 LTE FFT4096 + demap + LDPC，或 WiFi 11be 全链）表达为一张可查询的全局图；无行为变化（不生成新产物）。
- **依赖**：无（可立即开工）。

### S1 统一内存层次 + 全局数据放置/搬运规划（接管 xfer，P0）
- **目标**：把 C0–C4 的单核搬运能力，上升为**全程序**的放置、tiling、双缓冲、buffer 生命周期规划。
- **交付**：
  - 在 `xfer.py`（代价模型+burst 规划，已有 C1）之上，加 **DDR↔SPAD↔SPAD 的全局搬运编排**：跨 kernel 的预取、双缓冲 ping-pong、缓冲复用；
  - 全程序 buffer allocation / lifetime（SPAD 与 DDR 统一算），输出到 hostgen 桩与 DMA 描述符；
  - hostgen 接入 XferPlan（CB-01/CB-02 的 C2b 收尾）。
- **验收**：≥1 条整链的搬运由编译器生成（手写 lane 表/参数净行数下降）；预测 vs RTL 实测误差 <5%；bit-exact + 同二进制 A/B。
- **依赖**：S0；复用 C1（`xfer.py`）、C2/C3（`cgracc.layout`）。

### S2 代价模型升级 + 代价驱动全局划分（P1）
- **目标**：从「规则判 host」升级为「代价驱动 offload 划分 + Roofline 分析」。
- **交付**：`cost.py` 扩展为含带宽/容量/启动开销的模型；新增 partition 搜索（算子放 CPU/CGRA/引擎的决策，考虑 Amdahl、覆盖率、开销、跨核依赖）；把 E0–E4 / coverage ledger 的数据回灌为标定参数。
- **验收**：对冻结 held-out 集给出代价驱动的划分建议，且与现有 blocker 判定一致或更优；决策可解释（每算子给出入选理由与代价）。
- **依赖**：S0、S1（需要全程序图与搬运代价）。

### S3 全 SoC 调度与并发/重叠（P1）
- **目标**：kernel 级软件流水 + 多引擎并发，打破当前 `run_row` 同步串行。
- **交付**：跨 kernel stage 的 double buffering；DMA/AGU/CGRA/CPU 的任务图调度与事件/屏障；异步 HAL 的实际接入（`CGRACC_EMIT_STREAM` 从可选变主线）。
- **验收**：≥1 条整链在「DMA 与 compute 重叠」下同二进制 A/B 再降；无功能回归。
- **依赖**：S1（搬运/双缓冲）、S4（运行时同步原语可选协同）。

### S4 描述符运行时 + 动态 shape（P2，对应 C3 原规划）
- **目标**：descriptor-driven、多 Zc/多 PRB/多码长不重编译；运行期调度器。
- **交付**：描述符生成 + 运行期调度（task graph、事件/负载均衡）；DMA 屏障/缓存维护/一致性由 HAL 契约明确（`docs/contracts/abi.md`）。
- **验收**：同一内核在 ≥2 个 shape 配置下 bit-exact，且无需重编译；切换开销可测。
- **依赖**：S0、S1。

### S5 设计空间探索 / auto-tuning（P2）
- **目标**：自动搜 tiling / buffer 大小 / II / 并行度 / DMA 模式，代价驱动择优，形成配置库。
- **交付**：搜索框架 + 配置库 + 预测误差报告。
- **验收**：在 ≥2 条整链上找到优于手调基线的配置（或证明已接近 Roofline）。
- **依赖**：S2（代价模型）。

### S6 验证闭环强化（贯穿，正资产复用）
- **目标**：把现有 E0–E4/TRUTH/A-B 升级为「预测 vs 实测」的自动校准闭环。
- **交付**：profile 自动回灌代价模型；每阶段 bit-exact + 同二进制 A/B + PPA 门禁模板化。
- **验收**：代价模型预测误差随轮次收敛；红区（TECH-DEBT）可追踪。
- **依赖**：贯穿全部阶段。

---

## 4. 与现有 C0–C4 的映射

| 现有 | 归属到 | 说明 |
|---|---|---|
| C0 规则/账本 | S0/S6 前置 | 编译器优先规则、backlog 账本继续沿用 |
| C1 搬运代价+规划器 `xfer.py` | **S1 组件** | SoC 级搬运规划的原子能力 |
| C2/C2b hostgen 接入、布局变体 | **S1** | 单核搬运自动化，S1 的全程序编排建立其上 |
| C3 布局-微码协同 `cgracc.layout` | **S1** | 布局搜索作为 S1 的放置子问题 |
| C4 三链泛化（FFT4096/Viterbi/LDPC） | **S1 的验收样例** | 见 §7 在途任务 P4.76 |

> 简言之：**C 系列 = S1 在“搬运”方向的纵向切片**；S0/S2/S3/S4/S5 是新增加的横向能力。

---

## 5. 每阶段验收与度量（统一口径）

1. **编译器改动层**与 IR 说明（`ir/frontend/sched/emit/hostgen`）；
2. **生成物 diff**（`kernels.h`/`host_stubs.c`/`manifest.json`/分区表/held-out 覆盖/手写行数下降）；
3. **功能**：整链 bit-exact 门禁 + 编译产物 VP 对账；
4. **性能**：RTL 同二进制 A/B（`docs/TRUTH.md` 口径）；布局/精度相关过精度门；
5. **预测可信**：代价模型预测 vs 实测误差（目标 <5%）；
6. **账本**：更新 `PROGRESS-PANEL.md` §3/§4、`COMPILER-BACKLOG.md`、`docs/INDEX.md`。

主指标（SoC 级）：**整链拍数** + **端到端覆盖率** + **手写搬运/驱动净行数** + **held-out 编译成功率** + **预测误差**。

---

## 6. 风险与边界

- **模型外推**：代价模型在 DDR-M TB 标定；`burst_base/beat` 随突发长度/读写方向/行命中变化，跨链必须 RTL A/B 校准（延续 C 系列风险）。
- **SPAD 容量与「无自动溢 DDR」**：段间值默认只在 SPAD ping-pong，SPAD 不够即判 host——S1 若要支持「中间张量溢到 DDR」，需同时改 `segments.py` 与 hostgen，是重点难点。
- **单笔 DMA ≤1024 字**、启动开销累积：大张量吞吐受限，S1 需在 tiling 层解决。
- **动态 shape / 描述符**依赖运行时与 HAL 契约演进，属 C3 原规划，跨硬件/软件协同。
- **不要把 S 系列做成“重写”**：优先在现有 `DFG/Schedule/route/segments/hostgen` 上增量扩展，避免破坏已验证底座。

---

## 7. 在途任务衔接：P4.76（C4a/C4b，FFT4096 搬运规划器）

> 来源：另一会话遗留的**未提交**工作，位于当前工作区（`master` 分支），本计划将其登记为 S1/C4 的在途依赖。

**识别（`git status` 实测）**：
- 新增：`cgracc/cgracc/fft4096_xfer.py`、`cgracc/tests/test_fft4096_xfer.py`、`wlbench_cgra/core/wl_fft4096_xfer_gen.inc`；
- 修改：`wlbench_cgra/core/wl_tiled_fft4096.c`(+136)、`wlbench_cgra/core/wl_tslice_gen.inc`(+82)、`wlbench_cgra/tools/gen_fft4096_tw.py`、`GPCP_RTL/sw/soc/Makefile`；
- 证据日志：`docs/reports/logs/P4.76-*.log`、`docs/reports/data/P4.76-*`；
- 另有旧 stash：`p470b b1 sources`（历史遗留，勿丢）。

**完成度评估（2026-12-30 实测）**：`fft4096_xfer.py` 可运行（L0/L1 spair 8×16、L2 spair 8×8、L3 tburst 16×8；`generate_text()` 正常）；单测 `test_fft4096_xfer.py` **6/6 PASS**（WSL py3.10）；生成的 `wl_fft4096_xfer_gen.inc` 与生成器一致。
**门禁证据时间线**：`probe-all` **OK**（max_abs=2 @09:11）、LTE `crc_ok=1` **OK**（@09:12）；此前 `dump/l3/old` 失败（max_abs 200/45161）已被取代。但 `fft4096_xfer.py` 于 09:14、`.inc` 于 09:13 又被修改——**晚于最后一次通过**，故**当前树未验证**。对应 `COMPILER-BACKLOG` CB-06。

**已执行处置（2026-12-30）**：
1. 已把 P4.76 全部改动（14 文件：xfer 模块+单测+生成物+内核/Makefile 改动+P4.76 日志/数据）**存档到 `p4.76-wip` 分支**（commit `8d54d0a`）；`master` 保持干净（`548ec1b`）。
2. **未合并 master**：因当前树晚于最后通过被再次修改，需先重跑门禁。
3. **最终决定（2026-12-30，用户）：P4.76 不做了**。不合并、不重跑 FFT4096/LTE 门禁；`p4.76-wip` 分支保留作历史存档（不删除、不 `checkout/reset`）；CB-06 维持 `open` 但暂缓，FFT4096 burst 规划留待 S1 的通用搬运规划（`xfer.py` 泛化）重做，而非以手写 lane 表形式收尾。
4. 恢复现场（如需查阅）：`git checkout p4.76-wip`。

**与 S 系列关系**：P4.76 原属 S1（全局搬运规划）在 FFT4096 链上的纵向切片；现放弃，S1 改为在 S0 全局 IR 之上用通用搬运规划统一解决（见 `docs/reports/S0-WORKLOAD-GRAPH-IR.md`）。

---

## 8. 立即行动（首个 Sprint 清单）

1. [x] **P4.76** 已放弃（2026-12-30 用户决定）；存档 `p4.76-wip`（`8d54d0a`）保留不合并，CB-06 暂缓（见 §7）。
2. [x] **S0 全局 IR 最小 schema** 已落地：`cgracc/cgracc/ir/workload.py`（`Workload`/`OpNode`/`Tensor`/`BufferLayout`）+ `cgracc workload` 子命令；见 `docs/reports/S0-WORKLOAD-GRAPH-IR.md`。
3. [x] **S0 目标整链**：LTE PDSCH 接收链 11 阶段 / 14 张量，锁定为 `cgracc/workloads/lte_pdsch_chain.json`（P4.10 prof 快照口径）。
4. [x] 本文与 `COMPILER-ROADMAP.md` 的边界已写进 `docs/INDEX.md`（并登记 S0 报告）。
5. [x] **S1.1 全程序内存/搬运规划器**：`cgracc/memplan.py`（DDR 生命周期 first-fit 复用、SPAD 分块 tiling、双缓冲页/预取重叠预测）+ `xfer.plan_bulk`（连续字块 burst/single 选型）+ `workload --plan`；LTE 链：DDR 38,335 vs 无复用 40,449（省 2,114）、`td_wave` 23 块流式、模型搬运 67,242 拍（io_included 不叠加）、峰值 SPAD 100/128；见 `docs/reports/S1-MEMPLAN.md`。
6. [x] **S1.2 XferPlan → 驱动生成（FFT256 stage2/stage3）**：新增 `cgracc/xfer_gen.py` + 生成物 `wlbench_cgra/core/wl_fft256_xfer_gen.inc`；`wl_tiled_fft256.c` 的 stage2 数据 spair / stage3 tburst 改用生成 lane 表与参数宏（手写表清零）；单测 8 passed；WiFi 11be RTL 门禁 **PASS（bit-exact）**；见 `docs/reports/S1.2-XFER-GEN.md`。CB-01/CB-02 → done。
7. [x] **S1.3 stage1/W 表生成 + AGU run 级代价模型**：`xfer_gen` 新增 stage1 三搬合并表（data/W spair + scatter 单拍）与 stage2 W 常驻表，FFT256 默认路径手写搬运表清零；`xfer.AguRunCost`（W 常驻单拍 43、burst 9.6/burst+1.4/beat、每 run 140 拍）与 `fft256_stage{1,2,3}_transfer()` 经 3 组 stageprof dump 标定，**搬运/AGU 聚合量误差 ≤4.5%**；WiFi 11be 门禁 PASS（1,218,430 拍）；见 `docs/reports/S1.3-XFER-GEN-STAGE1-COST.md`。
8. [x] **S1.4 整段模型闭合 + MemPlan→C 首出口**：`KernelLaunchCost`（call 117 / install 1,225 / const 42/字 / loop 92）经干净 stageprof dump + HAL stats 标定，FFT256 整链预测 **210,933 vs 实测 211,080（−0.07%）**、逐 stage ±3.1%；`memplan_gen.py` 把 `MemPlan` 生成 C 头（DDR 分配表 + 块表 + 重叠表 + 分块/双缓冲异步搬运 helper，`workload --emit-c`），gcc+mock HAL 可执行验证；`memplan` 增隐式 I/O 缓冲入 DDR 分配；`xfer_gen` 推广盘点（LDPC 已由 `gen_wifi_lanes.py` 生成；Viterbi 非 pair 访问模式 → CB-06；FFT4096 沿用放弃决定）；见 `docs/reports/S1.4-MEMPLAN-GEN-KERNEL-MODEL.md`。CB-04 → done，CB-09 → 部分 done。
9. [x] **S2 代价模型升级 + 代价驱动全局划分**：`cost.py` 新增 `SocCostModel`（容量/带宽/启动开销，
   参数取自 target + S1 标定）+ `Roofline` + `Calibration`（coverage ledger 实测加速比 prior 5.04×、
   覆盖率/Amdahl、held-out 审计、E0–E4 bench ladder 回灌）；`partition.py` 代价驱动划分（blocker/
   容量门 → 净收益门+临界 runs → 单/成对翻转搜索吃双缓冲重叠），每算子可解释；冻结 held-out 48：
   blocker 判定 13/13 + 35/35 与审计一致，代价驱动 1 个净收益下沉 / 34 个单次净亏留 host（8 个给出
   临界 runs 4–48）；LTE 链 3 CGRA 保留 + 8 CPU 保留原引擎；见 `docs/reports/S2-COST-PARTITION.md`。
10. [x] **S3 全 SoC 任务图调度 + 能力声明 + 生成（socsched / socsched_gen）**：target 声明异步能力
   （`time_model.async_launch`、`dma.upload_async/download_async/issue_cycles`，tiled：阵列异步、下载异步、
   上传同步，issue 24）；`socsched.py` 把 'Workload+MemPlan' 展开为资源受限任务图（array/cpu/dma 三资源、
   load/store/cgra/cpu 任务、`op_done/compute/page_free/load/store` 事件），事件驱动 list scheduling；
   独立两算子链：串行 2,512 → memplan 保守 2,384 → **S3 调度 2,280**（多级流水 + 写回∥计算 + 异步启动）；
   `socsched_gen.py` 生成步骤表（ASYNC/WAIT_ARRAY/WAIT_DMA flags 由 Gantt 推出）+ 事件依赖表 + `s3_run()`；
   gcc+mock HAL 可执行 A/B：**实测 2,280 == 预测 < 串行 2,512**、DMA∥阵列重叠、数据逐字一致；LTE 链
   11 任务 == 2,115,016（全 io_included）；顺带修正 `memplan_gen` 双缓冲页步长（`spad_per_tile/2`）；
   见 `docs/reports/S3-SOC-SCHED.md`。**真实链驱动接 `s3_run()` 的 RTL A/B 未做 → S3.1 / CB-10**。
11. [x] **S3.1 真链接入（Viterbi 单拍 ∥，WiFi 门禁 A/B）**：先核对硬件约束——FFT256 stage2/LDPC
   双缓冲页**不可行**（`run_row_async` 行号 9bit/512 行，`fft8_tw_b1` 334 行、`ldpcbig` 353 行 →
   2×334>512 无法同驻；stage1/2 SPAD 布局读写重叠，无双缓冲空间）；改选唯一可行的 **Viterbi 单拍
   `acs`(阵列 334) ∥ `prep`(CPU)**：新增 `OpNode.launch_async`、`socsched_gen` 无搬运头自包含、
   `workloads/viterbi_step.json` → `s3_viterbi_step.h`（steps=[cgra ASYNC 0..334, cpu 117..267],
   tail WAIT_ARRAY；预测 334 vs 串行 484）；`wl_tiled_viterbi.c` 接 `s3_run`（钩子 + `WL_VIT_ASYNC=0`
   回退）。WiFi 11be 门禁双跑 **PASS bit-exact**：Viterbi 608,055 → **606,700（−1,355/−0.22%）**、
   整链 1,218,430 → **1,218,248（−182；其余阶段布局漂移 +708/+465 抵消）**；`static inline` 去虚化
   试验更差已回退。**未达 ≥−0.5% 整链**：大头（AGU∥阵列/跨组双缓冲）受 IMEM 512 行与 SPAD
   布局/端口语义约束，需 RTL/内核页支持；见 `docs/reports/S3.1-VITERBI-ASYNC-SCHED.md`。
12. [x] **S4 描述符运行时 + 动态 shape（WiFi LDPC 三码长单镜像，运行期查表）**：`cgracc.rtdesc`
   + `workloads/wifi_ldpc_shapes.json`：规格只给 z/layer_deg/表头与基图符号，编译器推导
   chunk_rows/groups/msg_words/e 并按 `expect` 与表头宏交叉校验 → 生成 `wlbench_cgra/core/rtdesc_wifi_ldpc.h`
   （`rd_shapes[]` 注册表 + `rd_find_n/z` 运行期查表 + `rd_decode` 下发口 + 运行期任务图调度器
   `rd_job/rd_worker/rd_sched`：`shape_n` 运行期解析、`deps` 事件位图、估时代价负载均衡、`exec`/`now` 钩子）；
   多 shape bench `wlbench_wifi_ldpc_rtdesc.c`（单镜像、无按码长分支、9 job 走调度器、未知 shape/缓冲不足拒绝）；
   RTL 门禁 `run-wlbench-wifi-ldpc-rtdesc` **PASS bit-exact**（N648/N1296/N1944 × max_iter 1/2/3 全 0 diff；
   查表切换 **15.2 拍/次**；同内核常驻、切换不重装）；同步/一致性契约落 `docs/contracts/abi.md` §8。
   见 `docs/reports/S4-RUNTIME-DESC.md`。**局限**：运行时调度仅单 worker 接真机，2-worker 均衡仅 host mock；
   `est` 未校准；NR 多 Zc / LTE 多 PRB 未接；表生成仍在 `gen_wifi_lanes.py`。
13. [x] **S5 设计空间探索（DSE）/ auto-tuning + 配置库 + 预测误差报告**：`cgracc/dse.py`
   （`Knob`/`DesignSpace`/`EvalResult`/`search` grid·coordinate·random + Pareto + `ConfigLibrary`
   + `prediction_error`；评估器：FFT256 搬运配置 / memplan 存储搬运 / socsched；`xfer.plan_pairs`
   增 `modes` 强制过滤、stage2 `w_resident` knob）。验收 ≥2 场景：① **WiFi 11be FFT256 子链**
   128 组配置（54 可行）：手写全单拍基线 981,391 → **210,933（−78.5%，4.65×）**，配置=spair/spair/
   tburst + W 常驻（= S1 生成物）；实测 stageprof 211,080（−0.07%），基线预测 vs 改动前实测 +1.5~1.8%；
   ② **LTE PDSCH 整链** 384 组存储/搬运/调度配置穷举全部 = 基线 2,115,016 → 配置空间内到顶（3 CGRA
   阶段 94.3%、CPU 归零下界差 5.70%、内存下界 1.05%）；③ 预测误差 21 条有效锚点 **MAPE 1.59% /
   max 4.46%**，2 离群（Viterbi prep 150 vs 2、S4 est ~36×）如实列出，LDPC 校准式误差 ≤1.51%。
   配置库 `cgracc/configs/library.json`、锚点 `configs/anchors.json`；见 `docs/reports/S5-DSE.md`。
14. [x] **S6 验证闭环强化（校准回灌 + 预测 vs 实测自动报告 + 门禁模板 + TECH-DEBT）**：
    `cgracc.calibrate` + `configs/calibration.json`（schema 1，含 revisions 历史）：rtdesc 实测 9 点
    OLS 拟合 `est=groups*(2509.4+11245.8*iter)`（`a_x10=25094/b_x10=112458`）回灌生成物
    `rtdesc_wifi_ldpc.h`（`rd_shape_t.est_base_x10/est_per_iter_x10` + `rd_job_est` 缺省校准式，
    `rtdesc --calibration`）；`socsched_gen --calibration` 把 Viterbi `prep` 150→2（实测净节省
    2.0 拍/步）回灌 `s3_viterbi_step.h`（serial 484→336、saved 150→2、cpu 步 [117,119]）；
    预测 vs 实测报告 `calibrate report`：合并锚点 **n=21→23、MAPE 1.59%→1.47%、max 4.46%、
    离群 2→0**（rtdesc 9 点 MAPE 97.2%→0.97%/max 1.51%；9-job makespan +0.41%；Viterbi 0%）；
    统一门禁模板 `tools/gate_template.py` + `docs/contracts/gate-plan.json`（7 门：5 个 bit-exact
    RTL 门 + 同二进制 A/B + 综合 PPA，`--only/--dry-run/--json/--md`，JSON+Markdown 报告）；
    TECH-DEBT 账本 `docs/reports/TECH-DEBT.json` + `cgracc.techdebt`（校验：必填/枚举/closed_by/
    CB 链接存在/evidence 存在；生成 `TECH-DEBT.md`）：12 条（open 10 / closed 2：TD-01/02 红区
    由本轮回灌关闭；red 2 / orange 3 / yellow 7）；见 `docs/reports/S6-VERIFY-LOOP.md`。
