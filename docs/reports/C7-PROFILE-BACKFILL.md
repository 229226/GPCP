# C7 面板待测项补测（WiFi / LTE / NR 窗口 6→7 项）

> 背景：C7 收口后 `docs/PROGRESS-PANEL.md` 仍有「未采集」格：WiFi C7 后窗口利用率与 FFT256
> 单独拍数、LTE 算子级 prof（含仿真/实际运行前三）与 3 个算子窗口、NR 窗口「总线事务占用率」。
> 本报告补齐全部待测项；DDR-M 口径（与 P4.72 / C4–C7 一致），无功能代码/RTL 改动（仅 prof 计数）。

## 1. WiFi（C7 后，`WL_WIFI_STAGE_PROF=1 + WL_WIFI_WIN_PROF=0/1/2/3`）

构建：`make -C GPCP_RTL/sw/soc BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 WL_WIFI_STAGE_PROF=1 WL_WIFI_WIN_PROF=k wlbench_wifi_11be`（换 k 前删 `wlbench_wifi_11be.o`）；仿真同 `run-wlbench-wifi-11be` 加载 3 个 bin，`--nwords 65`。

阶段拍数（prof, `res[20..24]`）：dmrs 2 / FFT256 195,424–198,927（4 次抖动）/ estimate 27,332（26,466–27,447）/ equalise 43,308（43,163–44,503）/ demap 2；`t_vit` 284,387–287,565、`t_hw_ldpc` 126,848–130,744、`t_chain` 266,038–269,571（与门禁 685,285 树一致）。

| 窗口（perf_cycles 窗口拍数） | array_busy | issued·nop | dma_beats | agu_busy | bus_busy | CGRA | 运行中 | AGU | 带宽 | 总线事务 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| FFT256（201,877） | 12,828 | 未报（U_slot 99.16%） | 13,124 | 157,928 | 159,228 | 6.35% | 99.16% | 78.23% | 6.50% | 78.87% |
| Viterbi（289,045） | 14,070 | 未报 | 7,742 | 214,093 | 214,210 | 4.87% | 99.70% | 74.07% | 2.68% | 74.11% |
| tiled LDPC（130,447） | 8,496 | 未报 | 6,276 | 93,030 | 92,846 | 6.51% | 98.87% | 71.32% | 4.81% | 71.18% |
| est+eq+demap（74,419） | 0 | 0 | 0 | 0 | 0 | 0.00% | — | 0.00% | 0.00% | 0.00% |

数据：`docs/reports/data/C7-wifi-win{0..3}-dump.txt`（win0=FFT256, win1=Viterbi, win2=LDPC, win3=est+eq+demap）。
FFT256 单独拍数 195,911（4 次中位；`res[21]`），前端 estimate+equalise+demap ≈ 70.6k，与面板「FFT256+前端 270,791」一致。

## 2. LTE（`WL_LTE_STAGE_PROF=1 + WL_LTE_WIN_PROF=0/1/2`）

构建：`make -C GPCP_RTL/sw/soc BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1 WL_BSS_CLEAR=0 WL_LTE_STAGE_PROF=1 WL_LTE_WIN_PROF=k wlbench_lte_pdsch_cgra_bm`（换 k 前删 `.o`）；仿真同 `run-wlbench-lte-pdsch-cgra`，`--nwords 65`。

算子级阶段拍数（WIN0 prof, `res[16..31]`；总 3,554,481 = prof 构建，门禁 3,536,504）：

| 阶段 | 拍数 | 占比（门禁分母） |
|---|---:|---:|
| Turbo 译码（lte_decode） | 1,577,189 | 44.6% |
| ofdm_modulate（FFT4096×2） | 959,719 | 27.1% |
| ofdm_demodulate（FFT4096×2） | 501,598 | 14.2% |
| map_to_grid | 370,501 | 10.5% |
| 其余（setup 1,864 / received 2 / transport_block 5,635 / encode 37,980 / modulate 21,358 / dmrs 2 / channel 2 / estimate 6,983 / equalise 21,786 / demap 41,181） | 117,0xx | 3.3% |

