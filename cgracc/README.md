# cgracc

> **体系结构研究流程（必读）**：见工作区根 [`README.md`](../README.md)——`tools/probe_cgra.sh` 用于秒级判定算子可下沉性（R5）。

面向静态调度 CGRA 的独立编译器。输入普通 C 源码，输出可写入 IMEM 的微码、
内核 ABI 头文件和主机调用桩。

编译器**不内置任何芯片**：阵列规模、寄存器数、算子、spad 几何、IMEM 深度、
互连和运行时都由硬件项目以 target 插件的形式提供。

```
C 源码 ──► clang IR ──► 定点 DFG ──► 路由/调度/切段 ──► 微码 + 主机桩
                                 ▲
                                 └── target：model.yaml + emitter.py + HAL
```

## 设计理念

> **一句话**：只要硬件有物理能力，就想办法让算子下沉——资源不够不是“不可编译”的
> 借口，而是“用性能换可实现”的权衡点；编译器负责自动找到“可实现且性能牺牲最小”
> 的方案。

这条是整个编译器开发的最高准则，任何前端/调度/切段/映射的取舍都服从它。具体化为
以下原则：

1. **能下沉就下沉**。下沉是目的，不是例外；能进阵列的算子不应该因为“麻烦”留在 CPU。

2. **唯一边界是“硬件无能力”**。只有软件层完全无法表达的情况才把函数保留在主机：
   目标不支持的数据类型/运算/指令、结构体或返回值 ABI 不支持、参数区定长写回越界等
   ——这类由 `eligible`/lowering 判定，判主机是正确结果，不是失败。

3. **资源不足 = 性能权衡，不是终点**。当一次排不下时——单轮拍数超 `max_run_cycles`、
   每 PE 私有寄存器耗尽、SPAD 容量或段间传递区不足、路由中转区不够、微码/IMEM 预算
   超限——编译器必须**自动牺牲性能换取可实现**：切更细的段、增大 `n_regions`、
   增加搬移/中转/RUN 次数。宁可慢一点，也要把它放上去。

4. **在可行方案里取最优**。一旦存在多个可行切分，选**总拍数（Σcycles）最小**的那个，
   把“牺牲”压到最小。

5. **搜索必须有界、失败必须可诊断**。任何调度/切段搜索都以可配置预算（工作量/时间/
   尝试次数）封顶；超预算时**快速回退到更细方案，或明确报“资源不足 / 预算耗尽”**，
   绝不无界挂起。失败原因要分类（资源不足 vs 能力不足 vs 其它），便于定位与迭代。

6. **正确性以对账为准，性能计数不掺和**。功能是否正确，只认结果对账（VP/golden）；
   FFT 蝶形数、LDPC 迭代/边数累计这类**性能/工作量计数（`perf_work`）不参与功能一致性
   判定**，只作架构研究的归一化输入。

落到本仓库的对应对照：预算护栏 `CGRA_SCHED_BUDGET` / `CGRA_SCHED_BUDGET_S`，切段
预算 `CGRA_CUT_BUDGET_S` / `CGRA_CUT_MAX_TRIES`，细化上限 `CGRA_CUT_MAX_REGIONS`，
结果字的 `perf_work` 类别（对账时自动排除）。开发新特性或调参时，先问一句：
**这样做是让更多算子“能下沉”，还是让可行方案“更省”**——都不满足的优化不值得做。

## 能力

- 单测 179 项通过；`tools/compare_add2.py` 黄金微码逐字一致。
- **S0 workload 全局图 IR**（`cgracc/ir/workload.py`，`python -m cgracc workload`）：整链算子图、
  DDR/SPAD 足迹、并发域、最小布局描述符（CB-03），可从 `manifest.json` / `partition.json` 反填；
  只做描述/查询/校验，不改任何生成物（见 `docs/reports/S0-WORKLOAD-GRAPH-IR.md`）。
