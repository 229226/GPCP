# GPCP 进度面板（文档维护版）

> 更新：2027-01-01 15:42（C17：**WiFi 4 档 WIN_PROF 重采、面板手工数值清零**——`tools/wifi_win_collect.py` 入库一键采集 0..3 档，4/4 bit-exact PASS；删 `manual_top3`，WiFi Top3 与 4 行窗口利用率全部由 `panel_prof.py` 从窗口 dump 自动算；面板 8 块 `PANEL-AUTO` 已无任何手工数值）  （C16：**剩余手工项自动采集**——CPU 基线/双口径剔除段/内部 DMA 忙拍从归档 dump 自动解析（NR 剔除 507,114/507,607、DMA 2,289；LTE CPU 20,299,537/剔除 4；WiFi CPU 2,615,388/剔除 0）；§0 选链行、§2 Top3 与窗口表、§3 能力指标全部改为 `PANEL-AUTO` 自动块，CI `--check` 覆盖；`tools/panel_prof.py` 新增）  （C15：**门禁/面板自动化闭环**——`tools/panel_collect.py` 从归档 dump 生成面板 §1 表 A/B/B-2（`--check` 挂 CI）；三门禁 `FN_PROF=1` 钩子 + `WCC_FLAGS_SIG` 补 prof 宏（免手删 .o）；门禁日志/dump 自动归档；清理 36 个 tmp 一次性脚本；C15 干净门禁 NR 1,302,815 / LTE 3,278,035 / WiFi 432,816，基线刷新）  （C14：**零扰动函数归因 profiler（C-FNPROF@1）**落地——tb 侧逐拍 PC + 10 个 CGRA 计数器只读 tap（`dbg_perf_o`，`ifndef SYNTHESIS`）；三链同二进制开/关 `--fn-prof` dump 逐字节一致、拍数相等；一次运行产出全部函数（NR 176 / LTE 27 / WiFi 47）；无链性能改动）  （C13b：Turbo 驱动压缩（FASTDRV）——`download_launch`（0 STAT 读）+ fwd async 化；**LTE 3,276,939（C13a 3,289,973 → −13,034，−0.40%）**；**[3] 段 DMA 下界确认**（FASTDRV=0/1 逐拍一致，C12d −150~300k 估算证伪：MMIO 读实测 ~30-70 拍非 250，302.8k 大部分为必要串行）；三链门禁 PASS）  （C13a：Turbo LLR kernel 下沉（pair-bank 布局修复）**门禁 PASS**——新核 `wl_tslice_turbo_llr` 116 节点 146 拍 + `turbo_llr_xfer` 4 批搬运表生成 + 驱动批处理；**LTE 3,289,973 拍（同树 3,555,110 → −265,137，−7.46%；vs C4 3,536,504 → −246,531）**；crc_ok=1 tb_ok=1 stub_err=0、BER=0；NR/WiFi 门禁无回归；pytest 429 passed）  
> 规则：四段结构 + 6 项利用率白名单（原 5 项；C10 新增**内部 DMA 占用率**）+ 双口径（含仿真/实际运行）；指标一律表格，未采集写「未采集」，禁估算。文件规范见 `AGENTS.md` §5/§6。  
> **口径变更**：自 P4.68 起所有仿真默认 DDR4-3200 快速模型 **M 档**（rd8/wr6/single30/tail80@5%，CPU+CGRA 双侧；CPU 写 B 延迟已计入，H-05 修复）。下表 Table A/B 主口径 = DDR-M 含仿真；ideal 口径数字仅作历史存档。

## 0. 循环优化状态

<!-- PANEL-AUTO:SEC0-STATE:BEGIN -->
- 按规则选链：**NR 整链 5.51% < WiFi 整链 8.18% < LTE 整链 11.41%**（实际运行 CGRA 利用率，`tools/panel_collect.py` 从门禁 dump 自动计算；LTE 阵列忙 373,952/净拍 3,278,031；窗口 prof 快照见 §2 自动块）。
<!-- PANEL-AUTO:SEC0-STATE:END -->

