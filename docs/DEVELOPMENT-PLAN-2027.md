# GPCP 开发计划 v3.9（2026-12-25 通用性优先修订）

> **v3.1 修订核心**：在 v3 的**算子覆盖账本（Coverage Ledger）**之上，新增 **双工作点 W1/W2 + 双榜（墙钟占比 / CPU 基线占比）** 优先级。P0.1 实测把覆盖率从假设的约 6% 修正到 **70.3%**，因此 v3.1 的主线不再是"补覆盖率"，而是：**先钉死 strict same-binary A/B，再打两个真实瓶颈——W2 的 LDPC 稳态效率、W1/W2 的 FFT 族**；位域批降为服务性小批。

---

## 0. 版本演进与判断确认

### 0.1 v1 → v2 → v3 → v3.1

| 版本 | 主要问题 | 本版修正 |
|---|---|---|
| v1 | 把整链 A/B 放在第一阶段；没考虑 benchmark/编译器/芯片三轨同步开发 | — |
| v2 | 增加了评估阶梯 E0–E4 与三轨成熟度 H/C/B，但阶段仍是粗线条，没说每阶段具体干什么 | — |
| **v3** | **阶段目标悬空、算子级工作没有展开** | **引入算子覆盖账本；每阶段列出具体算子清单、九步验收流程、覆盖门槛、整链评估门** |
| **v3.1** | **P0.1 实测推翻 v3 的覆盖率假设（约 6% → 70.3%）；"FFT 是覆盖率决胜点""LDPC 已下沉不再投入"两条判断都需要修正** | **新增双工作点 W1/W2 与双榜（墙钟占比/CPU 基线占比）优先级；P1 改为基线定稿 + LDPC 稳态效率，P2 改为 FFT 族，位域批降为 P3 服务性小批** |
| **v3.4** | **P2.2a/b 纯软件 FFT 下沉实测负收益（+83.7k/+44.4k）；用户允许修改 RTL；FFT 必须走结构级路径** | **新增 P2-RTL 专项：FFT 描述符/定序器 + AGU 多槽 + BFP/SCALE 微操作（R1）、FFT64 单 tile 模式（R2）；详见 `docs/history/P2-RTL-PLAN.md`** |
| **v3.5** | **外部 CGRA-FFT 调研推翻"单 tile 放 64 点 FFT"假设，并确认"IMEM 512 行"风险成立；专用 FFT 的 BFP 是必做项** | **R2 改为 FFT64 全流水（8 tile/符号）；BFP/SCALE 升为 R1 必做；目标 R1 ≤250k、R2 ≤160k；详见 `docs/history/CGRA-FFT-SURVEY.md` + `docs/history/P2-RTL-PLAN.md` v2** |
| **v3.6** | **用户确认纯 CGRA 路线；RTL 复核发现现行 AGU 只缺 SPAD→SPAD 方向，跨 tile 必过 RAM 是实现限制** | **R1d 新增 `addr_mode=2` SPAD shuffle：8×8 复转置 66 拍（vs 经 RAM ~456）；R2 串行 165.1k、双符号乒乓 158.4k；R2-alt 降为备选；详见 `docs/history/reports/P2.R1d-AGU-SHUFFLE.md` / `P2.R1d-1-RTL.md`** |
| **v3.7** | **R2 分解模型修正：64 点 FFT 只需 stage1→mid 一次转置；R2.0 软件全流水 bit-exact PASS** | **数据面 995 拍/2 符号；R2 串行预算 159.7k、双符号 156.4k；R2.1 用 0x0540 阶段表+shuffle uop 硬件串链；详见 `docs/history/P2-R2-PLAN.md` / `docs/history/reports/P2.R2.0-PIPELINE.md`** |
| **v3.8** | **R2.2 实测：BFP 硬件 + 主机胶水压缩落地，`[2]+[9]` 151,126 拍 ≤160k 达成；W64 32768 sx16 符号翻转修复** | **R2 出口达标（−56.96% vs P1.0a）；整链 906,518、samebin 3.502×、PPA 346,133µm²（+4.56%）/531.84MHz；剩余主机 conv/f0/f4 各 ~35k，host/DMA 重叠收益 <5% 留 P3；详见 `docs/history/reports/P2.R2.2-PIPELINE.md`** |
| **v3.9** | **用户决策：不做算子专用 RTL 深化，先补 CGRA 通用性；P2.R2.2 的 G_BFP 封存为专用参考（默认关闭）** | **插入 P2.G 通用性专项（G0 审计→G1 ISA v2→G2 RTL/编译器→G3 通用核迁移→G4 验收）；P2.R3/R4 暂停；专用化以后再讨论；详见 `docs/history/P2-GENERALITY-PLAN.md`** |
| **v3.10** | **P2.G1b 通用 ISA v2 落地：op 4→5 bit（bit46）+ ABS/变量移位/CLZ/POPCNT/BSWAP/OR** | **E0 `run-isa-v2` 208/208；held-out 35/48 = 72.9%（G1a 60.4%）；tiled-ops/smoke/LDPC/WiFi/phy-ops/fft-chain/E0 7/7 全 PASS；PPA 240,043 cells / 361,966µm²（vs R2.2 +4.57%）/ 543.61MHz；详见 `docs/history/P2.G1b-ISA-V2.md`** |

### 0.2 对用户判断的确认

你说的完全正确，而且这是芯片/加速器开发的通用规律：

> **先让 SoC 能加速单个算子 → 算子覆盖或运算量足够大 → 才跑整链评估性能。**

v3 把它形式化为两条规则：

1. **功能整链可以早跑，性能整链必须过覆盖门**：
   - 功能整链（跑通、逐字对拍）从 P1 起就可以跑，用于发现集成问题；
   - 但**任何端到端性能结论（E3）必须等 CGRA 覆盖的 cycle 占比 ≥60%，且通过严格 same-binary A/B**；覆盖不足时 Amdahl 上限很低（v3 曾按 6% 估算约 1.06×；P0.1 实测覆盖率已是 70.3%，但绝对性能瓶颈换到了 FFT 族——见 §0.3）。
2. **每个算子必须先过 E0/E1，才允许进入整链**：
   - E0：定向向量逐位/容差通过；
   - E1：cycles/word、array_util、run 开销可测；
   - 两者都过，才允许把该算子接到子系统/整链。

### 0.3 P0.1 实测后的修正（v3.1）

P0.1 的 V1c 基线（`docs/history/COVERAGE-LEDGER.md`）推翻了 v3 的三条隐含假设，本版据此修正：

| 项 | v3 假设 | P0.1 实测（V1c） | v3.1 结论 |
|---|---|---|---|
| 当前覆盖率 | 约 6%（只沉 LDPC decode） | **70.3%**（LDPC 单算子；Amdahl 上限 3.37×） | 覆盖门已候选满足；"先补覆盖率"不再是主矛盾 |
| FFT/IFFT 地位 | 占 net baseband 55%，是**覆盖率**决胜点 | W1 墙钟 **54.8%**，但 CPU 基线只占 **11.4%** | **仍是绝对性能第一杠杆，不能降级**；它不再是"覆盖率决胜点"，而是"绝对时延决胜点" |
| 位域链地位 | P1 第一优先 | CPU 基线 **3.2%**、W1 墙钟 15.6% | 对 NR 端到端加速比边际小；降为服务 WiFi / 编译器 C1 / 完整性的小批 |
| LDPC 地位 | 已下沉，不再投入 | W1 占 8.1%，但 **8 迭代稳态占 W2 的 52.4%** | **LDPC 稳态效率是 W2 第一杠杆**，必须单列专项 |

**双工作点纪律（新增，强制）**：

- **W1 = NR 1 PRB / LDPC 1 iter**：**641,195 拍**（net baseband，tiled 当前），用于功能门、逐段剖析和冒烟；
- **W2 = NR 1 PRB / LDPC 8 iter**：641,195 − 51,621 + 649,804 = **约 1,239,378 拍**，用于真实译码负载下的性能结论；
- 所有优化项必须同时报 **ΔW1 / ΔW2**；任何只报 W1 的收益不得写进论文主表。

> **一句话**：v3 的"覆盖率"回答的是"相对 CPU 还有多少加速空间"，v3.1 新增的"墙钟占比"回答的是"这颗处理器自己还慢在哪"。两个问题都要回答，不能再用一个覆盖率数字代替全部判断。

---

## 1. 项目定义

### 1.1 三层目标

| 层级 | 时间 | 目标 | 验收物 |
|---|---|---|---|
| 长期产品愿景 | 3–5 年 | 一套硬件靠软件重配支持 LTE/NR/WiFi 的基站基带 SoC | 芯片/产品（非当前阶段） |
| 中期研究目标 | 12–18 个月 | 体系结构论文：tiled CGRA 在多制式 PHY 上的性能-能效-可编程性 | 1 篇论文 + 复现包 |
| 近期作品集目标 | 3–6 个月 | 可展示的完整项目：架构、数据、代码、文档 | GitHub 仓库 + 技术报告 + 面试材料 |

### 1.2 范围边界（做 / 不做）

| 做 | 不做 |
|---|---|
| CVA6 + tiled CGRA 的 SoC 集成（AXI/NoC/DMA/SRAM/外设） | RF/模拟前端、天线、功放、ADC/DAC |
| PHY 全链软件：同步、FFT/IFFT、信道估计、均衡、解调、信道编码、速率匹配、加扰、映射 | 完整 MAC/调度硬件、RLC/PDCP 硬件 |
| 多制式：NR（BG1/BG2）、LTE（Turbo/Viterbi）、WiFi（11be LDPC） | 完整 eCPRI/以太网前传硬件（只留 AXI-Stream 端口） |
| 标准向量与独立开源实现交叉验证 | 64 项算子全覆盖（用分级覆盖矩阵说话） |
| 45nm 综合/STA + 活动因子功耗估算 | 商用 pJ/bit 宣称、流片级 signoff |

### 1.3 论文主 claim（只在 P3 之后允许写）