- **S1 全程序内存/搬运规划**（`cgracc/memplan.py` + `xfer.plan_bulk`）：DDR 生命周期 first-fit
  复用分配、SPAD 分块 staging（tiling）、`XferCost` 选 burst/single、双缓冲页与预取重叠预测；
  `workload ... --arch ... --plan`（见 `docs/reports/S1-MEMPLAN.md`）。
- **S1.2/S1.3 搬运表代码生成**（`cgracc/xfer_gen.py`）：`XferPlan`/布局派生 lane 表 → 生成物
  `wl_fft256_xfer_gen.inc`（stage1 三搬合并表、stage2 W 常驻、stage2 数据 spair、stage3 tburst；
  `LANE_BASE/CTRL/TILES/LANES/TSTEP/N` 宏），FFT256 驱动默认路径手写表清零
  （见 `docs/reports/S1.2-XFER-GEN.md`、`S1.3-XFER-GEN-STAGE1-COST.md`）。
- **S1.3 AGU run 级代价模型**（`xfer.AguRunCost` + `fft256_stage{1,2,3}_transfer`）：补 W 常驻单拍、
  burst 流水（9.6/burst + 1.4/beat）与每 run 140 拍开销，搬运/AGU 聚合量预测误差 ≤4.5%。
- **S1.4 整段级代价模型 + MemPlan → C 代码生成**：`xfer.KernelLaunchCost` +
  `fft256_chain_model()` 补内核调用/首装/常量上传/框架项（FFT256 整链预测 −0.07%）；
  `cgracc/memplan_gen.py` 把 `MemPlan` 生成 C 头（DDR 分配表 + 块表 + 重叠表 + 分块/双缓冲
  同步/异步搬运 helper），`workload ... --emit-c OUT`（见 `docs/reports/S1.4-MEMPLAN-GEN-KERNEL-MODEL.md`）。
- **S2 代价驱动 offload 划分 + Roofline**：`cost.SocCostModel`（容量/带宽/启动开销）、
  `Roofline`、`Calibration`（回灌 coverage ledger / held-out 审计 / bench ladder：prior 5.04×）；
  `partition.plan_partition(wl, model)` 逐算子比较 CPU vs CGRA（含首装/搬运/临界 runs），
  单/成对翻转搜索吃双缓冲重叠；`workload ... --offload [--offload-json OUT]`（见
  `docs/reports/S2-COST-PARTITION.md`）。
- **S3 全 SoC 任务图调度 + 调度代码生成**：`socsched.plan_schedule(wl, model, memplan=...)`
  把整链展开为 `array/cpu/dma` 三资源任务图（load/store 块、cgra/cpu 算子、事件
  `op_done/compute/page_free/load/store`），事件驱动 list scheduling（能力开关取自 target
  `model.yaml`：`async_launch` / `upload_async` / `download_async` / `issue_cycles`）；
  `socsched_gen` 生成 C 步骤表（ASYNC/WAIT_ARRAY/WAIT_DMA）+ 事件依赖 + `s3_run()`
  （`workload ... --sched [--emit-sched OUT] [--no-async]`）；独立两算子链串行 2,512 →
  调度 2,280（gcc+mock 可执行 A/B），见 `docs/reports/S3-SOC-SCHED.md`。
- **S3.1 真链接入**：`workloads/viterbi_step.json`（acs 334 ∥ prep 150）→ `socsched_gen` 生成
  `wlbench_cgra/core/s3_viterbi_step.h`，WiFi Viterbi 驱动用 `s3_run` 钩子跑（`WL_VIT_ASYNC=0`
  回退）；WiFi 11be 门禁 PASS bit-exact、Viterbi −1,355 拍；`OpNode.launch_async` 与无搬运
  自包含调度头。FFT256/LDPC 双缓冲受 IMEM 512 行/SPAD 布局约束不可行（见
  `docs/reports/S3.1-VITERBI-ASYNC-SCHED.md`）。
