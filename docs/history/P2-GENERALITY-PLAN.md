# P2.G 通用性优先专项计划（v1.0）

> **决策（2026-12-25 19:34，用户）**：不做算子专用 RTL 深化；先把 CGRA 做得通用一点，有什么不够的先提升整体通用性；专用化以后再讨论。
> 依据：`docs/DEVELOPMENT-PLAN-2027.md` v3.9。现状：P2.R2.2 已完成，但 `G_BFP` 属算子专用配置，封存为参考，不作为通用基线。

## 0. 原则

1. **架构通用、算子专用**：RTL 只加跨算子共性机制；单个算子的技巧留在 kernel / 库 / 可选扩展里。
2. **先测量、后扩 ISA**：每个新 op 必须来自 held-out blocker 统计，且至少服务 2 个算子族或 2 类测试，不凭直觉加指令。
3. **双基线记账**：通用基线（默认配置）与专用扩展（`G_BFP` 等）分开报数，论文主表只用通用基线。
4. **可回归**：每个新 op 必须有 E0/E1 向量、cgracc 支持、全量回归；任何一项缺失不得进基线。

## 0.1 G0 审计结果（2026-12-25，已执行）

> 报告：`docs/reports/P2.G0-GENERALITY-AUDIT.md` / `.csv` / `.json`；工具：`tools/p2g0_generality_audit.py`。
> 冻结集：**48 函数**（17 个既有库函数 + 31 个新增能力探针）；当前 **22/48 = 45.8%** 可直接编译为 kernel。
> 按来源：existing **4/17 (24%)**，new **18/31 (58%)**；按类别：matrix 4/4、control 4/5、dsp 6/10、comm 5/14、bitfield 3/15。
> **主要 blocker 排序：MEMORY-* 10 个 > CONTROL-* 4 个 > ANALYSIS-* 3 个 > ISA-* 7 个**（ISA 只占约 27% 的失败）。
> 结论：G1 必须先修**存储/ABI 模型**（i16/u8 数组、全局表动态索引、指针索引、运行期 shape），再补 ISA；否则加变量移位/CLZ 也只能解锁少数核。
> 因基线已 45.8%，G4 出口目标由原 ≥40% 上调为 **≥60%**（P4 仍 ≥70%）。
> **G1a 原型（T1–T6，2026-12-25）**：i8/i16 GEP、`load i16`、`trunc i32→i8`、hostgen i8* 已落地；`__builtin_assume` 区间识别 + `wl_map_*` 位下标契约；`--shape` 静态特化完成。复测 **29/48 = 60.4%**（+14.6pp），bitfield 6/15、comm 8/14、dsp 7/10；证据 `docs/reports/P2.G1a-PROTOTYPE.md` / `P2.G1a-T5.md` / `P2.G1a-T6.md`。
> **G1b ISA v2（2026-12-25）**：5-bit op（bit46）+ 7 条通用指令（ABS/SHLV/SHRV/CLZ/POPC/BSWAP/OR）已落地；E0 `run-isa-v2` **208/208**；held-out **35/48 = 72.9%**（G1a 60.4%，+12.5pp），6 个 ISA blocker 函数全部转绿；证据 `docs/history/P2.G1b-ISA-V2.md`、`docs/reports/P2.G1b-REGRESSION.md`。

## 1. 现有 RTL 资产分类

| 资产 | 性质 | 处置 |
|---|---|---|
| tiles / SPAD / PE 阵列 / AGU gather-scatter-burst | 通用基础 | 保留 |
| AGU `addr_mode=2` SPAD shuffle（tile→tile） | **通用**（任意跨 tile 置换/转置） | 保留；补边界用例与文档 |
| 0x0540 阶段表 + uop 微序列 | **通用**控制机制 | 保留；把 BFP 位（uop[3]）改成扩展位，机制本身不绑定 FFT |
| 0x0700 FFT 描述符骨架 | FFT 专用控制 | 冻结为可选，不再扩展 |
| `G_BFP`（R2.2） | 算子专用数值单元 | 收进 `CGRA_DSP_EXT`（默认关闭）；G3 用通用指令重写 BFP 后决定去留 |
| `wl_tslice_cmul16x8_w64m` / IMEM row383 | FFT kernel + 放置 hack | kernel 留 FFT 库；row383 由 cgracc 分配器修复（工具链通用问题） |
| `wl_tslice_fft8` 等 FFT 微码 | 软件 kernel | 保留为 FFT 库 |
| `wl_phy.c` FFT 串链 | FFT host glue | 保留为 FFT 库；抽通用 DMA/描述符 API |

## 2. 待审计的通用性缺口（G0 证实并排序）

