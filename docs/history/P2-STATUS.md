# P2 进度表（FFT 族）

> 计划：`docs/DEVELOPMENT-PLAN-2027.md` v3.4；专项：`docs/history/P2-RTL-PLAN.md` **v2**；预研：`docs/history/P2-FFT-PRECHECK.md`、`docs/history/P2.0-FFT-GLUE.md`；**外部调研：`docs/CGRA-FFT-SURVEY.md`**。
> **2026-12-25 08:00 用户决策：继续 FFT 正收益下沉，允许修改 RTL。**
> **2026-12-25 08:45 调研后修订：R2 改为"FFT64 全流水（8 tile/符号）"（原"单 tile"事实错误）；BFP/SCALE 升级为 R1 必做；R1 目标 250k、R2 目标 160k。**
> **2026-12-25 10:36 用户确认纯 CGRA 路线；R1d-0 完成：AGU 新增 addr_mode=2 SPAD shuffle，跨 tile 转置不再经 RAM。**
> **2026-12-25 19:34 用户决策（v3.9）：不做算子专用 RTL 深化，先补 CGRA 通用性；P2.R2.2 的 G_BFP 封存为“专用扩展参考”（默认关闭），转入 `docs/history/P2-GENERALITY-PLAN.md` P2.G 专项。**