- **S4 描述符运行时 + 动态 shape**（`cgracc/rtdesc.py`）：由基图元数据推导/校验多码长
  shape（`workloads/wifi_ldpc_shapes.json` → `wlbench_cgra/core/rtdesc_wifi_ldpc.h`：
  `rd_shapes[]` 注册表 + `rd_find_n/z` 运行期查表 + `rd_decode` 下发口 + `rd_job_t` 任务图
  调度器）；单镜像多 shape bench `wlbench_wifi_ldpc_rtdesc` 门禁 PASS bit-exact（N648/N1296/
  N1944 × max_iter 1/2/3，9/9；查表 15.2 拍/次）；同步/一致性契约见 `docs/contracts/abi.md` §8、
  报告 `docs/reports/S4-RUNTIME-DESC.md`。
- **S5 设计空间探索（DSE）/ auto-tuning**（`cgracc/dse.py`）：`Knob`/`DesignSpace` +
  `search`（grid/coordinate/random + Pareto）+ `ConfigLibrary` + `prediction_error`；
  评估器覆盖 FFT256 搬运配置（981,391→210,933，= S1 生成配置）、memplan 存储/搬运、
  socsched 调度；配置库 `configs/library.json`、预测误差锚点 `configs/anchors.json`
  （MAPE 1.59% / max 4.46%）；见 `docs/reports/S5-DSE.md`。
- **S6 验证闭环强化**（`cgracc/calibrate.py` + `cgracc/techdebt.py`）：实测校准表
  `configs/calibration.json`（rtdesc 9 点 OLS 拟合 `est=groups*(2509.4+11245.8*iter)`；
  socsched Viterbi `prep` 150→2 拍/步）经 `calibrate fit/apply` 回灌生成物
  （`rtdesc_wifi_ldpc.h` 的 `est_base_x10/est_per_iter_x10` + `rd_job_est` 校准式；
  `s3_viterbi_step.h` 校准后 serial 336/saved 2）；`calibrate report` 出预测 vs 实测收敛报告
  （合并锚点 n=21→23、MAPE 1.59%→1.47%、离群 2→0）；`techdebt` 校验并生成
  `docs/reports/TECH-DEBT.md`（12 条：open 10 / closed 2）；统一门禁模板
  `tools/gate_template.py` + `docs/contracts/gate-plan.json`（bit-exact/A-B/PPA，`--dry-run`/
  `--only`/`--json`/`--md`）；见 `docs/reports/S6-VERIFY-LOOP.md`。
- **C4 FFT4096 规划 burst**（`cgracc/fft4096_xfer.py`）：从 `LevelSpec` 推导 8B 复合访问表，
  复用 `xfer.plan_pairs` 自动规划 L0–L2 `spair` + L3 `tburst` 并生成
  `wlbench_cgra/core/wl_fft4096_xfer_gen.inc`；配合 `cgracc.layout` 的
  `wl_tslice_fft8_tw_b3` 变体与 `CGRA_LINK_ROUTE_CAP_<KERNEL>` 单核覆盖
  （`cli._with_route_cap_tries`）；LTE 整链 15,813,135→3,536,504（−77.63%，4.47×），
  H-04 无需 RTL；见 `docs/reports/C4-FFT4096-BURST.md`。
- **C5 Viterbi 非 pair 泛化**（`cgracc/viterbi_xfer.py`）：pm gather tburst
  （16 lanes × 4 beats）+ llr/npm/dec 单拍组生成 `wl_viterbi_xfer_gen.inc`；
  `cgracc.layout` 支持逐点/仿射映射生成 `wl_tslice_viterbi_acs_b1`；WiFi 整链
  −26.16%、Viterbi AGU −60.31%；见 `docs/reports/C5-VITERBI-LANES.md`。
- **C6 tiled LDPC post burst**（`cgracc/ldpc_rg.py`）：基图生成 WiFi 三码长
  行组 lane 表 + 每组 post 搬运模式（`AguRunCost` 比较 element vs CTRL[13]
  lane-major burst；表生成迁入 cgracc，TD-10 关闭）；WiFi 整链 −12.42%、
  LDPC −32.44%、LDPC AGU −55.65%；见 `docs/reports/C6-LDPC-POST-BURST.md`。