- **ISA**：变量移位（寄存器控制）、CLZ/bitlen、ABS、饱和加/减、比较/选择、字节/位打包、乘高位（MULH）。
- **存储/ABI**：指针/数组地址模型、跨 tile 数据视图、常量池管理——`docs/history/TECH-DEBT-LEGACY-2026-12-25.md` D5 的 held-out 0/9 主因。
- **控制**：循环/分支限制、函数调用、寄存器压力。
- **数据宽度**：int8/int16 SIMD、32×32 乘法、饱和语义。
- **工具链**：cgracc 对未支持 op 的处理、IMEM/SPAD 布局分配（例如 row383 手工放置）。

## 3. 阶段与门

### G0 通用性审计（3–5 天）

- 建立 held-out 函数集 **30–50 个**：位域（CRC/加扰/pack）、DSP（FIR/dot/clip）、矩阵（matvec/小矩阵）、通信（FFT/LDPC/EQ 片段）、控制类；包含现有 9 个编译失败样例。
- 用 cgracc 逐个编译，记录通过/失败与 blocker 分类：`ISA-missing` / `memory-model-ABI` / `control-flow` / `width-type` / `compiler-bug`。
- 产出 `docs/reports/P2.G0-GENERALITY-AUDIT.md` + CSV（每个 blocker 带最小复现）。
- **门**：每个 blocker 有复现；给出基线编译成功率与 Top-10 blocker 排序。

### G1 通用能力定义（1–2 周，按 G0 排序分两条线）

**G1a 存储/ABI 模型（优先，约占失败 50%）**：
- i16/u8 数组的 load/store 与扩展（`load i16`、`ptrtoint i8*`、`trunc i32→i8`）；
- 全局常量表的动态索引（`s_ax_*` 表，需范围分析/`--cases` 或表复制到 SPAD）；
- 指针/索引模型（结构体字段、参数数组外的 GEP）；
- 运行期 shape 的静态特化（`--cases`/shape 参数，或明确拒绝并给诊断）。

**G1b ISA v2（约占失败 27%）**：
- 按 G0 频次：`ABS`（3 例）、`变量移位`（1）、`CLZ`（1）、`POPCNT`（1）、`BSWAP`（1）；再评估 `SAT`/`SELECT`/byte permute/MULH。
- 编码方案二选一：**op 4→5 bit**（`target_tiled.yaml` 已写 `op_bits: 5`，RTL 4-bit 是已知口径差）或 **escape 前缀**；给出面积/时序估算。
- 定义语义（含负数舍入/饱和）与 cgracc 映射；起草 `arch.yaml` v0.4.0。

- **门**：G1a 方案覆盖 ≥70% 的 MEMORY/ABI 类 blocker；G1b 覆盖 ≥70% 的 ISA 类 blocker；预估面积 ≤+5%、fmax ≥500MHz；无语义歧义。

**G1b 结果（2026-12-25，已完成）**：7 条通用指令全部落地；E0 208/208；
held-out **35/48 = 72.9%**（+12.5pp vs G1a），6 个 ISA blocker 函数全部转绿；
面积 vs R2.2 **+4.57%**（≤+5%），fmax **543.61MHz**（≥500MHz）。证据
`docs/history/P2.G1b-ISA-V2.md`、`docs/reports/P2.G1b-REGRESSION.md`。

### G2 RTL + cgracc 实现（2–3 周）

- `cgra_pe_p3.sv` / `cgra_pkg.sv` 实现新 op 与译码；cgracc emitter/后端支持；每 op 加 E0 定向向量。
- **门**：新 op E0 全过；E0 7/7；全量回归 bit-exact；PPA 不退化（面积/频率按 G1 预算）。

**G2 结果（2026-12-25，ISA v2 部分）**：7 条新 op 在 RTL/cgracc 全链路落地，E0
`run-isa-v2` 208/208；全量回归（tiled-ops/smoke/LDPC/WiFi/phy-ops/fft-chain）PASS；
PPA 240,043 cells / 361,966 µm² / 543.61 MHz（+4.57%，≤+5%；fmax ≥500MHz）。
证据 `docs/history/P2.G1b-ISA-V2.md`、`docs/reports/P2.G1b-REGRESSION.md`。

### G3 通用核迁移验证（1–2 周）

- **BFP 纯 CGRA kernel**：只用通用 `MAX/ABS/CLZ/变量移位` 在每 tile 内实现 16 字归一化，与 `G_BFP` 对比 cycles/面积；目标 ≤1.15×（若超过，记录为“专用扩展候选”，不直接回退）。
- 另选 1 个 LDPC 或 FIR kernel 用新 op 重写，验证跨算子收益。
- **门**：2 个参考核 bit-exact；给出“通用基线”的 FFT 链拍数；形成 G_BFP 去留决策备忘。