- LTE Turbo 的 LLR 下沉已落地（C13a：−265,137，−7.46%，门禁 PASS）；C13b 已收：[3] 段确认 DMA 下界绑定（FASTDRV 0/1 逐拍一致；可省仅 idle 读+确认圈 ~70 拍/块，已拿）；fwd sync run_row 已 async 化。NR 已探明：LDPC 行组化劣化 3 倍排除（210 组固定开销）、量化下推不可行（CGRA 无 FPU）、FFT64 CPU 胶水近下限——NR 剩余 <15k 级。
- 瓶颈判定（当前）：单拍/事务笔数类大项已逐轮消除（C4 FFT4096、C6/C7 LDPC post 与派发、C8 WiFi scatter/llr、C10 NR 输出写回、**C12 LDPC 小 tiles 组 post burst**）；C11 修正：NR LDPC 是 BG2/Zc=80 叶核路径（不走行组驱动），H-07 对 NR 无收益（实测 NR 不变佐证）。WiFi 剩余：Viterbi 227,135（npm 单拍，32 lane 表容量）、FFT256+前端 155,092（est+eq ~70k 纯 CPU）、tiled LDPC 49,625（post 全 burst，剩 kernel/派发）。
- AGU 占用率成分（P4.71）：LTE 单拍 gather 56.79% + scatter 43.21%；WiFi 同构。G_SHUF/G_BFP=0 → AGU ≈ 事务笔数×单拍 DDR 延迟，降它只能减少事务笔数。总线事务占用率 = perf_bus_busy/拍数（P4.72，idx65）。
- 历史轮次与各轮同树 A/B 明细：`docs/reports/NIGHT-RUN-STATE.md` 轮次表 + 各轮报告（C4–C12）。
- 下一步：Turbo 链 CPU 侧优化已收尽（[3]=DMA 下界、fwd/bwd 驱动已 async 化）；剩余杠杆仅 DMA burst 长度（S=12 重排评估 <1% 排除）与阵列拍数。建议转向 **WiFi Viterbi npm tburst**（需批 RTL lane 表扩容 32→48，用户已批过的 H 系候选）或回 NR/WiFi 选链复评。

## 1. 整链

> 表 A / 表 B / 表 B-2 三块由 `tools/panel_collect.py --update docs/PROGRESS-PANEL.md` 从归档门禁 dump + 输入清单 `docs/reports/data/C15-panel-inputs.json` 自动生成；`--check` 校验（已挂 CI）。原始分子/分母/计数器见 `docs/reports/data/C15-panel.json`；CPU 基线、双口径剔除段、内部 DMA 忙拍、§2 prof 与 §3 指标均由 C16 从 `data/C15-panel-sources.json` 自动解析。

### 表 A 加速比（DDR-M 口径，全部实测扣减）

<!-- PANEL-AUTO:TABLE-A:BEGIN -->
| 整链 | 口径 | 实测拍数 | CPU 基线 | 加速比 | 本轮 Δ |
|---|---|---:|---:|---:|---:|
| NR 整链（tiled-smoke 296 字） | 含仿真（DDR-M） | **1,302,815** | **7,667,147**（samebin） | **5.89×** | — |
| NR 整链 | 实际运行（DDR-M） | **795,701**（剔除 507,114） | **7,159,540**（CPU 模式剔除 507,607） | **9.00×** | — |
| LTE 整链（PDSCH） | 含仿真（DDR-M） | **3,278,035** | **20,299,537**（同源码 CPU-only，DDR-M） | **6.19×** | — |
| LTE 整链 | 实际运行（DDR-M） | **3,278,031**（剔除 4） | **20,299,537** | **6.19×** | — |
| WiFi 整链（11be） | 含仿真（DDR-M） | **432,816** | **2,615,388**（同源码 CPU-only，DDR-M） | **6.04×** | — |
| WiFi 整链 | 实际运行（DDR-M） | **432,816**（剔除 0） | **2,615,388** | **6.04×** | — |
<!-- PANEL-AUTO:TABLE-A:END -->

