# GPCP 进度面板（文档维护版）

> 更新：2026-12-31 16:10（面板待测项补测：WiFi C7 后 4 窗口 / LTE 3 窗口 + 算子 prof / NR 窗口含总线事务；面板移至 `docs/PROGRESS-PANEL.md`；docs 历史资产归档 `docs/history/`；§1 整链沿用 C7/C4/P4.75 轮）  
> 规则：四段结构 + 5 项利用率白名单 + 双口径（含仿真/实际运行）；指标一律表格，未采集写「未采集」，禁估算。文件规范见 `AGENTS.md` §2/§5。  
> **口径变更**：自 P4.68 起所有仿真默认 DDR4-3200 快速模型 **M 档**（rd8/wr6/single30/tail80@5%，CPU+CGRA 双侧；CPU 写 B 延迟已计入，H-05 修复）。下表 Table A/B 主口径 = DDR-M 含仿真；ideal 口径数字仅作历史存档。

## 0. 循环优化状态

- 按规则选链（实际运行 CGRA 利用率，C7 后重算）：**WiFi 5.17% < NR 5.23% < LTE 10.31%** → 下一轮仍选 **WiFi**（最大点 = Viterbi 286,076 / 41.7%（AGU 213,453 = 74.6%，需 H-06）> FFT256+前端 270,791 / 39.5%（stage1 scatter 129,676，需 H-06）> tiled LDPC 128,418 / 18.7%（AGU 94,301 = 73.4%，H-06/H-07））。
- 本轮（C7）：`cgracc/ldpc_rg.py` 的 `dispatch_steps` 生成每组 4 个派发控制字 `rg_step[ngroups][4]`（lane 表双 bank）与首迭代零源 `msg_zero[msg_words]`；驱动 `rg_iter_plan`（0x0400/0x0520 打包启动；kernel `run_row_async` 等待期预装下一组 lane 表到另一 bank）＋ `wl_tiled_rg_decision`（硬判决 8→1 64-bit store）；WiFi 同树 A/B（`WL_RG_PLAN=0/1`）779,286→685,285（−94,001，−12.06%），tiled LDPC 226,320→128,418（−43.26%），LDPC AGU 95,039→94,301（−0.78%），rtdesc 9/9 0 diff，无 RTL。详见 `C7-RG-DISPATCH.md`。
- 瓶颈判定：LTE FFT4096 单拍已由 C4 消除、WiFi LDPC post 单拍已由 C6 消除、LDPC 派发/清零/硬判决已由 C7 消除（LDPC 剩 128,418 = AGU 94,301 + 阵列 8,472 + 其它 25.6k）；WiFi 剩余大项 Viterbi 单拍（AGU 213,453）与 FFT256 stage1 scatter 129,676 均需 H-06；小 tiles 组 post burst 需 H-07。
- 前轮（C6）：tiled LDPC post burst 化——同树 A/B WiFi 901,220→790,279（−12.31%），LDPC 345,209→234,302（−32.13%），LDPC AGU −56.40%，TD-10 关闭。详见 `C6-LDPC-POST-BURST.md`。
- 前轮（C5）：Viterbi 非 pair 泛化——WiFi 同树 A/B 1,220,451→901,220（−26.16%），Viterbi AGU 543,464→215,773（−60.31%），CB-06 全部 done。详见 `C5-VITERBI-LANES.md`。
- AGU 占用率成分（P4.71）：LTE 12,750,913 = 单拍 gather 56.79% + 单拍 scatter 43.21%（299,520 笔 1 beat，42.6 拍/笔，95.3% 忙拍无握手）；WiFi 1,430,050 同构（55.65/43.31/1.04%，42.4 拍/笔，94.9%）。G_SHUF/G_BFP=0 → AGU ≈ 事务笔数×单拍 DDR 延迟，降它只能减少事务笔数。
- 新指标（P4.72）：总线事务占用率 = perf_bus_busy/拍数（AXI 在途全程，idx65@0x0204）。C7 WiFi 68.19%（纯数据 3.96%）、LTE 81.87%（2.10%）、NR 4.94%（1.95%）。
- 下一步：H-06（FFT256 stage1 scatter + Viterbi llr/npm/dec 单拍升级，RTL 待批）；H-07（RTL burst 分段按 TILES，解锁 11-tile 组 post burst）；可选纯编译器：0x0530 预挂队列串联相邻搬运（预计再 −5~8k）。

