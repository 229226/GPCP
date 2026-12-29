# GPCP 工作区 —— 体系结构研究流程（所有 AI/开发者必读）

本工作区（`<repo>`）研究一颗**通用通信处理器芯片**（CVA6 + CGRA 的基站基带 SoC）。
本 README 规定**如何用 benchmark 探索其体系结构优劣**——所有 AI/开发者必须遵守本流程；
子仓 README 只是"怎么跑"的细节，**若与本文件冲突，以本文件为准**。

> 规范/细则：`wlbench/docs/spec/`（Spec-F 功能一致性 / Spec-P 性能测量）、
> `vp/docs/phy-cgra-status.md`（算子下沉现状）、`GPCP_RTL/docs/p3-cgra-feasibility.md`（容量评估）、
> `GPCP_RTL/docs/rework-session-log.md`（重构与发现复盘）。
>
> 归档区：`archive/2026-12-24-stale/README.md`（旧文档/脚本/诊断已移出活跃路径；不要引用归档内容作当前结论）。
>
> **文档索引（先看这份）**：`docs/INDEX.md`；一页纸状态：`docs/STATUS.md`；当前指标以 `docs/TRUTH.md` 为准。

## 0. 一句话总纲
**用 benchmark 探索体系结构优劣；SoC 用自己的测试集保证基本功能正确；`wlbench_cgra` 变体的编译产物正确性由 VP 功能对账保证；性能结论只从 RTL 同二进制 A/B + PPA 出，VP 只做趋势与参数扫描。**

### 0.1 读我顺序与关键概念（AI/新人先读这里）

> **工作流与仓库卫生总规则（唯一权威源）**：`docs/contracts/WORKFLOW-RULES.md`（含 R1–R6、指标白名单、循环优化流程、D1–D8 产物清理铁律）。

读我顺序：**本节 + §2 职责铁律** → `GPCP_RTL/docs/soc-wlbench-cgra-channel.md`（块核 SoC 通道）与
`GPCP_RTL/docs/errata-cgra-run-boundary.md`（run 边界缺陷与哨兵）→ 各子仓 README
（`wlbench/`、`wlbench_cgra/`、`cgracc/`、`vp/`、`GPCP_RTL/sw/soc/README.md`）。

三个关键概念（先定义，后文命令才有意义）：

- **SoC 测试集**：`GPCP_RTL/sim/soc/suite/` 下的一组裸机用例——每个 case 经 cgracc 编译成
  "host C + CGRA 微码/桩"混合镜像，在 Verilator SoC 上运行，用独立手算期望值逐字对拍；
  外加 6 个系统基础门（overhead/ring/dma/irq/parallel/cgracc-dot）。
  **这是 SoC 基本功能正确性的唯一判据**（§2 R1）。
- **编译产物**：cgracc 对内核 C 源生成的 CGRA 微码（`kernels.h` 的 `*_prog[]`）与 host 桩
  （`host_stubs.c`）。"能编译/能链接"不算对，必须由 VP 跑 `wlbench_cgra` 变体对账判定（§2 R2）。
- **VP 功能与精度**：同一 `wlbench` preset/seed 下，VP 与 SoC 各跑一次，只比较
  ①309 字结果字逐字一致性；②cycles 偏差归入 §2.1 的精度审计，**不作性能结论**。
  数值精度随时可对；VP 的周期只在审计通过后用于趋势。

## 1. 仓库/资产与平台（各自角色）

| 资产 | 路径 | 角色 |
|---|---|---|
| **wlbench**（主基准） | `wlbench/` | 通用 benchmark（浮点参考实现），**反映当前架构优劣**的主尺子 |
| **wlbench_cgra**（变体） | `wlbench_cgra/` | wlbench 的 CGRA 友好变体（C-BLK 块核），**便于编译到 CGRA 并在 CGRA SoC 上运行** |
| **cgracc**（编译器） | `cgracc/` | C → 微码/桩；含 `probe`（`tools/probe_cgra.sh`）秒级判定可下沉性 |
| **VP**（体系结构模型） | `vp/` | SoC 的体系结构级模型（`src/gpcp_vp.cpp`），**快**；体系结构探索 + 编译产物对账 |
| **SoC**（RTL 仿真） | `GPCP_RTL/sim/soc`（Verilator）、`GPCP_RTL/sw/soc`（裸机） | CVA6+CGRA 真实 RTL，**准但极慢**；用于系统正确性 |
| **PPA** | `GPCP_RTL/syn` | 综合/STA/功耗 → 面积/频率/能耗，用于能效与可行性 |

## 2. 平台职责铁律（HARD RULES，必须遵守）

> **开发路线（2026-12-14 修订，论文口径；取代旧"三句"）**：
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

### 2.1 论文证据链（每条主张必须有对应证据；2026-12-14）

| 主张 | 必须的证据 | 不作数 |
|---|---|---|
| 数值正确 | 每 kernel RTL golden 逐字/容差 + 日志 | "能编译/能链接"、VP 单边 |
| 性能 | RTL 同二进制 A/B 的 cycles/bit | VP 周期、标定扣减、单时间轴 |
| 能效 | 综合/STA/功耗 → pJ/bit（45nm 声明局限） | 估算、无功耗的加速比 |
| 通用 | 参数×制式覆盖矩阵（每格有 RTL 用例） | 只报一个 preset |
| 可编程 | held-out kernel 编译成功率 + blockers | 只报成功案例 |
| 可复现 | tag + 一条命令出表 | 手改的截图/散落日志 |

## 3. 标准工作流（每次架构迭代按此闭环，对应 §2 路线）

1. **改架构/编译器/参数**（`cgra/arch/*` yaml、RTL 参数、cgracc lowering、存储器/阵列规模等）。
2. **SoC 测试集回归（功能）**：`make -C GPCP_RTL/sim/soc run-soc-suite`
   （十几分钟；只调 case 时 `SUITE_SKIP_GATES=1`）。日常快速回归用 tier 门
   `bash GPCP_RTL/tools/verify.sh smart`（输入指纹缓存，通常秒级）。
3. **probe 可下沉性**：`bash wlbench_cgra/tools/probe_cgra.sh` → 看每个目标
   `compilable / emit_incomplete / blockers`（秒级）。