> 在 45nm、约 331k µm²、552.74 MHz 的 16-tile tiled CGRA 上，作为 CVA6 的紧耦合加速器，能在 NR/LTE/WiFi 三类基带 PHY 工作负载上取得 **≥2.5× 的端到端加速（V1c 候选 3.2×，待 strict same-binary A/B 定稿）**与 **可量化的 pJ/bit 能效**，同时保持 **≥70% 的 held-out 算子可编译率**——证明"通用"不必以数量级效率为代价。

- 若 P2（FFT 族）无法达标，退守 **"LDPC 加速带来的 3× 级端到端加速 + LDPC/整链能效"** 的 claim，并把 FFT 的绝对性能瓶颈写成负结果；不再使用旧的 bit-domain 分层 claim（覆盖率已被 LDPC 拉到 70.3%，旧叙事不成立）。
- **绝不允许用 VP 或模型数字补位。**

---

## 2. 核心机制：算子覆盖账本 + 整链性能评估门

### 2.1 算子覆盖账本（Coverage Ledger）

**定义**：对每个目标 workload，逐个列出其所有阶段/算子，记录：

| 字段 | 含义 |
|---|---|
| `stage` | 工作负载中的阶段编号（如 NR smoke 的 [0]…[9]） |
| `operator` | 具体算子（如 LDPC decode、FFT、QAM map） |
| `cpu_cycles` | 该算子/阶段在 CVA6-only 基线中的 cycles（来自 profile） |
| `share` | 该 stage 占 net baseband 总 cycles 的比例 |
| `accel_status` | 未加速 / 块核已有 / 已接链 / 已优化 |
| `precision` | `int-exact` / `qN-exact` / `qN-snr` / `bfp16-snr` / `f32-2e-3` |
| `plan_phase` | 计划在哪个阶段做（P1/P2/P3） |
| `target_cycles` | 目标加速后 cycles |
| `evidence` | 对应的 E0/E1/E2 门禁与日志 |

**三个派生指标**：
- `coverage_share = Σ(cpu_cycles of accelerated operators) / Σ(cpu_cycles of net baseband)`；
- `Amdahl_upper = 1 / (1 − coverage_share)`；
- `expected_speedup = 1 / ((1 − coverage_share) + Σ(share_i / speedup_i))`。

**维护方式**：`coverage_ledger.yaml`（机器可读）+ `COVERAGE-LEDGER.md`（人读）；每次算子状态变化必须更新，否则阶段门不通过。

### 2.2 整链性能评估门（E3 Gate）

| 门 | 条件 | 允许做什么 | 不允许做什么 |
|---|---|---|---|
| **E3 预览** | `coverage_share ≥ 30%` 且所有已加速算子 E0/E1 通过 | 跑整链，观察趋势，只作内部参考 | 写进论文/对外结论 |
| **E3 正式** | `coverage_share ≥ 60%` 且 `Amdahl_upper ≥ 2.5×` 且 **strict same-binary A/B 可用**；必须同时报 **W1/W2** | 出端到端加速比、cycles/bit、初步 pJ/bit | 多制式覆盖结论 |
| **E4 正式** | 每格 `coverage_share ≥ 60%`（按该 workload 计）或有明确说明 | 出覆盖矩阵、性能包络 | 无（注明抽样率） |

> **P0.1 实测（2026-12-24）**：NR 1 PRB 的 `coverage_share ≈ 70.3%`（V1c，LDPC decode 单算子），`Amdahl_upper ≈ 3.37×`，E3 覆盖门已候选满足。但 **覆盖门只保证"还有多少加速空间"，不保证"绝对性能好"**——当前 W1 墙钟仍有 54.8% 在 FFT/IFFT、10.9% 在 EQ/demap。因此 v3.1 加两条：E3 正式必须用**严格 same-binary A/B**；整链性能必须同时报 **W1（1 iter）/ W2（8 iter）** 两个工作点。

### 2.3 当前 NR 1 PRB 双榜（V1c 实测，P0.1 定稿）

> 数据源：`docs/history/COVERAGE-LEDGER.md` / `coverage_ledger.json`（V1c tiled CGRA-off，3,548,350 拍，net baseband 3,083,830；功能对拍 296/296 + header 24/24）。W1 = 当前 tiled 1 iter；W2 = 将 [6a] 替换为 8 迭代 649,804 拍后的稳态估算。**W2 为合成值，P1.0 strict A/B 后转实测。**

| stage | 算子 | W1 cycles | W1 占比 | CPU 基线 | CPU 占比 | W2 占比 | 现状 | v3.1 计划 |
|---|---:|---:|---:|---:|---:|---|---|---|
| [0] | TX 编码链（LDPC encode/CRC/RM/加扰） | 41,180 | 6.4% | 36,062 | 1.2% | 3.3% | CPU | P3 小批 |
| [1] | 信道构建 + h_fft | 60,982 | 9.5% | 317,857 | 10.3% | 4.9% | CPU | **P2 FFT 族** |
| [2] | TX IFFT + CP + 信道卷积 | 214,637 | 33.5% | 220,411 | 7.1% | 17.3% | CPU（胶水为主） | **P2 FFT 族** |
| [4] | DMRS LS/CE/平滑/噪声估计 | 3,522 | 0.5% | 3,597 | 0.1% | 0.3% | CPU | P3 |
| [5] | 均衡 + 解调（LLR） | 69,696 | 10.9% | 140,308 | 4.5% | 5.6% | CPU | **P3 EQ/demap** |
| [6a] | LDPC 译码（BG2 Zc=80，42 层） | 51,621 | 8.1% | 2,168,148 | **70.3%** | **52.4%（8 iter）** | 已下沉 | **P1 稳态效率** |
| [6b] | LLR 合并 + 逐 CB CRC24B | 38,525 | 6.0% | 38,525 | 1.2% | 3.1% | CPU | P3 小批 |
| [7] | TB CRC24A + 统计 | 3,905 | 0.6% | 4,157 | 0.1% | 0.3% | CPU | — |
| [8] | QAM 映射/资源置换 | 20,538 | 3.2% | 23,247 | 0.8% | 1.7% | CPU（块核已有） | P3 小批 |
| [9] | RX FFT | 136,526 | 21.3% | 131,462 | 4.3% | 11.0% | CPU（胶水为主） | **P2 FFT 族** |
| [10] | CRC 校验 + 统计 | 63 | 0.0% | 56 | 0.0% | 0.0% | CPU | — |

> 注：[1] 是粗粒度 stage（信道构建 + h_fft），P2.0 必须先拆子算子再判断可加速部分；上表 92% 是按整段计入的上限，实际值以拆分后的账本为准。

**双榜（按簇合并）**：

| 簇 | W1 墙钟占比 | W2 墙钟占比 | CPU 基线占比（加速空间） | 判定 |
|---|---:|---:|---:|---|
| **FFT 族 [1]+[2]+[9]** | **64.3%** | **33.3%** | **21.7%** | **A 级：绝对性能第一簇，且是最大未覆盖块** |
| **LDPC [6a]** | 8.1% | **52.4%** | 70.3%（已覆盖） | **A 级：W2 第一大头，做"自身效率"而非"新增覆盖"** |
| **EQ/demap [5]** | 10.9% | 5.6% | 4.5% | B 级：第三簇，量大且是 FFT 后的次瓶颈 |
| **位域 [0]+[6b]+[8]** | 15.6% | 8.1% | 3.2% | C 级：NR 加速比边际小；服务 WiFi/C1/完整性 |
| [4]+[7]+[10] | 1.1% | 0.6% | 0.2% | D 级：不做 |

**覆盖推演（v3.1）**：
- 现状：LDPC 单算子 → **coverage 70.3%**，Amdahl 3.37×；
- P1 完成：LDPC 效率提升，**coverage 不变**（70.3%），但 W2 整链下降 ≥14%；
- P2 完成：+FFT 族 [1]+[2]+[9] → **coverage ≈92.0%**，Amdahl ≈12.5×；
- P3 完成：+[5] + 位域小批 → **coverage ≈99.7%**。

> **结论**：v3 的"P1 位域 → P2 FFT → P3 CE/EQ"顺序作废。v3.1 的顺序是 **P1 基线定稿 + LDPC 稳态效率 → P2 FFT 族 → P3 EQ/demap + 位域小批 + E3**。原因不是覆盖率，而是**两个工作点的墙钟大头**：W1 在 FFT，W2 在 LDPC。

### 2.4 单个算子的标准加速流程（九步，所有算子统一）

> 每个算子都必须按这九步走；任何一步没有证据，不得进入下一步。

| 步 | 内容 | 产物 |
|---|---|---|
| 1 | **归属与双占比**：属于哪个 stage、CPU cycles、CPU 基线占比、当前墙钟占比（W1/W2）；`CPU<2%` 且 `W1/W2<2%` 的算子除非系统关键否则不做 | 账本条目 |
| 2 | **精度格式**：`int-exact` / `qN-exact` / `qN-snr` / `bfp16-snr` / `f32-2e-3`；先定容差 | 精度声明 |
| 3 | **E0 定向向量**：固定输入、独立 golden、逐位/容差通过 | E0 runner + 日志 |
| 4 | **内核设计**：输入/输出/常量/标量、每 tile 字数、内存布局、lane 表 | 内核规格 |
| 5 | **编译器路径**：手写 / 生成器 / C 编译；记录 C 轨等级 | 编译器记录 |
| 6 | **E0 通过**：全部向量通过；int 逐位、float 容差 | E0 报告 |
| 7 | **E1 微基准**：cycles/word、array_util、run 开销、与 CPU 对比 | E1 表 |
| 8 | **接入 E2 子系统**：加入位域链/子系统 benchmark，全 golden 通过 | E2 门禁 |
| 9 | **更新账本**：coverage、实际 speedup、遗留问题 | 账本更新 |

---

## 3. 现状基线

### 3.1 架构基线