## 1. 整链

### 表 A 加速比（DDR-M 口径，全部实测扣减）

| 整链                       | 口径          |                    实测拍数 |                             CPU 基线 |       加速比 | 本轮 Δ                                          |
| ------------------------ | ----------- | ----------------------: | ---------------------------------: | --------: | --------------------------------------------- |
| NR 整链（tiled-smoke 296 字） | 含仿真（DDR-M）  |           **1,345,111** |             **7,667,147**（samebin） | **5.70×** | —                                             |
| NR 整链                    | 实际运行（DDR-M） | **837,997**（剔除 507,114） |    **7,159,540**（CPU 模式剔除 507,607） | **8.54×** | 补齐                                            |
| LTE 整链（PDSCH）            | 含仿真（DDR-M）  |          **3,536,504** | **20,290,447**（同源码 CPU-only，DDR-M） | **5.74×** | 3,536,504（同树 A/B 15,813,135→3,536,504，−77.63%，4.47×） |
| LTE 整链                   | 实际运行（DDR-M） |    **3,536,500**（剔除 4） |                     **20,290,447** | **5.74×** | 3,536,500（C4）                                     |
| WiFi 整链（11be）            | 含仿真（DDR-M）  |           **685,285** |  **2,615,388**（同源码 CPU-only，DDR-M） | **3.82×** | **−94,001（−12.06%；同树 A/B 779,286→685,285）** |
| WiFi 整链                  | 实际运行（DDR-M） |     **685,285**（剔除 0） |                      **2,615,388** | **3.82×** | **−94,001（−12.06%）** |

> 门禁 bit-exact PASS：NR 296/296（1,344,287，P4.75）；WiFi PASS（C7 685,285 / 同树基线 779,286，`data_diffs=0 cw_diffs=0`、`sig_cpu_diff=0/42`、magic=0x600d、stub_err=0）；LTE PASS（C4 3,536,504 / 基线 15,813,135，`crc_ok=1 tb_ok=1 stub_err=0`）。rtdesc 门禁 C7 复跑 PASS（3 码长×3 iter 9/9 `post_diffs=0`；每迭代 648≈120k / 1296≈120k / 1944≈118k）。  
> 本轮 WiFi 同树 A/B（`WL_RG_PLAN=0/1`）：整链 779,286→685,285（−94,001，−12.06%）；tiled LDPC 226,320→128,418（−97,902，−43.26%）；LDPC AGU 95,039→94,301（−0.78%）；LDPC 非 AGU/阵列残余 122,809→25,645（−79.1%）；整链 AGU 引擎忙 463,441→466,242（59.5%→68.0%，分母变小）；`agu_ar` 3,995 不变。日志 `docs/reports/logs/C7-wifi-{base,plan}.log`，报告 `C7-RG-DISPATCH.md`。  
> 前轮 C6 同树 A/B（`WL_RG_POST_BURST=0/1`）：整链 901,220→790,279（−12.31%）；tiled LDPC 345,209→234,302（−32.13%）；LDPC AGU 211,161→92,061（−56.40%）；日志 `docs/reports/logs/C6-wifi-{base,burst}.log`。  
> 前轮 C4 同树 A/B（`WL_FFT4096_XFER=0/1`）：FFT4096 探针 3,296,999→227,903（14.47×，max_abs=2）；LTE 整链 15,813,135→3,536,504（−77.63%，4.47×）；AGU 80.7%→9.0%；日志 `docs/reports/logs/C4-{lte,probe}-*.log`。  
> 回归附注：P4.74 NR/LTE 较 P4.72 记录 +0.14%/+0.21%（emit 重跑/修复后微码布局抖动；功能 PASS，双口径明细未重采，沿用 P4.72 采集值）；C4 后 LTE 实际运行净拍按剔除 4 拍登记（剔除段明细未重采）；C7 相对 C6 的 790,279 差含树间布局漂移（同树基线 779,286），本轮 Δ 以同树 A/B 为准。

