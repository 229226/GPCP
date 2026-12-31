# CGRA 编译器功能调研（2023–2026）：领域基线 vs cgracc 缺口

> 目的：回答「学界/业界 CGRA 编译器普遍具备的功能里，`cgracc` 还缺什么」。
> 调研日期：2026-12-31（公开仓库/文档/论文检索，来源见 §6）。
> 对照口径：`cgracc/README.md`（能力与边界）、`docs/contracts/compiler.md`、
> `docs/reports/COMPILER-BACKLOG.md`、`docs/reports/TECH-DEBT.md`、S0–S6 报告与 `cgracc/cgracc/` 源码。
> 说明：本文是**能力盘点**，不改变任何生成物；结论中的「缺」指「领域常见而 `cgracc` 未实现/未接入」。

## 0. 结论速览

领域已收敛为六段式流水线：**ADL/架构描述 → 前端（LLVM 或 MLIR）→ 映射（模调度 + 布局布线，常见
ILP/SAT/模拟退火）→ 控制流处理（谓词化 / FSM / 弹性数据流）→ 内存映射（bank 划分 / LSQ / AGU）
→ 后端与验证（配置位流或可综合 RTL + 周期精确仿真 + golden 比对）**。

`cgracc` 的**强项**（公开 CGRA 编译器里较少同时具备）：SoC 级全链规划（S0–S6：Workload IR →
memplan → xfer_gen → cost/partition → socsched → rtdesc 动态 shape → DSE → 校准回灌）、
target 插件化（`model.yaml` + emitter + HAL）、hostgen 整文件混合编译、以及四层互校验证
（DFG 解释器 → IMEM 模拟器 → VP → RTL bit-exact 门禁 + 同二进制 A/B + PPA 门禁）。

**主要缺口**（按影响排序；详见 §3）：

| 编号 | 缺口 | 领域代表 | 我们的现状（证据） |
|---|---|---|---|
| G1 | 全局/精确映射求解器（ILP/SAT/退火），以及映射最优性证明 | CGRA-ME（ILP/退火/聚类 mapper）、SAT-MapIt、CREPE | 只有启发式（粗映射 + list/modulo/mesh + 切段细化）；modulo 调度仅独立 `schedule` CLI，未接 `compile-c`；无 `T − L*` 证据（`docs/PERF-BOTTLENECK-METHODOLOGY.md` 的 oracle 工具未出报告） |
| G2 | 通用控制流：非线性循环/未知边界/break/early-return → 谓词化、FSM 化或弹性数据流 | CGRA-Mapper（partial predication）、Calyx（control→FSM）、Dynamatic（Handshake/elastic） | 前端只支持常量/区间可定界的结构化循环与 if/else；held-out **35/48=72.9%**，剩余 13 失败中 CONTROL 6（`docs/history/reports/P2.G4.md`） |
| G3 | 循环级优化与流水：自动 tiling、软件流水、嵌套循环流水、后 PnR 应用流水 | CREPE（嵌套循环）、Cascade（post-PnR pipelining，8–34× 关键路径改善）、Dynamatic/MLIR 的 tiling | `compile-c` 不自动 tiling / 全局 ILP / 软件流水（`cgracc/README.md` 能力边界）；modulo 调度器独立存在未进端到端；LTE FFT4096/LTE 链的访问模式提取仍是 CB-06 open |
| G4 | 多前端与源码级提示（MLIR/ONNX/TOSA/Linalg/Halide/DSL、pragma） | Dynamatic/Polygeist、SODA/CGRA-Flow、Calyx/CIRCT、Amber/Halide、CGRA-Mapper | 只有 clang LLVM IR 的 C 子集；无 MLIR、无 `#pragma`/注解、无 DSL、无自动并行化 |
| G5 | 内存映射泛化：多 bank 划分与冲突联合优化、通用 affine 访问/AGU 生成、动态不可消歧访存（LSQ） | Dynamatic（memory partitioning、LSQ）、Amber/Lake（Unified Buffer/streaming）、多子图 ILP 存储分配 | SPAD 私有 128 字/tile + 双 bank 的**端口合法性检查**已有（`cgracc/cgracc/sched/spad_bank.py`），并有 AGU burst/shuffle、memplan 分块/双缓冲；但只支持有界动态下标（写回 ≤64 字）、无 LSQ 类动态访存、无通用访问模式提取（CB-03 draft / CB-06 open / CB-09 部分） |
| G6 | 可综合 RTL 生成与架构级 DSE / 自动时序模型 | CGRA-ME（Verilog + STA/面积引擎）、OpenCGRA、CGRA-Flow、Cascade（timing model 生成器） | 编译器只面向固定 `GPCP_RTL` 生成微码/桩，不生成 RTL；DSE 仅编译配置层（FFT256 128 组 / LTE 384 组），未做架构参数与 RTL 联合探索 |
| G7 | 形式化等价/翻译验证（LEC/BMC/SMT） | CIRCT（`circt-lec`、Verif/SMT dialect）、Calyx 诊断 pass | 仿真+bit-exact 很强，但无 LEC/BMC/SMT 与翻译验证（领域整体也缺端到端形式化，属前沿） |
| G8 | 多上下文/运行时：multi-context 映射、动态重配置、运行时 remapping/抢占 | CGRA-ME 2.0（static/elastic × single/multi-context）、AHA DPR 等 | 目标硬件为 single-context static；S4 `rtdesc` 有动态 shape 运行时与任务图调度器，但单线程、2-worker 仅 host mock 未上 RTL（TD-09）；无抢占/重映射 |