> 门禁 bit-exact PASS（C15 归档）：NR 296/296（`stub_err=0`，cycles=1,302,815）；LTE `crc_ok=1 tb_ok=1 stub_err=0`（cycles=3,278,035）；WiFi `data_diffs=0 cw_diffs=0`、`sig_cpu_diff=0/42`、`h_nz=234/234`、magic=0x600d（t_hw=432,816）；rtdesc 3 码长×3 iter 9/9 `post_diffs=0`（各链 gate 日志见 `docs/reports/logs/`）。
> 各轮同树 A/B 明细（C4 −77.63% / C5 −26.16% / C6 −12.31% / C7 −12.06% / C8 −24.60% / C10 −3.28%）与日志见 `docs/reports/NIGHT-RUN-STATE.md` 轮次表及各轮报告；本轮 Δ 一律以同树 A/B 为准（树间 emit 微码布局抖动 ≤0.7%）。
> C15 为工具/基线刷新轮：三链拍数以 C15 干净门禁构建为准（NR=13:49 门禁构建；LTE/WiFi=C15 独立 BUILD 干净重建），Δ 列留「—」，跨轮变化不归因本轮。

### 表 B 整链硬件利用率（整链归一化，DDR-M 双口径；5 项白名单）

<!-- PANEL-AUTO:TABLE-B:BEGIN -->
| 整链 | 口径 | CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 | 总线事务占用率 |
|---|---|---:|---:|---:|---:|---:|
| NR 整链 | 含仿真（DDR-M） | 3.36% | 99.72% | 5.60% | 2.19% | 5.29% |
| NR 整链 | 实际运行（DDR-M） | 5.51% | 99.72% | 9.16% | 3.59% | 8.65% |
| LTE 整链 | 含仿真（DDR-M） | 11.41% | 99.32% | 13.06% | 6.18% | 17.12% |
| LTE 整链 | 实际运行（DDR-M） | 11.41% | 99.32% | 13.06% | 6.18% | 17.12% |
| WiFi 整链 | 含仿真（DDR-M） | 8.18% | 99.30% | 48.23% | 5.48% | 48.54% |
| WiFi 整链 | 实际运行（DDR-M） | 8.18% | 99.30% | 48.23% | 5.48% | 48.54% |
<!-- PANEL-AUTO:TABLE-B:END -->

> 分母=该口径拍数（实际运行行用净拍数），分子/分母/计数器明细见 `docs/reports/data/C15-panel.json`（含 provenance）；剔除段实测无 AXI/阵列事务→分子不变。旧 ideal 口径（P4.65）已归档 `CHAIN-LEVEL-BASELINE.md`，不与 DDR-M 混用。

### 表 B-2 内部 DMA 占用率（第 6 指标，C10 新增：SoC scratch→RAM 内部 DMA 忙拍 / 整链拍数）

<!-- PANEL-AUTO:TABLE-B2:BEGIN -->
| 整链 | 口径 | 内部 DMA 占用率 | 分子（忙拍，0x5100_1020） | 分母（拍数） |
|---|---|---:|---:|---:|
| NR 整链 | 含仿真（DDR-M） | 0.18% | 2,289 | 1,302,815 |
| NR 整链 | 实际运行（DDR-M） | 0.29% | 2,289 | 795,701 |
| LTE 整链 | 含仿真（DDR-M） | 0.00% | 0 | 3,278,035 |
| LTE 整链 | 实际运行（DDR-M） | 0.00% | 0 | 3,278,031 |
| WiFi 整链 | 含仿真/实际运行（DDR-M） | 0.00% | 0（未使用 scratch DMA） | 432,816 |
<!-- PANEL-AUTO:TABLE-B2:END -->