### 表 B 整链硬件利用率（整链归一化，DDR-M 双口径；5 项白名单）

| 整链      | 口径          |  CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 |    总线事务占用率 |
| ------- | ----------- | --------: | ----------: | ------: | ------: | ---------: |
| NR 整链   | 含仿真（DDR-M）  |     3.26% |      99.72% |   5.45% |   1.95% |      4.90% |
| NR 整链   | 实际运行（DDR-M） | **5.23%** |      99.72% |   8.73% |   3.12% |  **7.85%** |
| LTE 整链  | 含仿真（DDR-M）  |     10.31% |      99.30% |   9.02% |   5.11% | **12.34%** |
| LTE 整链  | 实际运行（DDR-M） | **10.31%** |      99.30% |   9.02% |   5.11% | **12.34%** |
| WiFi 整链 | 含仿真（DDR-M）  | **5.17%** |      99.3% |  68.0% |   3.96% | **68.19%** |
| WiFi 整链 | 实际运行（DDR-M） | **5.17%** |      99.3% |  68.0% |   3.96% | **68.19%** |

> 分子（P4.72 门禁重测，新指标已入 dump；分母=整链拍数，实际运行行用净拍数）：  
> NR 43,805 / 698,896 / 73,129 / 26,177 / **65,752**（含仿真分母 1,342,608；实际运行分母沿用 P4.69 实测净拍 837,997，剔除段实测无 AXI 事务→分子不变）；  
> LTE **364,544 / 5,832,704−40,448 / 318,932 / 181,032 / 436,404**（C4 门禁 dump；分母 3,536,504；实际运行 3,536,500，剔除段明细未重采、分子沿用）；  
> WiFi **35,394 / 566,304·3,936 / 466,242 / 27,142 / 467,305**（C7 门禁 dump；分母 685,285；U_slot = (566,304−3,936)/566,304 = 99.30%；带宽 27,142×8 B / 685,285 = 0.32 B/拍 = 3.96% 峰值）。  
> 表 A 的 NR/LTE 拍数为 P4.69 记录（P4.72/P4.74 门禁复跑值 1,342,608→1,344,458 / 15,717,809→15,750,863，差 ≤0.21%，来自 bench 布局/emit 微码抖动；功能 PASS）；WiFi 为 C7 同树 A/B（`WL_RG_PLAN=0/1`）。  
> 旧 ideal 口径（P4.65）已归档 `CHAIN-LEVEL-BASELINE.md`，不与 DDR-M 混用。

## 2. 最大可优化点（算子/函数级，DDR-M 口径）

### 各链周期占用前三 — 含仿真口径

| 链    | #1                                                                   | #2                                                                                               | #3                                         |
| ---- | -------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------ | ------------------------------------------ |
| NR   | `[2] TX IFFT+CP+信道卷积` 323,617 / 24.1%（含 ph_conv_channel 127,481 ✗仿真） | `[6] 解扰+RM+LDPC+CRC` 207,537 / 15.4%（拆：LDPC 译码 91,170 / RM 合并 89,169 / 解扰 15,302 / CRC24B 5,918） | `[3] RX 噪声+写 grid` 189,133 / 14.1%（✗仿真）    |
| LTE  | `Turbo 译码`（lte_decode）1,577,189 / 44.6% ✓ | `ofdm_modulate`（FFT4096×2）959,719 / 27.1% ✓ | `ofdm_demodulate`（FFT4096×2）501,598 / 14.2% ✓（第 4 `map_to_grid` 370,501 / 10.5%） |
| WiFi | `Viterbi` 286,076 / 41.7% ✓                                          | `FFT256+前端` 270,791 / 39.5% ✓（拆：FFT256 195,911、estimate 27,332、equalise 43,308、demap 2；stage1 scatter 129,676 旧值） | `tiled LDPC` 128,418 / 18.7% ✓（C7 后，AGU 94,301） |