## 1. 领域基线：各段「普遍具备」清单

| 阶段 | 普遍能力 | 代表实现 |
|---|---|---|
| 架构描述 | XML/YAML/Python/JSON 的 CGRA ADL：阵列尺寸、PE 功能/寄存器、互连、存储、接口 | CGRA-ME（XML ADL v0/v1 + C++ API 生成器）、Morpher ADL、CGRA-Flow JSON、`model.yaml`（我们） |
| 前端 | LLVM pass 或 MLIR 抽取 DFG/CDFG；循环展开/内联/常量传播/死代码消除；识别热点核 | CGRA-ME/CGRA-Mapper（LLVM）；Dynamatic/Polygeist、SODA、EPFL/USI 控制流框架（MLIR）；Calyx（自研 IR + Dahlia/TVM 前端） |
| 映射/调度/布线 | 模调度 + 时空布局布线；MRRG 抽象；ILP、SAT、模拟退火、子图/部分映射、路径搜索 | CGRA-ME（ILP/ILP-heuristic/Anneal/Clustered）、SAT-MapIt（SAT 精确模调度，约 50% 基准更优）、CREPE（反向模调度+布局并发，嵌套循环，2×4 阵列 100% 成功） |
| 控制流 | 谓词化/部分谓词；控制编译成 FSM；弹性/握手数据流；编译级控制流优化 | CGRA-Mapper（partial predication）、Calyx（`TopDownCompileControl` 等控制→FSM pass）、Dynamatic（Handshake/elastic）、EPFL/USI 控制流 MLIR 框架（纯编译优化最高 2.1×） |
| 内存 | 多 bank 存储划分、统一缓冲抽象、流式访存/地址生成、LSQ（保序/乱序）、buffer placement 与 sizing | Dynamatic（`#pragma DYN array_partition`、spatial LSQ、`fpga20`/`fpl22` buffer placement、`--lsq-sizing`、`--sharing`）、Amber/AHA/Lake（Unified Buffer + streaming memory controller）、Plasticine/Spatial（banked scratchpad + AGU + DRAM 管理） |
| 流水/时序 | 应用级/算子级流水：post-PnR pipelining、寄存器吸收、自动时序模型与 STA | Cascade（8–34× 关键路径、7–190× EDP 改善 vs 无流水）、Dynamatic 时钟目标与缓冲插入 |
| 后端 | 产出配置位流（bitstream/config.json），或直接生成可综合 Verilog/SystemVerilog + 综合/布局脚本 | CGRA-ME、OpenCGRA、CGRA-Flow（Verilog + BYO 综合 Docker）、Calyx（CIRCT→Verilog）；Amber→bitstream |
| 验证 | 周期精确仿真 + C/C++ golden 结果比对；RTL 仿真；单元/集成/属性测试；部分接 LEC/BMC/SMT | OpenCGRA（功能/周期/RTL 三级 + 属性测试 + Verilator）、CGRA-Flow（Zeonica 逐周期 trace + VectorCGRA Verilator + pytest）、Morpher（自动测试数据抽取校验）、CIRCT `circt-lec`/SMT |