4. **VP 功能对账（不看周期）**：`bash wlbench_cgra/tools/run_vp_cgra.sh [slots seed]`
   （用当前 `selected_kernels.json` 选型）→ `mixed_check` 对账（int 逐字/float 容差）。
   凡改了编译产物（微码/桩/分区），**必须重跑本步**。VP 的 cycles/利用率只作归因与趋势，
   **不得写入性能结论**。
   4.1 **算子周期画像**：`python3 vp/tools/op_cycle_profile.py ...`（口径见
   `vp/docs/op-cycles-profile.md`）；只用于"谁占 CPU"的归因，不用于加速比。
5. **RTL 同二进制 A/B（性能主判据）**：同一镜像、同一输入，CGRA on/off 各跑一次，
   报 cycles、cycles/bit、array_runs；全量太慢时用代表性微基准 + 1 slot/1 frame。
   功能侧同时跑 `run-wlbench-smoke`（309 字，≈3.3 min）确认不回归。
   VP vs RTL 的误差按 §2.1 单独审计，不混入主表。
6. **PPA**：`GPCP_RTL/syn/*_syn.tcl` / `*_sta.tcl` → fmax/面积/功耗 → 能效(pJ/bit)；
   45nm 开源 PDK 只作相对/趋势，标注局限。
7. **回流**：据 2–6 的实测（suite 全绿、对账一致、覆盖率↑、加速比↑、能效、编不出清单）
   **改架构或改编译器**，收敛迭代。

## 4. 判定口径（结论从哪里来）

| 关心什么 | 用什么判 | 不作数 |
|---|---|---|
| SoC 基本功能正确性 | **SoC 测试集**：`run-soc-suite`（cgracc 混合 case + 系统基础门）+ `tools/verify.sh` tier 门 | 把"整链 309 字全对"单独当正确性证明 |
| 编译产物数值正确性 | **VP 对账**：VP 跑 `wlbench_cgra` 变体（run_vp_cgra.sh + mixed_check，逐字/容差） | 只看"能编译" |
| **VP 精度** | **VP vs RTL 固定点误差表**（words/cycles/array_runs/DMA，见 §2.1） | 把 VP 周期当结论；"VP 与 SoC 同跑"的循环对账 |
| 体系结构性能 | **RTL 同二进制 A/B 的 cycles/bit + 利用率 + PPA** | VP 周期、标定扣减、单 workload 加速比 |
| 能效/面积/频率 | **syn PPA** | 估算 |
| 算子能否下沉 | **probe**（compilable/emit/blockers） | 主观判断 |
| **瓶颈在硬件还是软件 / 是否优化到顶** | **`docs/perf-bottleneck-methodology.md`**（Roofline 判硬件天花板 + `T−L*` 判编译器到顶） | 凭"这轮没收益"下结论 |

### 4.1 瓶颈与"到顶"判定（长期流程）

任何"加速比/周期到底了"的结论，必须按 `docs/perf-bottleneck-methodology.md` 给出量化证据，而非经验判断。
**其中 `T` 必须是 RTL 同二进制 A/B 的实测值；用 VP 的 `T` 得出的"到顶"只算假设，不算结论。**

- **Roofline** 只判"离硬件天花板多远"（理想下界 `L_ideal`）；**不能**据此断言"软件还有优化空间"。
- **编译器是否到顶** = 实测 `T` 与带全部离散约束的最优解 `L*` 的差距 `T − L*`（→0 即到顶）。
- "到顶"须同时满足：`T − L* < 5~10%` + 多自由度穷举/oracle 无更优 + 利用率触顶；只满足后两条只能叫"启发式饱和"。

### 4.2 算子下沉规则（HARD RULE：按允许精度最大化下沉）

> 目标：**在精度允许的前提下，把算子切到硬件能容纳的最大粒度，能沉尽沉**。
> 这条规则优先于"少改、保守"的默认倾向；任何"某个算子没下沉"都必须能引用本规则
> 的某一关说明原因，而不是"还没来得及"。

**⓪ 对象门（先确认"是不是真实运行算子"）**

只对**真实运行路径上会被反复执行的计算算子**做下沉评估。以下**一律不是**下沉候选，
不得列入"可选下沉"清单：

- **造激励/参考的辅助生成器**：如 `ph_gold_next`（Gold 序列，仅用于生成测试序列/扰码
  激励）、PRBS、高斯噪声、导频/星座表构造等；
- 只用于 golden/对账或只跑一次的初始化、查表、配置类函数；
- 纯调度/记账类（MAC 调度、KPI 统计）。

判定方法：该函数是否在真实 RX/TX 链路的**每 slot / 每 CB / 每符号**上被调用，且其
输出进入后续信号处理。只在 `bench`/`testbench`/golden 路径出现的一律排除。
（`ph_gold_next` 曾被我误列为"按规则④净亏"，正确理由应是**它根本不是运行算子**。）

**① 精度门（先定容差，再谈下沉）**

- **整数核**：逐位一致（bit-exact），**无容差**。
- **浮点核**：单算子相对误差 ≤ **2e-3**，且**必须再过端到端 KPI**——因为 LDPC 译码会放大：
  MMSE 用 Q14 定点时仅 4.7% 采样超 2e-3，却造成 **215/309 KPI 字错**（见
  `vp/docs/phy-cgra-status.md` §数据类型定量实验）。
- **定点 int 不能冒充浮点**：Q14 有 4.7% 超差、Q18 仍有 0.3%；要≈0 必须 **float32
  （实测 0% 超差）** 或 Q24+int64。所以浮点算子要么走 fp32 数据通路，要么不下沉。
- **FFT 类**用 SNR/EVM 门而非逐点 2e-3（逐点门会误判）：16bit BFP + 分级缩放
  **SNR ≥ 64 dB、EVM ≤ 0.063%、LLR 不退化**即通过。

**② 切分门（切到"最大可容纳"，不是切碎）**

- 容量上限（当前硬件，2026-12-14 校准）：**spad 4096 字（双视图；单页 2048，PE 11 位页寻址）**、
  **IMEM 2048 行/bank**、**路由中转 64 字/段**（实测 MMSE 需 65/69 → 被拒）。