### 各链周期占用前三 — 实际运行口径（算子级，剔除后重排）

| 链               | #1                                | #2                                  | #3                                                           |
| --------------- | --------------------------------- | ----------------------------------- | ------------------------------------------------------------ |
| NR（837,997）     | **TX FFT64** 166,936 / 19.9% ✓    | **RX FFT64** 118,964 / 14.2% ✓      | **LDPC 译码** 91,170 / 10.9% ✓（第 4 RM 合并 89,169 / 10.6%）       |
| LTE（3,536,500）  | **Turbo 译码** 1,577,189 / 44.6% ✓ | **ofdm_modulate** 959,719 / 27.1% ✓ | **ofdm_demodulate** 501,598 / 14.2% ✓（第 4 map_to_grid 370,501 / 10.5%） |
| WiFi（685,285）   | **Viterbi** 286,076 / 41.7% ✓     | **FFT256+前端** 270,791 / 39.5% ✓（拆：FFT256 195,911） | **tiled LDPC** 128,418 / 18.7% ✓（C7） |

### 窗口硬件利用率（DDR-M 实测，最大可优化点）

| 最大可优化点                             |      窗口拍数 | CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 |    总线事务占用率 |
| ---------------------------------- | --------: | -------: | ----------: | ------: | ------: | ---------: |
| NR 实际-TX FFT64（C7 后重采）         |   165,469 |    2.12% |     100.00% |   6.19% |   1.25% | **3.16%** |
| NR 实际-RX FFT64（C7 后重采）         |   122,872 |    2.71% |     100.00% |   7.25% |   0.91% | **2.69%** |
| NR 实际-LDPC 译码（C7 后重采）        |    89,558 |   32.00% |      99.57% |  55.06% |  22.48% | **56.82%** |
| LTE 实际-ofdm_modulate（FFT4096×2）    |   958,863 |    9.98% |      98.86% |  16.41% |   7.91% | **16.56%** |
| LTE 实际-ofdm_demodulate（FFT4096×2）  |   500,387 |   19.12% |      98.86% |  32.28% |  15.15% | **32.57%** |
| LTE 实际-Turbo 译码（decode 窗口）     | 1,580,272 |   10.96% |      99.80% |   0.00% |   1.86% | **7.21%** |
| WiFi 实际-FFT256（C7 后）             |   201,877 |    6.35% |      99.16% |  78.23% |   6.50% | **78.87%** |
| WiFi 实际-Viterbi（C7 后）            |   289,045 |    4.87% |      99.70% |  74.07% |   2.68% | **74.11%** |
| WiFi 实际-tiled LDPC（C7 后）         |   130,447 |    6.51% |      98.87% |  71.32% |   4.81% | **71.18%** |
| WiFi 实际-est+eq+demap（CPU，C7 后）   |    74,419 |    0.00% |           — |   0.00% |   0.00% |  **0.00%** |

