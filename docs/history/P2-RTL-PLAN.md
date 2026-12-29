# P2-RTL 计划：FFT 正收益下沉（2026-12-25 立项，v2 调研后修订）

> 前置事实：`docs/history/P2.0-FFT-GLUE.md`、`docs/history/P2-DECISION.md`、**`docs/CGRA-FFT-SURVEY.md`（v2 新增）**。
> 当前基线：W1 整链 **1,102,257 拍**；FFT 段 **[2]+[9] = 347,069 拍**；
> 其中主机胶水 `f[0]+f[2]+f[4] = 204,739`（59%），阵列 kernel 约 46k（13%），
> AGU 往返约 19–28k（6–8%）。
>
> 上一轮结论：**不改 RTL 时，FFT 中间级下沉没有正收益**——
> P2.2a（逐 16 点）**+83.7k**、P2.2b（cmul16x8 单次搬运）**+44.4k**。
> 本轮起 **允许修改 RTL**，目标是把三个根因分别消除，而不是继续在主机 C 里绕。
>
> **v2 修订（2026-12-25 08:45，08:58 依 RTL 复核纠正）**：外部调研（`docs/CGRA-FFT-SURVEY.md`）后
> 修正了架构事实、升级了一条方案等级、收紧了两档目标：
> 1. **事实修正 A**：每 tile SPAD 共 **128 字（2 bank × 64）**，但数据区实际是 **64 字/页**
>    （bank 双缓冲）；64 点复数需 128 字数据，会占满全部 SPAD，无 W64/常量池、无下一符号
>    缓冲——**"单 tile 放一个 64 点 FFT"工程上不可行**，R2 重写为"8 tile/符号全流水"；
> 2. **事实修正 B（08:58 纠正）**：tiled top 的 IMEM 是 **每 tile 512 行**（`imem[0:511]`、
>    9 位 PC）；`cgra_pkg` 的 2048 行是共享架构常量，不适用于 tiled。**"IMEM 512→1024 行"
>    的担忧成立**，保留为 R2 前置检查（FFT64 微码链 ≤512 行，超了拆链或扩 IMEM）；
> 3. **方案升级**：BFP/SCALE 由"先软件 kernel、RTL 可选"改为 **R1 必做硬件微操作**
>    （专用 FFT 的 BFP 是 SQNR 75dB 与省面积的来源，也是我们 f[2] 107k 的主因）；
> 4. **目标收紧**：R1 `≤250k`（冲刺 220k）、R2 `≤160k`（stretch 120k）；
> 5. **R0 新增**：W64 常量资源账本 + 数据顺序图（bit-reversal 位置）+ SPAD 容量核算。

## 0. 外部对标（只用于校准，不写进验收门）

| 参照 | 数值 | 对我们的含义 |
|---|---:|---|
| 专用 64 点 FFT（802.11a/n/p，0.13–0.18µm） | **48–71 周期/符号** | 专用硬件下限；我们阵列 kernel 约 300 拍/符号（差 4–6×），含胶水约 12k 拍（差 170×） |
| 专用 5G BFP FFT（28nm） | 128–4096 点 SQNR>75 dB | BFP 是必做项，不是可选项 |
| CGRA vs ASIC FFT（1024 点 65nm，DRRA） | 能效差 3.45×，EDP 好 ≥10.9× | 通用性成本可接受，叙事有据 |
| 工业 LTE FFT CGRA | 39.94 GOPS/W vs ASIC 63.84；面积效率 107.57 vs 90.91 GOPS/mm² | CGRA 面积效率可反超 ASIC |
| CGRA 配置预取（多级缓存协同专利） | FFT 负载 1.55× | 支持 R1 描述符/定序器方向 |

## 1. 根因（按优先级）

| 根因 | 当前表现 | 为什么软件绕不过去 |
|---|---|---|
| **H1 主机填充/回读** | f[0] 输入扫描+转置 59,074；f[4] 输出缩放 38,389 | 每个符号 64 点都要 double→int 转换与 `[word][tile]` 转置；AGU 只在"主机准备好 RAM 缓冲"后搬运 |
| **H2 中间级在主机** | f[2] 中间旋转+BFP 107,276 | 8 group × 8 复乘 + 逐组 2^k BFP 全在主机；P2.2a/b 试图下沉，但主机准备输入的成本吃掉了阵列收益 |
| **H3 每次 run 的 AGU 配置/轮询** | f[5]+f[7] 19,421；P2.2b 额外 +44k | 每符号多次 gather/scatter，每次 setup + poll；没有"整段 FFT 流水"硬件调度 |
| **H4 旋转因子/常量无预算（v2 新增）** | W64 共 32 复点 = 64 字；每 tile 常量区 32 字/页（双页 64 字） | 原计划没写 W64 放哪；若每 tile 都要放全表则放不下，必须按 k0 组切分到 per-tile 常量 bank |
| **H5 数据顺序未显式化（v2 新增）** | 输入自然序 → `[word][tile]` 转置（`i&7`, `i>>3`）→ stage1 → mid → stage2 → 输出自然序 | 转置目前在主机 C 逐点写；R1/R2 必须把地址生成搬进 AGU，否则 f[0] 省不掉 |

