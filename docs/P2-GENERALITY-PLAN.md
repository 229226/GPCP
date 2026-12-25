# P2.G 通用性优先专项计划（v1.0）

> **决策（2026-12-25 19:34，用户）**：不做算子专用 RTL 深化；先把 CGRA 做得通用一点，有什么不够的先提升整体通用性；专用化以后再讨论。
> 依据：`docs/development-plan-2027.md` v3.9。现状：P2.R2.2 已完成，但 `G_BFP` 属算子专用配置，封存为参考，不作为通用基线。

## 0. 原则

1. **架构通用、算子专用**：RTL 只加跨算子共性机制；单个算子的技巧留在 kernel / 库 / 可选扩展里。
2. **先测量、后扩 ISA**：每个新 op 必须来自 held-out blocker 统计，且至少服务 2 个算子族或 2 类测试，不凭直觉加指令。
3. **双基线记账**：通用基线（默认配置）与专用扩展（`G_BFP` 等）分开报数，论文主表只用通用基线。
4. **可回归**：每个新 op 必须有 E0/E1 向量、cgracc 支持、全量回归；任何一项缺失不得进基线。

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
- **存储/ABI**：指针/数组地址模型、跨 tile 数据视图、常量池管理——`docs/TECH-DEBT.md` D5 的 held-out 0/9 主因。
- **控制**：循环/分支限制、函数调用、寄存器压力。
- **数据宽度**：int8/int16 SIMD、32×32 乘法、饱和语义。
- **工具链**：cgracc 对未支持 op 的处理、IMEM/SPAD 布局分配（例如 row383 手工放置）。

## 3. 阶段与门

### G0 通用性审计（3–5 天）

- 建立 held-out 函数集 **30–50 个**：位域（CRC/加扰/pack）、DSP（FIR/dot/clip）、矩阵（matvec/小矩阵）、通信（FFT/LDPC/EQ 片段）、控制类；包含现有 9 个编译失败样例。
- 用 cgracc 逐个编译，记录通过/失败与 blocker 分类：`ISA-missing` / `memory-model-ABI` / `control-flow` / `width-type` / `compiler-bug`。
- 产出 `docs/reports/P2.G0-GENERALITY-AUDIT.md` + CSV（每个 blocker 带最小复现）。
- **门**：每个 blocker 有复现；给出基线编译成功率与 Top-10 blocker 排序。

### G1 ISA v2 定义（1 周）

- 按 blocker 频次×影响排序候选 op：优先 `SHR/SHL 变量移位`、`CLZ`、`ABS`、`SAT`、`SELECT`，再评估 byte permute / MULH。
- 编码方案二选一：**op 4→5 bit**（`target_tiled.yaml` 已写 `op_bits: 5`，RTL 4-bit 是已知口径差）或 **escape 前缀**；给出面积/时序估算。
- 定义每个 op 的语义（含负数舍入/饱和）与 cgracc 映射规则；起草 `arch.yaml` v0.4.0。
- **门**：候选 op 集覆盖 ≥70% 的 ISA 类 blocker；预估面积 ≤+5%、fmax ≥500MHz；无语义歧义。

### G2 RTL + cgracc 实现（2–3 周）

- `cgra_pe_p3.sv` / `cgra_pkg.sv` 实现新 op 与译码；cgracc emitter/后端支持；每 op 加 E0 定向向量。
- **门**：新 op E0 全过；E0 7/7；全量回归 bit-exact；PPA 不退化（面积/频率按 G1 预算）。

### G3 通用核迁移验证（1–2 周）

- **BFP 纯 CGRA kernel**：只用通用 `MAX/ABS/CLZ/变量移位` 在每 tile 内实现 16 字归一化，与 `G_BFP` 对比 cycles/面积；目标 ≤1.15×（若超过，记录为“专用扩展候选”，不直接回退）。
- 另选 1 个 LDPC 或 FIR kernel 用新 op 重写，验证跨算子收益。
- **门**：2 个参考核 bit-exact；给出“通用基线”的 FFT 链拍数；形成 G_BFP 去留决策备忘。

### G4 通用性验收（1 周）

- 重跑 held-out 全集；更新 `COVERAGE-MATRIX-P1.md`、`generality-matrix.md`、TRUTH。
- 目标：P2.G 出口 held-out 编译成功率 **≥40%**（P4 前 ≥70%）；blocker 分类清零或登记技术债。
- **门**：报告 + 数据 + 无新增 one-off RTL。

## 4. 度量（唯一口径）

| 指标 | 含义 | P2.G 出口 |
|---|---|---|
| held-out compile rate | 冻结函数集一次编译通过率 | ≥40%（P4 ≥70%） |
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