- **单片尽量大**：run 的固定开销 **289 拍（纯阵列）～1200 拍（HAL 启停，Viterbi 实测）**；
  切太碎会把收益吃光（FFT 16 点核 768 run/FFT 就是这么亏的）。只在**超过容量**时切，
  切点取数据依赖的自然边界（行 / 层 / 块），并保证单片工作集**不跨页**
  （或显式用 `imm[10]=1` 指定页）。
- 切分后每片都必须能独立通过精度门（分片不能改变数值语义）。

**③ 可编译门**：cgracc 必须收敛并产出微码；不收敛时按 ② 的粒度**对半降规模重试**，
不允许因此放弃整条算子。

**④ 净收益门**：预计 run 固定开销 > 被下沉的计算量时不下沉，**除非**能与阵列/CPU
异步重叠（`overlap_saved > 0`）。"净亏"必须给出账本数字，不能凭感觉。
**负结果也是论文产出**：给出 cycles/开销账本即可，不因"不下沉"而删掉实验。

**⑤ 判定口径**：新增下沉必须同时交付三样——**精度证据**（mixed_check / golden 逐字或容差）、
**容量切分方案**（每片字数与 run 数）、**可跑的判定入口**（`run-*` 目标）。
"能编译 / 能链接"不算下沉。

**⑥ 优先级**：能沉尽沉 > 只沉热点；但每多沉一个算子，上面五关的产物都要齐。

> 全量通信算子目录（NR/LTE/WiFi × 参数全量取值 × 适用精度 × int32 可沉性）：
> **`GPCP_RTL/docs/operator-catalog.md`**。本节的规则约束该目录，不在此重复列表。

**⑦ 分类、命名与参数量（每个下沉对象必须声明）**

通信算子按**信号处理阶段**分类，前缀固定；规范名为 `<类别前缀>_<算法>_<粒度>`，
粒度取 `sym | blk | cb | layer | slot`。下沉内核函数名 = 规范名 + `_blk`，
host 包装 = 规范名 + `_blk_host`（与 `wl_ldpc_cgra_compact42` 的 `_compact` / `_compact_host` 同构）。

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

**参数量必须显式给出**（否则视为"未完成评估"，不得进入 ② 切分）：

- **输入缓冲**：名字 + 元素类型 + 字数；
- **输出缓冲**：同上（含原地 inout 的标注）；
- **常量/码表**：字数（能否压成位打包常量）；
- **标量参数**：个数（CGRA 内核不支持标量入参，必须折进缓冲或编译期常量化）；
- **单片合计字数** 与 **是否 ≤ spad 2048**，超了给出 ② 的切分粒度与片数。

判据：`单片合计 = 输入 + 输出 + 常量 + 状态`，必须 ≤ 2048 字（2 页）。

**⑧ 适用精度（每个下沉对象必须声明，且与①对齐）**

声明三要素：**数值格式** + **门限** + **是否需端到端复核**。格式用下列固定词汇，不得自造：

| 词汇 | 含义 | 门限 | 用在哪 |
|---|---|---|---|
| `int-exact` | 纯整数运算序列 | **逐位一致** | CRC、LDPC 层核、Viterbi、速率匹配、卷积编码 |
| `qN-exact` | QN 定点、同一整数运算序列 | **逐位一致** | Q 定点映射/查表类 |
| `qN-snr` | QN 定点 + 分级缩放 | **SNR ≥ 64 dB 且 EVM ≤ 0.063%** | FFT/IFFT 等变换类（逐点 2e-3 会误判） |
| `bfp16-snr` | 16bit 块浮点 + 逐级缩放 | 同上（SNR ≥ 64 dB） | 大动态范围变换 |
| `f32-2e-3` | float32 | 相对误差 ≤ 2e-3，**且必须过端到端 KPI** | MMSE/demap 等浮点算子 |

**必须写清的两件事**（这是踩过的坑）：

1. **格式要与实现核对，不能信函数名/注释**。本仓定点 PHY 头注释写"Q16"，但
   `FX_SHIFT = 24`、`fx_mul` 也按 24 位移 —— **实际是 Q24**；由此那条"n=256 时
   Q16 值 1.6e7 不溢出 int32"的论证在 Q24 下变成 **4.3e9，会溢出**。下沉前必须先统一
   Q 格式（或加分级缩放），否则数值不可信。
2. **整数算子也要说明"是否逐位可比"**：只有当运算序列（含移位/截断/饱和顺序）完全复刻时
   才能判 `int-exact`；任何改写（如把 `/` 换成乘倒数）都会破坏逐位性，必须降级为
   `qN-snr` 并给 SNR 证据。

## 5. 明确禁止 / 注意

- ❌ 用 Verilator 跑**全量** wlbench 做性能探索；论文主表的定点 RTL A/B 是明确例外，必须跑。
- ❌ 把"能编译/能链接"当"功能正确"——必须过 VP 功能对账。
- ❌ 把 VP 的周期、或标定扣减/单时间轴的"加速比"（如 2.73×）当作 RTL/对外结论；
  只能标 `model estimate`，并附 VP 精度审计的误差范围。
- ❌ 拿 `run-wlbench-cgra`（块核门）PASS 或其它探针"CRC24B 全对"当"RTL 已修好"的证据——
  块核都 ≤98 拍，吃不到 523 拍尾部窗口；**只有 `run-wl-crc-errata`（FIXED 守卫语义）全对
  才是修复成立的证据**（见 `GPCP_RTL/docs/errata-cgra-run-boundary.md`，2026-12-12 已 FIXED）。
- ✅ 改动了编译产物（微码/桩/分区 `selected_kernels.json`）后，**必须重跑 VP 对账**再下结论。

## 6. 工具快查

- probe：`wlbench_cgra/tools/probe_cgra.sh` → `wlbench_cgra/build/cgra-gen/probe.json`
- 选型：`vp/build/cgra-gen/selected_kernels.json`（C-SELECT@1；`wlbench_cgra/build/cgra-gen/`
  不存在时 `run_vp_cgra.sh` 回退到该路径）