## 2. 方案

### R1：FFT 流水描述符 + 零主机填充 + 硬件 BFP/SCALE（主方案，必做）

**一句话**：给 CGRA 增加一个 **FFT 专用描述符/定序器**，让
`输入转置 → stage1 8点FFT → 中间级 8复乘+BFP → stage2 8点FFT → 输出缩放`
在一个硬件序列里跑完，主机只负责首尾各一次数据搬运。

具体 RTL 改动（目标文件 `GPCP_RTL/rtl/cgra/cgra_top_tiled.sv` / `cgra_pkg.sv`）：

1. **新增 FFT 描述符寄存器组（0x0580 起）**
   - 字段：`src_ram` / `dst_ram`、`n_symbols`、`stage1_row/cycles`、
     `mid_row/cycles`、`stage2_row/cycles`、`scale_row/cycles`、
     `lane_stage1/2/mid/scale` 的 lane 表基址（4 个槽位）、`ctrl.start/done/error`；
   - 语义：启动后硬件按 `gather→stage1→scatter→gather(mid)→mid→scatter→...` 自动执行，
     完成置 done；主机轮询一次而不是每符号多次；
   - **v2 增补**：描述符增加 `sym_stride`（符号间地址跨步）与 `tile_base`（本符号使用
     tile 0..7 还是 8..15），支持描述符内双符号乒乓；`n_symbols` 最大 29（TX+RX 一轮链）。
2. **AGU 增加 "tile 置换 + 多 lane 槽 + 自动重载" 支持**
   - 现有 0x0420 lane 表 32 项已够（stage1 16 + mid 32 + stage2 16 + scale 16，分槽重载）；
   - 新增 `lane_table_base` 选择位和 `auto_reload`，让定序器在阶段间切换表而不写 MMIO；
   - 新增 `src_ram` / `dst_ram` 两个基址寄存器，阶段间只改基址，不重写整表；
   - **v2 增补**：`gather` 支持 **bit-reversal / stride-8 地址模式**（对应文献的地址 FIFO
     思路，把 f[0] 的 `[word][tile]` 转置做进 AGU），新增 `addr_mode` 字段（0=线性、
     1=stride8 转置、2=bitrev-64）。
3. **BFP（v2：从"可选"升级为必做）**
   - 新增 `wl_tslice_bfp16` 软件内核 **作为算术参考**，同时新增 **`FFT_BFP` tile 微操作**：
     输入 8 个复点（16 个 int32），输出 `mb → sh = 13-bitlen(mb)` 与 8 个左移结果，
     逐组共享指数（文献：逐级迭代共享指数 + 银行家舍入）；
   - 微操作占 1 个 uop 槽，周期目标 ≤40 拍/组（8 组/符号 = 320 拍）；
   - 保留 `sh` 数组（每符号 8 个 byte），供 scale 阶段用；与现有主机 BFP **逐位一致**
     （`sh = 13 - bitlen(mb)`，mb 为组内 max|re|,|im|）。
4. **输出缩放（v2：从"可选"升级为必做）**
   - 新增 **`FFT_SCALE` tile 微操作**：输入 8 个 int32 + 每 tile 一个 Q16 比例 `g`，
     输出 8 个 int32（`(int64)v*gq + 32768) >> 16`，与现有 `gq = g*2^28` 路径逐位一致）；
   - `g = (inverse ? 1.0 : 64.0)/sc * 2^-sh`，`sc = 8192/maxabs`，由定序器预计算成
     Q16 常量写入常量 bank（每符号 8 组 × 1 字 = 8 字）。

> 说明：R1 **不改变 64 点 FFT 的 8×8 分解方式**，只把现有 stage1/mid/stage2 三段的主机
> 胶水搬进硬件调度与 tile ALU；算术保持 Q13/Q15 定点，目标是**逐位一致**。