## 2. `cgracc` 已有能力（对照基线）

- 前端：clang IR → 定点 DFG；同文件内联、结构化 if/else→select、常量/区间可定界循环展开与谓词化、
  结构体/数组/全局常量表、Q15/Q16/Q31 区间定标、复数、i64 拆字、`--auto` 整文件划分与 outline。
- 映射/调度：粗映射 + 跨 PE 中转去重 + mesh 调度（资源/邻接/寄存器/端口/页分离规则见
  `cgracc/cgracc/verify/legality.py` R1–R9）、list / modulo / mesh 三种调度器、切段搜索
  （`n_regions` 4→16 细化）+ 寄存压力感知两遍映射 + 预算护栏与失败分类。
- 存储/搬运：SPAD 私有 128 字/tile（双 bank）+ 512×64 IMEM（`docs/contracts/arch.yaml`）；
  `xfer`（single/tburst/spair 代价择优）→ `xfer_gen` 生成 lane 表；`memplan` DDR 生命周期复用 +
  SPAD 分块 + 双缓冲；hostgen 生成 host 桩（常量常驻/动态前缀/输出区间/IMEM 静态分区/异步）。
- SoC 级（S0–S6）：Workload 全局图 IR、memplan、xfer、S2 代价/offload 划分/Roofline、
  S3 全 SoC 任务图调度 + `s3_run()` 代码生成、S4 动态 shape 运行时描述符 + 任务图调度器、
  S5 DSE（grid/coordinate/random + Pareto + ConfigLibrary + prediction_error）、S6 校准回灌 +
  门禁模板 + TECH-DEBT 账本。
- 验证：DFG 解释器 → IMEM 逐拍模拟器 → VP → RTL bit-exact 门禁 + 同二进制 A/B + PPA 门（7 门
  `docs/contracts/gate-plan.json`）；393 pytest（11 xfail=TD-11）；`test_mutation.py` 变异测试。

## 3. 缺口明细

### G1 全局/精确映射求解器与最优性证据
- 领域：CGRA-ME 提供 ILPMapper（完整 ILP）、ILPHeuristicMapper、AnnealMapper、ClusteredMapper；SAT-MapIt 用 SAT
  精确模调度（约 50% 基准优于 SoA）；CREPE 并发反向模调度+布局；映射质量/成功率是核心指标。
- 我们：`cgracc/cgracc/search.py` 只在候选（list×2 序、modulo×II 窗口）里选优；`compile-c` 端到端用
  mesh 调度 + 切段，无全局求解；`docs/PERF-BOTTLENECK-METHODOLOGY.md` 要求的 `T − L*` 判据尚无
  `tools/perf_oracle.py`/`oracle_tight.py`/`cutpoint_enum.py` 的入库结果。
- 影响：映射质量未证明接近最优；「到顶」只能称启发式饱和。

### G2 通用控制流
- 领域：CGRA-Mapper 支持嵌套循环与复杂 if/else（partial predication）；Calyx 把所有控制构造 lower
  成 FSM（`TopDownCompileControl` 等）；Dynamatic 用 Handshake 弹性数据流天然支持控制为主/不规则访存；
  EPFL/USI 2025/26 的 MLIR 控制流框架宣称任意控制流、纯编译优化最高 2.1×。
- 我们：能力边界明确不支持「上界未知的循环、浮点条件循环、块体含提前返回/break 的多块循环、多回边循环」；
  held-out 13 个失败中 CONTROL 6（`docs/history/reports/P2.G4.md`）。
- 影响：这是 held-out 成功率的首要剩余缺口，也限制通用 C 算子下沉。

### G3 循环级优化与软件流水
- 领域：CREPE 支持嵌套循环并同时优化 II 与单迭代调度长度；Cascade 做 post-PnR 应用流水（考虑互连
  hop 延迟，避免循环重排布线）+ 寄存器吸收 + 自动时序模型，报告 8–34× 关键路径 / 7–190× EDP 改善；
  Dynamatic/SODA 等 MLIR 管线自带 tiling/循环变换。
