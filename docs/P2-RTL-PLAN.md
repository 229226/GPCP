# P2-RTL 计划：FFT 正收益下沉（2026-12-25 立项）

> 前置事实：`docs/P2.0-FFT-GLUE.md`、`docs/P2-DECISION.md`。
> 当前基线：W1 整链 **1,102,257 拍**；FFT 段 **[2]+[9] = 347,069 拍**；
> 其中主机胶水 `f[0]+f[2]+f[4] = 204,739`（59%），阵列 kernel 约 45k（13%），
> AGU 往返约 19k（6%）。
>
> 上一轮结论：**不改 RTL 时，FFT 中间级下沉没有正收益**——
> P2.2a（逐 16 点）**+83.7k**、P2.2b（cmul16x8 单次搬运）**+44.4k**。
> 本轮起 **允许修改 RTL**，目标是把三个根因分别消除，而不是继续在主机 C 里绕。

## 1. 根因（按优先级）

| 根因 | 当前表现 | 为什么软件绕不过去 |
|---|---|---|
| **H1 主机填充/回读** | f[0] 输入扫描+转置 59,074；f[4] 输出缩放 38,389 | 每个符号 64 点都要 double→int 转换与转置；AGU 只在"主机准备好 RAM 缓冲"后搬运 |
| **H2 中间级在主机** | f[2] 中间旋转+BFP 107,276 | 8 group × 8 复乘 + BFP 全在主机；P2.2a/b 试图下沉，但主机准备输入的成本吃掉了阵列收益 |
| **H3 每次 run 的 AGU 配置/轮询** | f[5]+f[7] 19,421；P2.2b 额外 +44k | 每符号多次 gather/scatter，每次 setup + poll；没有"整段 FFT 流水"硬件调度 |

## 2. 两条 RTL 方案（先 R1，R2 可选）

### R1：FFT 流水描述符 + 零主机填充（主方案，必做）

**一句话**：给 CGRA 增加一个 **FFT 专用描述符/定序器**，让
`stage1 8点FFT → 中间级 8复乘+BFP → stage2 8点FFT → 输出缩放`
在一个硬件序列里跑完，主机只负责首尾各一次数据搬运。

具体 RTL 改动（目标文件 `GPCP_RTL/rtl/cgra/cgra_top_tiled.sv` / `cgra_pkg.sv`）：

1. **新增 FFT 描述符寄存器组（0x0580 起）**
   - 字段：`src_ram` / `dst_ram`、`n_symbols`、`stage1_row/cycles`、
     `mid_row/cycles`、`stage2_row/cycles`、`scale_row/cycles`、
     `lane_stage1/2/mid/scale` 的 lane 表基址（4 个槽位）、`ctrl.start/done/error`；
   - 语义：启动后硬件按 `gather→stage1→scatter→gather(mid)→mid→scatter→...` 自动执行，
     完成置 done；主机轮询一次而不是每符号多次。
2. **AGU 增加 "tile 置换 + 多 lane 槽" 支持**
   - 现有 0x0420 lane 表 32 项已够（stage1 16 + mid 32 + stage2 16 + scale 16，分槽重载）；
   - 新增 `lane_table_base` 选择位和 `auto_reload`，让定序器在阶段间切换表而不写 MMIO；
   - 新增 `src_ram` / `dst_ram` 两个基址寄存器，阶段间只改基址，不重写整表。
3. **BFP（先软件 kernel，RTL 可选）**
   - 先新增 `wl_tslice_bfp16`：输入 16 个 int32（8 复点），计算
     `mb=max|re|,|im|`、`sh=13-bitlen(mb)`，输出 16 个左移结果；
   - 用 cgracc 生成；若 kernel 行数 ≤512 且 E1 达标，**不新增 tile ALU 微操作**；
     只有 kernel 开销超过 5k/符号时才加 `FFT_BFP` 硬件微操作。