| 项 | `gpcp_4x4_tiled`（主线） | `gpcp_4x4`（冻结对照） |
|---|---|---|
| 阵列 | 16 tile × 128 字 SPAD，单 PE/tile | 16 PE 共享 SPAD（双视图 4096 字 / 单页 2048） |
| 控制 | AGU lane 表 + 0x0540 微任务队列（32 槽 × 16-bit uop） | compact ABI + 多段 run |
| 指令 | 64-bit 微码，IMEM 广播 | 40-bit ISA，IMEM 多 bank |
| PPA | **217,940 cells / 331,033 µm² / 552.74 MHz（WNS +0.1908 ns）** | 历史约 313k µm²（2026-12-03 口径），500MHz 未收敛 |
| 状态 | **主线** | 冻结 |

### 3.2 性能基线（带工作点）

| 工作负载 | 工作点 | 数字 | 证据 |
|---|---|---|---|
| NR LDPC BG2 Zc=80 42 层 | 1 迭代、跳过末次 msg scatter | **51,621 拍 / 93.39 µs @552.74 MHz** | `run-wlbench-ldpc-perf` |
| 同上 | 8 迭代稳态 | **649,804 拍 ≈ 1.18 ms**；稳态边际 **82,968 拍/迭代** | `run-wlbench-ldpc-iter` |
| WiFi LDPC N648 | 8 迭代 | **339,667 拍**；稳态 **40,356 拍/迭代** | `run-wlbench-wifi-ldpc-iter` |
| WiFi 11be 整链 | 7 符号 256 点 OFDM | CPU 1,279,607 → tiled **932,002 拍（1.37×）** | `run-wlbench-wifi-11be` |
| LTE 整链 smoke | 1 PRB / 1 slot / 1 迭代 | **1,102,257 拍**（历史 1,100,998；init ~104k / run ~987k / pack 8.8k） | `run-wlbench-cgra-tiled-smoke` |
| **NR 1 PRB — W1（当前）** | 1 iter / 净基带 | **641,195 拍**（tiled 当前） | `run-wlbench-cgra-tiled-profile` |
| **NR 1 PRB — W2（估算）** | 8 iter / 净基带 | **≈1,239,378 拍**（LDPC 占 52.4%） | 1-iter + 8-iter 合成，P1.0 转实测 |
| **NR 1 PRB — CPU 参考（V1c）** | tiled 软件结构、CGRA off | **3,548,350 拍**（net baseband 3,083,830） | `run-wlbench-cgra-v1c-cpu-profile` |

### 3.3 覆盖与可编程性基线

| 维度 | 现状 | 等级 |
|---|---|---|
| NR LDPC BG2 Zc=80 | 42/42 层逐字 | ✅ |
| **NR LDPC 覆盖率** | **70.3%**（CPU 基线，V1c 候选） | ✅（待 strict A/B） |
| **NR FFT 族 [1]+[2]+[9]** | CPU 基线 21.7%，W1 墙钟 64.3%，未加速 | ❌ |
| NR LDPC BG1 / 其它 Zc | 无 | ❌ |
| WiFi LDPC 648/1296/1944 | 三码长 tiled 解码 PASS | ✅ |
| LTE Turbo / Viterbi | 单步 ACS / 块核，未接链 | 🟡 |
| CRC 24A/24B / 其它 CRC | 24A/24B 已沉；家族未全 | 🟡 |
| TX 位域链（RM/加扰/LDPC 编码/QAM map） | CPU 为主；QAM 块核未批量接链 | 🟡 |
| Polar / PRACH | 无 | ❌ |
| held-out 编译 | 位域 9 函数 **0/9**；17 函数 13 host/blocker | ❌ |

### 3.4 三轨成熟度现状

| 轨道 | 级别 | 现状 |
|---|---|---|
| H（RTL） | **H2 子系统** | 单核/块核/整链 smoke 可跑；缺标准 AXI-Stream 与完整 SoC 接口 |
| C（编译器） | **C0 手写切片核** | 以 `wl_tslice_*` 为主；生成器未上线；held-out 0/9 |
| B（Benchmark） | **B1–B2** | 有微基准与整链 smoke；无标准向量、无同二进制 A/B、整链含仿真开销 |

> 当前差距 H2 − C0 = **2 级，已违反"三轨最多领先一级"**。所以 P0–P1 的重点是补 C 轨和 B 轨，不是继续加 RTL 功能。

---

## 4. 指标体系

### 4.1 四层指标

| 层 | 指标 | 定义/公式 | 用途 |
|---|---|---|---|
| **L0 正确性门** | 标准向量逐位/容差、回归全绿、单命令复现 | int-exact 逐位；f32 ≤2e-3 + 端到端 KPI；FFT SNR≥64 dB / EVM≤0.063% | 一票否决 |
| **L1 性能** | 端到端加速比 S = T_cpu / T_cgra；cycles/bit；T = cycles / fmax；**W1/W2 双工作点** | 同二进制 A/B；分母只能是本芯片 CVA6-only；W1 = 1 iter、W2 = 8 iter | 架构研究期主指标 |
| **L2 效率** | pJ/bit、Gbps/W、Gbps/mm²、fmax、面积 | 45nm 综合 + 活动因子估算；标 `estimate` | 产品/论文后期主指标 |
| **L3 通用/可编程** | 覆盖矩阵格数（只认 RTL）、held-out 编译成功率、blocker 分类、新增核人天 | 每格必须有 `run-*` 门禁与日志 | "通用" ground truth |

### 4.2 评估阶梯 E0–E4

| 级别 | 名称 | 规模 / 时长 | 目的 | 允许的结论 | 禁止的结论 |
|---|---|---|---|---|---|
| **E0** | 单元定向向量 | 单核 8–256 字，秒级 | 正确性 | 逐位/容差通过、coverage | 任何性能结论 |
| **E1** | 块核微基准 | 单算子真实尺寸，秒–分钟 | 微性能 | cycles/word、array_util、run 开销 | 端到端加速比 |
| **E2** | 子系统工作负载 | 位域链 1 PRB/1 slot，分钟 | 子系统性能 | 子系统 cycles/bit、A/B、CGRA 覆盖占比 | 整链/整机结论 |
| **E3** | 整链 PHY | 完整 PHY 或 WiFi 1 frame，十分钟–小时 | 端到端性能 | 端到端加速比、初步 pJ/bit | 多制式覆盖结论 |
| **E4** | 多制式矩阵 | 抽样矩阵，小时–隔夜 | 覆盖/回归 | 覆盖矩阵、性能包络、pJ/bit 全表 | —（注明抽样率） |

### 4.3 三轨成熟度 H/C/B

| 轨道 | 级别定义 |
|---|---|
| **H（RTL）** | H0 单元内核 → H1 块核/通道 → H2 子系统 → H3 整 SoC → H4 多制式/可制造性 |
| **C（编译器）** | C0 手写切片核 → C1 模板生成器 → C2 静态 shape C 编译 → C3 动态 shape/描述符 |
| **B（Benchmark）** | B0 定向向量 → B1 块核微基准 → B2 子系统 → B3 整链 → B4 多制式矩阵 |

### 4.4 三轨协同规则

1. **三轨最多领先一级**：阶段出口 `max(H,C,B) − min(H,C,B) ≤ 1`；
2. **三道门**：RTL 门 + 编译器门 + benchmark 门，全过才算阶段通过；
3. **契约冻结**：`arch.yaml` / `abi.md` / `bench.md` / `compiler.md`，semver 管理；
4. **互相约束**：benchmark 不得用编译器未支持的 C 特性；编译器不得发射 RTL 未实现的指令；RTL 新增特性必须配 E0/E1 用例；
5. **债务登记**：`BENCH-DEBT.md` / `COMPILER-DEBT.md` 每阶段更新。

### 4.5 口径铁律

1. 加速比分母 = 本芯片 CVA6-only；同二进制或同编译选项仅切开关；
2. LDPC 双工作点（1 iter + 8 iter）；**整链双工作点 W1（1 iter）/ W2（8 iter）**；整链双列（净基带 / 含仿真）；
3. T = cycles / fmax，注明 CGRA/CPU/SoC 主频假设；
4. 覆盖分级 ✅/🟡/🟠/❌，只认 RTL 证据；
5. pJ/bit 标 `estimate @45nm`；
6. **单一真相源 + 评估级别**：`TRUTH.md` 每条数字带 commit/命令/日志/E 级别；
7. **双指标**：每个优化必须同时报 `cpu_share`（相对 CPU 的加速空间）与 `wall_share`（W1/W2 绝对性能占比）；禁止用覆盖率一个数字代替优先级判断。

---

## 5. 技术路线（工作包）

### WP-0｜契约与三轨协同

| 编号 | 工作项 | 出口 |
|---|---|---|
| 0.1 | `docs/contracts/arch.yaml`（tiles/spad/imem/指令/描述符/时钟域） | CI 校验 |
| 0.2 | `docs/contracts/abi.md`（内核输入/输出/常量/标量参数/对齐） | hostgen + benchmark 共用 |
| 0.3 | `docs/contracts/bench.md`（结果字/golden/workload schema/E 级别） | 所有 `run-*` 带级别 |
| 0.4 | `docs/contracts/compiler.md`（C 子集/blocker/产物格式） | 每次编译器升级更新 |
| 0.5 | `tools/check_three_track.py`（级别差/契约版本/债务检查） | 阶段门自动检查 |

### WP-A｜架构与 RTL

| 编号 | 工作项 | 说明 |
|---|---|---|
| A1 | AGU 写吞吐 2→1 拍/字 | 稳态 msg AGU 42.8k 拍/迭代；RTL 改动 + 综合/STA |
| A2 | 微任务/硬件循环 | 降低小层 run 固定开销 |
| A3 | SPAD/IMEM 容量（128→256 字/tile） | BG1/大 FFT 需要；参数化综合 |
| A4 | 8×8 tiled 扩展研究 | 时间盒 4 周，只做综合级研究 |
| A5 | SoC 集成（AXI-Stream/DMA/存储映射） | 作品集 SoC 故事 |

### WP-B｜编译器与可编程性