- 前端支持：整文件自动划分（`--auto`）、子内核提取（outline）、常量闭包 CSE /
  切段常量克隆、位掩码抽象域与 `or → add` 强度削减、or/add 链重平衡、
  跨 PE 中转按（值, 目标 PE）去重、寄存器压力感知调度与两遍映射。
- 产物级门禁 `tools/check_stub_contract.py`（L0）：检查调用序列形状，默认禁止
  真机未验证的「多段合并 run / IMEM bank 1」；静态 IMEM 分区由
  `CGRACC_IMEM_PARTITION=1` 显式开启。
- Viterbi 判决位内核 346 拍/步；wlbench 的 CRC24A 以 `crc24_step` /
  `crc24_tail` 两个内核下沉。
- **wlbench 混合构建的稳定内核集是 3 个**：`crc24_step` / `crc24_tail` /
  `wl_result_words`。`wl_exp` 与 `wl_default_config` 留在 CPU：
  它们的 Q 定点会让 MAC 调度计数偏离 host。3 内核 + Viterbi 在 SoC 上 232 字一致。
- 已知边界：`wl_sqrt` 的 48 次 Newton 展开仍是长串行链，受 mesh 调度器放置与
  PE 8 个私有寄存器限制；16/64QAM demap 核还会碰到路由中转区差 1 字的问题，
  需要修编译器后再进。

## 安装

> 推荐开发/测试环境：**Linux 或 WSL2（Ubuntu 22.04，Clang 14）**——编译、单测与
> wlbench 混合构建都在 Linux 侧运行。`compile-c` 依赖 `clang`；没有 clang 时
> 可用 `--ll` 直接吃已有 IR。

```bash
# 在仓库根目录
cd cgracc
python -m pip install -e .
cgracc --version
```

只依赖 `PyYAML>=6`；Python ≥ 3.10。`compile-c` 需要 `clang`（Windows 上
通过 WSL 调用）。不安装也可以直接用 `python -m cgracc ...`。

## 快速开始

仓库自带两个**测试用**参考 target（不是生产硬件）：

```bash
python -m cgracc info --arch ref_4x4 --target-path tests/fixtures/targets
python -m cgracc conformance --arch ref_4x4 --target-path tests/fixtures/targets
python -m cgracc schedule --arch ref_4x4 --target-path tests/fixtures/targets \
    --dfg examples/dot4.json -o build/schedule.json
```

真实硬件用硬件项目提供的 target 目录。以 GPCP_RTL 为例：

```bash
python -m cgracc compile-c --arch gpcp_4x4 \
    --target-path ../GPCP_RTL/compiler/targets \
    --src examples/dot8.c --auto --route \
    --emit build/kernels.h --emit-host build/host
```

workload 全局图（S0，只读查询，不改产物）：

```bash
python -m cgracc workload --spec workloads/lte_pdsch_chain.json
python -m cgracc workload --partition build/partition.json --manifest build/host/manifest.json
# S1 memplan：DDR 复用 + SPAD 分块 + 双缓冲预取（几何取自 target）
python -m cgracc workload --spec workloads/lte_pdsch_chain.json \
    --arch gpcp_4x4_tiled --target-path ../GPCP_RTL/compiler/targets --plan
# S1.4 MemPlan → C 头（分配表 + 块表 + 重叠表 + 分块/双缓冲搬运驱动）
python -m cgracc workload --spec workloads/lte_pdsch_chain.json \
    --arch gpcp_4x4_tiled --target-path ../GPCP_RTL/compiler/targets --emit-c plan.h
# S2 代价驱动 offload 划分 + Roofline（可用冻结 held-out 48 验证）
python -m cgracc workload --spec workloads/lte_pdsch_chain.json \
    --arch gpcp_4x4_tiled --target-path ../GPCP_RTL/compiler/targets --offload
python -m cgracc workload --spec workloads/heldout_48.json \
    --arch gpcp_4x4_tiled --target-path ../GPCP_RTL/compiler/targets --offload
# S3 任务图调度 + 生成 C 步骤表/运行器（先 --emit-c 生成 memplan 头，sched 头 include 它）
python -m cgracc workload --spec workloads/lte_pdsch_chain.json \
    --arch gpcp_4x4_tiled --target-path ../GPCP_RTL/compiler/targets \
    --plan --emit-c plan.h --sched --emit-sched sched.h
```
```bash
# S4 描述符运行时：基图元数据 → 动态 shape 注册表 + 运行期任务图调度器 C 头
python -m cgracc.rtdesc --spec workloads/wifi_ldpc_shapes.json \
    --out ../wlbench_cgra/core/rtdesc_wifi_ldpc.h
```