4. **输出缩放（先软件 kernel，RTL 可选）**
   - 先新增 `wl_tslice_scale16`：输入 8 个 int32 + 每 tile 一个 Q16 比例 `g`，
     输出 8 个 int32；替代 f[4] 的 per-bin double 乘；
   - 同样由 cgracc 生成；TX 侧统一 `q*2^-12` 转 double（或保留 Q12 到 CP/卷积，
     见 P2.R1 验收）。

> 说明：R1 **不改变 64 点 FFT 的分解方式**，只把现有 stage1/mid/stage2 三段的
> 主机胶水搬进硬件调度与 tile ALU；算术保持 Q13/Q15 定点，目标是**逐位一致**。

**预期收益**：
- 消除 f[0]/f[2]/f[4] 的绝大部分主机时间（约 180–200k）；
- stage1/mid/stage2 的 AGU 往返合并为按符号一次的硬件序列（约 −10–15k）；
- 新增硬件执行成本约 15–25k（BFP/scale/调度）；
- **目标 `[2]+[9]` 260k ± 10k，W1 约 1.00–1.03M 拍**。

### R2：FFT64 单 tile 模式（冲刺方案，可选）

**一句话**：每个 tile 的 128 字 SPAD 正好放一个 64 点复数 FFT（re[64]+im[64]），
16 tile 并行处理 16 个符号；用一个新的 `wl_tslice_fft64` 内核（或专用 FFT64 引擎）
一次算完，彻底取消中间级的主机/AGU 往返。

- 首选软件生成 `wl_tslice_fft64`（C 循环 + 固定 Q13/Q15），先看 IMEM 行数；
- 若超过 512 行：RTL 选项是 **IMEM 深度 512→1024 行**（或加第二 bank），
  或加一个共享的 FFT64 蝶形引擎（复用 tile 复乘器）；
- **预期**：`[2]+[9]` ≤160k，W1 ≤0.92M；若引擎做得好可到 ≤120k（stretch）。

## 3. 工作包与排期

| 编号 | 内容 | 产出 | 预计 |
|---|---|---|---|
| **P2.R0** | 架构/微架构定义、周期模型、契约 v0.2.0 | `docs/P2-RTL-SPEC.md`、`docs/contracts/arch.yaml` 更新、周期预算表 | 3–5 天 |
| **P2.R1** | FFT 描述符 + 定序器 + AGU 多槽；BFP/SCALE 先软件 kernel | RTL diff + `wlbench_fft_bm` E2 基准 | 2–3 周 |
| **P2.R2** | FFT64 内核（先软件；超 512 行再扩 IMEM/引擎） | `wl_tslice_fft64` + E1 微基准 | 2–3 周（可选） |
| **P2.R3** | 集成、功能回归、综合/OpenSTA | E2 A/B 表 + PPA 报告 | 1–2 周 |
| **P2.R4** | E3 整链 A/B、文档、决策 | W1/W2 主表 + `P2-RTL-REPORT.md` | 1 周 |

> 总计：R1 path **6–8 周**；R2 追加 **2–3 周**。按你之前给的每周投入
> （20–30h）可把上下限放宽 20%；时间盒到 P2 总 10–12 周。

## 4. 验收门（必须同时满足）

### G0 正确性门
- E0 全绿：`run-wlbench-tiled-ops`（含新增 FFT64/BFP 向量）、`run-wlbench-ldpc-layers`、`run-wlbench-wifi-ldpc`；
- 新 FFT 路径与现有 Q12 结果**逐位一致**（首选）；若 R2 算法变化，必须有
  `--fx-phy` 容差门 + SNR≥64 dB / EVM≤0.063%；
- `check_stub_contract.py` / `check_ldpc_kernel_map.py` 全 PASS。

### G1 性能门（E2 FFT 子系统）
- R1：`[2]+[9] ≤ 280k`（基线门）；冲刺 `≤ 250k`；
- R2：`≤ 180k`；stretch `≤ 150k`；
- 必须同时报 `f[0..4]` 和 AGU/kernel 分项，不允许只报总数。