| 编号 | 工作项 | 出口 |
|---|---|---|
| B1 | 前端 blocker 清零（i16/ptrtoint/非结构化/运行期 shape） | 每类至少一个通过用例 |
| B2 | 切片核生成器（微码 + lane 表 + host 桩） | C1：至少 3 个核由生成器产出（P1 内）；P3 前 ≥5 |
| B3 | held-out 30–50 函数 | C2：≥70%，生成核 ≥0.7× |
| B4 | 描述符运行时 v2（多 Zc / 非 80 模数） | C3：多 Zc 不重编译 |

### WP-C｜Benchmark 工程

| 编号 | 工作项 | 出口 |
|---|---|---|
| C1 | 评估阶梯标签（所有 `run-*` 打 E0–E4 + runtime 预算） | `BENCH-LADDER.md` |
| C2 | E0 定向向量库（每算子独立 golden） | 全核 E0 runner |
| C3 | E1 微基准（cycles/word、array_util、run 开销） | 全核 E1 表 |
| C4 | E2 子系统 harness（位域链、同二进制 A/B、净基带分列） | `run-wlbench-sub` |
| C5 | E3/E4 harness（整链、抽样、并行、结果契约） | `run-wlbench-full` / `matrix` |
| C6 | 覆盖账本工具（`coverage_ledger.yaml` → 表/图） | `tools/coverage_report.py` |

### WP-D｜标准与算子覆盖

| 编号 | 工作项 | 出口 |
|---|---|---|
| D1 | 标准向量库（NR/LTE/WiFi，独立开源实现交叉验证） | 版本/命令入库 |
| D2 | NR BG1 46 层 + Zc 变体 + 多 PRB | 每格 RTL 门禁 |
| D3 | TX 位域链（CRC 家族/encode/RM/加扰/map） | P3 完成（服务 WiFi/C1/完整性，非 NR 主性能杠杆） |
| D4 | LTE Turbo 全链 + Viterbi 接链 | P4 |
| D5 | WiFi 11be 全 PHY（256 FFT/Viterbi/LDPC） | P4 |
| D6 | CRC16/11/6/32/8、Polar/PRACH 可行性 | CRC 全绿；Polar 负结果 |

### WP-E｜PPA 与能效

| 编号 | 工作项 | 出口 |
|---|---|---|
| E1 | 功耗流程（Yosys + OpenSTA + SAIF/VCD） | 动态/漏电，两种活动因子交叉 |
| E2 | pJ/bit 表（LDPC/FFT/WiFi） | 每 workload 一行 |
| E3 | SoC 面积/fmax | 整 SoC 估算 + 时钟域说明 |
| E4 | Gbps/W、Gbps/mm² | 论文设计空间 |

### WP-F｜验证与工程化

| 编号 | 工作项 | 出口 |
|---|---|---|
| F1 | `TRUTH.md` + `reproduce_headline.sh` | 一条命令出主表 |
| F2 | 覆盖矩阵自动化 | `coverage_matrix.py` |
| F3 | 架构规格 + 编程模型文档 | `arch-spec.md` / `programming-model.md` |
| F4 | 回归/CI | 对应级别 gate 不过不得进主干 |
| F5 | 三轨看板 | `THREE-TRACK.md` |

---

## 6. 阶段计划（P0–P5，详细 WBS）

### P0｜账本、阶梯、契约（2–3 周）

**目标**：先建立"评估什么、怎么评估、当前覆盖多少"的账本，不写新 RTL、不跑整链。

**具体任务**：
1. `docs/history/COVERAGE-LEDGER.md` + `coverage_ledger.yaml`：录入 NR 1 PRB、WiFi 11be、LTE Turbo 三个 workload 的全部 stage/operator、CPU cycles、现状、计划阶段、目标。
2. `docs/BENCH-LADDER.md` + `bench_ladder.yaml`：给每个 `run-*` 目标打 E0–E4 标签、runtime 预算、确定性检查。
3. `docs/contracts/` 四件套（arch/abi/bench/compiler）v0.1.0。
4. `docs/TRUTH.md`：主指标表，每条带评估级别。
5. `tools/reproduce_level.py --level E0`：跑所有 E0 目标。
6. `docs/THREE-TRACK.md`：H2/C0/B1–B2 现状、差距、下一步。
7. 打 tag `baseline-2026-12-24`。

**评估载体**：E0 only。
**出口**：三个 workload 账本完整；E0 全绿；契约冻结；三轨看板完成。
**允许结论**：现状描述、E0 通过率、coverage 实测值（V1c 70.3%，以 `COVERAGE-LEDGER.md` 为准）。
**禁止结论**：任何对外加速比、pJ/bit、整链性能。

---

### P1｜基线定稿 + LDPC 稳态效率（8–10 周）

**目标**：先把"到底快多少"钉死（strict same-binary A/B，W1/W2 两张表），再把 W2 的第一大头 LDPC 稳态效率做上去——稳态边际 82,968 → ≤60,000 拍/迭代，8 迭代 649,804 → ≤480,000 拍，W2 整链 ≈1,239,378 → ≤1,070,000 拍（−14%）。

**P1.0 严格 same-binary A/B（2 周，前置门）**

1. 同一 `wlbench_cgra_bm` 源码、同一编译选项，只切 `WL_CGRA_*` 开关，产出 CPU-only 与 tiled 两版；
2. 输出 W1/W2 两列：总拍、net baseband、逐 stage cycles、`coverage_share`、`Amdahl_upper`；
3. 写入 `TRUTH.md`，作为后续所有性能结论的唯一分母；
4. **P1.0 未过，P1 其余任务不启动。**

**P1.1 LDPC 稳态效率专项（6–8 周）**

| 项 | 现状 | 目标 | 验收 |
|---|---:|---:|---|
| 稳态边际 | 82,968 拍/迭代 | ≤60,000 拍/迭代 | `run-wlbench-ldpc-iter`（E1） |
| 8 迭代总拍 | 649,804 | ≤480,000 | 同上 |
| 1 迭代最好点 | 51,621 | 不回归（≤51,621） | `run-wlbench-ldpc-perf`（E1） |
| W2 整链 | ≈1,239,378 | ≤1,070,000 | P1.0 harness（E3 内部） |

关键工作：msg AGU burst 效率（42.8k/迭代）、成对下发覆盖、微任务小层固定开销、early-exit 调度（逐位结果不变）。任何 RTL 改动必须综合 + OpenSTA，fmax 不得低于 552.74 MHz 的 95%。

**P1.2 C1 生成器最小闭环（并行小批，2–3 周）**

- 用 3 个位域小核（CRC24A、scramble、QAM map）验证生成器，产出 ≥0.8× 手写核；
- 这是 C 轨 C0→C1 的最低要求，不占性能主线；位域链的完整批量下沉移到 P3。

**评估载体**：E1（LDPC 微基准）+ E3（仅 baseline，不出对外结论）。
**出口（三道门）**：
- RTL 门：LDPC E1 达标，回归全绿；
- 编译器门：C1 至少 3 核由生成器产出；
- Benchmark 门：strict same-binary A/B 的 W1/W2 两张表 PASS；
- 覆盖门：`coverage_share` 保持 70.3%（本阶段不新增覆盖）。
**允许结论**：LDPC 自身效率、W1/W2 基线。
**禁止结论**：多制式、论文主表加速比（P3 才允许）。

---

### P2｜FFT 族 [1]+[2]+[9]（10–12 周，**绝对性能决胜阶段；v3.4 允许 RTL 改造**）

**目标**：把 FFT 族从 W1 的 412.1k 拍（64.3%）压到 **≤250k（R1 基线门）**；R2 冲刺 **≤160k / stretch ≤120k**；W1 整链 R1 ≤1.01M、R2 ≤0.90M；coverage 70.3%→≈92%，Amdahl ≈12.5×。

> **定位修正**：FFT 在 CPU 基线只占 11.4%，所以它不是"覆盖率补丁"；它的价值在**绝对时延**——W1 的 54.8%、W2 的 28.3% 都在这里，是 LDPC 之外唯一能再砍 200k 的簇。
>
> **v3.4 关键变化**：P2.2a/b 已证明"主机准备 → AGU → 阵列 → AGU → 主机 BFP"结构下，
> 任何中间级下沉都没有正收益（+83.7k / +44.4k）。因此 P2 改为
> **RTL 结构改造专项**，详见 **`docs/history/P2-RTL-PLAN.md`**。
>
> **v3.9 关键变化（2026-12-25 19:34）**：R2.2 的 `G_BFP` 属算子专用数值单元，封存为
> "专用扩展参考"（`CGRA_DSP_EXT`，默认关闭），不进入通用基线；P2 收口后插入
> **P2.G 通用性专项**（`docs/history/P2-GENERALITY-PLAN.md`），先补变量移位/CLZ 等通用 ISA
> 与编译器/ABI 能力；P2.R3 的 E0/PPA 证据已随 R2.2 具备，P2.R4 暂停。

**P2 子阶段（以 P2-RTL-PLAN v2 为准）**：
1. **P2.R0 微架构定义（3–5 天）**：FFT 描述符字段、AGU 新语义、BFP/SCALE 时序、契约 v0.2.0；**W64 常量账本 + 数据顺序图 + SPAD 容量核算**（每 PE 每页 32 字数据 + 32 字常量）。
2. **P2.R1 零主机填充流水（2–3 周，主方案）**：FFT 描述符/定序器 + AGU 多 lane 槽/bitrev + **`FFT_BFP`/`FFT_SCALE` 微操作（必做）**；目标 `[2]+[9] ≤250k`（冲刺 220k）。
3. **P2.R2 FFT64 全流水模式（2–3 周）**：8 tile/符号 × 2 符号，IMEM 常驻微码链（stage1→mid→stage2→scale），主机只首尾搬运；目标 ≤160k（stretch 120k）；原"单 tile"方案作废。
4. **P2.R3 集成与 PPA（1–2 周）**：E0/E1/E2 回归 + 综合/OpenSTA；R1 面积 +≤3%，R2 +≤5%，fmax ≥500MHz。
5. **P2.R4 E3 与收口（1 周）**：strict same-binary A/B 增加 FFT 开关位，W1/W2 双列。