| 窗口（perf_cycles） | array_busy | issued·nop | dma_beats | agu_busy | bus_busy | CGRA | 运行中 | AGU | 带宽 | 总线事务 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ofdm_modulate（958,863） | 95,680 | 1,530,880·17,408 | 75,812 | 157,306 | 158,746 | 9.98% | 98.86% | 16.41% | 7.91% | 16.56% |
| ofdm_demodulate（500,387） | 95,680 | 1,530,880·17,408 | 75,812 | 161,546 | 162,968 | 19.12% | 98.86% | 32.28% | 15.15% | 32.57% |
| Turbo 译码 / decode（1,580,272） | 173,184 | 2,770,944·5,632 | 29,408 | 0 | 113,936 | 10.96% | 99.80% | 0.00% | 1.86% | 7.21% |

数据：`docs/reports/data/C7-lte-win{0..2}-dump.txt`（win0=decode, win1=ofdm_modulate, win2=ofdm_demodulate）。
注：decode 窗口 AGU=0、总线事务 7.21% 全为线性 DMA 搬运；C4 后 ofdm_modulate/demodulate AGU 16.41%/32.28%（旧 P4.72 为 90.44%/96.77%）。

## 3. NR 窗口补 idx65（总线事务）

prof 窗口此前只采 6 项（cycles/array_busy/issued/nop/dma_beats/agu_busy），不含 idx65。本轮把
`wlbench_cgra/core/wl_phy.c`（t3/t6/t2/t5/t9/txf/ldpc）与 `wl_mac.c`（lte_tick）的窗口数组扩为 7 项
（`_wi[7]` 追加 `65u`）；bench `GPCP_RTL/sw/soc/bench/wlbench_cgra_bm.c`
把各窗口 `bus_busy` 追加写到 `RESULT_BASE[598..606]`（原 [528..595] 6 项布局不变）；
`GPCP_RTL/sim/soc/Makefile` 的 `run-wlbench-cgra-tiled-profile` 目标 `--nwords 264 → 336`。

| 窗口（perf_cycles） | array_busy | issued·nop | dma_beats | agu_busy | bus_busy | CGRA | 运行中 | AGU | 带宽 | 总线事务 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| TX FFT64（165,469） | 3,505 | 56,080·0 | 2,065 | 10,248 | 5,233 | 2.12% | 100.00% | 6.19% | 1.25% | 3.16% |
| RX FFT64（122,872） | 3,332 | 53,312·0 | 1,120 | 8,908 | 3,308 | 2.71% | 100.00% | 7.25% | 0.91% | 2.69% |
| LDPC 译码（89,558） | 28,657 | 458,512·1,984 | 20,130 | 49,312 | 50,886 | 32.00% | 99.57% | 55.06% | 22.48% | 56.82% |

数据：`docs/reports/data/C7-nr-prof-dump.txt`（`run-wlbench-cgra-tiled-profile` 输出），日志 `docs/reports/logs/C7-nr-prof.log`。
（窗口拍数较 P4.47 旧值 166,936/118,964/91,170 变化来自重编/布局抖动。）

## 4. 与面板同步

- 表 B 注 WiFi 分子补齐：`35,394 / 566,304·3,936 / 466,242 / 27,142 / 467,305`（U_slot 99.30%、带宽 0.32 B/拍 = 3.96%）。
- §2 前三：LTE 两表由「未采集」填为 Turbo 译码 / ofdm_modulate / ofdm_demodulate；WiFi FFT256 单独补 195,911。
- 窗口表：NR 3 行总线事务填 3.16%/2.69%/56.82% 并更新窗口拍数；LTE 3 行、WiFi 3 行 + est+eq+demap 全部实测。
- 本轮无 RTL/微码改动；门禁数字不变（WiFi 685,285 / LTE 3,536,504 / NR 1,345,111）。
