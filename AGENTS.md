# GPCP —— AI 开发规则（唯一权威源）

> 生效：2026-12-29。本文件是本项目**所有 AI 开发规则、判定口径、优化流程与仓库卫生铁律的唯一权威源**，
> 合并自原 `README.md` §2–§5、原 WORKFLOW-RULES 文档（已并入本文件，不另保留）、`docs/reports/PROGRESS-PANEL.md`、
> `docs/reports/NIGHT-RUN-STATE.md` 及用户下达的规则。
> `README.md` 回归项目简介/资产角色/工具快查/基线事实，不再承载规则；其它文档只放事实与状态。
> 冲突时以本文件为准；修改本文件须经用户明确同意。

---

## 1. 平台职责铁律（R1–R6）

> 开发路线（2026-12-14 修订，论文口径）：
> **① SoC 功能正确性 = 自己的测试集；② 编译产物数值正确性 = VP 功能对账（bit-exact）；
> ③ 性能结论 = RTL 同二进制 A/B（CGRA on/off）+ 综合 PPA；VP 只做趋势与参数扫描，且必须锚定 RTL 点。**

- **R1｜SoC 的正确性来源 = 自己的测试集**（不变）。
  两层：①基本功能测试集 `GPCP_RTL/sim/soc/suite/`；②tier 门 `bash GPCP_RTL/tools/verify.sh quick|full|slow|smart`。
  整链 `run-wlbench*` 只作覆盖/回归，不是正确性的唯一来源。
- **R2｜编译产物（微码/桩）的数值正确性 = VP 跑 `wlbench_cgra` 对账**（不变）。
  `run_vp_cgra.sh` + `mixed_check.py` + `probe_cgra.sh`。**VP 是功能参考，不是周期参考**；
  VP 的 cycles 不得进入论文主表或对外结论。
- **R3｜VP 精度 = 一次性审计，不是研究目标**（替代旧 R3 的循环对账）。
  固定 workload 上比 VP vs RTL 的 words/cycles/array_runs/DMA，出误差表；kernel 级中位误差
  ≤10%、p90 ≤20% 才可用于趋势，否则只保留序关系。**禁止**把"VP 与 SoC 同跑 wlbench"当作精度结论。
- **R4｜性能主判据 = RTL 同二进制 A/B**（替代旧 R4 的"只用 VP"）。
  同一负载、同一输入，CGRA on/off 各跑一次（能同一二进制则同一；否则同一编译选项、仅切运行期开关），
  报 cycles、cycles/bit、array_runs。全量太慢时用"代表性微基准 + 1 slot/1 frame"，但必须是 RTL。
  **禁止**用 VP 的标定扣减模型（如 2.73×）宣称端到端加速比；此类数字只能标 `model estimate`。
- **R5｜wlbench 是代理负载，不是标准**。论文主表用 3GPP/802.11 参数微基准 + RTL 全链；
  wlbench 用于回归与相对比较；主版难编译时用 `wlbench_cgra` 变体。
- **R6｜"架构好不好" = RTL cycles/bit + PPA + 覆盖率 + 可编程性**（替代旧 R6 的 VP 周期）。
  单一 workload 的加速比不作数。

### 1.1 论文证据链（每条主张必须有对应证据）

| 主张 | 必须的证据 | 不作数 |
|---|---|---|
| 数值正确 | 每 kernel RTL golden 逐字/容差 + 日志 | "能编译/能链接"、VP 单边 |
| 性能 | RTL 同二进制 A/B 的 cycles/bit | VP 周期、标定扣减、单时间轴 |
| 能效 | 综合/STA/功耗 → pJ/bit（45nm 声明局限） | 估算、无功耗的加速比 |
| 通用 | 参数×制式覆盖矩阵（每格有 RTL 用例） | 只报一个 preset |
| 可编程 | held-out kernel 编译成功率 + blockers | 只报成功案例 |
| 可复现 | tag + 一条命令出表 | 手改的截图/散落日志 |

### 1.2 判定口径（结论从哪里来）

| 关心什么 | 用什么判 | 不作数 |
|---|---|---|
| SoC 基本功能正确性 | **SoC 测试集**：`run-soc-suite` + `tools/verify.sh` tier 门 | 把"整链 309 字全对"单独当正确性证明 |
| 编译产物数值正确性 | **VP 对账**：`run_vp_cgra.sh` + `mixed_check`（逐字/容差） | 只看"能编译" |
| **VP 精度** | **VP vs RTL 固定点误差表**（words/cycles/array_runs/DMA） | 把 VP 周期当结论；"VP 与 SoC 同跑"的循环对账 |
| 体系结构性能 | **RTL 同二进制 A/B 的 cycles/bit + 利用率 + PPA** | VP 周期、标定扣减、单 workload 加速比 |
| 能效/面积/频率 | **syn PPA** | 估算 |
| 算子能否下沉 | **probe**（compilable/emit/blockers） | 主观判断 |
| **瓶颈在硬件还是软件 / 是否优化到顶** | **`docs/PERF-BOTTLENECK-METHODOLOGY.md`**（Roofline + `T−L*`） | 凭"这轮没收益"下结论 |