> 口径：busy = start→done 全程（含首拍 DDR-M 写延迟）；NR 分子 2,289 为 C10 prof 实测（7 次 TX 输出调用 × ~327 拍，`RESULT_BASE[620]` 读 `0x5100_1020` 只读累计）；C15 起分母统一用门禁口径拍数（含仿真=门禁拍数、实际运行=净拍数）；LTE/WiFi 未接内部 DMA（0）。

## 2. 最大可优化点（算子/函数级，DDR-M 口径）

### 各链周期占用前三 — 含仿真口径

<!-- PANEL-AUTO:SEC2-TOP-SIM:BEGIN -->
| 链 | #1 | #2 | #3 |
|---|---|---|---|
| NR（1,302,815） | `[2] TX IFFT+CP+信道卷积` 323,617 / 24.84%（含 ph_conv_channel 127,481 ✗仿真） | `[6] 解扰+RM+LDPC+CRC` 207,537 / 15.93%（拆：LDPC 译码 91,170 / RM 合并 89,169 / 解扰 15,302 / CRC24B 5,918） | `[3] RX 噪声+写 grid` 189,133 / 14.52%（✗仿真） |
| LTE（3,278,035） | `Turbo 译码` 1,577,189 / 48.11%（✓） | `ofdm_modulate（FFT4096×2）` 959,719 / 29.28%（✓） | `ofdm_demodulate（FFT4096×2）` 501,598 / 15.30%（✓） |
| LTE 第4 | `map_to_grid` 370,501 / 11.30%（✓） | | |
| WiFi（432,816） | `Viterbi` 230,271 / 53.20%（✓ C16 重采） | `FFT256+前端` 86,194 / 19.91%（✓ C16 重采） | `est+eq+demap` 74,051 / 17.11%（✗CPU C16 重采） |
<!-- PANEL-AUTO:SEC2-TOP-SIM:END -->

### 各链周期占用前三 — 实际运行口径（算子级，剔除后重排）

<!-- PANEL-AUTO:SEC2-TOP-ACTUAL:BEGIN -->
| 链 | #1 | #2 | #3 |
|---|---|---|---|
| NR（795,701） | `TX FFT64` 166,936 / 20.98%（✓） | `RX FFT64` 118,964 / 14.95%（✓） | `LDPC 译码` 91,170 / 11.46%（✓） |
| NR 第4 | `RM 合并` 89,169 / 11.21%（✓） | | |
| LTE（3,278,031） | `Turbo 译码` 1,577,189 / 48.11%（✓） | `ofdm_modulate（FFT4096×2）` 959,719 / 29.28%（✓） | `ofdm_demodulate（FFT4096×2）` 501,598 / 15.30%（✓） |
| LTE 第4 | `map_to_grid` 370,501 / 11.30%（✓） | | |
| WiFi（432,816） | `Viterbi` 230,271 / 53.20%（✓ C16 重采） | `FFT256+前端` 86,194 / 19.91%（✓ C16 重采） | `est+eq+demap` 74,051 / 17.11%（✗CPU C16 重采） |
<!-- PANEL-AUTO:SEC2-TOP-ACTUAL:END -->

### 窗口硬件利用率（DDR-M 实测，最大可优化点）