```bash
# S5 DSE：FFT256 搬运配置搜索 / 整链存储-调度配置搜索 / 预测误差报告
python -m cgracc.dse fft256 --library configs/library.json
python -m cgracc.dse chain --spec workloads/lte_pdsch_chain.json \
    --arch gpcp_4x4_tiled --target-path ../GPCP_RTL/compiler/targets \
    --library configs/library.json
python -m cgracc.dse pred --anchors configs/anchors.json
```

```bash
# S6 校准回灌（fit/apply/report）与 TECH-DEBT 账本
python -m cgracc.calibrate fit --write
python -m cgracc.calibrate apply --check
python -m cgracc.calibrate report --anchors configs/anchors.json \
    --calibration configs/calibration.json --md ../docs/reports/S6-CALIBRATION-REPORT.md
python3 -m cgracc.techdebt --check --strict
# 统一门禁模板（WSL/Linux 仓库根；--dry-run 只列命令）
python3 ../tools/gate_template.py --plan ../docs/contracts/gate-plan.json --dry-run
```

`--emit-host` 生成：

| 文件 | 内容 |
|---|---|
| `kernels.h` | 每个内核的微码数组、段偏移、输入/输出基址、每地址 Q 表 |
| `host_stubs.c` | 与 C 源码同名同签名的调用桩：量化 → 上传动态前缀 → 逐段启动 → 下载输出 → 反量化；常量区一次上传后常驻 spad |
| `cgracc_target.h` | 主机 HAL 的三个函数声明（硬件项目实现） |
| `manifest.json` | 内核签名、段数、spad 布局 |

桩把 spad 分成两段：**动态前缀**（输入/标量，每次调用重传）和**常驻区**
（全局常量表/常量/返回字，只在换内核后重传一次）。批量调用同一内核时可以先
调 `cgracc_prime_<K>()` 预热常量；主机若绕过桩直接改写 spad，调用
`cgracc_spad_invalidate()` 让缓存失效即可。

## target 插件

一个 target 就是一个目录：

```
<target-root>/<name>/
  model.yaml     必需：时间 / 算子 / 存储 / 搬运 / 互连五段契约
  emitter.py     可选：Emitter 子类；缺省回退到通用 listing
```

发现顺序：

1. `--target-path DIR`（可重复）；
2. 环境变量 `CGRA_TARGET_PATH`（`os.pathsep` 分隔）；
3. 当前目录的 `targets/`、`arch/`；
4. 已安装包的 entry point 组 `cgracc.targets`（`TargetPlugin`）。

完整契约、host HAL 和 entry point 示例见 [docs/targets.md](docs/targets.md)。

## CLI

| 命令 | 用途 |
|---|---|
| `info` | 打印 target 模型摘要 |
| `conformance` | 接入验收：6 正向 + 4 负向 |
| `schedule` | DFG → Schedule（`list` / `modulo` / `mesh`） |
| `check` | 合法性检查（规则全部来自模型） |
| `emit` | Schedule → target 产物 |
| `search` | 候选调度 × II → 检查 → 代价 → 最优 |
| `compile-c` | C 源码 → DFG → 调度/切段 → 微码（`--auto` 自动主机/内核划分） |
| `compile` | Python 直线函数 → DFG → 调度（实验路径） |