### 1.3 瓶颈与"到顶"判定（长期流程）

任何"加速比/周期到底了"的结论，必须按 `docs/PERF-BOTTLENECK-METHODOLOGY.md` 给出量化证据，而非经验判断。
**其中 `T` 必须是 RTL 同二进制 A/B 的实测值；用 VP 的 `T` 得出的"到顶"只算假设，不算结论。**

- **Roofline** 只判"离硬件天花板多远"（理想下界 `L_ideal`）；**不能**据此断言"软件还有优化空间"。
- **编译器是否到顶** = 实测 `T` 与带全部离散约束的最优解 `L*` 的差距 `T − L*`（→0 即到顶）。
- "到顶"须同时满足：`T − L* < 5~10%` + 多自由度穷举/oracle 无更优 + 利用率触顶；只满足后两条只能叫"启发式饱和"。

### 1.4 标准工作流（每次架构迭代按此闭环）

1. **改架构/编译器/参数**（`cgra/arch/*` yaml、RTL 参数、cgracc lowering、存储器/阵列规模等）。
2. **SoC 测试集回归（功能）**：`make -C GPCP_RTL/sim/soc run-soc-suite`；日常快速回归 `bash GPCP_RTL/tools/verify.sh smart`。
3. **probe 可下沉性**：`bash wlbench_cgra/tools/probe_cgra.sh` → `compilable / emit_incomplete / blockers`。
4. **VP 功能对账（不看周期）**：`bash wlbench_cgra/tools/run_vp_cgra.sh [slots seed]` → `mixed_check`；凡改了编译产物**必须重跑本步**。
   算子周期画像 `python3 vp/tools/op_cycle_profile.py` 只用于"谁占 CPU"的归因，不用于加速比。
5. **RTL 同二进制 A/B（性能主判据）**：同一镜像、同一输入 CGRA on/off；功能侧同时跑 `run-wlbench-smoke` 确认不回归。
6. **PPA**：`GPCP_RTL/syn/*_syn.tcl` / `*_sta.tcl` → fmax/面积/功耗 → 能效(pJ/bit)；45nm 开源 PDK 只作相对/趋势，标注局限。
7. **回流**：据 2–6 的实测改架构或改编译器，收敛迭代。

### 1.5 明确禁止 / 注意

- ❌ 用 Verilator 跑**全量** wlbench 做性能探索；论文主表的定点 RTL A/B 是明确例外，必须跑。
- ❌ 把"能编译/能链接"当"功能正确"——必须过 VP 功能对账。
- ❌ 把 VP 的周期、或标定扣减/单时间轴的"加速比"（如 2.73×）当作 RTL/对外结论；只能标 `model estimate`，并附 VP 精度审计的误差范围。
- ❌ 拿 `run-wlbench-cgra`（块核门）PASS 或其它探针"CRC24B 全对"当"RTL 已修好"的证据——**只有 `run-wl-crc-errata`（FIXED 守卫语义）全对才是修复成立的证据**。
- ✅ 改动了编译产物（微码/桩/分区 `selected_kernels.json`）后，**必须重跑 VP 对账**再下结论。

---

## 2. 算子下沉规则（HARD RULE：按允许精度最大化下沉）

> 目标：**在精度允许的前提下，把算子切到硬件能容纳的最大粒度，能沉尽沉**。
> 这条规则优先于"少改、保守"的默认倾向；任何"某个算子没下沉"都必须能引用本规则的某一关说明原因，
> 而不是"还没来得及"。

**⓪ 对象门（先确认"是不是真实运行算子"）**

只对**真实运行路径上会被反复执行的计算算子**做下沉评估。以下**一律不是**下沉候选，
不得列入"可选下沉"清单：

- **造激励/参考的辅助生成器**：如 `ph_gold_next`（Gold 序列，仅用于生成测试序列/扰码激励）、PRBS、高斯噪声、导频/星座表构造等；
- 只用于 golden/对账或只跑一次的初始化、查表、配置类函数；
- 纯调度/记账类（MAC 调度、KPI 统计）。

判定方法：该函数是否在真实 RX/TX 链路的**每 slot / 每 CB / 每符号**上被调用，且其输出进入后续信号处理。
只在 `bench`/`testbench`/golden 路径出现的一律排除。（`ph_gold_next` 曾被误列为"按规则④净亏"，正确理由应是**它根本不是运行算子**。）

**① 精度门（先定容差，再谈下沉）**