### G2 整链门（E3，同二进制）
- W1 整链：R1 `≤ 1.03M`；R2 `≤ 0.95M`；
- strict same-binary A/B 的 FFT 开关位新增 `bit2`（R1）/`bit3`（R2），
  同一 ELF 可切，"FFT CGRA vs FFT CPU"单独成表；
- 不回归：LDPC/WiFi/位域 A/B 保持。

### G3 PPA 门
- R1（控制+ALU）：面积增加 **≤3%**，fmax 不低于 **500 MHz**；
- R2（若扩 IMEM/FFT 引擎）：面积增加 **≤15%**，fmax 不低于 **500 MHz**；
- 综合：`synth -noabc` + nangate45 2ns，OpenSTA 结果写入 `docs/reports/P2.R-PPA.md`；
- 若 PPA 超限，先回退到 R1 的纯调度方案，不硬上 R2。

## 5. 测试与基准

1. **E0**：`wl_tslice_fft64` 黄金向量（16 tile 各 1 个符号，Q13 输入），
   与现有 `ph_fft64_fx_core2` 参考逐位对比；`wl_tslice_bfp16` 16 个输入/16 个输出向量。
2. **E1**：新 `run-fft64` 微基准（cycles/符号、array_util、装载/常量开销）。
3. **E2**：`tools/wlbench_fft_bm.c`（1 slot × 14 符号 × 64 点，CPU/tiled/RTL 三模式），
   输出 `[2]+[9]`、f[0..4]、AGU 分项；入口 `run-wlbench-fft`。
4. **E3**：`run-wlbench-cgra-samebin-ab` 增加 FFT 路径开关位；跑 W1/W2 两列。
5. **回归**：每次 RTL 改动后必须跑
   `run-wlbench-tiled-ops`、`run-wlbench-ldpc-layers`、`run-wlbench-wifi-ldpc`、
   `run-wlbench-cgra-tiled-smoke`；全绿才允许进下一步。

## 6. 风险与回退

| 风险 | 概率 | 影响 | 应对 |
|---|---|---|---|
| FFT 描述符/定序器 RTL 引入时序违例 | 中 | fmax < 500MHz | 定序器独立时钟域/简单 FSM；先做 R1 控制逻辑再考虑 R2 |
| BFP 与现有逐位不一致 | 中 | 功能 golden 失败 | 先做纯软件 `wl_tslice_bfp16` 验证，再 RTL 替换；保留旧路径 |
| IMEM 行数不够放 FFT64 | 高 | R2 需要扩 IMEM | 先软件生成并统计行数；超 512 行走 1024 行选项 |
| 面积超 15% | 中 | PPA 论文数据难看 | R1 控制逻辑先做；R2 作为可选 |
| 与 LDPC/WiFi 争 IMEM/AGU | 中 | 回归红 | 每次 RTL 改动跑全套 E0/E1；FFT 描述符使用独立 lane 槽 |

## 7. 最先做的 3 件事（P2.R0 开始）

1. 在 `docs/P2-RTL-SPEC.md` 写清楚：FFT 描述符字段、AGU 新语义、BFP/SCALE 微操作时序；
2. 用现有软件模型验证 **tile 映射**：`tile t = k0 + 8*s`，stage1/mid/stage2 共用同一
   tile 顺序；先不写 RTL，用 `wl_tslice_cmul16x8` + 32 lane AGU 做 E2 原型；
3. 在 `docs/contracts/arch.yaml` 增补 instruction/AGU 字段，版本从 0.1.0 → 0.2.0；
   同步 `bench_ladder.yaml` 增加 `run-fft64` / `run-wlbench-fft`。

## 8. 决策点

- **P2.R0 结束**：若软件原型证明 `[2]+[9]` 可 ≤280k，则进 R1；否则转 P3；
- **P2.R1 结束**：若 ≤280k 达成，R2 只作为 stretch；若 R1 只到 300k+，再评估是否做 R2；
- **P2.R2 开始前**：确认 IMEM 行数与面积预算；不满足则回退 R1 结果。