`compile-c` 的关键选项：

```text
--auto            扫描整个文件，自动判定内核与主机函数
--ll FILE         直接使用已有的 .ll（存在则跳过 clang，可省略 --src）
--max-prog-words N
                  --auto 时单内核微码上限（words，0=不限）；超过则保留主机，
                  用于小 RAM SoC（GPCP_RTL 裸机只有 512 KB）
-I, --include DIR 额外头文件搜索目录（可重复）
--route           粗映射 + 跨 PE spad 中转 + mesh 重调度（推荐）
--cases FILE      测试向量：第一遍 profile、第二遍收紧 Q
--partition FILE  整文件划分清单（内核/主机、阻塞特性、调用边）
--emit-build DIR  生成 partition.mk（整文件混合编译的构建片段）
--emit FILE       输出微码头文件
--emit-host DIR   输出 kernels.h / host_stubs.c / cgracc_target.h / manifest.json
--split N         每 N 层强制插一次 spad 中转
```

### 整文件混合编译

```bash
python -m cgracc compile-c --arch gpcp_4x4 \
    --target-path ../GPCP_RTL/compiler/targets \
    --src src/wlbench.c --include include --include src --auto \
    --partition build/partition.json --emit-build build/hybrid
```

- `--auto` 在零个可替换内核时也返回 0：整文件保留在主机；
- `partition.json` 给出每个函数的 kind、阻塞特性和调用边；
- `partition.mk` 用 `objcopy --weaken-symbol` 把原内核降为弱符号，由生成的
  同名强符号桩接管，不需要改源码。

### 搜索预算与失败分类

调度与切段搜索都有预算，环境变量非法值回退默认：

| 变量 | 默认 | 含义 |
|---|---|---|
| `CGRA_SCHED_BUDGET` | `8000000` | 单次 `schedule()` 工作量上限（节点-候选迭代 / 放置尝试次数） |
| `CGRA_SCHED_BUDGET_S` | `0`（不限） | 单次 `schedule()` 墙钟上限（秒，浮点） |
| `CGRA_CUT_BUDGET_S` | `20` | 整个切段（含多档扫描与细化）墙钟上限（秒） |
| `CGRA_CUT_MAX_REGIONS` | `16` | 细化时 `n_regions` 上限（4 → 8 → 12 → 16） |
| `CGRA_CUT_MAX_TRIES` | `600` | 单档内 `_attempt` 总次数上限 |

超工作量/墙钟抛 `SearchBudgetExceeded`；拍数、寄存器、SPAD、中转或微码装不
下抛 `ResourceInfeasible`。切段把搜索预算超限视作“该图太贵，需要更细”，转成
`ResourceInfeasible` 交给上层细化；细化都没找到可行方案时，`compile-c --auto`
把该内核判为主机，并在 `partition.json` 的 `reason` 里区分原因：

- `保留主机（资源不足）：资源不足，已尝试细化仍不可行：…`
- `保留主机（搜索预算耗尽）：资源不足，已尝试细化仍不可行：…`

其它 `RuntimeError` 仍按 `调度失败：…` 记录；`eligible()` 的能力不足判定不变，
仍是直接判主机。

### 离线验收：跑通 wlbench

没有真实硬件时，用 `tools/sim_hal/cgracc_target_sim.c`（按 `imemsim.py` 的语义
实现的三个 HAL 函数）把混合构建跑起来，并与纯 CPU 版本逐字对比：

```bash
# 1) Windows 侧生成混合构建（内核 + 主机桩 + 微码头）
python -m cgracc compile-c --auto --arch ref_4x4 \
    --target-path tests/fixtures/targets \
    -I ../wlbench/include --src ../wlbench/src/wlbench.c \
    --emit-build build/wb_mixed

# 2) WSL 侧编译、链接（内核降弱符号）、运行、diff
tools/run_wlbench_mixed.sh build/wb_mixed 500 1
# PASS: 混合构建与纯 CPU 结果一致（500 slots, seed 1）
```