**评估载体**：E1（FFT 微基准）+ E2（`wlbench_fft_bm`）+ E3（整链）。
**出口（三道门）**：
- RTL 门：R1 `[2]+[9] ≤250k`；R2 `≤160k`（stretch ≤120k）；全部 E0/E1 回归；
- 编译器/工具门：FFT kernel 由生成器或 C2 产出；新契约 `arch.yaml` v0.2.0 生效；
- Benchmark 门：E2 A/B 表、E3 W1/W2 双列、strict same-binary 可用；
- PPA 门：R1 面积 +≤3% / R2 +≤5%，fmax ≥500MHz（R2-alt 若启用另行 ≤15%）。
**允许结论**：FFT 族子系统性能、W1/W2 更新。
**禁止结论**：多制式、论文主表最终加速比（P3 才允许）。

---

### P2.G｜通用性优先专项（5–6 周，2026-12-25 插入）

**目标**：把"能加速一个算子"变成"能编译一类算子"。RTL 只加跨算子共性机制；算子专用技巧留在 kernel/库/可选扩展。详见 `docs/history/P2-GENERALITY-PLAN.md`。

**阶段**：
1. **G0 通用性审计（3–5 天）**：30–50 个 held-out 函数（位域/DSP/矩阵/通信/控制），cgracc 逐个编译，blocker 分类（ISA-缺失 / 存储-ABI / 控制流 / 位宽 / 编译器 bug），产出基线编译成功率与 Top-10 blocker。
2. **G1 通用能力定义（1–2 周）**：**G1a 存储/ABI（优先：i16/u8、全局表、指针索引、运行期 shape）** + G1b ISA v2（ABS/变量移位/CLZ/POPCNT/BSWAP 等）；编码方案（op 4→5 bit 或 escape 前缀）；面积/时序预算；`arch.yaml` v0.4 草案。
3. **G2 RTL + cgracc（2–3 周）**：PE/译码实现 + 编译器支持 + 每 op E0；E0 7/7 与全量回归。
4. **G3 通用核迁移验证（1–2 周）**：用通用指令重写 BFP 纯 CGRA kernel（目标 ≤1.15× `G_BFP` 拍数）；另选 1 个 LDPC/FIR 核交叉验证。
5. **G4 通用性验收（1 周）**：held-out 编译成功率 ≥60%（G0 基线 45.8%；P4 前 ≥70%）；覆盖矩阵与 TRUTH 更新；专用扩展去留决策备忘。

**出口（四道门）**：
- 通用性门：held-out ≥60%（G0 基线 45.8%），blocker 每类有复现与处置；
- ISA 门：新 op 覆盖 ≥70% ISA 类 blocker，且被 ≥2 个算子族使用；
- 回归门：E0 7/7、既有核 bit-exact、PPA 面积 ≤+5% / fmax ≥500MHz；
- 文档门：`P2.G0-GENERALITY-AUDIT.md` + `P2-GENERALITY-PLAN.md` + TRUTH/矩阵同步。

**允许结论**：通用性指标、通用基线性能。
**禁止结论**：把 `G_BFP` 专用配置的 151,126 当作通用架构主结果。

---

### P3｜EQ/demap + 位域小批 + E3 正式（8–10 周）

**目标**：补齐 [5] 均衡/解调（69.7k→<30k）与位域小批（[0]+[6b]+[8]，100k→<50k），coverage 从 ≈92% 到 ≈99%；**此时跑 E3 正式整链性能评估**（W1+W2、strict same-binary）。

**算子清单**：

| 序号 | 算子 | W1 cycles | 目标 | 精度 | 关键工作 |
|---|---|---:|---|---|---|
| 1 | EQ MRC / ZF / MMSE | 69.7k 内 | tiled 核 | `f32-2e-3` 或 Q12 | 先做 host C 精度实验，再上阵列 |
| 2 | Demap QPSK/16/64/256QAM | 69.7k 内 | tiled 核 | `q15-snr` + 端到端 KPI | LLR 精度过端到端 |
| 3 | TX 位域批：CRC 家族/LDPC encode/RM/加扰 | 41.2k | <20k | `int-exact` | 表驱动小核 + 32-bit 打包 |
| 4 | RX 位域批：LLR combine/CB CRC/QAM map | 59.1k | <30k | `int-exact`/`q15-exact` | 与 LDPC 前后处理合并 |
| 5 | 噪声估计 / EESM | 少量 | 可选 | — | 优先级低 |

**具体任务**：
1. 每个算子按九步流程；精度实验先在 host C 做。
2. 接入 E2 子系统；更新覆盖账本。
3. **E3 正式门检查**：coverage ≥95%（目标 ≈99%）、Amdahl ≥10×、strict same-binary A/B 可用。
4. 跑 NR 1 PRB 整链 E3：W1 + W2 两列，报 S、cycles/bit、T；净基带/仿真分列。
5. 同步做 WiFi 11be E3（复用 FFT/EQ 核）。
6. 更新 `TRUTH.md` 与论文主表。

**评估载体**：E2 + **E3 正式**。
**出口**：
- 覆盖门：`coverage_share ≥ 95%`（目标 ≈99%）；
- E3 A/B 表：NR W1 + W2；
- 精度门：全部算子逐位/容差通过；
- 三轨：H3/C2/B3（C3 留 P4）。
**允许结论**：端到端加速比、cycles/bit、初步 pJ/bit。
**禁止结论**：多制式覆盖结论（P4 才允许）。

---

### P4｜多制式与可编程性覆盖（10–14 周）

**目标**：把单制式扩展为 NR/LTE/WiFi 三制式矩阵，并把 held-out 编译成功率提到 ≥70%。

**具体任务**：
1. **NR**：BG1 46 层；Zc 20/64/80/128 变体；PRB 1/4/10 抽样；每格 RTL 门禁 + 覆盖账本。
2. **LTE**：Turbo 全链（fwd/bwd/交织/硬判）、Viterbi 接链、CRC 家族。
3. **WiFi**：11be 全 PHY（256 点 FFT + Viterbi + LDPC）；648/1296/1944 三码长已有。
4. **可编程性**：held-out 30–50 函数；前端 blocker 清零；C2 静态 shape；生成核 ≥0.7×。
5. **E4 矩阵**：运行 `coverage_matrix.py`，每格标注 ✅/🟡/🟠/❌、覆盖率和评估级别。
6. **标准向量**：NR/LTE/WiFi 各至少一个独立开源实现交叉验证。

**评估载体**：E2/E3 per cell + E4 汇总。
**出口**：
- 覆盖矩阵 ≥20 个 ✅ 格；
- 每格有 E2/E3 证据和 coverage；
- held-out ≥70%；
- 三轨 H4/C3/B4。
**允许结论**：覆盖矩阵、性能包络、每格 pJ/bit。

---

### P4.5｜整链 FFT4096 下沉（2026-12-27 插入，时间盒 2 周）

> 触发：整链阶段分解 `docs/reports/CHAIN-LEVEL-BASELINE.md` —— LTE PDSCH 整链 19.36M 中
> `ofdm_modulate`+`ofdm_demodulate` 的 4×FFT4096（CPU 标量 `fft4096_cpu`）= **18.07M（93.35%）**，
> 已下沉的 Turbo 仅 4.5%。WiFi 同样 FFT256 占 51.5%。→ 整链最大可优化点 = 未下沉的 FFT。

**目标**：LTE 整链的 FFT4096 换 tiled CGRA 引擎（8⁴ radix-8 DIF 四级，`wl_tslice_fft8` +
`wl_tslice_cmul16x8_w64m`，Q15 twiddle 单表，不依赖 G_BFP、不改 RTL）。
**出口**：`run-wlbench-lte-pdsch-cgra` PASS（crc_ok=1 tb_ok=1），**整链 ≤6.5M 拍（≥3× vs CPU double 21.29M）**；
单次 FFT4096 ≤0.20M 拍；日常门禁全 PASS。详 `docs/history/reports/P4.5-FFT-OFFLOAD-PLAN.md`。
**评估载体**：E2（LTE 整链）+ E1（FFT4096 探针）。

---

### P4.6｜WiFi 11be 整链下沉（FFT256 + Viterbi，2026-12-27 夜插入；2026-12-28 完成）

> 触发：P4.5 后 WiFi 整链 931,698 拍（CPU 1,285,287 = 1.38×）中
> `ofdm_demodulate` FFT256×7 = **479,994（51.5%）** + `Viterbi` K=7 = **276,625（29.7%）**
> 均为 CPU 标量（合计 81.2%）；已下沉的 LDPC 仅 6.4%。→ WiFi 整链最大杠杆 = FFT256 + Viterbi。

**目标**：FFT256 改 tiled CGRA 8×8×4 radix DIF 引擎（复用 fft8/cmul16x8，新增小核 fft4x2，
Q15 twiddle 表）；Viterbi 接现有 `wl_tslice_viterbi_acs`（rev6 状态重标号 + MOD=64 AGU 复制）。
**出口**：`run-wlbench-wifi-11be` PASS（sig_ok=1、CPU/tiled LDPC 均 PASS、diff=0）、
**WiFi 整链 ≤420k 拍（≥3× vs CPU 1,285,287）**；日常门禁全 PASS。详 `docs/history/reports/P4.6-WIFI-OFFLOAD-PLAN.md`。
**评估载体**：E3（WiFi 整链）+ E1（FFT256 / Viterbi 子段）。
**结果（2026-12-28）**：P4.6 首版 349,590 拍 = 3.67×；P4.6b 284,614（Viterbi 偏移回归）；**P4.10b 修正后 272,783 拍 = 4.58×**（CPU 1,250,074）；
Viterbi 69,668、tiled LDPC 56,673；FFT256 引擎 93,760（stage1 30.7k / stage2 42.6k / stage3 20.1k，预缩已入核）；报告 `docs/history/reports/P4.6-WIFI-TILED.md`。

---

### P4.7｜LTE 整链 CPU 阶段优化（2026-12-28 完成）