- **整数核**：逐位一致（bit-exact），**无容差**。
- **浮点核**：单算子相对误差 ≤ **2e-3**，且**必须再过端到端 KPI**——因为 LDPC 译码会放大：
  MMSE 用 Q14 定点时仅 4.7% 采样超 2e-3，却造成 **215/309 KPI 字错**（见 `vp/docs/phy-cgra-status.md` §数据类型定量实验）。
- **定点 int 不能冒充浮点**：Q14 有 4.7% 超差、Q18 仍有 0.3%；要≈0 必须 **float32（实测 0% 超差）** 或 Q24+int64。所以浮点算子要么走 fp32 数据通路，要么不下沉。
- **FFT 类**用 SNR/EVM 门而非逐点 2e-3（逐点门会误判）：16bit BFP + 分级缩放 **SNR ≥ 64 dB、EVM ≤ 0.063%、LLR 不退化**即通过。

**② 切分门（切到"最大可容纳"，不是切碎）**

- 容量上限（当前硬件，2026-12-14 校准）：**spad 4096 字（双视图；单页 2048，PE 11 位页寻址）**、
  **IMEM 2048 行/bank**、**路由中转 64 字/段**（实测 MMSE 需 65/69 → 被拒）。
- **单片尽量大**：run 的固定开销 **289 拍（纯阵列）～1200 拍（HAL 启停，Viterbi 实测）**；
  切太碎会把收益吃光（FFT 16 点核 768 run/FFT 就是这么亏的）。只在**超过容量**时切，
  切点取数据依赖的自然边界（行 / 层 / 块），并保证单片工作集**不跨页**（或显式用 `imm[10]=1` 指定页）。
- 切分后每片都必须能独立通过精度门（分片不能改变数值语义）。

**③ 可编译门**：cgracc 必须收敛并产出微码；不收敛时按 ② 的粒度**对半降规模重试**，不允许因此放弃整条算子。

**④ 净收益门**：预计 run 固定开销 > 被下沉的计算量时不下沉，**除非**能与阵列/CPU 异步重叠（`overlap_saved > 0`）。
"净亏"必须给出账本数字，不能凭感觉。**负结果也是论文产出**：给出 cycles/开销账本即可，不因"不下沉"而删掉实验。

**⑤ 判定口径**：新增下沉必须同时交付三样——**精度证据**（mixed_check / golden 逐字或容差）、
**容量切分方案**（每片字数与 run 数）、**可跑的判定入口**（`run-*` 目标）。"能编译 / 能链接"不算下沉。

**⑥ 优先级**：能沉尽沉 > 只沉热点；但每多沉一个算子，上面五关的产物都要齐。

> 全量通信算子目录（NR/LTE/WiFi × 参数全量取值 × 适用精度 × int32 可沉性）：**`GPCP_RTL/docs/operator-catalog.md`**。

**⑦ 分类、命名与参数量（每个下沉对象必须声明）**

通信算子按**信号处理阶段**分类，前缀固定；规范名为 `<类别前缀>_<算法>_<粒度>`，
粒度取 `sym | blk | cb | layer | slot`。下沉内核函数名 = 规范名 + `_blk`，host 包装 = 规范名 + `_blk_host`。

| 类别 | 前缀 | 含义 | 本仓示例 |
|---|---|---|---|
| 变换 | `fft` / `ifft` | FFT/IFFT/DFT | `fft_q16_blk` |
| 信道估计与均衡 | `ce` / `eq` | 信道估计、MMSE/LS 均衡 | `eq_mmse_blk` |
| 检测与解调 | `det` / `demap` | MIMO 检测、软解映射（LLR） | `demap_qam_blk` |
| 调制与映射 | `map` | 星座映射、层映射 | `map_qam_blk` |
| 信道编码—编码 | `enc` | LDPC / Polar / 卷积编码 | `enc_ldpc_layer_blk` |
| 信道编码—译码 | `dec` | LDPC 层 / Viterbi / Polar 译码 | `dec_viterbi_blk` |
| 速率匹配与交织 | `rm` / `ilv` | 位选择、交织/解交织 | `rm_select_blk` |
| 加扰与序列 | `scr` / `seq` | 加扰/解扰、ZC/Gold **运行时**生成 | `scr_bits_blk` |
| 校验 | `crc` | CRC 计算/校验 | `crc24_step` |
| 同步与随机接入 | `sync` / `rach` | PSS/SSS 检测、PRACH 前导检测 | `sync_pss_blk` |
| 软信息与合并 | `comb` / `llr` | HARQ 软合并、LLR 限幅/量化 | `comb_harq_blk` |
| 测量与上报 | `meas` | CSI/RSRP 等（多为浮点，通常不下沉） | `meas_csi_blk` |

**参数量必须显式给出**（否则视为"未完成评估"，不得进入 ② 切分）：输入缓冲、输出缓冲（含原地 inout 标注）、
常量/码表字数、标量参数个数（CGRA 内核不支持标量入参，必须折进缓冲或编译期常量化）、
单片合计字数与是否 ≤ spad 2048（超了给出 ② 的切分粒度与片数）。