<!-- PANEL-AUTO:SEC2-WIN-UTIL:BEGIN -->
| 最大可优化点 | 窗口拍数 | CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 | 总线事务占用率 |
|---|---:|---:|---:|---:|---:|---:|
| NR 实际-TX FFT64（C10 后重采） | 118,005 | 2.97% | 100.0% | 8.55% | 1.75% | 4.41% |
| NR 实际-RX FFT64（C10 后重采） | 120,442 | 2.77% | 100.0% | 6.80% | 0.93% | 2.15% |
| NR 实际-LDPC 译码（C10 后重采） | 94,475 | 30.33% | 99.6% | 54.74% | 21.31% | 56.75% |
| LTE 实际-ofdm_modulate（FFT4096×2） | 958,863 | 9.98% | 98.9% | 16.41% | 7.91% | 16.56% |
| LTE 实际-ofdm_demodulate（FFT4096×2） | 500,387 | 19.12% | 98.9% | 32.28% | 15.15% | 32.57% |
| LTE 实际-Turbo 译码（decode 窗口，C13a 后未重采） | 未采集 | 未采集 | 未采集 | 未采集 | 未采集 | 未采集 |
| WiFi 实际-FFT256+前端（C16 重采） | 86,194 | 14.88% | 99.2% | 43.12% | 13.44% | 44.64% |
| WiFi 实际-Viterbi（C16 重采） | 230,271 | 6.11% | 99.7% | 67.48% | 3.07% | 67.54% |
| WiFi 实际-tiled LDPC（C16 重采） | 54,128 | 15.70% | 98.9% | 28.86% | 9.36% | 28.74% |
| WiFi 实际-est+eq+demap（C16 重采） | 74,051 | 0.00% | 未采集 | 0.00% | 0.00% | 0.00% |
<!-- PANEL-AUTO:SEC2-WIN-UTIL:END -->

> 判定：三表均由 `tools/panel_collect.py` 从 `C15-panel-sources.json` 指向的归档 prof dump 自动计算（NR=C10 后重采窗口、LTE=C7 WIN_PROF、WiFi=C16 重采 4 档 WIN_PROF，Top3 与窗口利用率全部自动计算、无手工常量）。C11 细分：NR TX core2 107,844 = chain_run 45,434（42.1%，含一次性 init 18,850）+ scratch 写 33,948（31.5%，1,792 次 × 18.9 拍）+ 量化 18,800 + maxabs 5,875 + DMA 1,172 + flush 783；RX 整调用 105,053 = 量化 38,528 + chain 29,309 + 输出 Q12 28,668 + maxabs 8,548——CPU 胶水已近架构下限，剩余大项为 LDPC AGU（H-07）。细分见 `C11-NR-FFT64-DECOMPOSE.md`、`C9-NR-TXF-GLUE.md`、`C9b-NR-TXOUT-SLOWDOWN.md`、`C9c-NR-STORE-COALESCE.md`、`C9d-B-MMIO-SPAD.md`、`C10-SCRATCH-DMA.md`。下一轮按排序选 **NR**。

## 3. 编译器/下沉能力

<!-- PANEL-AUTO:SEC3-COMPILER:BEGIN -->
held-out 35/48 = 72.9%；tiled emit 核 **65**；覆盖矩阵 26✅/31；技术债 open 9/closed 4；编译器账本 done 10/其它 4（自动统计；核归属 🔧/✋/🏗/🧪）。
<!-- PANEL-AUTO:SEC3-COMPILER:END -->

> C13a 新核 `wl_tslice_turbo_llr`（emit 第 65 核）；详细能力清单与账本见下方。

- 能力清单（S0–S6 + C4–C10）：`xfer.plan_pairs` 复用算子 = FFT256 stage3 / FFT4096 L3 / Viterbi pm gather；`cgracc.layout` 变体 8 个；`cgracc/ldpc_rg.py` 生成三码长 LDPC 表 + post 模式 + 派发计划 + 零源；`fft256_s1sct` / `viterbi llr spair` 生成表；C4 `fft4096_xfer`、C5 `viterbi_xfer`；C10 新增 SoC scratch SRAM + 内部 DMA 硬件能力与 HAL `cgracc_target_scr_dma_write()`（hostgen 模板生成）；C13a 新增 `cgracc.turbo_llr_xfer`（LLR 批处理 lane 表 + 批结构表 + cpu_ks 生成）与新核 `wl_tslice_turbo_llr`（emit 第 65 核）。手写剩余：CB-09 部分（MemPlan 未接真实驱动）、CB-10 部分（双缓冲受 IMEM 约束）、CB-13（编译级在环 DSE）。
- 账本：`docs/reports/COMPILER-BACKLOG.md`（CB-01/02/04/05/06/07/08/11/12/14 done；CB-09/10 部分；CB-03 draft；CB-13 open）；`docs/reports/TECH-DEBT.md`（13 条：open 9 / closed 4，C13a 新增 TD-13；C6 关闭 TD-10；TD-05 C4 关闭）。

