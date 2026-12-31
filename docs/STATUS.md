# GPCP 项目状态总览（2026-12-31）

> 一页纸看全项目。**当前主指标（双口径整链 / 5 项利用率 / 最大可优化点 / 本轮状态）以
> `docs/PROGRESS-PANEL.md` 为准**；本文只做状态汇总与入口。数值来源见面板与所列报告。

## 1. 阶段状态

| 阶段 | 状态 | 入口 |
|---|---|---|
| P0 口径/账本/阶梯/契约 | ✅ 完成（2026-12-24） | `tools/p0_accept.sh`；`docs/history/` 历史归档 |
| P1 基线 + LDPC + C1 + B2 | ✅ 完成（2026-12-25） | `tools/p1_accept.sh` |
| P2 FFT 族（R2.2 封存为专用参考）+ P2.G 通用性（held-out 35/48 = 72.9%） | ✅ 完成（2026-12-25） | `tools/p2_accept.sh` |
| P3 EQ/demap/位域（coverage 91.6%） | ✅ 完成（2026-12-25） | `docs/history/reports/P3-FINAL-REPORT.md` |
| P4 多制式（NR/LTE/WiFi 整链下沉） | ✅ 完成（2026-12-28） | `docs/history/reports/P4-FINAL-REPORT.md` |
| **S0–S6 SoC 级编译器**（Workload IR → MemPlan → 搬运代价/生成 → 调度/运行时 → DSE → 校准与验证闭环） | ✅ 完成（2026-12-30/31） | `docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`、各 `S*.md` |
| **C4–C7 编译器轮**（FFT4096 burst / Viterbi 非 pair / LDPC post burst / 行组派发计划） | ✅ 完成（2026-12-31） | `C4-FFT4096-BURST.md` … `C7-RG-DISPATCH.md` |

## 2. 当前基线（DDR4-3200 M 档，双口径）

| 整链 | 实测拍数（含仿真 / 实际运行） | CPU 基线（同源码） | 加速比 | 证据 |
|---|---|---:|---:|---|
| NR 整链（tiled-smoke 296 字） | 1,294,787（C10 同树 A/B 基线 1,338,711）/ 实际运行口径未重采 | 7,667,147（同源码 CPU-only） | 5.92×（含仿真） | `docs/reports/C10-SCRATCH-DMA.md`；双口径明细沿用 `docs/reports/NIGHT-RUN-STATE.md`、P4.75 |
| LTE 整链（PDSCH） | 3,536,504 / 3,536,500（剔除 4） | 20,290,447 | 5.74× | `docs/reports/C4-FFT4096-BURST.md` |
| WiFi 整链（11be） | 685,285 / 685,285（剔除 0） | 2,615,388 | 3.82× | `docs/reports/C7-RG-DISPATCH.md` |

- 整链硬件利用率（整链归一化，C7/LTE C4/NR P4.72）：NR 5.23% / 99.72% / 8.73% / 3.12% / 7.85%；
  LTE 10.31% / 99.30% / 9.02% / 5.11% / 12.34%；WiFi 5.17% / 99.30% / 68.0% / 3.96% / 68.19%
  （列序：CGRA / CGRA 运行中 / AGU / 总线带宽 / 总线事务；实际运行口径）。
- PPA（`cgra_top_tiled`，P4.72 综合+OpenSTA；C4–C7 无 RTL，PPA 不变）：
  **241,222 cells / 362,723.98 µm² / 525.81 MHz**（WNS +0.0982 ns，≥500 MHz）。
  证据 `docs/history/data/P4.72-synth_stat.txt`、`docs/reports/CHAIN-LEVEL-BASELINE.md`。
- 技术债：`docs/reports/TECH-DEBT.md` 12 条（open 8 / closed 4）；编译器缺口账本 `docs/reports/COMPILER-BACKLOG.md`（CB-14 等 done）。

## 3. 编译器（cgracc）能力速览

- held-out 35/48 = 72.9%；tiled emit 核 62；覆盖矩阵 26✅/31。
- 搬运规划：`xfer.plan_pairs`（FFT256 stage3 / FFT4096 L3 / Viterbi pm）、`layout` 6 变体、
  `ldpc_rg` 三码长 LDPC 表 + post 模式 + 派发计划；校准回灌（`configs/calibration.json`）。
- 路线图：`docs/reports/COMPILER-ROADMAP.md`（C0–C4）、`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`（S0–S6）。
- 下一轮优化方向：**WiFi**（Viterbi 单拍 AGU 213,453、FFT256 stage1 scatter 129,676 需 H-06 硬件批准；
  LDPC 剩 25.6k 残余派发；H-07 解锁小 tiles 组 burst）。

## 4. 入口

| 想了解 | 文件 |
|---|---|
| 进度面板（四段完整版） | `docs/PROGRESS-PANEL.md` |
| 文档导航 | `docs/INDEX.md` |
| 基准条目库（P0–P3 基线详表） | `docs/TRUTH.md` |
| 文件规则与审计 | `AGENTS.md` §5 / `tools/check_layout.py` |