**⑧ 适用精度（每个下沉对象必须声明，且与①对齐）**

| 词汇 | 含义 | 门限 | 用在哪 |
|---|---|---|---|
| `int-exact` | 纯整数运算序列 | **逐位一致** | CRC、LDPC 层核、Viterbi、速率匹配、卷积编码 |
| `qN-exact` | QN 定点、同一整数运算序列 | **逐位一致** | Q 定点映射/查表类 |
| `qN-snr` | QN 定点 + 分级缩放 | **SNR ≥ 64 dB 且 EVM ≤ 0.063%** | FFT/IFFT 等变换类 |
| `bfp16-snr` | 16bit 块浮点 + 逐级缩放 | 同上（SNR ≥ 64 dB） | 大动态范围变换 |
| `f32-2e-3` | float32 | 相对误差 ≤ 2e-3，**且必须过端到端 KPI** | MMSE/demap 等浮点算子 |

**必须写清的两件事**：① 格式要与实现核对，不能信函数名/注释（本仓定点 PHY 头注释写"Q16"但实际 `FX_SHIFT=24` 是 **Q24**）；
② 整数算子也要说明"是否逐位可比"——任何改写（如把 `/` 换成乘倒数）都会破坏逐位性，必须降级为 `qN-snr` 并给 SNR 证据。

---

## 3. 量化指标白名单与口径（严格约束）

### 3.1 只允许报这 5 项利用率，且一律用表格

| 指标 | 唯一定义 |
|---|---|
| CGRA 利用率 | `array_busy / 拍数` |
| CGRA 运行中利用率 | `(issued − nop) / issued` |
| AGU 占用率 | `perf_agu_busy / 拍数` |
| 总线带宽占用率 | `dma_beats / 拍数`（仅数据相位 beat） |
| 总线事务占用率 | `perf_bus_busy / 拍数`（AXI 主口在途事务拍数：读 AR→末拍 R、写 AW→B，含地址相位与等待/响应全程；P4.72 新增） |

- **禁止估算、禁止新增指标、禁止口头报数**；未采集写「未采集」。
- 覆盖 **NR / LTE / WiFi 三整链**，整链归一化与算子窗口两层级都要报。
- 周期与 CPU 基线、最大可优化点分**双口径**：「含仿真」与「实际运行」（剔除仿真台架函数，实测扣减）。
- 仿真台架剔除清单：NR 为 `init / pack / [1] / [3] / mac 信道推进 / 到达 / EVM / info 回写 / ph_conv_channel`；LTE 为 `lte_received + lte_channel`；WiFi 无。
- 同二进制 A/B 判据：`same_results=True`，296 个结果字逐字 + 3 个派生统计字容差。

### 3.2 最大可优化点粒度与防误判

- 粒度为**算子/函数级**，最小到「LDPC 译码」这类可独立计时、可独立优化的功能单元；**禁止捆绑**（「解扰+RM+LDPC 译码+CRC」不合格，必须拆成 4 条）。
- **已下沉 / 部分下沉也算 ✓** 可优化点（例：WiFi FFT256 必须计入）。
- 每链必须单独给出「周期占用前三（函数/算子）」表，分**含仿真**与**实际运行**两套，作为选点的防误判校验。
- 必须区分「易下沉到 CGRA」与「已判定软件平台」两类判定；判定软件平台需给出窗口利用率证据。

### 3.3 仿真真实性标注（2026-12-29 起默认 DDR 口径）

- **所有仿真默认走 DDR4-3200 快速模型 M 档**（`tb_soc.cpp` 默认：`mem_rd_base=8, mem_wr_base=6, mem_single_extra=30, mem_tail_add=80, mem_tail_pct=5`，CPU/CGRA 双侧）；参数标定自 Ramulator 2 DDR4-3200AA trace 重放（`tools/ddr/`、`docs/reports/traces/DDR4_3200_PROFILES.txt`）。面板/门禁/夜间循环均以该口径为准。
- 老「理想存储」口径仍可显式复现：`--mem-rd-base 0 --mem-wr-base 0 --mem-single-extra 0 --mem-tail-add 0 --mem-tail-pct 0`（仅作历史对照，不得与 DDR 数字混用）。
- CPU 写真实计入 B 延迟（H-05 已修：CVA6 MMIO 低半区配置为非幂等区域，写缓冲不合并同址 MMIO 写；见 `P4.68-DDR-NI-MMIO-COALESCING-FIX.md`）。
- SoC 主存仍是行为级数组＋延迟模型，没有真实 DDR 控制器的 bank/refresh 级闭环；**不得直接换算板级 ns/ms 或宣称板级加速比**；需要精度时以 trace-driven Ramulator 参考为准并注明「开环参考」。