> 触发：P4.5+4.6 后整链分解显示 CPU 侧 Gold/QPSK/解扰/清零/OFDM 拷贝仍占 ~0.6M；
> 不动 RTL/cgracc，只改 `lte_stages.inc` 的 CPU 阶段实现。

**做法**：Gold 31-bit 流式快进（取代 2×2431 数组全表填充）；`modulate` 流式异或直写 sym（去 e_sc）；
`descramble` 流式解扰 + acc 下标自增去 `%`；`map_to_grid` 64-bit 展开清零；
`ofdm_modulate` 64-bit 复点读写 + CP 复用；新增 `WL_LTE_STAGE_PROF` 剖分宏（避开 .bss 重叠）。
**结果（2026-12-28）**：**LTE 整链 2,656,646 → 2,383,632 拍（−10.3%）= 8.93×**（CPU double 21,289,521），
crc_ok=1 tb_ok=1；`docs/history/reports/P4.7-LTE-CPU-STAGES.md`。
**下一步**：FFT4096 引擎融合核/合并 gather（目标整链 ≤2.1M / ≥10×）、Turbo CPU LLR ~288k。

---

### P4.8｜FFT8+twiddle 融合核 + LTE CPU 小阶段收尾（2026-12-28 完成）

> 触发：P4.7 后 LTE 2.38M = FFT4096 4×274k（46%）+ ofdm_mod CPU 拷贝 235k + Turbo 870k；
> WiFi 284.6k = FFT256 93.8k（stage2 42.6k）+ Viterbi 69.7k + CPU 68k。

**做法**：新增融合核 `wl_tslice_fft8_tw`（fft8+cmul 逐位一致，308 拍/3 段 236 节点，常量 spad32..39）；
FFT4096/FFT256 stage2 先 gather W 再单次融合核调用（省 owner 常量重传+核启动）；
LTE：CRC24A 半字节表（28k→4.5k）、rate_match 去 `%`、descramble 无分支、equalise int32、
ofdm_mod 成对缓存行读（k 与 k+512 共用 D 行，写两顺序流 + CP）；WiFi：estimate 精确倒数乘移位、
equalise 64-bit 读去死写。
**结果（2026-12-28）**：**LTE 整链 2,383,632 → 2,083,873 拍（10.22×）**；**WiFi 284,614 → 272,783（4.58×）**；
单次 FFT4096 274,391 → **244,236（18.17×，max_abs=2）**；`docs/history/reports/P4.8-FUSED-FFT.md`。
**负结果**：fft4x2_tw 被 cgracc MUL_MAX 拒绝（原始 TD 需 ±1M bound 而乘操作数 ≤32767）；
64×64 分块转置拷贝 868.9k（更慢）；Turbo 上传提前与下载重叠无收益（fill_meas 已盖住 DMA）。

---

### P4.9｜LTE Turbo 切片核 S=8 → S=10（2026-12-28 完成）

> 触发：P4.8 后 LTE 2.188M 中 Turbo decode ~800k（37%）；S=8 每 SISO 14 块，搬运/启动每块固定开销大。

**做法**：`gen_turbo_tslice.py` 默认 `TURBO_STEPS=10` 重生成 `wl_tslice_turbo.inc`
（SPAD 100 字+6 常量，fwd 493 / bwd 489 行，≤512 上限；S=11 预计 >512 不可行）；
驱动按 STEPS 泛化 `s_meas`/`fill_meas`/`upload_meas` 与 bwd 末尾 LLR 范围 `llr_range(0, k0-2)`。
**结果（2026-12-28）**：Turbo 块级 **850,458 → 810,334 拍（3.94× vs CPU double 3,195,675，108 bit 0 diff）**；
**LTE 整链 2,188,483 → 2,083,873 拍 = 10.22×**；`docs/history/reports/P4.9-TURBO-S10.md`。

---

### P4.10｜LTE 小阶段再压 + 结果区/.bss 重叠修复（2026-12-28 完成）

> 触发：P4.9 后 LTE 2.148M（9.91×），距 10× 差 ~19k；equalise/map 仍有 6 周期取模分支、demod 抽取 2×32-bit 读。

**做法**：`lte_stages.inc` equalise/map 按 CRS 周期分组展开（去 `%`/分支）、map 清零 8× 展开、
demod 64-bit 读取；bench 写结果区前把 `rx_info/tb_bits` 复制到栈（修复 `RESULT_BASE=0x80070000`
在 normal 构建与 `tb_bits` 重叠被自身诊断字覆盖的问题，check 抓出）。
**结果（2026-12-28）**：**LTE 整链 2,148,232 → 2,083,873 拍 = 10.22×**（首次跨 10×），crc/tb ok；
`docs/history/reports/P4.10-LTE-10X.md`。

---

### P4.12/4.13｜LTE ofdm_mod 拷贝 2× 展开 + WiFi equalise 重排（2026-12-28 完成）

- P4.12：`lte_ofdm_modulate` 位反序成对缓存行拷贝循环 2× 展开（tt+=2）→ ofdm_mod 695k→669k，
  **LTE 整链 2,118,911 → 2,083,873 = 10.22×**；`docs/history/reports/P4.12-LTE-10X2.md`。
- P4.13：`wifi_equalise` CGRA 路径改 k 外层/s 内层复用 yoff/h → equalise 33.9k→28.3k，
  **WiFi 整链 275,896 → 272,783 = 4.58×**（CPU 1,250,074）；`docs/history/reports/P4.13-WIFI-EQUALISE.md`。
- P4.11 负结果：FFT4096 merged 32-lane gather 使 LTE 2,130,284（+10k 更慢）已回退。

---

### P4.14｜AGU 单字 scatter 早发 AW（RTL，2026-12-28 完成）

> 触发：P4.13 后最大单块 FFT4096 scatter 107.6k/次（44%，3 拍/元素：AW→W→B 串行）。

**做法**：`GPCP_RTL/rtl/cgra/cgra_top_tiled.sv` G_SCAT 写侧在 B 握手拍提前发下一元素 AW
（slave 已有 `cg_aw_early_ok` 同拍收 AW 直接进 A_WR），成交则直接进 SC_W_W，否则退回
SC_W_AW；`m_axi_awaddr` 早发拍取 FIFO 头地址。3 拍/元素 → 2 拍/元素（读侧 2 拍下限）。
**结果（2026-12-28）**：FFT4096 **244,384 → 211,776**（20.95×，scatter 107,594→74,986）；
**LTE 整链 2,083,873 → 1,953,441（10.90×）**；**WiFi 整链 272,783 → 254,003（4.92×）**；
tiled-smoke 841,706；Turbo 块级 805,419；PPA 240,454 cells / 362,378 µm² / 524.91 MHz（WNS +0.0949，≥500MHz PASS）；
全量 11 门禁 PASS；`docs/history/reports/P4.14-AGU-EARLY-AW.md`。

---

### P4.15｜WiFi/LTE 驱动收紧（2026-12-28 完成，无 RTL/微码改动）

- FFT256 stage2 W 因子只依赖 tile（8 个），常驻 spad16..31 一次（省 27 次 W gather）。
- Viterbi：setup_tab lanes=11 常驻 shape（lane25/26 const 跳过），搬运改 0x0520 packed start
  （SRC+TSTEP+MOD+lane_base+dir），去掉每步 tstep×2/shape×2 配置写读回。
- FFT256/FFT4096 驱动改用 `cgracc_target_gather_run_lb_ready`（省 busy 预轮询）。
- 负结果：stage1 W 常驻（w64lo + b 外层）t_chain +2,169 已回退。
- 结果：**LTE 1,953,441 → 1,930,155（11.03×）**；**WiFi 254,003 → 239,877（5.18×，CPU 重测 1,243,679）**；
  FFT4096 探针 **205,947（21.55×）**；报告 `docs/history/reports/P4.15-DRIVER-TIGHTEN.md`。

---

### P4.16｜CPU 微优化 + WiFi 代码对齐（2026-12-28 完成）

- LTE ofdm_modulate：偶 k0 下 `rev8(k0+1)=rev8(k0)+512`，省一次 rev8（ofdm_mod 592,285→572,779）。
- WiFi estimate：LTF ±2000 符号化，8 乘 → 2 乘 64000（estimate 17,944→16,750）。
- WiFi bench/fft/viterbi 对象加 `-falign-functions=64` 稳定 I$ 布局（未对齐 241,658 → 238,961）。
- 负结果：LTE 对象同对齐 +890 已回退。
- 结果：**LTE 1,930,155 → 1,917,168（11.10×）**；**WiFi 239,877 → 238,961（5.25×，CPU 重测 1,255,729）**；
  报告 `docs/history/reports/P4.16-CPU-MICRO.md`。

---

### P4.17｜Viterbi flags 常驻 + FFT 内核直启（2026-12-28 完成）

- Viterbi：flags 每 tile 固定，每 call gather 一次到 spad10（核只读 10/写 11..15、常量在 16..41）；
  shape lanes=10（scatter 仅 1 个 const 跳过），Viterbi 59,324→58,100。
- FFT4096/FFT256 驱动：每层首调用走 `*_spad()` 装常量/IMEM/owner，其后同核直调
  `cgracc_target_run_row(row,cycles)`（fft8_tw 113/308、fft8 0/172）。
- 负结果：Turbo LLR 逆序扫描 +9,160 已回退。
- 结果：**LTE 1,917,168 → 1,895,312（11.23×）**；**WiFi 238,961 → 236,292（5.34×，CPU 1,261,731）**；
  FFT4096 探针 **202,342（21.93×）**；报告 `docs/history/reports/P4.17-KERNEL-FASTPATH.md`。

---

### P4.18｜Turbo fwd / Viterbi ACS 内核直启（2026-12-28 完成）

- `wl_turbo_cgra.c` fwd 循环内后续块改直调 `cgracc_target_run_row(0,493)`（首块 wrapper 已装 owner/常量/IMEM）；
  Turbo 块级 805,419→801,374；LTE 整链 1,895,312→1,890,280（11.26×）。