| 编号 | 任务 | 状态 | 证据 | 备注 |
|---|---|---|---|---|
| P2.0 | FFT 胶水诊断 + 微优化 | ✅ 完成 | `docs/history/P2.0-FFT-GLUE.md` / `docs/reports/logs/P2.0a-fft-glue-profile.log` | 倒数表 −6,659 拍（−0.60%），逐位一致；maxabs 合并 / O3 / inline 均否决 |
| P2.1 | TX 输入整数化（Q12 直存） | ❌ 原型否决 | `docs/history/P2.0-FFT-GLUE.md` §2.8 | 功能 PASS，但整链 +2.9k（噪声内）；f[0] −3.3k 被段间波动抵消 |
| P2.2 | 4 符号批量 / 中间级下沉 | ❌ P2.2a/b 均否决 | `docs/history/P2.0-FFT-GLUE.md` §2.6/§2.7 | P2.2a（逐 16 点）+83.7k；P2.2b（cmul16x8 单次搬运）+44.4k；结论：需零拷贝+BFP 下沉的架构级改造，不在本轮 |
| **P2.R0** | RTL 微架构定义 + 软件原型（含 **W64 常量账本 + 数据顺序图 + SPAD 容量核算**） | ✅ 完成（2026-12-25） | `docs/history/P2-RTL-SPEC.md` v1.0、`docs/reports/P2.R0-fft-cycle-model.md`、`docs/reports/data/P2.R0-tile-map.json`、`docs/contracts/arch.yaml` v0.2.0 | 周期模型 R1 保守 243.6k / R2 158.4k；tile 映射 SNR 62.6–68.8 dB PASS；arch/bench 契约同步 |
| **P2.R1** | FFT 描述符/定序器 + AGU 多槽/bitrev + **BFP/SCALE 硬件微操作（必做）** | 🟡 R1a/R1b 完成；**R1c 负结果否决** | `docs/reports/P2.R1a-KERNELS.md`、`P2.R1b-RTL.md`、`P2.R1c-CMUL8.md` | R1a：cmul16x8 129 拍；BFP/SCALE 必须 RTL；R1b：0x0700 骨架 PASS、E0 7/7、PPA +0.32%；**R1c：cmul16x8+AGU 直通整链 +11,400（f[2] +6,750）→ 否决**；`≤250k` 目标不成立 |
| **P2.R1d** | **AGU SPAD shuffle（tile→tile，纯 CGRA 跨 tile 重排）** | ✅ **R1d-0/R1d-1 完成**（2026-12-25） | `docs/reports/P2.R1d-AGU-SHUFFLE.md`、`P2.R1d-0-shuffle-model.md`、`P2.R1d-1-RTL.md`、`docs/history/P2-RTL-SPEC.md` v1.1、`docs/contracts/arch.yaml` v0.3.0 | 8×8 复转置 **66 拍**（4×4 18 拍）；乒乓链式逐字 PASS；PPA 337,090µm²（+1.83%）/ fmax 507.62MHz；`run-fft-shuffle` PASS |
| **P2.R2.0** | **FFT64 全流水软件原型（stage1→copy→shuffle→cmul→stage2）** | ✅ **完成（2026-12-25）** | `docs/reports/P2.R2.0-PIPELINE.md`、`GPCP_RTL/sw/soc/bench/wl_fft_pipeline_bm.c` | **8 符号 512 复点（1024 字）bit-exact diff=0**；数据面 995 拍/2 符号；`run-fft-pipeline` PASS；host 串链 53.7k/批 |
| **P2.R2.1** | **0x0540 阶段表 + shuffle uop + 12 条微程序（一笔描述符/批）** | ✅ **完成（2026-12-25）** | `docs/reports/P2.R2.1-CHAIN.md`、`GPCP_RTL/sw/soc/bench/wl_fft_chain_bm.c`、`docs/history/P2-RTL-SPEC.md` §5.5 | **8 符号 512 复点 bit-exact diff=0**；分段自检全 0；链核心 **1047 拍/2 符号**；PPA 336,502µm²（+1.65%）/ 507.62MHz；`run-fft-chain` PASS |
| **P2.R2.2** | **29 符号整链接入 + BFP 硬件 + 主机胶水压缩** | ✅ **完成（2026-12-25）** | `docs/reports/P2.R2.2-PIPELINE.md`、`docs/reports/logs/P2.R2.2-profile.log`、`GPCP_RTL/sw/soc/bench/wl_fft_chain_bm.c` | **[2]+[9] 151,126 拍 ≤160k（−56.96%）**；smoke 296/296、整链 906,518；BFP 移位回读 diff=0；tiled-phy-ops 833ppm；PPA 346,133µm²（+4.56%）/ 531.84MHz；samebin 3.502×。**专用参考，已封存；G_BFP 将收进 `CGRA_DSP_EXT`（默认关闭，G2 实施）** |
| **P2.R2-alt** | 专用 FFT 引擎（仅 R2 达不到 200k 时评估） | ⬜ | — | 需单独面积预算（+10–20%） |
| **P2.R3** | 集成 + E0/E1/E2 + 综合/STA | 🟡 证据随 R2.2 具备 | `docs/reports/P2.R2.2-PIPELINE.md` | E0 7/7、PPA/STA 已完成；报告可归档，不再单独跑 R2.3 |
| **P2.R4** | E3 + W1/W2 主表 + 收口 | ⏸ 暂停 | — | 转 P2.G 通用性专项；专用配置不入主表 |
| **P2.G0** | 通用性审计（held-out 48 函数 + blocker 分类） | ✅ **完成（2026-12-25）** | `docs/reports/P2.G0-GENERALITY-AUDIT.md` / `.csv` / `.json` | **22/48 = 45.8%**；existing 4/17 (24%)，new 18/31 (58%)；主要 blocker：MEMORY-* 10 > CONTROL-* 4 > ANALYSIS-* 3 > ISA-* 7 |
| **P2.G1** | 通用能力定义（存储/ABI 优先 + ISA v2） | ✅ **完成（2026-12-25）** | `docs/history/P2.G1a-MEMORY-ABI.md`、`docs/history/P2.G1b-ISA-V2.md`、`docs/reports/P2.G1a-T6.md`、`P2.G1b-ISA.md` | G1a T1–T6 + **G1b ISA v2（ABS/变量移位/CLZ/POPCNT/BSWAP/OR，5-bit op bit46）**；held-out **35/48 = 72.9%**；E0 208/208；pytest 11F/222P 基线不变 |
| **P2.G2** | RTL + cgracc 实现与回归 | ✅ **ISA v2 完成（2026-12-25）** | `docs/history/P2.G1b-ISA-V2.md`、`docs/reports/P2.G1b-REGRESSION.md` | E0 `run-isa-v2` PASS 208/208；tiled-ops/smoke/LDPC/WiFi/phy-ops/fft-chain 全 PASS；pytest 11F/222P 基线不变；PPA **240,043 cells / 361,966µm²（vs R2.2 +4.57%）/ 543.61MHz（WNS +0.1605ns）** |
| **P2.G3** | 通用核迁移（BFP16 纯 CGRA / FIR8 运行期增益跨算子） | ✅ **完成（2026-12-26）** | `docs/reports/P2.G3-KERNELS.md`、`run-bfp16-pure`、`run-fir8-var` | BFP16 纯 CGRA **136/136 PASS**、**286 拍/批**（67+219）vs `G_BFP` 277/278（**1.03× ≤1.15×**）；FIR8 运行期增益：旧 ISA 不可编译 → ISA v2 **190 拍**、**1024/1024 PASS**；通用基线 FFT 链核心 **1333 拍/2 符号**（1047+286，vs 专用 1324 +0.68%）；**`G_BFP` 默认关闭（封存 `CGRA_DSP_EXT`）** |
| **P2.G4** | 通用性验收（held-out ≥60%） | ✅ **完成（2026-12-26）** | `docs/reports/P2.G4.md` / `.csv` / `.json` | 重跑冻结 48 函数 **35/48 = 72.9%**（门 ≥60% PASS，G0 基线 45.8%）；覆盖矩阵（`COVERAGE-MATRIX-P1.md` §5、`generality-matrix.md` §3.2）与 TRUTH C-21 已更新 |
| P2.3 | FFT E2 子系统 A/B | ⬜ | — | 独立 `wlbench_fft` 载体待建 |
| P2 出口 | `[2]+[9] ≤250k`（R1）/ `≤160k`（R2）；冲刺 120k | ✅ 专用 R2.2 配置 151,126（参考）；**通用基线链核心 1333 拍/2 符号** | `docs/TRUTH.md` P-28/P-29 | 基线 351,163；冲刺 120k 未达；专用配置不入通用主表；通用基线（G_BFP 关闭）见 P-29 |