---

## 4. 循环优化流程（用户 2026-12-28 定规则）

1. **选链**：从 NR / LTE / WiFi 三整链中选「**实际运行口径 CGRA 利用率最低**」者。
2. **选点**：取该链「**实际运行口径最大可优化点**」（算子级 top3 按拍数降序第一个 ✓；先以 §3.2 前三表校验）。
3. **执行**：**编译器优先**（§4.2）——能做成编译器能力（布局 / 搬运与 burst 规划 / 分块 / 调度 / 桩生成）就先改编译器；编译器无法表达时才手写兜底并记录阻塞点；若涉及硬件架构变更按 §4.1 处理。
4. **门禁**：只跑该链门禁，须 bit-exact PASS：
   - NR：`make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke`（296/296 + stub_err/sat=0 + exit 0x600D）
   - LTE：`make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra`
   - WiFi：`make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be`
   - 负结果或整链回归**必须回退**，并记录负结果报告。
5. **落账**：更新 `docs/reports/PROGRESS-PANEL.md`、`docs/reports/CHAIN-LEVEL-BASELINE.md`、`.workbuddy/memory/MEMORY.md` 与当日日志，然后 git 提交。
6. **重算**：重算三链实际 CGRA 利用率，进入下一轮；**无用户叫停不得停下**。
7. **止损**：同一优化点连续 2 轮无收益 → 换点或换链。

### 4.1 重大硬件修改决策（需用户确认，不得自行实施）

出现以下情况时：**写入 `docs/reports/PENDING-HW-DECISIONS.md`**（背景 / 收益 / 风险 / 建议），跳过该点继续其它软件可优化点或下一条链：
- RTL 修改（尤其影响 `cgra_top_tiled` 面积 / fmax / 时序，需重综合 + OpenSTA）
- SPAD 容量/端口、AGU 硬件队列/带宽、DMA 位宽、阵列规模等架构变更
- 任何需要改 golden 数值契约、改变 bit-exact 语义的方案

当前待决项：H-01 SPAD 扩容（20–24 KiB）、H-02 AGU 层队列、H-03 FFT64 kernel 首装移入 boot（非硬件）、H-04 FFT4096 burst scatter。

### 4.2 编译器优先规则（Compiler-First，用户 2026-12-29 定）

**总则**：每轮选定优化点后，先问「这个优化能否做成编译器能力」；**能则必须优先改造编译器**（`cgracc` 及其生成链：frontend / lowering / sched / emit / hostgen，含 `proto/emit.py` 的 plan 生成），**不得在 `wlbench_cgra/core` 手写一次性特例来绕过**。编译器生成的搬运/布局方案自动复用、可复现、可对账；手写只作编译器当前无法表达时的临时兜底，且必须留下迁移路径。

**判定（按序问；任一为「是」即走编译器路线）**：

1. 优化对象是**可复用的搬运 / 布局 / 分块 / 调度模式**（如 gather/scatter lane 表与 burst 形态、双 bank 拆分、tile 划分、批次与重叠、host 桩参数），而不是一次性首装/调试开销？
2. 目标行为能在 `cgracc` 现有 IR/lowering 中表达，或可通过新增 IR/分析/pass 表达（数据布局、访问描述符、tiling、burst 选择），并由 hostgen 自动生成对应 host 桩/驱动片段？
3. 方案能泛化到同类算子（held-out 或覆盖矩阵至少 2 个用例），而不只是当前单点？

- **是** → 改编译器：新增/扩展 pass 或 IR，重 emit 全量生成物，驱动层不再手写该参数；报告记录「编译器能力项」。
- **否** → 允许手写兜底，但必须在代码注释与报告里写明：编译器缺的具体能力（缺哪层：IR / 分析 / pass / hostgen）、为何本轮不做、迁移触发条件；并登记到 `docs/reports/COMPILER-BACKLOG.md`。

**编译器改动交付物（缺一不可）**：

- 改动层与 IR 说明（frontend / lowering / sched / emit / hostgen；新参数、新指令或新布局语义）
- 生成物 diff（`kernels.h` / `host_stubs.c` / `manifest.json` / 分区表；held-out 与覆盖矩阵变化）
- 功能证据：该链 bit-exact 门禁 + 编译产物按 R1/R2 做 VP 功能对账（改微码/桩必须重跑）
- 若涉及布局/精度 → 过 §2① 精度门；若涉及 RTL → 按 §4.1 先经用户确认
- 性能证据：RTL 同二进制 A/B（R4），报拍数/利用率变化
- 复用证据：同一改动至少在 1 个其它用例生效（或明确说明只对单点生效的原因）

**手写兜底的临时性**：