- 我们：`cgracc/README.md` 能力边界自述「不支持自动 tiling / 全局 ILP / 软件流水」；`sched/modulo.py`
  （Rau 简化模调度，MII→II 递增）只在 `schedule`/`search` CLI 路径，未接 `compile-c` 端到端；
  目标 `max_run_cycles` 与 IMEM 512 行约束也限制长核流水（见 CB-10）。

### G4 多前端与源码级提示
- 领域：MLIR 已成主流基础设施（Dynamatic/Polygeist、SODA/CGRA-Flow、EPFL/USI、Calyx 经 CIRCT），
  前端覆盖 ONNX/TOSA/Linalg/Halide/DSL；Dynamatic 有 `#pragma DYN array_partition`；Amber/Halide 用
  schedule primitives 指定并行/存储；Calyx 的 Dahlia/Systolic/TVM 前端。
- 我们：仅 `clang -O2` LLVM IR 的 C 子集（无 C++/OpenCL/ONNX/MLIR）；无 pragma/注解，配置靠 CLI 选项
  与 JSON spec（`--cases`、`--offload`、`--shape` 等）。

### G5 内存映射泛化
- 领域：Dynamatic 的 memory partitioning（block/cyclic/complete）、空间 LSQ（保序/乱序，II=1 目标）、
  buffer placement（fpga20/fpl22）与 LSQ sizing、资源分享；Amber/Lake 的 Unified Buffer + streaming
  memory controller；论文级「访存图案变形+回溯调度」「ILP 多子图存储分配」。
- 我们：AGU burst/shuffle + xfer 规划 + memplan 分块/双缓冲/生命周期复用 + SPAD 双 bank 物理冲突检查
  （`spad_bank.py` 逐拍×全轮校验）；但动态下标只支持有界范围（读展开≤64 字/写回≤64 字），无 LSQ/乱序
  访存；通用访问矩阵提取未做（CB-06 open：FFT4096/Viterbi 非 pair 访问）；布局描述符 CB-03 仍 draft；
  `memplan_gen` 未接真实驱动（CB-09 部分）。

### G6 RTL 生成与架构级 DSE
- 领域：CGRA-ME/OpenCGRA/CGRA-Flow 都能从架构描述生成可综合 Verilog/SystemVerilog 并接综合/STA/功耗；
  Cascade 自动生成 CGRA 时序模型；CGRA-ME 用于架构探索。
- 我们：面向既有 `GPCP_RTL` 做编译（微码/桩/调度头/描述符头），不生成 RTL；DSE 只搜编译配置
  （`docs/reports/S5-DSE.md`），架构参数与 RTL 联合探索未做；PPA 走固定综合/STA 门（`docs/reports/S6-GATES.md`）。

### G7 形式化验证
- 领域：CIRCT 提供 `circt-lec` 逻辑等价、SMT/Verif dialect 支持 LEC/BMC；Calyx 有 WellFormed/Papercut/
  SynthesisPapercut 诊断 pass。**端到端源程序 vs 配置位流的等价性仍是公开研究空白**。
- 我们：功能验证链条强（DFG 解释器/IMEM 模拟器/VP/RTL bit-exact 门/同二进制 A/B/变异测试），但只有
  规则检查（legality R1–R9）与仿真比对，无形式化 LEC/BMC。

### G8 多上下文与运行时
- 领域：CGRA-ME 2.0 mapper 支持 static/elastic × single/multi-context 与 predication；AHA 系有动态
  可重构（DPR）与 streaming memory controller；运行时映射/重映射研究（NoC MPSoC 等）。
- 我们：硬件 single-context static；S4 `rtdesc` 有动态 shape 注册表 + `rd_sched_*` 任务图调度器（单镜像
  3 码长门禁 PASS），但单线程协同、2-worker 负载均衡仅 host mock 未上 RTL（TD-09）；无抢占/重映射/多租户。

## 4. 我们强于常见开源框架的点（公平对照）

1. **SoC 级全链规划**：多数开源 CGRA 编译器只做 kernel 映射或 IR→RTL；`cgracc` 额外具备全程序
   DDR 复用 / SPAD 分块 / 双缓冲 / 搬运代码生成 / 代价驱动 offload / 任务图调度 / 动态 shape 运行时 /
   DSE / 实测校准回灌（S0–S6，见 `docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`）。