- `wl_tiled_viterbi.c` 42 步 ACS：首步 wrapper，其后直调 `run_row(0,334)`；Viterbi 58,094→57,159，
  WiFi 236,292→235,394（5.36×）。
- 报告 `docs/history/reports/P4.18-TURBO-VITERBI-FAST.md`。

---

### P4.19｜Gold 序列改编译期常量表（2026-12-28 完成）

- WiFi LTF（c_init=0x11BE）234×QPSK 常量表；LTE CRS（N_ID=1）2×40 常量表；均用原 C 实现哈希核对。
- `wifi_dmrs()`/`lte_dmrs()` 变空操作：WiFi dmrs 10,389→2，整链 235,394→224,733（5.54×）；
  LTE dmrs 8,591→2，整链 1,890,280→1,886,381（11.29×）。
- 报告 `docs/history/reports/P4.19-CONST-TABLES.md`。

---

### P4.20｜LTE 加扰/解扰 Gold 改常量表（2026-12-28 完成）

- N_RNTI=0x1234 的 800-bit 加扰序列改 `lte_scram_bits[25]` 常量表（主机逐位哈希核对），
  modulate/demap 扁平循环；移除运行时 gold_adv31/init/bit。
- modulate 17,465→14,735、demap 30,581→27,546；LTE 整链 1,886,381→1,881,623（11.31×）。
- 报告 `docs/history/reports/P4.20-SCRAM-TABLE.md`。

---

### P4.21｜tiled LDPC rg 调度器 packed msg + tstep 缓存（2026-12-28 完成）

- msg burst gather/scatter 改 0x0520 packed start（省 tstep/SRC/CTRL 写），post/msg tstep 缓存去重复写。
- WiFi 整链 224,733→224,023（5.56×），tiled LDPC 54,632→53,954；`run-wlbench-wifi-ldpc` PASS（12层+3case 0 diff）。
- 报告 `docs/history/reports/P4.21-RG-PACKED.md`。

---

### P4.22｜WiFi 跳过未消费训练符号（2026-12-28 完成）

- STF 符号0 无消费者：tiled/CPU 路径 FFT 只算符号1..6（6 符号）；equalise/demap 只算 SIG/DATA 符号3..6。
- FFT256 69,183→60,069、equalise 28,291→18,564；WiFi 整链 224,023→205,156（−18,867，5.60×，
  CPU 同源码基线 1,245,977→1,149,123 同步跳过）。报告 `docs/history/reports/P4.22-SKIP-TRAINING.md`。

---

### P4.23｜LTE 解扰+解速率匹配合并（2026-12-28 完成）

- 按圆缓冲 324 bin 直接解扰求和（无 llr_buf 回写、acc 无 RMW），demap 27,546→22,879；
  LTE 整链 1,881,623→1,876,324（11.35×）。报告 `docs/history/reports/P4.23-DEMAP-COLLECT.md`。

---

### P4.24｜热点固件 -O3 -funroll-loops（2026-12-28 完成）

- Makefile：wl_turbo_cgra / lte-pdsch bench(lte_stages) / wl_tiled_fft4096 / WiFi 三对象加 `-O3 -funroll-loops`。
- 结果：Turbo 766,279；LTE 1,876,324→1,843,618（11.55×）；FFT4096 200,630（22.12×）；
  WiFi 205,156→190,360（CPU 同源码 -O3 1,010,731 → 5.31×；绝对 −14.8k）。
- 报告 `docs/history/reports/P4.24-COMPILER-OPT.md`。

---

### P4.25｜WiFi tiled LDPC 驱动/调度对象 -O3 -funroll-loops（2026-12-28 完成）

- Makefile：`wwifi/wl_wifi_ldpc.o`、`wwifi/wl_wifi_ldpc_cgra.o`、`wwifi/wl_ldpc_tiled_rg.o` 加 `-O3 -funroll-loops`（保留 `-fno-inline`）。
- 结果：WiFi 190,360→181,232（5.58×；tiled LDPC 53,995→44,762，8.14×，−17.1%）；其余整链不变。
- 负结果：运行时 `cgracc_target_tiled.o` 加 O3 破坏行为（h_nz=220 / tiled LDPC 375,518 / data_diffs=31），回退 -O2。
- 报告 `docs/history/reports/P4.25-WIFI-LDPC-O3.md`。

---

### P4.26｜FFT4096 lvl1/2 twiddle 常驻复用（2026-12-28 完成）

- `wlbench_cgra/core/wl_tiled_fft4096.c`：lvl1/2 循环改 `t0` 外层/`g` 内层，W 每 t0 gather 一次常驻 spad16..31（W gather 批 128→37）。
- 结果：FFT4096 探针 200,630→**180,548**（−10.01%，24.58×）；LTE 整链 1,843,618→**1,762,951**（−80,667，12.08×；decode 768.1k 升至最大阶段 43.6%）。
- 报告 `docs/history/reports/P4.26-FFT-W-REUSE.md`。

---

### P5｜能效、SoC 与收口（8–10 周）

**目标**：补 pJ/bit、Gbps/W、Gbps/mm²；补 AXI-Stream SoC demo；论文 + 作品集收口。

**具体任务**：
1. 功耗流程：SAIF/VCD → OpenSTA `report_power`；动态 + 漏电；两种活动因子交叉。
2. pJ/bit 表：LDPC、FFT、WiFi、NR 整链。
3. SoC demo：样本进 → PHY → 比特出；AXI-Stream + DMA + 存储映射。
4. 8×8 扩展研究（时间盒 4 周，只做参数化综合 + 面积/fmax 外推）。
5. 论文初稿 + 作品集（README/架构图/结果表/演示/博客）。
6. `reproduce.sh`：一条命令输出全部图表。

**评估载体**：E4。
**出口**：
- pJ/bit ≥3 行；SoC demo PASS；
- 论文所有数字可追溯；
- 作品集完成。

---

## 7. 优先级矩阵

| 优先级 | 事项 | 理由 |
|---|---|---|
| **P0** | P0.2–P0.7 收口；P1.0 strict same-binary A/B | 所有数字的可信地基；没有同二进制分母，后面所有优化无法验收 |
| **P1a** | LDPC 稳态效率（W2 第一大头 52.4%） | 82,968 → ≤60,000 拍/迭代；这是真实译码负载下最大的绝对收益 |
| **P1b** | FFT 族 [1]+[2]+[9]（W1 64.3% / W2 33.3%） | 唯一能再砍 200k 的簇；与 LDPC 并列，不是"补覆盖率" |
| **P2** | EQ/demap [5]；C1 生成器 | 第三簇 + 三轨补课；C1 是 C 轨最低门槛 |
| **P3** | 位域批、LTE Turbo、WiFi 全 PHY、held-out、8×8 研究 | 服务通用性/完整性，不服务 NR 端到端加速比 |
| **不做** | RF/模拟、完整 MAC/协议栈、商用 pJ/bit、VP 周期结论 | 超出单人/仿真条件 |

---

## 8. 风险与应对

| 风险 | 表现 | 应对 |
|---|---|---|
| **FFT 攻不下来**（最大技术风险） | P2 结束 [2]+[9] 仍 >250k，W1 锁在 500k+ | 时间盒 + 明确回退：论文退守"LDPC 3× 级 + 绝对瓶颈分析"，把 FFT 负结果写成分析 |
| **LDPC 稳态效率停滞** | W2 的 52.4% 锁死在 82,968 拍/迭代 | P1 专项 + early-exit/AGU 优化；P1.0 后先确认 W2 实测值 |
| **W1/W2 混报** | 用 1-iter 冒烟点代表真实译码性能 | 双工作点纪律；`TRUTH.md` 必须两列，缺一列即 FAIL |
| **三轨失衡** | RTL 加功能，编译器/benchmark 跟不上 | "最多领先一级" + 三道门 + 三轨看板 |
| **评估越级** | 早期用整链大 benchmark | E0–E4 标签 + 阶段门 + runtime 预算 |
| **算子精度不达标** | EQ/demap 定点误差放大 LDPC | 先 host C 精度实验，再上阵列；必须过端到端 KPI |
| **范围蔓延** | "整颗 SoC"不断加子系统 | 锁定 §1.2 边界；新增子系统过"主 claim"评审 |
| **AI 生成代码质量** | 破坏微架构/时序/数值 | 任务卡 + 强制回归 + RTL 改动必综合/STA |
| **功耗模型不准** | pJ/bit 被质疑 | 两种活动因子交叉；标 estimate @45nm |
| **BG1 工作集超容量** | 46 层编译/分段失败 | 先算 SPAD 预算；按行组切分 |
| **8×8 无底洞** | RTL/工具链重做 | 时间盒 4 周；只做综合级研究 |

---

## 9. 最近两周行动清单（P0）

| # | 任务 | 验收命令/产物 |
|---|---|---|
| 1 | ✅ `docs/history/COVERAGE-LEDGER.md` + `coverage_ledger.json`：NR 1 PRB / WiFi 11be / LTE Turbo 三本账（2026-12-24 完成，V1c 基线） | 每 workload 的 stage/operator/CPU cycles/share/plan_phase 完整；`python3 tools/check_coverage_ledger.py` PASS |
| 2 | `docs/BENCH-LADDER.md` + `bench_ladder.yaml`：全部 `run-*` 打 E0–E4 | `python3 tools/check_bench_ladder.py` PASS |
| 3 | `docs/contracts/` 四件套 v0.1.0 | `tools/check_contracts.py` PASS |
| 4 | `docs/TRUTH.md`：主指标 + 评估级别 | 含 51,621 / 296/296 / 42/42 三条样例 |
| 5 | `tools/reproduce_level.py --level E0` | 全部 E0 目标 PASS |
| 6 | `docs/THREE-TRACK.md`：H2/C0/B1–B2 + 差距 | 一页图 |
| 7 | 打 tag `baseline-2026-12-24` | `git tag` 可见、`git status` 干净 |