- 手写特例必须带注释 `/* COMPILER-FIRST-TODO: <缺的编译器能力> */`；
- 下一轮同类优化点之前先迁进编译器；连续 2 轮未迁移须在面板 §3 列出未迁移项与原因；
- 禁止在 `wlbench_cgra` 里复制粘贴多份同构 lane 表/参数（应做编译器模板或至少参数化生成器）。

**度量与记录（每轮面板 §3 必填）**：

- 本轮编译器改动（pass / 能力 / 生成物）；
- 编译器自动生成 vs 手写的搬运方案数（或手写驱动净行数变化）；
- held-out 成功率（基线 35/48 = 72.9%）与 tiled emit 核数（基线 56）；
- 手写兜底项与未迁移原因。

---

## 5. 面板、文档与夜间运行规范

- 面板以文档维护：`docs/reports/PROGRESS-PANEL.md`，四段结构（循环优化状态 / 整链 / 最大可优化点 / 本轮状态），数值一律表格。
- 对话回复**只留一行面板指针**，不重复粘贴大表；答疑类回复可给结论表，末尾仍附指针。
- 夜间状态与轮次记录：`docs/reports/NIGHT-RUN-STATE.md`；硬件决策队列：`docs/reports/PENDING-HW-DECISIONS.md`；整链基准：`docs/reports/CHAIN-LEVEL-BASELINE.md`。
- 文档放置：`docs/` 根只放当前态/契约/索引（`INDEX.md`、`STATUS.md`、`TRUTH.md`、`BENCH-LADDER.md`、`docs/contracts/` 等）；阶段计划与历史状态放 `docs/history/`；阶段报告放 `docs/reports/*.md`，日志放 `docs/reports/logs/`，数据表放 `docs/reports/data/`，DDR trace/dump 放 `docs/reports/traces/`。
- 夜间运行方式：在**本对话内**连续自动循环，**不设定时任务**；授权期限见 `NIGHT-RUN-STATE.md`。

---

## 6. 产物生命周期与仓库卫生铁律（D1–D8）

| 编号 | 规则 | 量化约束（可判定） |
|---|---|---|
| **D1 产物分区** | 生成物只能落在指定目录，禁止散落源码树；**删目录前必须确认无追踪文件** | 允许：`GPCP_RTL/build/`、`GPCP_RTL/sim/*/build*`、`vp/build*`、`cgracc/build/`、`docs/reports/traces/`；一次性实验一律进 `tmp/`。`git ls-files <path>` 非空时**禁止整目录删除**，只能删内部生成物（如 `GPCP_RTL/sim/cgra`、`sim/fp32`、`sim/tiled` 含 Makefile/tb 源码） |
| **D2 索引准入** | 命中 `.gitignore` 的文件不得进入 git 索引 | `git ls-files \| git check-ignore --no-index --stdin` 输出**只能**是白名单（当前 115 个 `GPCP_RTL/sw/soc/gen/*.h`，不可移除，见 `GPCP_RTL/.gitignore` 注释） |
| **D3 留存上限** | 带时间戳的迭代产物只留最近 2 次；PPA 只留 STA 所需最终网表 + 报告 | `*_pwr_*` / `*_sta_*` 目录 ≤2；单次综合网表导出 ≤3 个版本 |
| **D4 大文件门槛** | 单个 ≥50 MB 或单目录 ≥200 MB 的生成物必须登记或删除 | 登记路径/用途/到期轮次到 `docs/reports/ARTIFACT-LEDGER.md`（按需创建）；未登记即删 |
| **D5 工具链单版本** | `third_party/` 每类工具只保留一个版本；下载包解压后即删 | 同族目录 ≤1；`*.tgz`/`*.tar.gz` 数量 = 0 |
| **D6 调试开关默认关** | 写出 GB 级文件的开关默认关，用完即删 | `CVA6_INSTR_TRACE=0`；`*.dasm`、`.gch` 不视为证据，门禁后可清 |
| **D7 夜间循环收尾** | 每轮提交前执行「清理 + 体检」，再进下一轮 | `tmp/` 中 >24h 未访问文件清除；体检四条命令全过才提交 |
| **D8 证据与缓存分离** | 门禁日志/checker 结果属证据永久保留；编译缓存属消耗品可随时删 | 保留 `docs/reports/*.md`、`docs/reports/logs/*.log`、`docs/reports/data/*`、`docs/reports/traces/*_dump.txt` 与 `DDR4_3200_PROFILES.txt`；可删 `build*/`、`.gch`、`*.trace` |

**每轮体检命令**（输出贴进面板一行；PowerShell 5.1 不支持 `&&` 与 `rm -rf`，须用 `;` 与 `Remove-Item -Recurse -Force`）：
```bash
git ls-files | git check-ignore --no-index --stdin | wc -l          # 期望 115（白名单）
git status --short | grep '^ D'                                     # 必须为空（防误删追踪源码）
find . -type f -size +50M -not -path './.git/*'                     # 逐项登记或删除
du -sh GPCP_RTL/build GPCP_RTL/third_party tmp docs/reports         # 超阈值告警
```