判定：C7 后 WiFi 三个窗口已实测（prof 构建 `WL_WIFI_STAGE_PROF=1 + WL_WIFI_WIN_PROF=0/1/2/3`）：FFT256 窗口 AGU 78.23%、Viterbi 74.07%、LDPC 71.32%，总线事务与 AGU 同量级（78.87/74.11/71.18%）——三个窗口都仍被单拍/事务笔数支配；LTE 窗口 ofdm_modulate/demodulate 的 AGU 16.41/32.28%（C4 计划化后远低于旧 90%/97%），Turbo 译码 0% AGU 但总线事务 7.21%（全为 DMA）；NR LDPC 窗口总线事务 56.82%。窗口数据来源：`docs/reports/data/C7-wifi-win{0..3}-dump.txt`、`C7-lte-win{0..2}-dump.txt`、`docs/reports/data/C7-nr-prof-dump.txt`（NR）。剩余最大点 Viterbi 单拍（AGU 213,453）与 FFT256 stage1 scatter 129,676 均需 H-06（tburst/spair dstbase）；LDPC 剩 25.6k 残余派发。下一轮按排序选 **WiFi**。

## 3. 编译器/下沉能力

held-out 35/48 = 72.9%；tiled emit 核 **62**（C4/C5 新增 b3、viterbi_acs_b1；C6 未增减）；覆盖矩阵 26✅/31；核归属 🔧/✋/🏗/🧪。

- **前轮（C7，行组派发计划生成化）**：① `cgracc.ldpc_rg.dispatch_steps()` 生成每组 4 个派发控制字 `{pre}rg_step[ngroups][4]`（pg/mg/ps/ms，lane 表双 bank 0/16，post burst 位按 C6 规划）＋ 首迭代零源 `{pre}msg_zero[msg_words]` → `wl_wifi{,_1296,_1944}_lanes.h`；desc/rtdesc 加 `.grp_plan`/`.msg_zero`；② `wl_ldpc_tiled_rg.c` 新增 `rg_iter_plan()`（0x0400/0x0520 打包启动、对偶 `0x0410` 设 tstep/mod、kernel `run_row_async` 等待期预装下一组 16 条 lane 表到另一 bank、`array_wait`）、`wl_tiled_rg_iter_ex()`（首迭代 msg 读零源，免入口清零）、`wl_tiled_rg_decision()`（硬判决 8×int32 符号拼 1×64-bit store）；`WL_RG_PLAN=0` 回退旧路径；③ 同树 A/B 779,286→685,285（−12.06%），tiled LDPC 226,320→128,418（−43.26%），LDPC 非 AGU/阵列残余 122,809→25,645（−79.1%），无 RTL；④ 三码长 rtdesc 9/9 0 diff（每迭代 648/1296/1944 均 ~120k）；⑤ 无 RTL，PPA 不变；新增单测 2 条（全量 417 passed, 11 xfailed）。详见 `C7-RG-DISPATCH.md`。
- 编译器改动/自动生成（S0–S6 + C4–C7）：`xfer.plan_pairs` 复用算子 = FFT256 stage3 / FFT4096 L3 / Viterbi pm gather（3 个）；`cgracc.layout` 变体 6 个；`cgracc/ldpc_rg.py` 生成三码长 LDPC 表 + post 模式（12/24、36/48、60/72 组 burst）+ 派发计划 `rg_step` + 首迭代零源 `msg_zero`；C4 `fft4096_xfer`、C5 `viterbi_xfer`。手写剩余：CB-08（stage1 scatter 单拍，H-06 待批）、CB-09 部分（MemPlan 未接真实驱动）、CB-10 部分（双缓冲受 IMEM 约束）、CB-13（编译级在环 DSE）；CB-14 done（C6+C7）。
- 账本：`docs/reports/COMPILER-BACKLOG.md`（CB-01/02/04/05/06/07/11/12/14 done；CB-09/10 部分；CB-03 draft；CB-08/13 open）；`docs/reports/TECH-DEBT.md`（12 条：open 8 / closed 4，C6 关闭 TD-10；TD-05 C4 关闭）。

> 数据搬运分工（C7 更新）：kernel 布局变体由 `layout.py` 生成（6 个）；FFT256/FFT4096/Viterbi-pm 全部 lane 表/参数宏由 `xfer.plan_pairs` 规划生成；WiFi LDPC 三码长 lane 表 + post 搬运模式 + 行组派发计划/零源由 `cgracc/ldpc_rg.py` 生成；`rtdesc`/`socsched` 生成物经校准表回灌（`--calibration`）；`MemPlan`→C 头（`memplan_gen`）尚未接真实驱动（CB-09）。