2. **工程化验证闭环**：bit-exact RTL 门 + 同二进制 A/B + PPA 阈值统一到 `gate-plan.json`；模型预测
   与实测锚点 MAPE 1.47%/max 4.46%（`docs/reports/S6-CALIBRATION-REPORT.md`）；TECH-DEBT 账本。
3. **target 插件化与整文件混合编译**：`model.yaml`/emitter/HAL 三段式，`--auto` 自动划分内核/主机 +
   `objcopy` 弱符号接管，能直接落到裸机 SoC 工程。
4. **Host 级搬运代价模型与校准**：XferCost/AguRunCost/KernelLaunchCost + 校准表回灌生成物。

## 5. 建议优先级（按收益/成本）

| 优先级 | 事项 | 对应层/账本 | 说明 |
|---|---|---|---|
| P0 | 控制流泛化（break/early-return/未知上界→谓词化或 FSM） | 前端 lowering + irscan blocker | 直接冲 held-out（CONTROL 6/13）；不改 RTL |
| P0 | 把 modulo/软件流水接进 `compile-c`（内层循环级），评估 `max_run_cycles`/IMEM 约束 | sched + frontend | README 自述缺口；Cascade 量级说明收益大 |
| P1 | 通用访问模式提取 + 自动 tiling / 自动 bank 分配 | CB-03/CB-06/CB-09 | LTE FFT4096、Viterbi 非 pair 仍手写/单拍；tiling 是性能上限主因 |
| P1 | 全局映射求解器（ILP/SAT/退火，可预算受限）作可选后端 | 新模块/mapper | 提供质量与成功率；顺便补齐 `T − L*` 证据（oracle） |
| P1 | 编译级 DSE 在环（registers/route caps/II） | CB-13 | 复用 S5 框架 + S6 校准 |
| P2 | 源码 pragma/注解 + 自动并行化；MLIR/ONNX 前端 | 前端 | 扩负载面；工程量大 |
| P2 | 形式化 LEC/BMC / 翻译验证 | verify | 长期；领域亦空白 |
| P2 | 多 context/运行时 remapping | 需硬件配合 | 先落地 TD-09 多 worker 到 RTL |

## 6. 参考（2026-12-31 访问）

- Calyx — *A Compiler Infrastructure for Accelerator Generators* (ASPLOS'21): <https://par.nsf.gov/servlets/purl/10232894>；
  默认 pass 列表: <https://docs.calyxir.org/source/src/calyx_opt/default_passes.rs.html>
- Dynamatic (EPFL) — Intro: <https://epfl-lap.github.io/dynamatic/Intro.html>；优化与指令:
  <https://epfl-lap.github.io/dynamatic/UserGuide/OptimizationsAndDirectives.html>；LSQ:
  <https://epfl-lap.github.io/dynamatic/UserGuide/LSQ.html>
- CGRA-ME 2.0 (UofT) — 贡献者指南（流程图/组件）: <https://cgra-me.ece.utoronto.ca/docs/contributors_guide>；
  Mapper 支持矩阵: <https://cgra-me.ece.utoronto.ca/docs/features/mapping-support>
- OpenCGRA (PNNL) — DOE CODE 摘要（功能/周期/RTL 三级建模、Verilator、属性测试、综合表征）:
  <https://www.osti.gov/doecode/biblio/49401>
- Cascade — *An Application Pipelining Toolkit for CGRAs* (IEEE TCAD 2024):
  <https://dl.acm.org/doi/10.1109/TCAD.2024.3390542>
- SAT-MapIt — *SAT-Based Exact Modulo Scheduling Mapping for Resource-Constrained CGRAs* (ACM JETC 2024):
  <https://doi.org/10.1145/3663675>
- CREPE — *Concurrent Reverse-Modulo-Scheduling and Placement for CGRAs* (IEEE TPDS 2024):
  <https://doi.org/10.1109/TPDS.2024.3402098>
- *Efficient Application Execution Framework for CGRAs*（模调度/展开/SplitMS 汇总）:
  <https://hal.science/hal-04651635>