## 当前口径

- `[2]+[9]` 基线（P1.0a）：351,163 拍；
- P2.0 后：**347,069 拍**；
- v2 目标：R1 250k（冲刺 220k）/ R2 160k（stretch 120k）；
- **R0 周期模型（2026-12-25）**：R1 理想 152.2k / 保守 243.6k；R2 理想 90.5k / 保守 158.4k
  → 与目标吻合（余量 2.6%/1.0%）。见 `docs/reports/P2.R0-fft-cycle-model.md`。
- **R1a/R1b（2026-12-25）**：cmul16x8 129 拍；BFP/SCALE 实验确认必须 RTL；0x0700
  描述符骨架 PASS（`run-fft-desc`）；E0 增量复跑 331.3s / 7 门 PASS。
- **R1c（2026-12-25）**：cmul16x8 + AGU 直通中间级实测整链 **1,113,657（+11,400）**、
  `f[2]` **114,026（+6,750）** → 否决；三次中间级下沉（P2.2a/b/R1c）均负收益，
  与 `docs/history/P2-DECISION.md` 选项 B 一致。
- **R1d-0（2026-12-25 10:45）**：确认现行 AGU 只做 RAM↔SPAD；新增 `addr_mode=2`
  **SPAD shuffle**（复用每 tile raddr3 读口 + 16:1 读 mux + dma_we_oh 写口，仅加
  一级旁路寄存）。8×8 复转置 **67 拍**→模型；R2 含两处转置后串行 165.2k，
  双符号乒乓重叠后 **158.4k**，160k 可守住但无余量。见 `P2.R1d-0-shuffle-model.md`。
- **R2.0（2026-12-25 12:45）**：FFT64 全流水软件原型 PASS（4 批×2 符号，512 复点
  （1024 字）bit-exact diff=0）；数据面 **995 拍/2 符号**（fft8 172+AGU copy 258+shuffle 264+
  cmul 129+fft8 172）；host 串链 53.7k/批。下一步 R2.1 用 0x0540 硬件串链。
- **R1d-1（2026-12-25 11:20）**：RTL 实测 **8×8 复转置 66 拍、4×4 18 拍**，
  乒乓 A→B→A 逐字 diff=0；`run-fft-shuffle` PASS；PPA **337,090µm²（+1.83%）/
  220,609 cells / fmax 507.62MHz**，面积门 +≤3%、fmax ≥500MHz 均 PASS。
  见 `docs/reports/P2.R1d-1-RTL.md`。