**预期收益（v2 收紧）**：
- 消除 f[0]/f[2]/f[4] 的绝大部分主机时间（约 180–200k）；
- stage1/mid/stage2 的 AGU 往返合并为按符号一次的硬件序列（约 −10–15k）；
- 新增硬件执行成本约 10–20k（BFP/scale/调度）；
- **目标 `[2]+[9]` 250k ± 10k（冲刺 220k），W1 约 0.98–1.01M 拍**。

### R2：FFT64 全流水模式（v2 重写；原"单 tile"方案作废）

**一句话**：把 `ph_fft64_fx_core2` 的整条软件流程做成 **IMEM 常驻微码链**，
8 个 tile 处理一个符号的 64 点 FFT（每 tile 一个 8 点 FFT 组），16 tile 同时跑
2 个符号；主机只在首尾各搬一次 128 字。

**事实依据（v2，08:58 依 RTL 复核）**：
- 每 tile SPAD 共 **128 字（2 bank × 64）**；逻辑地址 0..63 是数据区（bank 可双缓冲），
  64..127 是常量池（固定 bank1）。64 点复数 = 128 字数据，会占满全部 SPAD，
  **没有 W64/常量池、也没有下一符号的缓冲**——原"单 tile"方案工程上不可行；
- reMORPH 的 `3M+41 ≤ DM` 公式：DM=64 字/页时 M=8 复点（16 字）余量充足，M=64 不可能；
- 现行 core2 的布局（`tile = i&7`，每 tile 16 字）已经是正确且唯一的映射，
  R2 只需把"主机调用 4 次内核"变成"硬件一次跑完整条链"。

具体做法：
1. **IMEM 常驻微码链**：`stage1(fft8×8 tile) → mid(cmul16x8 + BFP×8组) → stage2(fft8×8 tile)
   → scale(8 tile)` 编译成 ≤32 个 uop 的 0x0540 微任务链（LDPC 大层链已有 21 uop 先例）；
   **前置检查**：tiled 每 tile IMEM 只有 **512 行**（9 位 PC），整条链（含 fft8/cmul/bfp/scale
   内核 + 调度 uop）必须 ≤512 行；超了先拆成两条微任务链（stage1|mid 与 stage2|scale），
   仍不够再评估 IMEM 扩到 1024 行（成本 +PPA）；
2. **常量预装**：每个 tile 的常量池（逻辑地址 64..127，64 字）预装自己那组 W64
   （k0 固定的 8 个复点 = 16 字）、Q16 比例（8 字）、BFP 阈值/预留（40 字）；
3. **双符号乒乓**：符号 A 用 tile 0..7，符号 B 用 tile 8..15；描述符 `tile_base` 切换；
   数据区 64 字/页 × 2 页 = 每 tile 可同时持有一个符号的 stage1 与 stage2 数据；
4. **输入直通（可选 stretch）**：若上游 TX 映射 kernel 能直接写 SPAD（零主机拷贝），
   则 f[0] 完全消失；否则保留一次 128 字 DMA。

**预期**：`[2]+[9] ≤160k`，W1 ≤0.90M；若输入直通 + W 生成器优化做得好可到 ≤120k（stretch）。

### R2-alt：专用 FFT 引擎（可选，仅当 R2 达不到 200k 时评估）

借鉴 CREMA/DRRA2 的"由 CGRA 模板生成专用 FFT 加速器"路线：在现有 tile 阵列旁加
一个 **FFT64 专用数据通路**（AGU + W 生成器 + 8 个基 4 蝶形 + BFP 单元），
复用 tile 的复乘器；类似 Xilinx XAPP1356 在 AI Engine 阵列中按块配置 FFT 的做法。
- 优点：可到 64 点 48–71 周期量级（专用硬件水平）；
- 代价：面积可能超 R1 的 +3%，需单独预算（+10–20%）；与"通用 CGRA"叙事有张力，
  只在 R2 失败时作为论文对比项。

## 3. 工作包与排期

| 编号 | 内容 | 产出 | 预计 |
|---|---|---|---|
| **P2.R0** | 架构/微架构定义、周期模型、**W64 常量账本 + 数据顺序图 + SPAD 容量核算**、契约 v0.2.0 | `docs/history/P2-RTL-SPEC.md`、`docs/contracts/arch.yaml` 更新、周期预算表 | 3–5 天 |
| **P2.R1** | FFT 描述符 + 定序器 + AGU 多槽/bitrev + **BFP/SCALE 硬件微操作** | RTL diff + `wlbench_fft_bm` E2 基准 | 2–3 周 |
| **P2.R2** | FFT64 全流水微码链（8 tile/符号 × 2 符号，IMEM 常驻） | `wl_tslice_fft64_chain` + E1 微基准 | 2–3 周 |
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