> P0 阶段**不写新 RTL、不做正式 A/B、不出对外加速比**。先把"账本、阶梯、契约"做出来；strict same-binary A/B 是 P1.0 的第一个动作。P0.1 已于 2026-12-24 完成（V1c，coverage 70.3%）。

---

## 10. 附录

### A. 任务卡模板（给 AI 执行用）

```text
【任务】<一句话目标>
【评估级别】E0 / E1 / E2 / E3 / E4（不得高于阶段允许级别）
【输入】commit=<hash>；文件=<路径>；当前基线=<数字>
【允许改动】<目录/文件白名单>
【必须运行】<验收命令 1>；<验收命令 2>；<回归门>
【必须产出】diff + 运行日志 + 指标前后对比表 + 覆盖账本更新
【回退条件】任一回归失败 / 综合时序恶化 >5% / 数值非逐位一致
【禁止】改口径；越级评估；用 VP 周期当结论；跳过回归
```

### B. 覆盖账本条目模板

```yaml
- workload: nr_1prb_smoke
  stage: "[2]"
  operator: "tx_ifft_cp_conv"
  cpu_cycles: 216653
  share: 0.34
  accel_status: "none"   # none / block_kernel / integrated / optimized
  precision: "bfp16-snr"
  plan_phase: "P2"
  target_cycles: 100000
  evidence:
    e0: ""
    e1: ""
    e2: ""
```

### C. `TRUTH.md` 主表模板

| 类别 | 指标 | 工作点 | 值 | 单位 | 评估级别 | commit | 命令 | 日志 | 备注 |
|---|---|---|---|---|---|---|---|---|---|
| 性能 | LDPC 1 iter | BG2 Zc=80 / 1 iter | 51,621 | cycles | E1 | … | `run-wlbench-ldpc-perf` | … | 93.39 µs @552.74 MHz |
| 性能 | LDPC 8 iter | BG2 Zc=80 / 8 iter | 649,804 | cycles | E1 | … | `run-wlbench-ldpc-iter` | … | ≈1.18 ms |
| 性能 | WiFi 11be | EHT SU 20MHz / 7 sym | 932,002 vs 1,279,607 | cycles | E3 | … | `run-wlbench-wifi-11be` | … | 1.37× |
| 覆盖 | NR BG2 | Zc=80 / 42 层 | 42/42 | pass | E0 | … | `run-wlbench-ldpc-layers` | … | 1/2/1 迭代 0 diff |
| PPA | cgra_top_tiled | nangate45 / 2 ns | 217,940 cells / 331,033 µm² / 552.74 MHz | — | — | … | `make -C GPCP_RTL/syn …` | … | WNS +0.1908 ns |

### D. 术语表

| 术语 | 含义 |
|---|---|
| PHY | 物理层：把比特变成波形、再变回来的数字信号处理 |
| MAC | 媒体接入控制：调度、HARQ、随机接入；本项目用 CPU 软件 |
| 前传 | DU 与 RU 之间的数据链路；本项目用 AXI-Stream 桩 |
| pJ/bit | 每比特能量，能效核心指标 |
| cycles/bit | 每比特周期数，架构效率指标 |
| held-out | 未参与手工优化、用于测试"通用编译能力"的函数集合 |
| **coverage_share** | 被 CGRA 加速的算子 CPU cycles / net baseband 总 cycles，Amdahl 上限的直接度量 |
| **E0–E4** | 评估阶梯：定向向量 / 块核微基准 / 子系统 / 整链 / 多制式矩阵 |
| **H/C/B** | 三轨成熟度：RTL / 编译器 / Benchmark |

### E. 关键文档索引

- 根 `README.md` §2/§2.1/§4
- 旧版 master-roadmap（2026-12-14）曾归档于 `archive/`（该目录已被 .gitignore 排除并清理）；
  现行文档见 `GPCP_RTL/docs/master-roadmap.md`
- `GPCP_RTL/docs/performance-timeline.md`
- `GPCP_RTL/docs/generality-matrix.md`
- `GPCP_RTL/docs/operator-catalog.md`
- `docs/DEV-ITERATION-FLOW.md`
- `docs/PERF-BOTTLENECK-METHODOLOGY.md`

---

> **本计划的唯一成功标准**：一年后，一个陌生人拿到仓库，能在一天内复现"多制式 PHY 的端到端加速比 + pJ/bit + 覆盖矩阵"三张表，并相信这些数字。
>
> **v3 的额外成功标准**：每个进入整链性能评估的 workload，`coverage_share ≥ 60%`；每个算子都能在覆盖账本里找到它的 E0/E1/E2 证据链。

---

## 9. v3.2 证据更新（2026-12-25，P1 执行中）

> 本节只更新**已实测**的事实与目标校准，不改变 v3.1 的阶段骨架。

### 9.1 三轨进展

| 轨道 | v3.1 起点 | 当前 | 证据 |
|---|---|---|---|
| H | H2 | **H2**（保持） | E0 7/7 PASS（320.3 s）；整链 smoke 1,102,257 拍；LDPC 42/42 层 |
| C | C0 | **C1（4 核）** | `tools/gen_slice_kernel.py`；scrllr16 + QPSK/16QAM/64QAM 已接入产品构建；`tiled-ops` PASS；cycles ≥1.00× 手写 |
| B | B1–B2 | **B2** | 位域 E2 **1.85×**（563,888 vs 1,043,082）；E1 37 个微基准 |

**P1 出口的三轨目标（H2/C1/B2）已达成；最大差距 1 级，规则满足。**

### 9.2 P1.1 LDPC 稳态证据（校准）

- 正式基线 `run-wlbench-ldpc-iter`：**82,868 拍/iter**（array 40,197，msg gather+scatter ~42.7k）。
- profile（`run-wlbench-ldpc-prof`）：稳态增量 **89,764**（含 rdcycle 打点）；构成：
  - gather **27,099（30.2%）** + scatter **28,089（31.3%）**；
  - kernel 6,579（7.3%）；层内 host 12,940（14.4%）；硬判决+flush 6,157（6.9%）。
- 结论：**msg 搬运是 LDPC 的唯一大杠杆**；L1 16-bit msg 压缩是达到 ≤60k 的必要条件。
- L2（去 signpack）实测 **93,219**（+10.4k）→ 否决，保留 signpack。

### 9.3 P2 FFT 目标校准

- 当前 W1 [2]+[9] = **351,163 拍**；fx 子阶段 f[0]+f[2]+f[4] = **208,943（76%）**，阵列 kernel 仅 8,659（3.2%）。
- 同算法 A/B：CPU FFT8 比 CGRA 慢 **90k 拍**（FFT 段 1.26×），但整链只差 8.8% → **换核不是 P2 杠杆**。
- 建议 P2 目标改为：基线 `[2]+[9] ≤ 280k`、冲刺 `≤ 200k`，`150k` 仅作 stretch；详见 `docs/history/P2-FFT-PRECHECK.md`。

### 9.4 P1.3 位域 E2 排序

- E2 实测：CRC 4.31×、QAM map 3.88×、demap 1.89×，但 LDPC encode/RM/加扰/LLR 解扰仍 1.00×。
- 因此 P3 位域小批优先攻 **LLR 解扰（114k）与 rate matching（24.5k）**，不再优化已 4× 的 CRC。


---

## 10. v3.3 执行状态（2026-12-25 凌晨快照）

> 本节只记录已发生的执行结果，不改变 v3.1 的阶段骨架。

### 10.1 P1 出口（已达成）

| 出口项 | 目标 | 实际 | 证据 |
|---|---|---|---|
| 三轨 | H2/C1/B2 | **H2/C1/B2** | `docs/history/THREE-TRACK-P1.md` |
| strict same-binary A/B | 前置门 | **2.959×**（CGRA 1,102,257 vs CPU 3,261,592） | `docs/history/P1.0c-SAMEBIN-AB.md` |
| C1 生成器 | ≥5 核 | 4 核（scrllr16/QPSK/16QAM/64QAM），≥1.00× 手写 | `docs/history/P1.2-C1-GENERATOR.md` |
| 位域 E2 | A/B 表 | **1.85×**（563,888 vs 1,043,082） | `docs/history/P1.3-BITDOMAIN.md` |
| 标准向量 | 至少 LDPC 编码 | **BG1/BG2 × Zc20/64，8/8 逐位一致** | `docs/history/logs/P1.3-ldpc-stdvectors.log` |
| LDPC 稳态 | ≤60k/iter | ❌ 82,868（L1 未完成） | `docs/history/P1.1-LDPC-BACKLOG.md` |

### 10.2 P2 预研（P2.0 已执行）

- FFT 胶水微优化：倒数表 **−6,659 拍（−0.60%）**，逐位一致；
- maxabs 合并、core `O3`、全局 `-finline-functions` 均为负收益；
- 结论：P2 必须做结构改动（整数输入路径 / 4 符号批量 / 中间级下沉）；v3.5 调研后目标
  改为 `[2]+[9] ≤250k` 基线、`≤160k` 冲刺（R2）。详见 `docs/history/P2.0-FFT-GLUE.md`、`docs/history/CGRA-FFT-SURVEY.md`。

### 10.3 下一步（按优先级，2026-12-25 05:00 更新）

1. **P2-RTL 已立项**（2026-12-25 08:00 用户决策：继续 FFT，允许改 RTL）：
   P2.2a/b 纯软件下沉均负收益（+83.7k / +44.4k），转 `docs/history/P2-RTL-PLAN.md` **v2**；
   外部调研（`docs/history/CGRA-FFT-SURVEY.md`）修正 R2 为"8 tile/符号全流水"、BFP 升为必做；
   先做 P2.R0 微架构定义（含 W64 常量账本）与软件原型，再决定 R1/R2；
2. **P1.1-L1** msg 压缩（需全 kernel base 重排，专门排期 0.5–1 天；
   已提供 `tools/check_ldpc_kernel_map.py` 防布局漂移）；
3. **P3**：EQ/demap（[5] 69.8k）与 LLR 解扰（[6b] 38.5k）为下一批确定可下沉项；
4. P1.4 / P4：BG1 译码、LTE Turbo 全链、标准外部向量。