> 数据搬运分工（C10 更新）：kernel 布局变体由 `layout.py` 生成（8 个）；FFT256/FFT4096/Viterbi-pm 全部 lane 表/参数宏由 `xfer.plan_pairs` 规划生成；WiFi LDPC 三码长 lane 表 + post 模式 + 行组派发计划/零源由 `cgracc/ldpc_rg.py` 生成；`rtdesc`/`socsched` 生成物经校准表回灌（`--calibration`）；CPU 批量写回 RAM 走 SoC scratch SRAM + 内部 DMA（HAL `cgracc_target_scr_dma_write`）；`MemPlan`→C 头（`memplan_gen`）尚未接真实驱动（CB-09）。
>
> 分析工具（C14 新增）：`C-FNPROF@1` 零扰动函数归因——`gpcp_soc.sv` 只读观测口 `dbg_perf_o[319:0]`（`ifndef SYNTHESIS`）+ `tb_soc.cpp --fn-prof --fn-syms` + `tools/fn_prof_syms.py` / `tools/fn_prof_report.py`；三链 dump 与改前逐字节一致、`sum(cycles)` 守恒、NR/LTE `sum(array_busy)` 与门禁 dump 一致；输出 `data/C14-*-fnprof.csv`；已接入三门禁 `FN_PROF=1` 并在 NR live 验证（C15）。
>
> 自动化工具（C15 新增）：`tools/panel_collect.py`（归档 dump + `data/C15-panel-inputs.json` → `data/C15-panel.json` + 面板 §1 自动块；`--update` / `--check` 入 CI）；`GPCP_RTL/sim/soc/Makefile` 三门禁 `FN_PROF=1`（自动 syms/CSV/report）+ 日志 `tee` 到 `logs/<TAG>-gate-*.log` + dump 自动归档 `data/<TAG>-*-dump.txt`（`GATE_TAG` 默认 C15）；`WCC_FLAGS_SIG` 补 prof 宏（换档自动重编，免手删 `.o`）；`tools/fn_prof_validate.sh`（三链零扰动校验）。


## 4. 本轮状态

- 本轮：**C17 WiFi 4 档窗口重采、面板手工数值清零**（自动化收尾轮；链性能数据沿用 C15 干净门禁）。① 新增 `tools/wifi_win_collect.py`：一键按 `WL_WIFI_STAGE_PROF=1 WL_WIFI_WIN_PROF=0..3` 重建干净 WiFi 固件、跑仿真、执行 `check_wifi_11be.py`（WCC_FLAGS_SIG 已含 prof 宏，自动重编），输出 `data/C16-wifi-win-collect.json`。② 4/4 PASS：win0 FFT256+前端 86,194（CGRA 14.88% / AGU 43.12%）、win1 Viterbi 230,271（CGRA 6.11% / AGU 67.48% / 总线事务 67.54%）、win2 tiled LDPC 54,128（CGRA 15.70% / AGU 28.86%）、win3 est+eq+demap 74,051（CPU，CGRA 0%）。③ `C15-panel-sources.json` 删除 `manual_top3`，`tools/panel_prof.py` 改为按 4 档窗口拍数降序自动算 WiFi Top3 与窗口硬件利用率；面板 8 块 `PANEL-AUTO` 已零手工数值，`--check` 全通过。④ WiFi 最大可优化点为 `Viterbi` 230,271 / 53.20%（✓）；选链结论不变。详见 `docs/reports/C17-WIFI-WIN-AUTO.md`；证据 `data/C16-wifi-win{0..3}-dump.txt`、`logs/C16-wifi-win*.log`。