- VP 混合运行+对账+利用率：`wlbench_cgra/tools/run_vp_cgra.sh [slots seed]`（或 `python3 vp/tools/verify_phy_cgra.py`）
- 混合构建：`wlbench_cgra/tools/cgra_build.sh`（含 `WB_DEFS=-DWL_CGRA_LEAF=1`）
- 对账：`vp/tools/mixed_check.py`；利用率：`vp/tools/report_cgra_util.py`
- SoC RTL：`GPCP_RTL/sim/soc`（`tb_soc`，Verilator）；契约：`wlbench/tools/gen_contract.py`
- **SoC 测试集**：`make -C GPCP_RTL/sim/soc run-soc-suite`（十几分钟；
  `SUITE_CASES="dot8 vadd8" SUITE_SKIP_GATES=1` 聚焦调试）
- **SoC tier 门**：`bash GPCP_RTL/tools/verify.sh smart`（87 门 + 输入指纹缓存，通常秒级；
  quick/full/slow 口径见脚本头注释）
- **块核 CGRA 通道**：`make -C GPCP_RTL/sim/soc run-wlbench-cgra`（≈3 s，194 字契约 WLKB@1，
  5 核 × 2 次；通道设计见 `GPCP_RTL/docs/soc-wlbench-cgra-channel.md`；最快档
  `run-wlbench-cgra-smoke` 只跑 CRC24A 三核）
- **LDPC 层核 CGRA 通道**：`make -C GPCP_RTL/sim/soc run-wl-ldpc-cgra`（68 字契约 WLLB@1，
  默认 layer 18，走 upload_2d/set_view/run_row_bank/reg_write 整套 HAL）；
  逐层扫描 `bash GPCP_RTL/tools/sweep_ldpc_layers.sh`（`LAYERS="18 19"` 可指定）。
  设计与两个真实 RTL 缺陷（2D-DMA 跨突发脱节、cycles 语义分歧）见
  `GPCP_RTL/docs/soc-ldpc-cgra-sink.md`
- **CRC 诊断/哨兵**：`make -C GPCP_RTL/sim/soc run-wl-crc-probe`（实测 ≈31 s，内核位精确性回归）/
  `run-wl-crc-errata`（实测 ≈33 s，run 边界哨兵，见 errata 文档）
- **VP 结果字对账（功能）**：`python3 vp/tools/check_rv_vs_soc.py <vp_result> <soc_dump> --allow-short`
  （只判 309 字逐字；cycles 不作性能结论）

## 7. 当前能力基线（随架构演进更新，非永久结论）

### 7.0 当前真相表（2026-12-14；只列已复现的数字）

> ⚠ **STALE（2026-12-24）**：本表是 2026-12-14 历史口径，**已被 `docs/TRUTH.md` 取代**；引用任何数字前请查 `docs/TRUTH.md` 的 `status` 与 `评估级别`。本表仅保留作历史对照，不作为当前结论。
>
> **当前口径（2026-12-25）**：严格同二进制 A/B（tiled CGRA vs CPU）**2.959×**（1,102,257 vs 3,261,592 拍）；
> NR smoke 1,102,257 拍；FFT 族 [2]+[9] 347,069 拍；LDPC 稳态 82,868 拍/iter；
> PPA 217,940 cells / 331,033 µm² / 552.74 MHz（nangate45 2 ns）。
> 开发路线见 `docs/development-plan-2027.md` v3.3；全部数字以 `docs/TRUTH.md` 为准。

| 项 | 数字 | 证据 | 口径 |
|---|---|---|---|
| SoC 测试集 | **6 gates + 14 cases PASS** | `run-soc-suite` 2026-12-12，116.7 s | 功能 |
| LDPC 层核 | **42/42 逐字** | `sweep_ldpc_layers_par.sh` 2026-12-13 | 功能 |
| wlbench smoke | **309/309，10,028,046 cycles** | RTL `run-wlbench-smoke` 2026-12-12 | 1 PRB×1 slot |
| 已选内核 | **47（42 LDPC + 5 CRC）** | `selected_kernels.json` | 编译期 |
| PPA | **无有效数据** | `ppa_dp` 2026-12-10 三通路 FAIL | 待重跑 |
| 端到端加速比 | **不作结论** | VP 2.73× 仅 `model estimate` | 待 RTL A/B |
| VP 周期精度 | **未审计** | 仅 309 字功能一致 | 待 §2.1 审计 |

> §7.x/§8 中的 **1.03×、1.95×、2.73×、FFT 69.9M/78.3%** 均为历史口径或模型值；
> 与本表冲突时**以本表为准**，引用时必须带 `model estimate` / `stale` 标注。

- **SoC 基本功能测试集**（三句①的落地）：`GPCP_RTL/sim/soc/suite/` 现有 **14 个 cgracc 混合 case +
  6 个系统基础门**（overhead/ring/dma/irq/parallel/cgracc-dot），
  `make -C GPCP_RTL/sim/soc run-soc-suite` 全绿（`RESULT: PASS (6 gates + 14 cases)`，2026-12-12
  实测 116.7 s）是基本功能达标的判据。**同核连续多次调用（`crc24b_rep`：519 行长核 + 3 次链式
  调用 + 哨兵写，专覆盖"IMEM 写污染"类）、每 case `array_runs` 断言、`tools/verify.sh` tier
  接线**均已落地——已由反向实验证明：revert IMEM 写译码修复时该 case 精确复现"第 1 次对、
  第 2/3 次错"并 FAIL。case 数以 `suite/runner.sh` 为准。
- **块核 CGRA 通道**（三句②的 SoC 侧覆盖）：`make -C GPCP_RTL/sim/soc run-wlbench-cgra`
  —— 194 字契约 WLKB@1，5 个 CRC 块核各连续调 2 次（首装 + 免重装复用 + 换核重装），
  逐字对 golden，**≈3 s**（2026-12-12 实测 PASS：K_N=10，`array_runs=10`；拍数随在途
  datatype 实验的 `start.S` 清零改动在 15~16k 间浮动，判据 ≤1M 不变）。
  设计与判定见 `GPCP_RTL/docs/soc-wlbench-cgra-channel.md`。
  注意：通道内核都 ≤98 拍，**覆盖不到 523 拍尾部 spill 窗口**——它 PASS ≠ 整链对
  （该类由 suite 的 `crc24b_rep` 覆盖）。