### G1 性能门（E2 FFT 子系统；v2 收紧）
- R1：`[2]+[9] ≤ 250k`（基线门）；冲刺 `≤ 220k`；
- R2：`≤ 160k`；stretch `≤ 120k`；
- **每符号 FFT 成本**（扣除 CP/卷积等约 78k 后的 FFT 核心 / 29 符号）：
  R1 ≤6k 拍/符号，R2 ≤2.8k 拍/符号；
- 必须同时报 `f[0..4]` 和 AGU/kernel 分项，不允许只报总数；
- 与 §0 的"专用 64 点 48–71 周期"对标只作报告注脚，不作 gate。

### G2 整链门（E3，同二进制）
- W1 整链：R1 `≤ 1.01M`；R2 `≤ 0.90M`；
- strict same-binary A/B 的 FFT 开关位新增 `bit2`（R1）/`bit3`（R2），
  同一 ELF 可切，"FFT CGRA vs FFT CPU"单独成表；
- 不回归：LDPC/WiFi/位域 A/B 保持。

### G3 PPA 门
- R1（控制+ALU）：面积增加 **≤3%**，fmax 不低于 **500 MHz**；
- R2（微码链+常量重排，无新增大硬件）：面积增加 **≤5%**，fmax 不低于 **500 MHz**；
- R2-alt（若启用）：面积增加 **≤15%**，fmax 不低于 **500 MHz**，单独出报告；
- 综合：`synth -noabc` + nangate45 2ns，OpenSTA 结果写入 `docs/reports/P2.R-PPA.md`；
- 若 PPA 超限，先回退到 R1 的纯调度方案，不硬上 R2。

## 5. 测试与基准

1. **E0**：`wl_tslice_fft64` 黄金向量（16 tile 各 1 个符号，Q13 输入），
   与现有 `ph_fft64_fx_core2` 参考逐位对比；`wl_tslice_bfp16` 16 个输入/16 个输出向量；
   **新增 `wl_tslice_scale16` 逐位向量**（含 sh=0..12 全档）。
2. **E1**：新 `run-fft64` 微基准（cycles/符号、array_util、装载/常量开销）；
   **新增 BFP/SCALE 微操作的单独周期表**（≤40 拍/组目标）。
3. **E2**：`tools/wlbench_fft_bm.c`（1 slot × 14 符号 × 64 点，CPU/tiled/RTL 三模式），
   输出 `[2]+[9]`、f[0..4]、AGU 分项；入口 `run-wlbench-fft`。
4. **E3**：`run-wlbench-cgra-samebin-ab` 增加 FFT 路径开关位；跑 W1/W2 两列。
5. **回归**：每次 RTL 改动后必须跑
   `run-wlbench-tiled-ops`、`run-wlbench-ldpc-layers`、`run-wlbench-wifi-ldpc`、
   `run-wlbench-cgra-tiled-smoke`；全绿才允许进下一步。

## 6. 风险与回退（v2 更新）

| 风险 | 概率 | 影响 | 应对 |
|---|---|---|---|
| FFT 描述符/定序器 RTL 引入时序违例 | 中 | fmax < 500MHz | 定序器独立时钟域/简单 FSM；先做 R1 控制逻辑再考虑 R2 |
| BFP 与现有逐位不一致 | 中 | 功能 golden 失败 | 先做纯软件 `wl_tslice_bfp16` 验证，再 RTL 替换；保留旧路径 |
| **W64/常量池容量不足** | 中 | R1/R2 需要重排常量 | R0 先做资源账本；每 tile 常量池 64 字，只需 W64 子表 16 字 + Q16 比例 8 字，余量 40 字；不足时改用共享 W ROM |
| **IMEM 512 行不够放 FFT64 微码链** | 高 | R2 需要拆链或扩 IMEM | R0/R2 前先实测内核行数（fft8/cmul/bfp/scale + 调度 uop）；超 512 行先拆两条微任务链，再评估 IMEM 1024 行（成本 +PPA） |
| 面积超 R1 +3% | 中 | PPA 论文数据难看 | R1 控制逻辑先做；R2 只加微码，不加硬件；R2-alt 单独预算 |
| 与 LDPC/WiFi 争 IMEM/AGU | 中 | 回归红 | 每次 RTL 改动跑全套 E0/E1；FFT 描述符使用独立 lane 槽 |
| 主机侧 BFP 缓存一致性（新） | 低 | 结果错 | BFP 全在 tile 内完成，不落主机；每符号结束时统一写回 8 个 sh 字节 |