详见 [docs/hybrid.md](docs/hybrid.md)。

## 工作原理

1. **前端**：`clang -O2` 先展开固定次数循环；同文件函数调用先在 IR 层内联
   （SSA 重命名 + 块拼接 + `ret` 变 `phi`），剩下的单块计数循环按测试向量给出的
   上界展开并谓词化；`if/else` 按结构化 CFG 求值，`phi` 变 `select`；结构体参数
   按 spad 字布局解析字段偏移。无法内联的调用、未知上界的循环把整个函数判为主机。
2. **降低与定标**：复数拆两路；每个值带 `(node, Q, lo, hi)`。硬件乘法操作数
   只有 16 位有符号，定标按区间传播自动选 Q；常量除数折成精确倒数乘法，
   运行期除数展开为钳位 + 两次 Newton；
   `select` 展开成掩码选择；运行期只读下标展开成固定读 + 选择链。
3. **路由与调度**：粗映射选 PE；跨 PE 或活跃期过长的边插 `st`+`ld` 经 spad
   中转；mesh 调度检查邻居、8 个寄存器、发射槽和 spad 物理 bank 端口。
4. **切段与寄存器分配**：超过单次 run 上限或寄存器不足时按依赖深度切段，
   段间值落 spad；每 PE 8 寄存器按最后使用点分配。
5. **发射**：`Schedule → target`。GPCP_RTL 4x4 的 emitter 输出每拍 16 个 32-bit
   指令字和 C 头文件。
6. **校验**：DFG 解释器 → IMEM 逐拍模拟器 → 真实 RTL 闭环，三层语义对齐。

详见 [docs/architecture.md](docs/architecture.md)。

## 测试

```bash
python -m unittest discover -s tests -v
python tools/compare_add2.py
```

测试只使用 `tests/fixtures/` 里的参考 target、混合编译 fixture 和黄金微码，
不读取任何外部仓库。179 项覆盖：模型、调度、合法性、发射编码、多段、动态下标、
主机桩、target 插件发现、整文件划分、调用内联、构建片段、结构化控制流、局部数组、
有界循环展开（单块 / 跨两块 / 多块带守卫）、分支区间收敛与 `select` 折叠、
三前驱 `phi`、常量除数折叠、switch 值表、i64 拆字、整数算术、位运算与无符号比较、
结构体布局、结构体值 `phi`、结构体参数搬运、全局常量表、非 void 返回、图切段、
整数数组、`memset`、多维下标、主机桩常量常驻与输出区间、微码预算裁剪、
位掩码抽象域与 `or → add` 强度削减、or/add 链重平衡、跨 PE 中转去重、
寄存器压力感知调度与两遍映射、IMEM 静态分区 / 单 run 形状、桩契约检查（L0）、
纯 IR 编译路径、CLI 和变异测试。

## 能力边界