- **LDPC 层核 CGRA 通道**（2026-12-13 新增，`run-wl-ldpc-cgra` / `tools/sweep_ldpc_layers.sh`）：
  **修正了"SoC 侧只沉 5 核"这一旧结论的直接原因**——不是编译不出，而是 RTL 侧
  **缺一整套 2D/异步/视图 HAL**（`upload_2d`/`download_2d`/`set_view`/`*_async`/
  `run_row_page_bank_async`/`wait`/`dma_wait`/`reg_write`，共 14 个调用里缺 5 组）。
  补齐后 **LDPC compact 层核在 RTL 上真跑并逐字正确**（layer 18 实测 48/48 bit-exact）。
  过程中定位两个真实缺陷（均记录在 `GPCP_RTL/docs/soc-ldpc-cgra-sink.md`）：
  ① **`cycles` 语义分歧**：VP 是"循环体拍数"（81+9 回跳=90），RTL 的 `num_cycles`
     是"总拍数上限"，照抄只跑 1 遍循环体；
  ② **2D-DMA 跨突发地址脱节**：RAM 侧 `dma_baddr` 用线性 `dma_idx`、spad 侧用 2D
     `dma_cur`，跨突发（每行 80 字 > 单突发 64 字，必然跨）后两侧错位——现用
     "按 64 字分段线性搬运"绕开，根治需 RTL 让 `dma_baddr` 跟随 2D 走位。
  覆盖范围：**`tools/sweep_ldpc_layers.sh` 全 42 层实测 42/42 PASS（48/48 逐字一致）**，
  含工作集 1930 字、需要跨 spad 双页的 layer 0–3。
  关键根因（2026-12-13 定位并修复，见 `docs/soc-ldpc-cgra-sink.md §3.5`）：
  `cgra_top.sv` 取指时用 `buf_page` **无条件覆盖**指令 `imm[10]`（页位），而 compact42
  发射的是 11 位绝对地址 ⇒ page1 操作数被别名回 page0（`1066 → 42`），与 page0 数据
  撞同一物理 bank（spad 1R1W）⇒ 表现为"看似随机的读写口冲突 + 结果错"。
  恰好只有跨 1024 字的层触发，DEG≤4 的层一直"看着正常"。
  修法 = 按位 OR：`imm[10] | buf_page`（`imm[10]=1` 保留绝对页，`=0` 仍注入 buf_page，
  双缓冲语义不变）。CRC 通道逐位不变（128/128、296/296）。
- **VP 精度首测**（三句③）：smoke 工作点（1 PRB × 1 slot，seed 1）下 VP 与 SoC 结果字
  **309/309 逐字一致**（`vp/tools/check_rv_vs_soc.py --allow-short`，2026-12-12 实测）。
  周期对账暂缺：wlbench 变更后 CPU 周期标定指纹漂移（`calib_status=missing(fingerprint)`，
  VP 账本 cpu_cycles=0），在 `vp/` 下 `make calibrate` 重标定后才能比 cycles。
- **CRC24A / CRC24B**：端到端下沉 + 逐字一致（2026-12-12 起 CB 级 CRC24B 已恢复下沉）。
  > 2026-12-12 曾发现并修复一个 RTL 缺陷：`cgra_top.sv` 的 **IMEM 主机写译码把 spad 主机
  > 窗口（0xA000..0xBFFF）一起罩住**——CPU 写 spad 输入字会同时把对应 IMEM 行覆盖成
  > 输入数据的两份拷贝（`{2{wdata[31:0]}}`）；同核第 2 次起不重装 IMEM，污染固化，
  > `crc24b_step`（523 行，唯一取指到污染行的核）算错。修复 = 两处写译码收窄
  > （行为级 + 综合宏路径）。修后 `run-wlbench-smoke` **309/309**（cycles 10,028,046）、
  > `run-soc-suite` **6 gates + 14 cases** 全 PASS（新增 `crc24b_rep` 长核重复调用 case
  > 专守此类，含 `array_runs` 断言与哨兵写）、`run-wl-crc-errata` 哨兵已反转为 FIXED
  > 回归守卫（期望 8×`0x00840121`，再现 `0x460100` 即报复发）。机制、最小复现与
  > 证据链见 `GPCP_RTL/docs/errata-cgra-run-boundary.md`（FIXED）。
  > ⚠️ 已知红门：`run-new-kernels` 因 **stale gen 产物 vs 新 ISA**（committed 的
  > `gen/*_prog.h` 还是旧 32 位编码）FAIL，待 datatype 在途实验重新生成 54 个 gen
  > 文件后自愈，与本缺陷无关。
- **精度格式基线**：真字长 S1/S2 结论见 §8.8（i8 LLR 安全、i6 边缘、i4 不可用；FFT 用 bfp16；i16 MMSE/channel 严格尾部不达标，待端到端级联）。当前 B0 仍保持 CPU double，未下沉。
- **`wl_phy_map`**：单核数值正确；整链 VP 构建受多源性能限制，未端到端。
- **FFT 蝶形**：仅小 n 可调度；n≥4 超路由/中转槽预算。
- **`wl_phy_demap` / `ph_conv_channel` / `wl_ldpc`**：未达标/未做/编不出（动态下标、建表守卫、变长 alloca、i64+分支）。
- 已知修复：块核桩在 `WL_CGRA_LEAF=1` 下被 GCC IPA 破坏传参 → 叶核加 `__attribute__((noipa))`。
- 根因：CGRA 为静态空间阵列（无分支、spad 仅立即数地址、单 run≤512 拍、IMEM 8192、路由中转槽有限）——治本靠**架构**（spad 索引/间接寻址、8×8+、循环硬件），非单纯磨编译器。详见 `vp/docs/phy-cgra-status.md`。
### 7.x 下沉审计：wlbench_cgra smoke 主链（按 §4.2 规则，int32 通路）

**范围**：当前研究目标为 **int32 数据通路**的 CGRA，需要 fp32 的算子不在本轮范围。
smoke 主链（1 PRB / 1 UE / 1 slot / LDPC 1 iter）的块算子与判定如下：