## 7. 最先做的 4 件事（P2.R0 开始；v2 增加第 4 件）

1. 在 `docs/history/P2-RTL-SPEC.md` 写清楚：FFT 描述符字段、AGU 新语义（含 addr_mode）、
   BFP/SCALE 微操作时序、双符号乒乓；
2. **W64 常量资源账本**：每 tile 常量池（逻辑地址 64..127，64 字）= W64 子表 **16 字**
   （本 tile 对应 k0 的 8 个复点）+ Q16 比例 **8 字**（8 组 × 1 字）+ BFP 阈值/预留 **40 字**；
   输出一张"tile × k0 → 常量地址"表；
3. **数据顺序图**：输入自然序 → `[word][tile]` 转置 → stage1 → mid → stage2 → 输出自然序，
   标出每一步的地址生成器（AGU addr_mode=1/2）与 bit-reversal 发生位置；
4. 在 `docs/contracts/arch.yaml` 增补 instruction/AGU 字段，版本从 0.1.0 → 0.2.0；
   同步 `bench_ladder.yaml` 增加 `run-fft64` / `run-wlbench-fft`。

## 8. 决策点（v2 更新 + R1c 实测 10:20 + R1d-0 10:45）

> **R1c 实测结论**：cmul16x8 + AGU 直通的中间级下沉整链 **+11,400 拍**
> （f[2] +6,750）→ 否决；原"主机准备 → AGU → 阵列 → AGU → 主机"路径的
> `≤250k` 目标不成立。详见 `docs/reports/P2.R1c-CMUL8.md`。
>
> **R1d-0 修正（2026-12-25 10:45）**：复核 RTL 发现现行 AGU 只有 RAM↔SPAD
> 两个方向，跨 tile 必过 RAM 是**实现限制而非物理限制**；每 tile 已有专用 DMA
> 读口、16:1 读 mux、写使能，补 `addr_mode=2` SPAD shuffle 即可。8×8 复转置
> **67 拍（R1d-1 实测 66 拍）** vs 经 RAM ~456 拍。R2 全流水恢复可行性：串行 165.1k，双符号乒乓
> **158.4k**。**R2-alt 专用引擎降为备选**。详见 `docs/reports/P2.R1d-AGU-SHUFFLE.md`。

- **P2.R1d-1 结束（2026-12-25，已完成）**：`run-fft-shuffle` PASS（8×8 复转置
  66 拍、4×4 18 拍、乒乓链式逐字一致）；PPA **337,090µm²（+1.83% vs 331,033）/
  fmax 507.62MHz**，项目 +3% 门与 ≥500MHz 门均 PASS；
- **P2.R2 开始前**：确认 R1d-1 PASS + 微码链 uop 数 ≤32 + **内核总行数 ≤512 行** +
  常量布局 + 双符号乒乓调度可实现；
- **P2.R2 结束**：若 ≤160k 达成，P2 收口；若只到 200k+，R2-alt 进入评估（需重新做面积预算）。

## 9. 与外部调研的对应关系（索引）

| 本计划条目 | 调研依据 |
|---|---|
| R1 描述符/定序器 | `CGRA-FFT-SURVEY.md` §2.7、§3.2、§5（工业 CGRA 配置预取 1.55×） |
| R1 BFP/SCALE 必做 | §2.5（专用 FFT BFP SQNR 75dB）、§3.3 |
| R1 AGU bitrev/stride 模式 | §2.4（ADRES 混洗嵌入、XPP 地址 FIFO、reMORPH vcp/hcp） |
| R2 8 tile/符号 | §2.2（reMORPH 3M+41 公式）、§2.6（DRRA 存储扩展） |
| W64 常量账本 | §2.3（reMORPH 运行时重载、DRRA2 W 生成器、Liu&Liu CORDIC） |
| R2-alt 专用引擎 | §4.2（CREMA 小 4–5×快 4×、DRRA2 AGU+W 生成器+蝶形） |
| 目标 250k/160k | §4.1（64 点 48–71 周期专用下限，校准而非照搬） |