**G3 结果（2026-12-26，已完成，PASS）**：`docs/reports/P2.G3-KERNELS.md`
- **BFP16 纯 CGRA**（`wl_tslice_bfp16_max` 67 拍 + `_apply` 219 拍 = **286 拍/批**，
  16 tile 并行，仅 ABS/MAX/CLZ/SHLV/SHRV）：8 批 **136/136 PASS**；vs `G_BFP`
  277/278 拍 = **1.03× ≤ 1.15×**（专用面积 +9,631 µm² 可省）。
- **跨算子 FIR**（`wl_tslice_fir8_var`，输出右移量 `data[24]&15` 运行期 / SHRV）：
  旧 ISA（临时去掉 7 条 ISA v2 op 的 target）**0 内核**（`运行期位移量 [0,15] 无法特化`）
  → ISA v2 **190 拍 / 2 段**、**1024/1024 PASS**（固定 `>>12` FIR8 182 拍，+4.4%）。
- **通用基线 FFT 链核心**：1047 + 286 = **1333 拍/2 符号**（vs 专用 `G_BFP` 1324，
  +0.68%）；整链 `[2]+[9]` 通用化接入留待后续。
- **`G_BFP` 去留**：差距 1.03× < 15% → 默认关闭，封存 `CGRA_DSP_EXT` 可选参考。

### G4 通用性验收（1 周）

- 重跑 held-out 全集；更新 `COVERAGE-MATRIX-P1.md`、`generality-matrix.md`、TRUTH。
- 目标：P2.G 出口 held-out 编译成功率 **≥60%**（G0 基线 45.8%；P4 前 ≥70%）；blocker 分类清零或登记技术债。
- **门**：报告 + 数据 + 无新增 one-off RTL。

**G4 结果（2026-12-26，已完成，PASS）**：`docs/reports/P2.G4.md` / `.csv` / `.json`
- 重跑冻结 48 函数：**35/48 = 72.9%**（G0 45.8% → G1a 60.4% → G1b/G4 72.9%），
  门 ≥60% 达标；分项 bitfield 9/15、comm 9/14、control 4/5、dsp 9/10、matrix 4/4；
  existing 8/17、new 27/31。
- 剩余 13 失败主 blocker：CONTROL 非结构化控制流 6、ANALYSIS-Q 区间未知 2、SHAPE 1、
  MEMORY 全局指针 1、RESOURCE 路由中转区 1、OTHER 1、ANALYSIS-Q 格式 1（记入技术债）。
- 覆盖矩阵已更新：`docs/history/COVERAGE-MATRIX-P1.md` §5、`GPCP_RTL/docs/generality-matrix.md` §3.2；
  TRUTH 新增 C-21（P2.G4）与 P-29（通用基线 FFT 链核心 1333 拍）。
- 无新增 one-off RTL（RTL 维持 G1b ISA v2：240,043 cells / 361,966 µm² / 543.61 MHz）。

## 4. 度量（唯一口径）

| 指标 | 含义 | P2.G 出口 |
|---|---|---|
| held-out compile rate | 冻结函数集一次编译通过率 | **≥60%**（基线 45.8%；P4 ≥70%） |
| blocker count by class | ISA/ABI/控制/宽度/工具 | 每类有清单与复现 |
| op reuse | 每个新 op 被 ≥2 个算子族使用 | 100% |
| area/fmax | nangate45 / 2 ns | ≤+5% / ≥500MHz |
| regression | E0 全绿 + 既有核 bit-exact | 100% |

## 5. 与现行计划的关系

- **P2.R2.2 封存**：`[2]+[9]` 151,126 与 3.502× 保留为“专用扩展参考”，不计入通用基线；R2.3 的 E0/PPA 证据随 R2.2 已具备；R2.4 暂停。
- **P2.G 插在 P3 前**：先把通用编译能力做上来，再谈 EQ/demap 等新算子下沉。
- **专用化再讨论**：G3 之后若通用 BFP kernel 与 `G_BFP` 差距 >15%，再单独评估是否保留 DSP 扩展；不提前扩大专用硬件。

## 6. 风险

| 风险 | 应对 |
|---|---|
| ISA 扩展改动 IMEM 编码，影响全部 kernel | G1 做编码方案对比 + G2 全量回归；宁可用 escape 前缀也不破坏既有 64-bit slot |
| 每 PE 加桶形移位器面积/频率 | 16 个 PE（不是 256）；先综合估算，超预算则改为共享辅助单元 |
| held-out 集设计偏差 | G0 冻结用例；包含外部风格函数与现有失败样例 |
| 通用 BFP 比专用慢 | 目标 ≤1.15×；超过则记录数据，专用化以后再讨论 |