| 算子 | 数据类型 | 适用精度（§4.2⑧） | 现状 | 按 §4.2 的判定 |
|---|---|---|---|---|
| LDPC compact42（42 层） | int32 | **`int-exact`** | **已下沉**；RTL 42/42 逐字；`run_vp_cgra.sh --smoke` 已置 `WL_LDPC_CGRA_COMPACT=1` | ①逐位✓ ②单片最大 1930 字 ≤ 2048✓ ③可编译✓ ④层核替代 CPU 译码，净收益✓ → **沉** |
| CRC24A / CRC24B（5 核） | int32 | **`int-exact`** | **已下沉**；128/128、296/296、309 字逐字 | 同上 → **沉** |
| `wl_fft4096_blk` / `wl_ifft4096_blk` | double | `bfp16-snr` 或 `f32-2e-3` | 未沉 | ①Q14 定点 4.7% 超 2e-3（且逐点 run 固定开销净亏）；16bit BFP 可过 SNR 门但需 64 点核，**cgracc 不收敛**。需 fp32 → **本轮不下沉** |
| `wl_mmse_run_blk` | double | `f32-2e-3` | 未沉 | ①Q14 → 215/309 KPI 错（译码放大），float32 才 0% 超差 → 需 fp32 → **本轮不下沉** |
| `wl_demap_run_blk` | double | `f32-2e-3` | 未沉 | 同上（LLR 浮点，Q 定点不可）→ **本轮不下沉** |
| `wl_map_run_blk` | double | `f32-2e-3` | 未沉 | 同上 → **本轮不下沉** |
| `ph_gold_next`（Gold 序列） | int32 | —（非运行算子） | 未沉 | **按⓪排除**：它是造激励的序列生成器，不是真实运行的被加速算子（此前误按④"净亏"解释，已纠正） |

#### 7.x.1 int32 上还有哪些通信算子可沉（勘察结果）

smoke RX 链之外，仓库里的 int32 通信算子集中在**定点 PHY**（`wlbench_cgra/core/wl_phy_fixed.c`，
`WL_PHY_FIXED=1`）。这些算子**全部是整数**（无 fp32 依赖），是 int32 通路的合法下沉对象：

按 §4.2⑦ 的规范命名与参数量口径重列（参数量 = 输入 + 输出 + 常量 + 状态，单位：32 位字）：

| 规范名 | 类别 | 原函数 | 适用精度（§4.2⑧） | 参数量（字） | 单片字数 / ≤2048 | 切分方案 | 状态 |
|---|---|---|---|---|---:|---|---|
| `dec_viterbi_blk` | 译码 | `fx_viterbi` | **`int-exact`**（LLR/路径度量全整数；须复刻同一加/比较序列） | in `llr` 2n；out `bits` n；out `dec` 2n；状态 128；表 4 → `5n+132` | n=256 → **1412 ✓** | n≤383（取 256）；8192 位 → 32 段 | 待做 |
| `rm_select_blk` | 速率匹配 | `fx_rate_match` | **`int-exact`**（纯位选择，无算术） | `bits` nin + `idx` nout + `bits` nout → `nin+2nout` | 520/512 → **1544 ✓** | 按输出段切；除法预生成 idx | 待做 |
| `enc_conv_blk` | 编码 | `fx_conv_encode` | **`int-exact`**（生成多项式按位异或） | `bits` n + `bits` 2(n+6) + 状态 6 → `3n+18` | n=512 → **1554 ✓** | 按段切 | 待做 |
| `map_qam_blk` | 调制 | `fx_map` | **`q24-exact`**（同一 Q24 星座表与乘加；若上游是 double 则按 `f32-2e-3`） | `bits` nb + `sym` 2nb/qm + 表小 → `nb+2nb/qm` | 1024,qm4 → **1536 ✓** | 按符号块切（qm=2 临界 2048） | 待做 |
| `demap_qam_blk` | 解调 | `fx_demap` | **`q24-snr`**：LLR 相对误差 ≤2e-3 + **端到端 KPI 复核**（LDPC 会放大）；现用 `double sigma2`，须先定点化 | `sym` 2·nsym + `llr` nsym·qm → 320 | 固定 **320 ✓** | 不需切 | 待做（精度风险最高） |
| `fft_q16_blk` | 变换 | `wl_phy_fft_fx_q16` | ⚠ **格式待统一**：名字/注释称 Q16，实现是 **Q24**；按 Q24 计 n=256 峰值 4.3e9 **溢出 int32**。定为 **`q16-snr`**（先改真 Q16 或加分级缩放，SNR ≥64dB / EVM ≤0.063%） | inout `x` 2n + `tw` n → `3n` | n=256 → **768 ✓** | 不需切 | **受阻**（先修格式） |


**优先级（并行度 × 调用频度 × 可切分性）**：
1. `dec_viterbi_blk`（PUSCH/PUCCH 卷积码译码；64 状态天然并行；表压成 4 字常量）；
2. `rm_select_blk`（位选择完全并行，先解决除法）；
3. `map_qam_blk` / `demap_qam_blk`（每符号独立；demap 需先把 `sigma2` 定点化）；
4. `fft_q16_blk` / `enc_conv_blk`（受 run 固定开销或位串行限制，收益需实测）。

**结论**

1. **smoke RX 链在 int32 上已 100% 下沉**：47/47（42 个 LDPC 层 + 5 个 CRC 核）。
2. 该链剩余算子分两类**按规则排除**：`wl_fft4096_blk`/`wl_ifft4096_blk`/`wl_mmse_run_blk`/
   `wl_demap_run_blk`/`wl_map_run_blk` 需 fp32（按①，本轮 int32 通路不覆盖）；
   `ph_gold_next` 是造激励的序列生成器（按⓪，非运行算子）。
3. **下一批下沉对象**是 §7.x.1 表里 6 个 int32 算子（`dec_viterbi_blk` 优先）。
   它们全部卡在**内核形态**而非精度，统一按「compact 单缓冲 ABI + §4.2⑦ 参数量/切分」推进；
   参数量已给出，单片均 ≤2048 字。

## 8. 最新进展（CGRA 并行化成果，T1–T24）

> §7 的能力基线部分已被本节更新：**LDPC 已端到端下沉并并行**、**FFT 已全段下沉并并行**；demap/chan_conv 等仍不可沉。