## 4. 本轮状态

- 本轮（补测 + 归档；无代码优化）：① 面板待测项全部补齐——WiFi C7 后 4 窗口（`WL_WIFI_STAGE_PROF=1 + WL_WIFI_WIN_PROF=0/1/2/3`，dump 落 `docs/reports/data/C7-wifi-win{0..3}-dump.txt`）、LTE 3 窗口 + 算子阶段拍数（`WL_LTE_STAGE_PROF=1 + WL_LTE_WIN_PROF=0/1/2`，dump 落 `docs/reports/data/C7-lte-win{0..2}-dump.txt`）、NR prof 窗口补 idx65 总线事务（`wlbench_cgra/core/wl_phy.c`/`wl_mac.c` 窗口 6→7 项，`GPCP_RTL/sw/soc/bench/wlbench_cgra_bm.c` 追加 `RESULT_BASE[598..606]`，prof 门禁 `--nwords 336`）；② 面板移至 `docs/PROGRESS-PANEL.md`；③ docs 历史资产归档 `docs/history/{reports,logs,data}/`（106+216+88 份 + 3 份旧调研），reports 根收敛至 32 份当前报告/账本，`tools/check_layout.py` 加收紧规则（reports 根只留账本 + S*/C*/COMPILER-*/OSS-*/E0-*；history 子目录白名单）与单测，`docs/INDEX.md` 重写；④ 无 RTL 改动、无性能数字变化（窗口数字更新为 C7 后实测）。
- 前轮（C7）：**C7 行组派发计划生成化**（纯编译器/驱动无 RTL）。① `cgracc/ldpc_rg.py`：`dispatch_steps()` → `{pre}rg_step[ngroups][4]`（每组 pg/mg/ps/ms 控制字，lane 表双 bank 0/16）＋ `{pre}msg_zero[msg_words]` 零源；三码长 lane 头重生成；`rtdesc.py` 生成的 desc 加 `.grp_plan`/`.msg_zero`；② `wl_ldpc_tiled_rg.c`：`rg_iter_plan()`（0x0400 64-bit 打包启动 post、0x0520 打包字 msg、每组两次 0x0410 设 (tstep=1,mod=zc)、kernel 异步发射 + 等待期预装下一组 lane 表到另一 bank）、`wl_tiled_rg_iter_ex()`（iter0 msg gather 读零源，免入口 2816 字清零）、`wl_tiled_rg_decision()`（648 次字节 store → 81 次 64-bit store）；`wl_wifi_ldpc_cgra.c` 接新字段/新路径；Makefile 透传 `WL_RG_PLAN=0`（同树 A/B）；③ 先测分解（临时探针，已还原）：131k 残余里 清零 59.7k + 硬判决 19.4k + 组内派发 50k；④ 同树 A/B：WiFi 整链 779,286→685,285（−94,001，−12.06%），tiled LDPC 226,320→128,418（−97,902，−43.26%），LDPC AGU 95,039→94,301，`data_diffs=0 cw_diffs=0`、`sig_cpu_diff=0/42`、`magic=0x600d`、`stub_err=0`；⑤ rtdesc 9/9 0 diff（648≈121k/1296≈120k/1944≈118k 每迭代）、1296/1944 差分门 PASS、`wifi_ldpc` 差分门 PASS；迭代基准 max_iter=1 223,669→119,729、稳态边际 165.6k→120k；⑥ 无 RTL、PPA 不变；⑦ 新增单测 2 条（全量 417 passed, 11 xfailed）；未决 H-06（FFT256 stage1 scatter + Viterbi llr/npm/dec 单拍）、H-07（小 tiles 组 post burst）、S6 校准系数待按新实测重标；详见 `C7-RG-DISPATCH.md`。