支持：同文件函数调用（IR 层内联后再降低，递归/外部符号除外）、常量次数的直线循环、
单块计数循环、跨两块计数循环（while 条件在 header、do-while 条件在 latch）与
跨多块的 do-while（块体跨多个基本块、header 带守卫或内部还有结构化分支，
内层自环先展开）按上界展开（上界来自 `--cases` 的实测区间，或常量）、
初值/上界来自运行期数据的循环（递减 `while (k > 0)`、do-while 的 `icmp eq/ne`
计数、递增的运行期初值）按区间最不利端点定轮数并逐轮谓词化（不收敛、区间未知
或超过展开上限时留给主机）、分支条件对两侧操作数的区间收敛（循环入口守卫）、
`select` 条件在区间上可判定时折叠、整数 `add`/`sub`/`mul`（Q0）、
位运算 `and`/`or`/`xor`/`shl`/`lshr`/`ashr`（Q0，i32；位移量必须是常量）、
`i64` 计数器/下标（值在 32 位内时按 Q0 降低）与结构体 `i64` 字段
（拆高低两字，`trunc` 取低字、`lshr 32` 取高字）、
结构化 `if/else`（`phi` 变 `select`，分支写回按条件合并；`if / else-if / else`
链的汇合块可带 3 个及以上前驱，嵌套层逐级组合）、
`fcmp` 的 `o*`/`u*` 谓词、有符号与无符号 `icmp`（无符号比较在区间可能为负时
按符号位分流，不依赖操作数非负）、`fptosi`/`sitofp`、指针 `select`
（含内联 GEP 候选组成的指针选择树：载入时每个候选地址各读一次再按条件选择）、
常量与运行时下标的局部数组（映射到 spad 暂存区，写后读前递；运行时下标读按
alloca 大小展开成选择链，不需要 profile）、结构体参数的字段访问
（按 spad 字布局，含结构体内数组的运行时下标读与多维下标 `a[i][j]`）、
`{ double, double }` 这类聚合值的 `phi` / `insertvalue` / `extractvalue`
（按前驱块选边，汇合处逐元素 `select`）、`i32`
数组的读写（Q0 原始整数，支持常量下标与运行时下标读）、`llvm.memset` 清零
（`bitcast`/`i8` GEP 链，按 spad 整字写 0）、`llvm.lifetime.*` 标记、复数运算、
范围有界的只读动态下标，以及范围有界的动态下标写回（展开成逐地址谓词化写，
上限 64 字）；结构体参数的主机搬运（纯 i32 字段按 spad 字整块拷贝，混合字段
按 `(字偏移, C 字节偏移)` 逐字段量化/反量化）；全局常量表（`@tab = global
[N x %struct.X]` → spad 常量区，常量下标读；`@switch.table` 这类标量值表
支持运行期下标，按索引区间展开成固定读 + 选择链）；非 void 返回值（结果写回 spad
固定字，主机桩返回）；static 内核（`--globalize-symbol` + 弱化后替换）；
大 DFG 自动切段（路由中转区与段间传递区按数据区实际末尾动态上移，
段间地址 ping-pong 复用）。

不支持：无法内联的函数调用（递归、外部符号、参数/返回类型不符；判主机）、
上界未知的循环、浮点条件循环、块体含提前返回/`break` 的多块循环、多回边
循环、守卫条件无法收敛归纳变量区间的循环、复数除法、
超过 16 位定点的乘法操作数、未知范围的动态下标、写回范围超过 64 字的 scatter、
结构体字段是主机指针、结构体值作为函数参数/返回值、含指针字段的结构体
参数、变长 `alloca`、`i64` 数组、整数除法、运行期位移量（`shl`/`lshr`/`ashr`
的位移量必须来自 `imm`）、`i64` 位运算（`i64` 拆字除外）、
非整字对齐或超大范围的
`memset`、自动 tiling / 全局 ILP / 软件流水。

## 目录

```
cgracc/                 编译器核心（无架构名）
  ir/                   机器模型、DFG、Schedule
  frontend/             clang IR、降低/定标、路由、切段、寄存器分配、IMEM 模拟
  sched/                list / modulo / mesh 调度器
  emit/                 Emitter 接口 + 通用 listing
  verify/               合法性检查
  targets.py            target 插件发现与加载
  hostgen.py            主机桩 + cgracc_target.h
  conformance.py        接入验收
  cli.py                CLI
tests/
  fixtures/targets/     测试用参考目标（ref_4x4 / ref_8x8）
  fixtures/golden/      固定黄金微码
examples/               示例 DFG 与 C 内核
docs/                   targets / architecture / porting
```

## 硬件项目需要提供什么

- `model.yaml`：机器契约；
- `emitter.py`：`Schedule` → 指令字（可选，缺省 listing）；
- `cgracc_target.c`：实现 `cgracc_target.h` 的三个 HAL 函数。

不需要改编译器核心。GPCP_RTL 的实现见硬件仓库
`GPCP_RTL/compiler/targets/gpcp_4x4/`。