### 8.1 通用 async 并行框架（算子无关，opt-in，默认零影响）
三类并行已落地：
- **DMA↔阵列**：`hostgen` 通用 async 发射器（对所有下沉内核默认生成 `*_async_upload/_run/_wait/_fetch`；`upload/download_async` + 非阻塞 `run_row_page_bank_async` + `array_wait/dma_wait`）。
- **跨单元双缓冲**：spad 校回真实 **4096（双视图组）** 后，跨 group/单元双 page ping-pong（此前误配 2048 致 `view×2048` 越界）。
- **CPU↔CGRA**：`Vp::advance_cpu_overlap`——阵列在飞时，组间 CPU/axilite 拍只推超出阵列窗口的余量、窗口内计入 `overlap_saved`；阵列空闲时逐值退化为原 `advance`。是 T13 `apply_cross_slot_overlap` 的算子无关推广。

开关（全默认不改变基线）：`CGRACC_EMIT_ASYNC`、`FFT_SINK`(0/1/2)、`WL_LDPC_CGRA_COMPACT`、`WL_LDPC_PIPE`、`WL_PHY_CGRA_PIPE`。

### 8.2 FFT 全段下沉并行演进（S4，`FFT_SINK=2`）
> ⚠ 本表是 **calib miss 口径**（CPU 未记账，overlap 可大于 cycles），不得与 2.73×/RTL 表同表比较；
> 含 CPU 的口径是 §5.3 的 −0.03%（净亏）。以 §7.0 为准。

| 阶段 | cycles | overlap | 时间利用率 | 数值 |
|---|---:|---:|---:|---|
| T21 同步全段 16 点核 | 189.9M | 0 | 28.8% | 309/309, SNR 68.6dB |
| T22 DMA 同页异步 | 147.3M | 25.3M | 37.1% | 309/309 |
| T23 通用async+spad4096双视图+跨组双缓冲 | 84.3M | 36.0M | 64.9% | 309/309 |
| **T24 +CPU↔CGRA** | **69.9M** | **84.0M** | **78.3%** | 309/309, SNR 68.6dB |
已到模型地板（array 54.72M + run_fixed ≈14.97M ≈69.69M）。

### 8.3 LDPC 并行化（T1–T13）
- 修 `VP_REGS=8` 越界 → compact 恢复 array≈135.3M、**309/309 IDENTICAL**；
- CGRA 段 −17.6%（403.25M→332.52M）；DMA↔阵列 overlap 37.27M；CPU↔CGRA（记账）S4 783M→544M（旧口径）。

### 8.4 关键结论/口径（随数据一起读）
- **定点 FFT 可行**：16 位 BFP+分级缩放 4096 点 SNR 64–68.6dB；原“对 double 逐值 2e-3”门禁会误判，**应改 SNR**。
- **cgracc 只能编 ≤16 点核**（32/64 点不收敛/中转超限）→ 768 run/FFT 固定开销是 FFT 净亏根因，**非算法问题、是编译器/架构**。
- **端到端“相对纯 CPU”绝对加速比尚不能宣称**：VP 单时间轴 + calib；FFT calib miss（cpu=0，只记组间 axilite≈33.68M 重叠，不串行加回 674M host C）。`overlap>cycles` 是“累计隐藏设备工作时间>墙钟”的会计口径（三引擎并行）。
- RTL 落地需：异步 DMA 引擎 + 阵列可非阻塞启动 + 双视图 spad + 多核 CPU。

### 8.5 运行（在 `vp/` 下、WSL）
```
CONFIG_MK=/mnt/d/Data/GPCP/tmp/imem32768.mk FFT_SINK=2 bash wlbench_cgra/tools/run_vp_cgra.sh 4 1
```

### 8.6 详细文档与提交
- 文档：`.codeartsdoer/plans/ldpc-parallel/`（`FINAL-REPORT.md` 总报告、`RESULTS.md`、`FEASIBILITY-modulo.md`、`T18-fft-4step.md`、`FFT-parallel-analysis.md`、`task.md` T1–T24）。
- 提交：主仓 `…→23c2f21`、vp 子模块 `…→99008c4`（全部 opt-in、默认零影响）。

### 8.7 SoC 测试集、块核通道与 VP 精度基线（2026-12-12，对齐开发路线三句）

- **SoC 正确性判据上收**：新增 `GPCP_RTL/sim/soc/suite/`（**14 个** cgracc 混合 case + 6 个系统基础门，
  `make -C GPCP_RTL/sim/soc run-soc-suite`，实测 `PASS (6 gates + 14 cases)`，116.7 s）；整链
  `run-wlbench*` 改定位为覆盖/回归（§2 三句①）。新增 `crc24b_rep` case 专覆盖"IMEM 写污染"类
  （长核 + 同核 3 次链式调用 + 哨兵写），每 case 带 `array_runs` 断言，已接线 `verify.sh`。
- **新增块核 CGRA 通道** `run-wlbench-cgra`（WLKB@1，194 字，5 核 × 2 次，≈3 s，实测 PASS）
  与 **IMEM 写污染 errata + 哨兵**（`run-wl-crc-probe` / `run-wl-crc-errata`；缺陷为
  `cgra_top.sv` IMEM 主机写译码罩住 spad 主机窗口，`crc24b_step` 第 2 次调用起恒错，
  **已修复**：两处写译码收窄，crc24b 已重新下沉，smoke 309/309）——见
  `GPCP_RTL/docs/errata-cgra-run-boundary.md`（FIXED）。
- **VP 精度首测**：VP↔SoC smoke 结果字 309/309 逐字一致（`check_rv_vs_soc.py`）；周期对账
  待标定表重生成（§7"VP 精度首测"条）。
- **真字长精度矩阵**：见 §8.8（`type_exp` S1/S2，host C，5313 cells）；`215/309` 属 VP tile=4 MMSE 集成实验，不等于纯算子量化。
- **已知红门**：`run-new-kernels` FAIL（574/732 汇值全 0）＝ committed `gen/*_prog.h` 旧 32 位
  编码 vs 新 ISA 的 stale 产物，待 datatype 在途实验重生成 54 个 gen 文件后自愈。
### 8.8 真字长精度实验：可下沉算子的格式门限（S1/S2，2026-12-13，host C）