**Makefile 自动收尾**：`make -C GPCP_RTL housekeeping`（= `syn prune-old` + 清 `.gch`/GB 级 trace + 清 `tmp/` >24h 文件 + D2 白名单体检）。

---

## 7. 规则权威与修订

- 本文件是唯一权威规则源；`README.md` 只保留项目简介、资产角色、工具快查、基线事实与进展。
- 用户新增/修改规则时，先更新本文件再执行；自动循环不得自行修改本文件。

---

## 8. 协作澄清（用户 2026-12-30 定）

- **有什么不懂的先问用户**：需求有歧义、术语/口径不明、多个合理方案、缺少关键输入（数据/配置/外部条件）、或执行中发现前提不成立/与规则冲突时，**先问清楚再动手，不得自行猜测或硬做**。
- **提问方式**：写清现状与证据 → 给出候选项及各自影响（有推荐则标「推荐」）→ 一次问清；用户答复前不做不可逆或高代价动作（改 RTL/契约、重跑长门禁、删文件、批量改动）。
- **先自查再问**：能从仓库/文档/实测确认的事实先按 §1.2 判定口径、§4.1 硬件决策、§4.2 编译器优先自查；确认后仍不确定再问。**禁止凭猜测补全用户意图**；自查清楚了就按规则闭环执行，不把可自查的事推回给用户。
- **紧急阻塞**（门禁/契约被破坏等）：可先做只读排查与止损（如回退未提交改动），再向用户报告并请确认下一步。

---

## 9. 文件与目录组织规范（所有类型文件，用户 2026-12-30 定）

> 适用于仓库内**所有文件**：文档、报告、数据、日志、脚本、代码、生成物、临时文件。
> 判定器：`python3 tools/check_layout.py --refs --strict`（结构规则 + 当前态文档 `docs/...` 引用断链；0 error 0 warning 才通过）。
> 历史遗留（2026-12-30 前）按「不改历史文件名」保留（§9.5 白名单）；**新增/移动/改名一律按本节**。

### 9.1 顶层职责（根目录不得散落文件）

| 目录 | 放什么 | 不放什么 |
|---|---|---|
| `GPCP_RTL/` | RTL / 固件 / 仿真 / 综合 / target 插件及其 `docs/` | 仓库级脚本（→`tools/`）、阶段报告（→`docs/reports/`） |
| `cgracc/` | 编译器包（`cgracc/` 内 snake_case 模块）、单测（`tests/`）、配置 `configs/`、工作负载 `workloads/` | 生成缓存（`build/` 忽略） |
| `wlbench_cgra/`、`wlbench/`、`vp/` | 负载内核 / 载具 / 参考模型及其 `docs/` | — |
| `tools/` | 仓库级脚本（校验 `check_*.py`、A/B、生成器、门禁 `gate_template.py`、布局审计 `check_layout.py`）；可按主题建子目录（先例 `tools/ddr/`） | 一次性实验（→`tmp/`） |
| `docs/` | 文档树（见 §9.2） | 构建/缓存 |
| `tmp/` | 一次性实验、临时构建/采集（`.gitignore`）；命名 `<轮次>_<主题>.*`；>24h 未访问清理（D7） | 证据（门禁日志/报告不放此处） |
| `archive/` | 只读历史归档（`.gitignore`） | 活跃文件 |

- 根目录只允许 `README.md`、`AGENTS.md`、`.gitignore`（放新根文件须先修订本节）。
- 生成物/缓存不入库（`build*/`、`__pycache__/`、`*.egg-info/`、`.pytest_cache/` 均在 `.gitignore`）；生成物只落在既定生成目录（`build/`、`wlbench_cgra/core/`、`GPCP_RTL/sw/soc/gen/` 等，D1）。

### 9.2 docs 布局与命名