- **R2.2（2026-12-25 18:40）**：FFT64 全流水整链接入。新增 **BFP 硬件**（G_BFP：
  17 拍并行 max + 1 拍算 sh + 260 拍流水移位，0x05E0..0x05EC 回读移位量）与
  **W64 int16 钳位修正**（32768→32767，修 cmul n0=0 符号翻转）；cmul 微码固定
  IMEM **row 383**。主机侧压胶水：静态 32 项 lane 表/常驻 stage+uop、8-lane 两遍
  gather/scatter、maxabs fmax.d 无分支、RX 输入 8× 展开、TX 直接写 CP 缓冲、
  L==3 卷积特化 2× 展开、输出缩放展开。结果：**`[2]+[9]` 151,126（[2] 93,471 +
  [9] 57,655）**，vs P1.0a 351,163 **−56.96%**；整链 smoke **906,518**（−17.8%）、
  296/296；BFP 移位回读全 0 diff；tiled-phy-ops FFT8 833 ppm；E0 7/7 419.8s；
  samebin **3.502×**（906,518 vs 3,174,816）。PPA **346,132.8µm²（+4.56%）/
  226,839 cells / fmax 531.84MHz（WNS +0.1197ns）**。见 `docs/reports/P2.R2.2-PIPELINE.md`。
- **G3（2026-12-26）**：通用核迁移验证。BFP16 纯 CGRA（`wl_tslice_bfp16_max` 67 拍
  + `wl_tslice_bfp16_apply` 219 拍 = 286 拍/批，16 tile 并行）**136/136 PASS**，
  vs `G_BFP` 277/278 拍 = **1.03× ≤1.15×**；跨算子 FIR8 运行期增益（SHRV）旧 ISA
  拒绝（`运行期位移量 [0,15] 无法特化`）→ ISA v2 **190 拍、1024/1024 PASS**；
  **通用基线 FFT 链核心 = 1047 + 286 = 1333 拍/2 符号**（vs 专用 1324 +0.68%）；
  **G_BFP 去留：默认关闭，封存 `CGRA_DSP_EXT` 可选参考**。见
  `docs/reports/P2.G3-KERNELS.md`。

## 决策备忘（2026-12-25）

- P2.2a/b 均否决；当前架构 FFT 天花板约 347k；
- **08:45 外部调研后（08:58 依 RTL 复核纠正）**：R1 方向（描述符/定序器）有工业先例；BFP 升级为必做；R2 的"单 tile"假设被推翻（每 tile 128 字 SPAD，数据区 64 字/页，64 点复数占满全部 SPAD 无 W/双缓冲空间），改为 8 tile/符号全流水；**IMEM 每 tile 512 行（9 位 PC），R2 前必须检查微码链行数**。详见 `docs/CGRA-FFT-SURVEY.md` §0/§5。
- **10:30 用户选择纯 CGRA 路线**：R2-alt 专用引擎降为备选；改走 **R1d AGU shuffle**。
  RTL 核对确认"跨 tile 必过 RAM"只对现行 AGU 成立——gather 源/scatter 目的都是 AXI
  地址；但每 tile 已有专用 DMA 读口、16:1 读 mux、写使能，补 `addr_mode=2` 即可
  tile→tile。**P2 的 160k 目标恢复可行性**，前提是 R1d-1 实测 ≤80 拍/转置。

## 验收入口（2026-12-25）

```bash
bash tools/p2_accept.sh            # 已有 profile 日志：FFT gate + same-bin + TRUTH/LADDER
python3 tools/check_fft_gate.py docs/reports/logs/P2.0-final-profile.log --baseline 351163 --target 160000 --strict-target
```

- `check_fft_gate.py` 解析 `[2]+[9]` 与 f[0..4] 子阶段，输出相对 351,163 基线的 Δ 与目标判定；
- 当前 **151,126 / 目标 160,000（已达成，余量 8,874 拍）**；`p2_accept.sh` 已加
  `--target 160000 --strict-target`，PASS 表示 R2.2 目标达成且 samebin/TRUTH/LADDER 全过。
- **R2.1（2026-12-25 13:50）**：0x0540 阶段表（0x055C/0x0560..0x05DF）+ shuffle uop
  （uop[15:13] 选表、uop[12]=1 进 G_SHUF）实现；12 条微程序一笔描述符跑完
  2 符号（fft8→copy→4×shuffle→cmul→fft8）。`run-fft-chain` PASS：4 批×2 符号
  512 复点 bit-exact、分段自检全 0、链核心 **1047 拍/2 符号**。PPA 336,502µm²
  （+1.65% vs 331,033）/ fmax 507.62MHz。关键坑：fft8 的 16 字 spill 区
  39..54 → 新增 `wl_tslice_cmul16x8_w64m`（W64 22..37、舍入读 data[38]），
  其 emit 行 129 与 fft8 重叠，手工装到 IMEM row200。