> 回答“算法本身在不同字长/参数下是否可行”，不上 SoC。全部为 host C 参考模型 + double 对照；
> 判定分两层：数值筛选（EVM/SNR、over2e3≤0.1%、bit_agree）与链路门限（ΔSNR@BLER=10%）。
> 2026-12-10 的 13 类 `qN` 矩阵是“宽容器小数位扫描”（q8=int32 Q8、q20=int64 Q20），
> 只作历史 Stage-1 参考：`wlbench_cgra/testbench/type_exp/results/type_matrix.md`。

**S1 元素/判决算子全网格（2107 cells，447 pass / 1660 fail，8 并行 28.6 s）**

| 算子 | cells | 通过 | 关键结论 |
|---|---:|---:|---|
| MMSE 1×1/2×2/4×4 | 490 | f32 96/98；i16q14 0/196；i16q15 0/196 | 严格 0.1% 尾部下 **16-bit 不够**；f32 可用。4×4 高相关最差 |
| channel LS/LMMSE | 252 | f32 84/84；i16q14/q15 各 0/84 | 同上；16-bit LSB 对近零分母过粗 |
| demap QPSK/16/64/256QAM | 1176 | i16q14 113/294；i8 34/294；i6 26/294；i4 18/294 | 误差 i4>i6>i8；严格通过率受 scale/clip 网格限制，高 QAM 需更细定标 |
| FFT 64–4096 | 189 | f32 42/42；bfp16 21/21；f16 12/42；i16q14 1/42；bf16 0/42 | **bfp16 是 16-bit FFT 的可用路线**；纯 i16q14 需输入 backoff/块定标；bf16 不满足 60 dB |

**S2 真实 5G NR LDPC + 量化 LLR（3206 cells，2513 pass / 693 fail，16 并行 7580.5 s）**

- 网格：BG1/BG2 × Zc {2,20,64,128,384} × rate {1/3,1/2,2/3,3/4,0.92} × LLR {i4,i6,i8,i16q14} × alpha {0.75,0.8125} × {AWGN, TDL-C}；precision 3000 + BLER 曲线 96 + 校准 100 + iter 10。Monte Carlo 每点 ≥1e6 bits / ≥100 块错误。
- **ΔSNR@BLER=10%（相对 double，dB）**：i16q14 中位 **0.031**（p90 0.031，max 0.719）；i8 中位 **0.094**（p90 0.219）；i6 中位 **0.375**（p90 0.719）；i4 中位 **0.906**（p90 1.344）。L3/L4 自检 PASS（单调且 i8/i16≈double）。
- 精度点通过数：i16q14 587/629、i8 507/629、i6 392/624、i4 327/624；double/f32 全通过。

**结论（可用于选型）**

1. **LLR 推荐 8-bit**：i8 的链路损失中位 0.094 dB（<0.1 dB）；**6-bit 是边缘**（0.375 dB，部分配置 >0.5 dB）；4-bit 不可用（~0.9 dB）。若系统能接受 0.3–0.5 dB 损失，6-bit 可作面积折中。
2. **LDPC 内部用 i16 Q14/Q15（32-bit 累加）可行**：i16 的 ΔSNR 中位 0.031 dB；需要关注饱和计数，但链路门限通过。
3. **MMSE/channel 的 16-bit 数据通路过不了“严格算子尾部”**（0.1% 样本超 2e-3）；f32 是安全选择。是否可用 i16 必须由 **MMSE→demap→LDPC 端到端级联**判定，本轮尚未做。
4. **FFT 选 bfp16**：64–4096 全过 60 dB；纯 i16 Q14 只在特定 backoff 下可用；bf16 不达标。
5. **旧的 q20/int64“门限”不是硬件结论**：qN 是容器小数位；真字长实验表明 i8 LLR + i16 内部/bfp16 已覆盖主要路线。

**边界与缺口**：host C 简化模型；LDPC 为 BG1/BG2 + 速率匹配（无 HARQ），TDL-C 为块衰落简化；未做 MMSE/demap 量化输出级联进 42 层 LDPC 的端到端表；未上 RTL。原始 per-cell JSON（约 40 MB）未入库，可用下列命令重生成。

```bash
cd wlbench_cgra/testbench/type_exp
JOBS=8 sh run_exp2.sh full        # S1，约 30 s
JOBS=16 sh run_exp2.sh ldpc-full  # S2，约 2.1 h
```

证据：`results2/full/summary.md`、`results2/ldpc-full/summary.md`（及同名 `.json`、`grid_*.json`、`repeat_check.json`）。

## 9. 仓库结构变更（2026-12-07：单仓化 + 子目录改名 GPCP→GPCP_RTL）

- 原结构：`root + 4 个 gitlink 子仓（GPCP / cgracc / vp / wlbench；无 .gitmodules 的“伪子模块”）`。
- 已合并为**单一 git 仓库**：删除各嵌套 `.git` 与 `.gitmodules`（**子仓历史不再保留**；操作前已整根备份，见下）。
- **子目录 `GPCP`（旧名）改名 `GPCP_RTL/`**（含 rtl/compiler/sim/sw/syn 等）。
- **全仓路径引用 `GPCP/`→`GPCP_RTL/`**：只改“指向子目录的引用”（`.../GPCP/GPCP`、`$ROOT/GPCP`、`<ROOT>/GPCP`、`../GPCP`，以及裸相对 `GPCP/xxx`），共 **59** 个文件（首轮 19 + 本轮裸路径 40）；**root 路径 `<repo>/...`、项目名“GPCP”、以及 `cgracc/vp/wlbench` 等其它目录均未改**；幂等复跑 = 0 残留。
- **提交**：`510a653`（init 单仓，1230 文件）、`b4431cc`（路径修正 19 文件）。
- **验收**：`git ls-files` = 1231；`git status` 干净（untracked=0）；`.gitignore` 忽略 139 项 build 产物。顶层：`GPCP_RTL/`、`cgracc/`、`vp/`、`wlbench/`、`wlbench_cgra/`、`docs/`、`tools/`、`tmp/`。
- 备份：整根备份目录 `<repo>_backup_20261207`（可回滚）。
- 提示：C 编译器 target 路径已同步改为 `.../GPCP_RTL/compiler/targets`（如 `cgracc compile-c --target-path`）；Windows 下 `core.autocrlf=true`，`git add` 会有 `LF will be replaced by CRLF` 提示（无害）。