- `docs/` 根 = **当前态**文档：`.md` 文件名**全大写主题**（`INDEX.md` `STATUS.md` `TRUTH.md` `BENCH-LADDER.md` `DEVELOPMENT-PLAN-2027.md` `PERF-BOTTLENECK-METHODOLOGY.md` `DEV-ITERATION-FLOW.md` 等）；配置/数据 `.yaml/.json` 用小写 `snake_case`（`bench_ladder.yaml` `coverage_ledger.json` `coverage_matrix.yaml` `three_track.json`）；子目录只允许 `contracts/`（契约：`abi.md` `bench.md` `compiler.md` `arch.yaml` `gate-plan.json` 等组件名）、`history/`（历史阶段计划/状态/账本快照，允许历史混合大小写）、`reports/`。
- `docs/reports/` 根 = 报告 + 活跃账本：
  - 报告 `.md`：**全大写主题**，`<系列>-<主题>.md`（系列 `P4.74` / `S6` / `E0` / `COMPILER` …；版本后缀单小写字母允许：`P4.70b`、`P2.G1a`）；禁止下划线/空格/中文、禁止连续 ≥3 小写字母（历史遗留见 §9.5）；新报告禁止 `final/final2/new/old/draft` 等模糊词。
  - 活跃账本：`PROGRESS-PANEL.md`、`NIGHT-RUN-STATE.md`、`COMPILER-BACKLOG.md`、`COMPILER-ROADMAP.md`、`SOC-LEVEL-COMPILER-ROADMAP.md`、`PENDING-HW-DECISIONS.md`、`TECH-DEBT.md`（源数据 `TECH-DEBT.json` 成对同目录）、`CHAIN-LEVEL-BASELINE.md`、`ARTIFACT-LEDGER.md` 等（大写主题）。
  - 子目录仅 `data/` `logs/` `traces/`，**其下平铺不再建子目录**：
    - `data/`：机器可读结果与证据数据（`*.json` `*.csv` `*.txt` dump/统计、`*synth_stat.txt` `*sta_opensta.log` 类工具输出）；命名 `<系列>-<主题>.<ext>`（系列大写前缀、主题小写连字符，如 `S6-calibration-report.json`、`P4.69-lte-cpu-dump.txt`）；自动生成的报告型 md 放 `docs/reports/` 根大写命名（如 `S6-CALIBRATION-REPORT.md`），不放 `data/`。
    - `logs/`：运行/门禁/测试日志（`*.log`）；命名 `<系列>-<主题>.log`（`E0-run-isa-v2.log`、`S6-pytest.log`、`S6-gate-wifi_11be.log`）。
    - `traces/`：DDR 原始事务 trace / replay dump（`.trace` 忽略、replay txt 保留），`DDR4_3200_PROFILES.txt` / `DDR4_3200_replay.txt` 风格。
  - E0 专用旧日志子目录（E0-logs）**已删除、不再新建**：E0 日志统一 `docs/reports/logs/E0-<target>.log`，摘要 `docs/reports/data/E0-summary.json` + `docs/reports/E0-SUMMARY.md`（`tools/reproduce_level.py` 按此写，`tools/check_e0_summary.py` 校验）。

### 9.3 文件名通用规则（所有类型）

- 仅 ASCII `[A-Za-z0-9._-]`，无空格/中文；扩展名小写。
- 多词分隔：文档/报告/数据/日志用 `-`（kebab）；代码/脚本/C 符号用 `_`（snake_case）；同一目录内一致。
- 禁止备份/临时/拷贝后缀：`*.bak`、`*~`、`*_old`、`*_tmp`、`*copy*`、`File (1)`；版本靠 `<系列>-...` 或 git 历史，不靠文件名堆 `final2/new`。
- 同名冲突靠规范命名/归档解决，不靠错位存放：旧版根下 TECH-DEBT 已归档 `docs/history/TECH-DEBT-LEGACY-2026-12-25.md`，现行账本 `docs/reports/TECH-DEBT.md`。

### 9.4 代码 / 脚本 / 配置

- 编译器模块 `cgracc/cgracc/*.py` snake_case，入口 `python -m cgracc.<module>`；配置 `cgracc/configs/*.json`（`library.json` `anchors.json` `calibration.json`）；工作负载 `cgracc/workloads/*.json`（小写 snake_case）。
- 仓库脚本 `tools/<topic>_<action>.py|sh`（snake_case；校验器 `check_<topic>.py`、门禁 `gate_template.py`、布局审计 `check_layout.py`）。
- 不在代码目录散落输出（dump/log/json 走 `docs/reports/{data,logs}/` 或 `tmp/`）。

### 9.5 历史遗留白名单与执行流程

- `LEGACY_LOWERCASE_REPORTS`（保留原名不改）：`P1.0-ab-baseline.md` `P1.0a-fft8-ab.md` `P1.0c-samebin-ab.md` `P1.3-bitdomain-ab.md` `P2.R0-fft-cycle-model.md` `P2.R1d-0-shuffle-model.md`；历史日志 `final-acceptance-2026-12-25*.log`、`regression-2026-12-25-*.log` 保留原名（不再新增此类）。
- **落盘前**：先判类型（文档/报告/数据/日志/脚本/生成物/临时）→ 按 §9.1–§9.4 选目录与命名。
- **移动/改名**：必须全仓更新引用（`grep` 旧名：文档/脚本/Makefile/测试/索引/生成器文案），重生成受影响生成物，并把改名后的旧路径从校验器白名单同步。
- **阶段收尾/提交前**：`python3 tools/check_layout.py --refs --strict` 必须 0 error 0 warning（`--refs` 检查当前态文档中 `docs/...` 引用存在；`{json,md}`/`*` 等占位跳过）。
