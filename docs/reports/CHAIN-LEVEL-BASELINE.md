# 整链级基准与阶段分解（2026-12-27 初测；2026-12-28 P4.26 更新；P4.27 加利用率 §7；P4.28 补 AGU busy）

> **P4.44 注（最新）**：P2 第二步——LLR 解扰（`wl_scr_llr_mask_packed_blk`）8 元素/迭代 +
> 简化 SWAR 取负：rx6[0] 7,386→4,699，[6] 窗口 71,899→68,876（CGRA 41.6%/AGU 30.4%/总线 29.2%）；
> 门禁 **677,175 拍**（−2,802 PASS）；samebin CPU 2,973,679 → **4.39×**；实际运行
> **360,835 / 2,663,130 = 7.38×**；利用率 含仿真 6.47/99.7/5.62/3.96、实际 12.14/99.7/10.55/7.44。
> 详见 `P4.44-P2-DESCRAMBLE.md`。

> **P4.43 注**：P2 第一步——`ph_rm_store_cb` copy 段（去 no-op clip + 64-bit
> 合并写）：rx6[2] 14,854→8,816，[6] 窗口 77,556→71,899（CGRA 39.9%/AGU 29.1%/总线 28.0%）；
> 门禁 **679,977 拍**（−5,489 PASS）；samebin CPU 2,973,180 → **4.37×**；实际运行
> **363,468 / 2,662,631 = 7.33×**。利用率含仿真 6.44/99.7/5.59/3.95；实际 12.05/99.7/10.47/7.39。
> 详见 `P4.43-P2-RM-STORE.md`。

> **P4.42 注**：P1——`ph_conv_channel`（仿真台架，[2] 内实测 37,264 拍）计入「实际运行」
> 剔除 → 实际运行 **368,839 / CPU 2,659,670 = 7.21×**（剔除和 316,627）；含仿真仍 685,466 / 4.33×。
> 实际运行利用率 11.88% / 99.7% / 10.32% / 7.28%。实际口径 Top：[6] 78,314(21.2%) >
> [2]净 59,505(16.1%) > [9] 58,864(16.0%) → **实际口径最大可优化点= [6]**（仿真口径仍 [2]）。
> FX core2 周边微优化两试（整数 maxabs / 4 累加器）均无收益已回退。详见 `P4.42-P1-CONV-EXCLUSION.md`。

> **P4.41 注**：NR EESM beta 幂共享（t=exp(−p10/24)，200 exp → 50 exp + 乘法链）：
> 门禁 **685,466 拍**（−32,361，PASS）；samebin CPU 2,970,219 → **4.33×**；
> 实际运行 **406,103 / 2,693,343 = 6.63×**（剔除和 279,363）。利用率：含仿真 6.39/99.7/5.55/3.92；
> 实际 10.79/99.7/9.37/6.61。lte_tick 窗口 29,675（自 174,128 累计 −83%）。
> 详见 `P4.41-NR-EESM-BETA-POWERS.md`。

> **P4.40 注**：NR `lte_tick` EESM 快速 exp（`wl_exp_fast`，10 阶 Horner
> 替代 18 项 Taylor；`wl_eff_sinr` 250 次 exp 换用）：门禁 **717,827 拍**（−123,888，−14.7%，
> PASS）；samebin CPU 3,021,073 → **4.21×**（原 3.71×）。双口径：含仿真 717,827 / 4.21×；
> 实际运行 **438,512 / 2,744,504 = 6.26×**（剔除和 279,315）。整链利用率：含仿真 6.10% /
> 99.7% / 5.30% / 3.74%；实际运行 **9.99% / 99.7% / 8.68% / 6.12%**。实际运行 Top：
> [2] 97,136(22.2%) > [6] 78,164(17.8%) > [9] 58,906(13.4%) > lte_tick 58,104(13.3%)。
> 详见 `P4.40-NR-EESM-FASTEXP.md`。

> **P4.39 注**：NR [5]/[9] 窗口补测（6-counter）：[5] 62,845 拍 CGRA 12.7% /
> 运行中 100.0% / AGU 2.3% / 总线 3.5%；[9] 58,842 拍 5.7% / 100.0% / 12.8% / 3.0%。
> 四窗口 array_busy 合计 43,459 ≈ 整链 43,805（99.2% 定位到段）。[2] 子项拆解
> （rdcycle）：TX FFT 54,505(57.2%) / **ph_conv_channel 37,248(39.1%，仿真台架)** /
> CP 拷贝 1,697；剔除仿真卷积后 [2] 净 ≈ 58k。门禁 PASS 841,715（`P4.39-nr.log`）。
> 详见 `P4.39-NR-T5-T9-WINDOW.md`。

> **P4.38 注**：规则修正——**已下沉（含部分）也算「可/已下沉 CGRA」✓**，最大可优化点 =
> 按拍数降序首个 ✓ 项（WiFi 恢复 FFT256 59,807；NR=[2] TX IFFT+CP+信道卷积 93,580；LTE=decode）。
> NR [2] 段窗口 94,392 拍：CGRA 3.7% / 运行中 100.0% / AGU 8.0% / 总线 2.2%（主要 CPU：CP+仿真卷积）；
> [6] 段窗口（CGRA 37.2%/99.6%/27.1%/26.1%）留作备选。门禁 PASS 841,715。详见 `P4.38-NR-T2-WINDOW.md`。

> **P4.37 注**：NR [6] 段（解扰+RM+LDPC 译码+CRC，易下沉最大点）窗口 6-counter 采集：
> 77,119 拍，CGRA **37.2%**（运行中 99.6%）/ AGU **27.1%** / 总线 **26.1%**（已部分在 CGRA，
> 与 accelerated=[2],[6a],[9] 一致）；默认门禁复测 841,715 PASS。详见 `P4.37-NR-T6-WINDOW.md`。

> **P4.35 注**：双口径（含仿真 / 实际运行）定稿：每链剔除「非真实基带函数」
> （NR 278,269 拍 = init+pack+[1]+[3]+mac 信道/到达+EVM+info 回写；LTE 4 拍；WiFi 0）后：
> NR 实际运行 **563,446 拍 / CPU 2,850,876 = 5.06×**（含仿真 841,715 = 3.71×）；
> LTE 1,757,438 = 12.11×；WiFi 181,346 = 5.57×。实际运行 top3：NR lte_tick 174,424
> (31.0%) / TX IFFT+CP+卷积 93,580 / 解扰+RM+LDPC 77,863；最大点两口径同（NR lte_tick、
> LTE decode、WiFi FFT256）。NR 实际运行整链利用率（分母 563,446）：CGRA 7.77% /
> 运行中 99.7% / AGU 6.76% / 总线 4.77%。详见 `P4.35-DUAL-CALIBER.md`。

> **P4.34 注**：NR 整链（=此前所称 tiled-smoke 296 字，`run-wlbench-cgra-tiled-smoke`，
> TRUTH C-02/P-10）三个最大点窗口补 `dma_beats`（6-counter 子集）→ **总线带宽占用率 0.0%**
> （lte_tick 174,184 / [3] 114,469 / init 104,432 拍）；门禁复测 841,715 PASS（`P4.34-nr.log`）。
> 术语：**NR 整链 = tiled-smoke**；**LTE 整链 = LTE PDSCH**（LTE 唯一 CGRA 整链门禁）；
> **WiFi 整链 = 11be**。

> **P4.33 注**：三条整链的最大可优化点窗口利用率表补齐（LTE 3 点 + smoke 3 点，
> WiFi 见 P4.31/P4.32）。LTE：decode 窗 774,840 拍 阵列 22.4%（U_slot 99.8%）/ AGU 0 /
> DMA 13.1% / 标量 64.6%；ofdm_modulate 526,374：17.1% / 99.1% / AGU 41.4% / 标量 41.3%；
> ofdm_demodulate 372,610：24.2% / 99.1% / AGU 58.4% / 标量 17.1%。smoke：lte_tick 174,166 /
> [3] 113,211 / init 104,412 三点阵列/AGU/DMA=0、标量 100%（5-counter 子集）→ 应软件下沉。
> 门禁复测：LTE 1,757,442 PASS、smoke 841,715 PASS。详见 `P4.33-ALLCHAINS-WINDOW-UTIL.md`。

> **P4.32 注**：补「未下沉 CPU 段」窗口表（`WL_WIFI_WIN_PROF=3`，
> estimate+equalise+demap）：窗口 31,403 拍，阵列 0% / AGU 0 / DMA 0 / 总线 0 /
> 标量 100%（STATE_CPU 31,774）→ 判定「应软件下沉/向量化」。规则澄清：第 2 段
> 「最大可优化点」= **启用 CGRA 下沉后的整链最大可优化点**（不限于已下沉程序，含
> 未下沉 CPU 段/搬运段），每个点都给窗口级硬件利用率表。详见 `P4.31-WINDOW-UTIL.md` §5。

> **P4.31 注**：被下沉程序**窗口级**硬件利用率（窗口 = 程序调用前后 65-counter 差分，
> prof 构建 `WL_WIFI_STAGE_PROF=1 WL_WIFI_WIN_PROF=0/1/2`，res[64..128]）。FFT256 窗口 62,478 拍：
> 阵列 19.9%（U_slot 99.4%）/ AGU 50.0% / 标量 28.8% / DMA 1.3% / 总线 35.8%（burst 1.03）；
> Viterbi 窗口 47,120：29.9%（99.7%）/ 42.0% / 27.3% / 0.8% / 27.8%；tiled LDPC 窗口 45,561：
> 18.6%（98.9%）/ 24.6% / **56.8%** / 0% / 16.6%。判定：核内微码到顶（U_slot≈99%），
> 阵列只占 19–30%，瓶颈在 AGU（FFT256 scatter 2×gather）与标量（LDPC 56.8%）。
> 默认门禁复测 181,346 PASS。详见 `P4.31-WINDOW-UTIL.md`。

> **P4.30 注**：WiFi FFT256 内部 AGU 剖分（prof 构建 `WL_FFT256_PROF`，采样
> `perf_read(PERF_AGU_BUSY)`，`g_fft256_prof[8..18]`，结果字 `res[25..44]`）。实测 FFT256
> AGU **31,212 拍** = stage1 12,396（39.7%）+ stage2 9,515（30.5%）+ stage3 9,301（29.8%）；
> 按操作 **scatter 18,674（59.8%）** > data gather 9,312（29.8%）> W gather 3,226（10.3%）；
> 每批 scatter 恰为 gather 的 2.0 倍（517 vs 258 / 261 vs 130）。默认构建门禁复测 **181,346 拍
> （5.57×）** 与 P4.29 完全一致。详见 `P4.30-FFT256-AGU-PROFILE.md`。

> **P4.29 注**：WiFi 整链补 AGU 阶段级剖分探针（`wlbench_wifi_11be.c` 8 次
> `perf_read(PERF_AGU_BUSY)` 快照 → 结果字 `[19..26]`，checker 打印）。实测 WiFi AGU 忙
> 62,205 拍 **100% 来自三个已下沉 CGRA 阶段**——FFT256 **31,211 拍（50.2%）**、Viterbi
> **19,775 拍（31.8%，占该阶段 42.5%）**、tiled LDPC **11,219 拍（18.0%，占 25.1%）**；
> dmrs/estimate/equalise/demap 的 AGU = 0（31,211+19,775+11,219=62,205 与 perf[64] 闭合）。
> 门禁 WiFi **181,346 拍（5.57×）**（+32 探针插桩抖动，PASS）。详见 `P4.29-WIFI-AGU-PROFILE.md`。

> **P4.28 注**：RTL 新增 AGU 专用忙计数器 `perf_agu_busy`（perf 索引 64 @0x0200，
> `g_busy` = G_GATH/G_SCAT/G_BURST/G_SHUF/G_BFP），bench/checker 扩到 65 计数器
> （`--nwords 65`，smoke `--nwords 192` 尾部 +1 字），PPA 240,676 cells / 361,599.07 µm² /
> 541.01 MHz（WNS +0.1516 ns）。门禁实测：LTE **1,757,442 拍（12.11×）**、WiFi **181,314 拍
> （5.57×）**、tiled-smoke **841,715 拍（3.71×）**。**AGU 忙占比：LTE 24.8%（435,368 拍）、
> WiFi 34.3%（62,204 拍）、smoke 4.5%（38,063 拍，其中 shuffle 7,308 拍）**——AGU 是 LTE/WiFi
> 最忙的 CGRA 硬件部件；四类拆分（阵+AGU+DMA+标量）LTE 20.1/24.8/5.9/≈49.2%、
> WiFi 19.3/34.3/0.6/≈45.7%、smoke 5.2/4.5/0.4/≈89.9%。详见 §7 与 `P4.28-AGU-BUSY.md`。

> **P4.27 注**：本轮仅补硬件利用率采集（bench 结果区 `[64..127]` perf 计数器），阶段分解仍按
> P4.26 口径；插桩重建后门禁实测 LTE **1,758,591 拍（12.11×）**、WiFi **181,241 拍（5.58×）**、
> tiled-smoke **841,706 拍（3.71×）**（LTE −4,360 / WiFi +9 为对象布局抖动，算法未改）。
> 首轮利用率与瓶颈判定见 §7 与 `docs/reports/P4.27-HW-UTILIZATION.md`。

> **最新状态（2026-12-28，P4.26 完成后）**
> - **LTE PDSCH 整链**：**1,762,951 拍** vs CPU double 21,289,521 = **12.08×**
>   （P4.5 FFT4096 + P4.7 CPU 阶段 + P4.8 融合核/小阶段 + P4.9 Turbo S=10 +
>   P4.10 equalise/map/demod + P4.12 ofdm_mod 展开 + P4.14 AGU 早发 AW + P4.15 AGU ready +
>   P4.16 ofdm rev8 化简 + P4.17 FFT 内核直启 + P4.18 Turbo fwd 直启 + P4.19 CRS 常量表 + P4.20 加扰常量表 + P4.23 demap bin 收集 + P4.24 热点对象 -O3 -funroll-loops + P4.26 FFT4096 lvl1/2 W 常驻复用，
>   `docs/reports/P4.25-WIFI-LDPC-O3.md`）。
> - **WiFi 11be 整链**：**181,232 拍** vs 同源码 CPU 基线（同 -O3 构建）1,010,731 = **5.58×**
>   （P4.6 FFT256+Viterbi 下沉 + P4.6b 预缩/Gold + P4.8 融合核/equalise + P4.10b Viterbi 偏移修正 +
>   P4.13 equalise 重排 + P4.14 AGU 早发 AW + P4.15 stage2 W 常驻 / Viterbi packed start / AGU ready +
>   P4.16 estimate 符号化 / 64B 对齐 + P4.17 flags 常驻 / FFT 内核直启 + P4.18 ACS 直启 + P4.19 LTF 常表 + P4.20 LTE 加扰常表 + P4.21 rg packed msg + P4.22 跳过训练符号 + P4.24 热点对象 -O3 -funroll-loops + P4.25 WiFi LDPC 驱动/调度对象 -O3，
>   `docs/reports/P4.25-WIFI-LDPC-O3.md`）。
> - **tiled-smoke 296 字**：**841,706 拍**（P4.17 门禁）vs 3,126,268 = 3.71×。
> - 历史：P4.5 后 LTE 2,656,646（8.00×）→ P4.7 2,383,632（8.93×）→ P4.8 2,188,483（9.73×）
>   → 2,148,232（9.91×，P4.9）→ 2,120,078（10.04×，P4.10）→ 2,083,873（10.22×，P4.12）
>   → 1,953,441（10.90×，P4.14）→ 1,930,155（11.03×，P4.15）→ 1,917,168（11.10×，P4.16）
>   → 1,895,312（11.23×，P4.17）→ 1,890,280（11.26×，P4.18）→ 1,886,381（11.29×，P4.19）→ 1,881,623（11.31×，P4.20）→ 1,876,324（11.35×，P4.23）→ 1,843,618（11.55×，P4.24）→ **1,762,951（12.08×，P4.26）**；
>   WiFi P4.6 349,590（3.67×）→ P4.6b 284,614（4.43×）→ 275,896（P4.10b）→ 272,783（4.58×，P4.13）
>   → 254,003（4.92×，P4.14）→ 239,877（5.18×，P4.15）→ 238,961（5.25×，P4.16）
>   → 236,292（5.34×，P4.17）→ 235,394（5.36×，P4.18）→ 224,733（5.54×，P4.19）→ 224,023（5.56×，P4.21）→ 205,156（5.60×，P4.22）→ 190,360（5.31×，P4.24）→ **181,232（5.58× vs -O3 CPU 1,010,731，P4.25）**；
>   更早 WiFi 931,698/1,285,287 为 `wifi_y` 双重 /256 退化口径（stale）。
> 目的：回答两个问题 —— ① **整链级**加速比是多少（不看块级）；
> ② 下沉之后，**整链最大可优化点**在哪里（阶段 × 拍数 × 占比 × 执行单元）。
> 数据均为 SoC（CVA6 + tiled CGRA 16 tile）实测 `rdcycle`；阶段剖分为 prof 构建测得
> （bench 保留 `WL_WIFI_STAGE_PROF`/`WL_FFT256_PROF`/`WL_LTE_STAGE_PROF`/`WL_FFT4096_PROF`）。
> 证据：`docs/reports/P4.19-lte.log`、`P4.19-lte-prof.txt`、`P4.19-wifi.log`、`P4.19-wifi-prof.txt`、
> `P4.19-wifi-cpu-baseline.log`、`P4.18-turbo-cgra.log`、`P4.17-fft4096-probe.log`、`P4.19-gates.log`。

## 1. 整链级基准（绝对拍数，CPU 基线实测）

| 整链（等级） | 当前拍数 | CPU 基线 | 加速比 | 下沉部分 | 结论 |
|---|---:|---:|---:|---|---|
| **LTE PDSCH 整链**（E2，2 符号 240RE QPSK / E=800 / CRC24A，crc_ok=1 tb_ok=1） | **1,757,442**（P4.28 门禁） | 21,289,521（同 bench 双精度 Turbo CPU 基线） | **12.11×** | Turbo(S=10)+FFT4096 融合/直启/W 常驻+CPU 小阶段+AGU 早发 AW/ready+ofdm rev 化简+常表+demap 收集+热点 -O3（P4.2..P4.26）+P4.28 AGU busy 计数器（RTL） | 已下沉 FFT/Turbo；AGU 忙 24.8% 为最忙 CGRA 部件，标量仍 ≈49.2% |
| **WiFi 11be 整链**（E3，EHT SU 20MHz MCS0，7 符号） | **181,346**（P4.29 门禁） | 1,010,731（同源码关 tiled FFT/Viterbi，同 -O3 构建，全 CPU LDPC 口径） | **5.57×** | FFT256(6符号)+Viterbi+LDPC+AGU ready/直启+LTF 常表+rg packed msg+跳过训练符号+热点 -O3+LDPC 驱动/调度 -O3（P4.6..P4.25）+P4.28 AGU busy 计数器（RTL）+P4.29 AGU 阶段剖分探针 | 已下沉 FFT256/Viterbi/LDPC；AGU 忙 34.3% 为最忙 CGRA 部件（FFT256 50.2%/Viterbi 31.8%/LDPC 18.0%），标量 ≈45.7% |
| **tiled-smoke 296 字**（E3 通用整链，samebin；= NR 整链） | **677,175**（P4.44 门禁） | 2,973,679 | **4.39×** | 数据面多算子，控制面仍 CPU；P4.40/41 EESM −156,249、P4.43 RM −5,489、P4.44 解扰 −2,802 | P4.44 门禁 PASS（AGU 5.62%，shuffle 7,308 拍）；实际运行口径 360,835 / 7.38× |

> 演进：LTE 19,357,558（1.10×）→ 2,656,646（P4.5 8.00×）→ 2,383,632（P4.7 8.93×）
> → 2,188,483（P4.8 9.73×）→ 2,148,232（P4.9 9.91×）→ 2,120,078（P4.10 10.04×）
> → 2,083,873（P4.12 10.22×）→ 1,953,441（P4.14 10.90×）→ 1,930,155（P4.15 11.03×）
> → 1,917,168（P4.16 11.10×）→ 1,895,312（P4.17 11.23×）→ 1,890,280（P4.18 11.26×）
> → 1,886,381（P4.19 11.29×）→ **1,881,623（P4.20 11.31×）**；
> WiFi 931,698（退化口径）→ 349,590（3.67×）→ 284,614（4.43×）→ 275,138（错误口径）
> → 275,896（P4.10b）→ 272,783（P4.13 4.58×）→ 254,003（P4.14 4.92×）→ 239,877（P4.15 5.18×）
> → 238,961（P4.16 5.25×）→ 236,292（P4.17 5.34×）→ 235,394（P4.18 5.36×）
> → **224,733（P4.19 5.54×）**。
> 单次 FFT4096 探针：274,391 → 244,384（P4.8）→ 211,776（P4.14）→ 205,947（P4.15）
> → 202,342（P4.17）→ 200,630（P4.24，22.12×）→ **180,548 拍**（P4.26，CPU 4,437,308 = **24.58×**，max_abs=2 LSB）。

## 2. LTE PDSCH 整链阶段分解（P4.26 后，正常门禁 1,762,951；FFT 部分按探针 180,548 折算）

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 12 | `decode`（Turbo 8 iter × 2 SISO，S=10） | **768,059** | **43.57%** | CGRA + CPU LLR ~288k | 已下沉；CPU LLR 大 |
| 6 | `ofdm_modulate`（2×FFT4096 361,096 + CPU 拷贝 165,470） | **526,566** | **29.87%** | CGRA + CPU | 已下沉；CPU 拷贝大 |
| 8 | `ofdm_demodulate`（2×FFT4096 361,096 + RE 抽取 11,298） | **372,394** | **21.12%** | CGRA | 已下沉 |
| 11 | `demap`（解扰 + 解速率匹配，bin 收集） | 22,185 | 1.26% | CPU | 流式解扰 + 去取模 |
| 5 | `map_to_grid` | 21,882 | 1.24% | CPU | 64-bit 清零 + 分组 |
| 2 | `encode`（Turbo 编码 + 速率匹配） | 21,168 | 1.20% | CPU | 去 `%` |
| 3 | `modulate`（加扰 + QPSK） | 12,082 | 0.69% | CPU | 流式直写 sym |
| 10 | `equalise`（ZF 均衡） | 7,740 | 0.44% | CPU | int32 + 分组 |
| 1 | `transport_block`（TB + CRC24A） | 4,168 | 0.24% | CPU | CRC 半字节表 |
| 9 | `estimate`（LS） | 2,781 | 0.16% | CPU | — |
| 4 | `dmrs`（CRS） | **2** | 0.00% | CPU | 常量表 |
| 0/7 | `setup`/`channel`/`received` | 836 | 0.05% | CPU | — |

构成：**FFT4096 4 次 ×180.5k = 722,192（40.96%）**；**Turbo decode 768.1k（43.57%，已超过 FFT 成为最大阶段）**；
CPU ofdm 位反序拷贝 **165,470（9.39%）**；RE 抽取 **11,298（0.64%）**；其余 CPU 小阶段 ~93k（5.3%）。
（单次 FFT4096 内部剖分见 P4.25 实测：scatter 73.1k/35.4%、fft8 53.5k/25.9%、data_gather 39.8k/19.3%、
w_gather 30.2k→P4.26 W 复用后 ~10.2k、setup 2.5k。）

## 3. WiFi 11be 整链阶段分解（P4.25 后）

整链 **181,232 拍** = t_chain 90,004 + Viterbi 46,466 + tiled LDPC 44,762
（同源码 CPU 基线同 -O3 构建：t_chain 424,117 + Viterbi 222,556 + CPU LDPC 364,058 = 1,010,731）。
阶段剖分（prof 构建，`P4.24-wifi-prof.txt`，含 ~1k rdcycle 开销、t_chain 90,860）：

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 2 | `ofdm_demodulate`（**FFT256 ×6**，跳过 STF，tiled 4×8×8） | **59,807** | **65.8%**（t_chain 内）/ 33.0%（整链） | CGRA | 已下沉 |
| — | — stage1 radix-4+cmul（12 批，含核内预缩） | 23,037 | 25.4% | CGRA | |
| — | — stage2 radix-8融合（24 批，W 常驻+内核直启） | 22,166 | 24.4% | CGRA（gather+scatter 11,512 / kernel 9,417） | |
| — | — stage3 radix-8（12 批，内核直启） | 14,123 | 15.5% | CGRA | |
| — | — setup + flush | 24 | 0.0% | HAL | |
| 6a | `Viterbi`（K=7，42 步，flags 常驻+ACS 直启，-O3） | **46,456**（normal 46,466） | **25.6%**（整链） | CGRA | 已下沉（4.79× vs -O3 CPU） |
| 6b | `decode` LDPC（N648，tiled，rg packed msg + 驱动/调度 -O3） | **44,762** | **24.7%**（整链） | CGRA | 已下沉（**8.14×** vs -O3 CPU 364,385） |
| 4+5 | `equalise`+`demap`（仅 SIG/DATA 4 符号） | 13,672 | 7.5%（整链）/ 15.0%（t_chain） | CPU | 未下沉 |
| 3 | `estimate`（LS，符号化点积） | 17,377 | 9.6%（整链）/ 19.1%（t_chain） | CPU | 未下沉 |
| 1 | `dmrs`（LTF 常量表） | **2** | 0.0% | CPU | 常量表 |

（t_chain prof 合计 90,860 = 2+59,807+17,377+13,672+2 取整。）

## 4. tiled-smoke 296 字 阶段分解（P3.3 口径；当前 P4.17 门禁 841,706）

| 项目 | 拍数 | 占比 |
|---|---:|---:|
| `lte_tick`（MAC 调度/控制层，CPU） | **174,055** | **20.7%** |
| `[3]` 每符号 RX 噪声 + 写 grid | **113,066** | **13.4%** |
| `init`（初始化段） | **104,308** | **12.4%** |
| `[2]` 每符号 TX IFFT+CP+信道卷积（含 CGRA FFT8 链） | 93,079 | 11.1% |
| `[6]` 解扰/解速率匹配片段 | 77,033 | 9.2% |
| `[9]` 每符号 RX FFT（含 CGRA FFT8 链） | 57,339 | 6.8% |
| `[5]` 均衡 + 解调（LLR） | 56,523 | 6.7% |
| `[0]` TX 载荷/CRC/LDPC 编码/速率匹配/加扰 | 39,987 | 4.8% |
| `[1]` 信道构建 + h_fft | 24,940 | 3.0% |
| `[8]` QAM 映射 / 资源置换 | 20,683 | 2.5% |
| `pack`（收尾打包） | 8,777 | 1.0% |
| 其余（[4] DMRS 3,507 / [7] LDPC 译码 3,685 / [10] 82） | 7,274 | 0.9% |

最大单块是控制面 `lte_tick` 20.7%，没有单一 >25% 的算子块（数据面已较为均衡）。

## 5. 整链最大可优化点（2026-12-28 P4.24 更新结论）

**LTE PDSCH 整链（1.763M，12.08×）**：
1. **Turbo decode 768.1k（43.57%）**：SISO 阵列/DMA ~500k + CPU LLR ~288k（~168 拍/k，16 加载 +
   14×4 指令 max；alpha/beta 行冷加载占大头）；fwd 直启已省 4k；逆序扫描尝试 +9k 已回退；
   下一步 LLR 下阵列或预取/布局改造。
2. **FFT4096 引擎 4×180.5k ≈ 722.2k（40.96%）**：P4.26 lvl1/2 W 常驻后单次 180,548（−10.0%）；
   内部（P4.25 prof 实测）**scatter 73.1k（35.4%，2.23 拍/字=单字 AXI 写）** + fft8 53.5k +
   data_gather 39.8k + w_gather ~10.2k + setup 2.5k；进一步需 burst scatter/lvl2 半阵列（8/16 tile）/
   scatter 与 kernel 双缓冲重叠或层融合。
3. **ofdm_modulate CPU 拷贝 165.5k（9.39%）**：成对 16B D$ 行 + 2× 展开 + rev8(k+1) 化简，接近带宽下限。
4. **ofdm_demodulate 372.4k（21.12%）**：FFT 361.1k + 抽取 11.3k，与 2 同源受益。
5. 其余 CPU 小阶段 ~93k（demap 22.2k / map 21.9k / encode 21.2k / modulate 12.1k / equalise 7.7k…）。

**WiFi 11be 整链（181.2k，5.58× vs -O3 CPU）**：
1. **t_chain 90.0k（49.7%）**：FFT256 59.8k（s2 22.2k / s1 23.0k / s3 14.1k，6 符号）；equalise+demap 13.7k（4 符号）；
   estimate 17.4k（D$ 行随机访问主导）；dmrs 已消除。
2. **Viterbi 46.5k（25.6%）**：42 步 ×1,106，核 334；scatter ~288/步 + gather ~209 + flags 常驻 +
   packed start；下一步可考虑决策槽/搬运合并或状态布局削减 mirror 写。
3. **tiled LDPC 44.8k（24.7%）**：24 组 ~1.87k，小码块复用 LTE 大层链；P4.25 驱动/调度对象 -O3 后
   54.0k→44.8k（8.14× vs CPU 364,385），剩余为运行时（-O2）与 kernel 搬运。
4. **CPU 侧 31.0k（17.1%）**：equalise+demap 13.7k、estimate 17.4k。

**tiled-smoke 296 字（3.71×，841,706）**：无单一巨大块。`lte_tick` 174k（20.7%）、`[3]` 113k（13.4%）、
`init` 104k（12.4%）、`[2]`/`[9]` FFT8 链 host 转置/缩放 93k+57k。

**一句话**：P4.19–P4.26 将 Gold 序列常表化、LDPC rg 调度紧凑化、跳过 WiFi 未消费训练符号、热点对象/LDPC 驱动 -O3 -funroll-loops 与 FFT4096 lvl1/2 W 常驻复用，LTE 达 12.08×、WiFi 181.2k（5.58× vs -O3 CPU）；当前最大可优化点是 **LTE Turbo CPU LLR（~288k，decode 768.1k 占 43.6%）** 与 **LTE FFT4096 搬运（scatter 73.1k 占单次 35.4%，2.23 拍/字）**、**LTE ofdm 拷贝（165.5k）** 与 **WiFi t_chain CPU equalise/estimate（31k）**以及 **Viterbi/LDPC 搬运开销**。

## 6. 复现

```bash
# LTE 整链（P4.28 门禁 1,757,442）
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra
# WiFi 整链（P4.28 门禁 181,314）
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be
# tiled-smoke（P4.28 门禁 841,715）
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke
# FFT4096 探针
make -C GPCP_RTL/sim/soc run-wlbench-fft4096-probe
# 同源码 CPU 基线（WiFi）：WL_WIFI_NO_TILED_FFT=1 WL_WIFI_NO_TILED_VIT=1 构建 wlbench_wifi_11be
```

阶段剖分：LTE `WL_LTE_STAGE_PROF=1`（`RESULT_BASE[16..29]`，`--nwords 16`）；
WiFi `WL_WIFI_STAGE_PROF=1` + `WL_FFT256_PROF=1`（`RESULT_BASE[20..32]`，`--nwords 17`）；
FFT4096 `WL_FFT4096_PROF=1`（`RESULT_BASE[7..14]`）。

## 7. 整链硬件部件利用率（P4.28：含 AGU busy 首轮实测，2026-12-28）

> 采集：LTE/WiFi bench 结果区 `[64..128]` 写 perf.h 的 **65** 个计数器（`--nwords 65`；
> idx64 = `perf_agu_busy` @ MMIO 0x0200，P4.28 新增）；smoke 结果字 `[313..377]`
> （`--nwords 192`）。`GPCP_RTL/tools/checks/cgra_util_report.py` 统一口径并在 checker 打印；
> tiled-smoke 用 `cgra_util_chain.py`。日志：`P4.28-lte.log`、`P4.28-wifi.log`、
> `P4.28-tiled-smoke.log`；报告 `P4.28-AGU-BUSY.md`。
> 口径：U_time=array_busy/perf_cycles；U_slot=(issued−nop)/issued；
> U_pe_run=Σpe_active/(16×array_busy)；U_pe_all=Σpe_active/(16×perf_cycles)；
> **AGU 忙 = `g_busy`（G_GATH/G_SCAT/G_BURST/G_SHUF/G_BFP 非空闲拍）/perf_cycles**，
> 与 DMA 拷贝引擎互斥、与阵列可重叠（未联合计数，不入互斥账本）；`shuf_cycles` ⊂ AGU 忙；
> 带宽峰值=64-bit AXI 单向 8 B/拍（实测=dma_beats×8/拍）；「整链归一化」分母=实测整链拍数
> （阵列/DMA/AGU 取计数拍、CPU 取余量；perf 观测窗/整链：LTE 100.2%、WiFi 105.8%、smoke 99.9%）。
> **四类拆分** = 阵列 + AGU + DMA + 标量（标量 = 余量 − AGU，假设 AGU 忙拍落在 CPU 桶内且与阵列零重叠）。

| 指标 | LTE PDSCH（1,757,442） | WiFi 11be（181,314） | tiled-smoke（841,715） |
|---|---|---|---|
| 互斥账本（perf 窗） | 阵 20.1%（353,536）/ DMA 5.9%（103,995）/ CPU 74.0%（1,303,048），合计 100.0% | 阵 18.2%（34,986）/ DMA 0.6%（1,170）/ CPU 81.0%（155,358），合计 99.9% | 阵 5.2%（43,805）/ DMA 0.4%（3,091）/ CPU 94.5%，合计 100% |
| **AGU 忙（idx64，新）** | **24.73% 窗 / 24.77% 整链（435,368 拍）** | **32.44% 窗 / 34.31% 整链（62,204 拍）** | **4.53% 窗 / 4.52% 整链（38,063 拍）** |
| 其中 SPAD shuffle（⊂ AGU） | 0 拍 | 0 拍 | 7,308 拍（占 AGU 忙 19.2%） |
| agu_ar（AR 次数） | 168,448（2.58 拍/AR） | 21,704（2.87 拍/AR） | 1,511（25.2 拍/AR） |
| **四类拆分（整链归一化）** | 阵 20.12% + AGU 24.77% + DMA 5.92% + 标量 ≈49.19% | 阵 19.30% + AGU 34.31% + DMA 0.65% + 标量 ≈45.75% | 阵 5.20% + AGU 4.52% + DMA 0.37% + 标量 ≈89.91% |
| 硬件合计（阵+AGU+DMA） | 50.81% | 54.25% | 10.09% |
| U_time / U_pe_all | 20.1% / 20.0% | 18.2% / 18.1%（整链 19.3% / 19.2%） | 5.2% / 5.2% |
| U_slot / U_pe_run | 99.5% / 99.5% | 99.4% / 99.4% | 99.7% / 99.7% |
| 阵列 runs / 均次拍数 | 992 / 356.4 拍 | 126 / 277.7 拍 | 289 / 151.6 拍 |
| SPAD bank 冲突 / word 冲突 | 0.00% / 0 | 0.00% / 0 | 0.00% / 0 |
| dma_busy / starts / words / beats / bursts（均 burst） | 5.9% / 404 / 45,024 / 330,848 / 300,820（1.1） | 0.6% / 8 / 1,056 / 43,040 / 39,559（1.1） | 0.4% / 37 / 2,745 / 26,849 / 3,077（8.7） |
| DMA 等待占 DMA 忙（ar/aw/b/data） | 1.7%（1,058/706/0/0） | 5.6%（66/0/0/0） | 4.9%（150/0/0/0） |
| 总线带宽（整链归一） | 1.51 B/拍 = 18.83% 峰值 | 1.90 B/拍 = 23.74% 峰值 | 0.26 B/拍 = 3.19% 峰值 |
| imem_writes / mmio_spad_wr/rd | 17,632 / 7,544 / 2 | 1,056 / 184 / 0 | 2,478 / 164 / 3 |

**判定**：三条整链均远未到硬件瓶颈——**AGU 是 LTE/WiFi 最忙的 CGRA 硬件部件（24.8% / 34.3%，
高于阵列 20.1% / 19.3%）**，DMA 5.9% / 0.6% / 0.4%，AXI 带宽 18.8% / 23.7% / 3.2% 峰值，
硬件合计仅 50.8% / 54.3% / 10.1%；已下沉核内 U_slot≈99.5%+（发射槽无 NOP 气泡）。析出 AGU 后
CPU 标量仍占 49.2% / 45.7% / 89.9%。下一步：① AGU 搬运优化（LTE FFT4096 单字 scatter
均 burst 1.1、2.58 拍/AR → burst scatter/收紧；WiFi AGU 34.3% 最高）：AGU 忙降 10% 按实测
拍数线性推算 LTE −43.5k→12.42×、WiFi −6.2k→5.77×、smoke −3.8k→3.73×；② 继续下沉 CPU 标量
（LTE Turbo LLR ~288k、ofdm 拷贝 165k；WiFi estimate/equalise/LLR 打包；smoke lte_tick/init），
而非加 PE/加带宽。遗留：AGU 与阵列重叠未联合计数（四类拆分依赖零重叠假设）。
（P4.27 首轮仅阵列/DMA/CPU：1,758,591 拍时阵 20.1%/DMA 5.9%/CPU 74.0%、WiFi 19.3/0.6/80.1、
smoke 5.2/0.4/94.4，见 `P4.27-HW-UTILIZATION.md`。）

### 7.1 WiFi AGU 阶段级剖分（P4.29，2026-12-28）

探针：`wlbench_wifi_11be.c` 8 次 `perf_read(PERF_AGU_BUSY)` 快照（窗口 A entry/dmrs/fft256/
estimate/equalise/demap/viterbi → 结果字 `[19..25]` raw；窗口 B LDPC → `[26]`），checker
相邻相减打印。仅默认构建有效（`WL_WIFI_STAGE_PROF` 下 `res[20..24]` 被阶段拍数复用）。

| 阶段 | AGU busy（拍） | 占总 AGU 62,205 | 占该阶段拍数 |
|---|---:|---:|---:|
| ofdm_demodulate（FFT256 ×6） | **31,211** | **50.2%** | —（阶段 prof 59,807 参考 ≈52%） |
| Viterbi | **19,775** | **31.8%** | **42.5%**（/46,490） |
| tiled LDPC | **11,219** | **18.0%** | **25.1%**（/44,681） |
| dmrs / estimate / equalise / demap | 0 | 0.0% | — |
| **合计** | **62,205** | **100%** | = perf[64]，闭合误差 0 拍 |

（门禁：WiFi **181,346 拍**（P4.29 门禁，+32 探针插桩），t_chain 90,175 / t_vit 46,490 /
t_hw_ldpc 44,681，PASS，日志 `P4.29-wifi.log`。剖分结论：AGU 100% 在已下沉 CGRA 阶段内，
CPU 阶段 AGU=0；下一步 AGU 优化按 FFT256 → Viterbi → LDPC 顺序定靶。）

### 7.2 WiFi FFT256 AGU 内部剖分（P4.30，2026-12-28）

prof 构建：`BUILD=../../build/sw_wifi_tiled_prof WCC_TILED=1 WL_BSS_CLEAR=0
WL_WIFI_STAGE_PROF=1 WL_FFT256_PROF=1`（`wl_tiled_fft256.c` `g_fft256_prof[8..18]` →
`res[25..44]`；dump `GPCP_RTL/sim/soc/build_tiled/wifi_11be_prof_dump.txt`）。

| stage（批数） | AGU 总（拍） | 占总 AGU | 占 stage 时间 | 明细（每批平均） |
|---|---:|---:|---:|---|
| stage1 radix-4+cmul（12 批） | **12,396** | **39.7%** | 52.0%（23,853） | data gather 3,096（258/批）+ W gather 3,096（258/批）+ scatter 6,204（517/批） |
| stage2 radix-8（24 批） | **9,515** | **30.5%** | 41.5%（22,950） | W 常驻 130（1 次）+ data gather 3,120（130/批）+ scatter 6,265（261/批） |
| stage3 radix-8（12 批） | **9,301** | **29.8%** | 64.0%（14,545） | gather 3,096（258/批）+ scatter 6,205（517/批） |
| **合计** | **31,212** | **100%** | — | 明细和 = stage 总（闭合）；≈ P4.29 默认构建 31,211（+1 拍） |

按操作：**scatter 18,674（59.8%）** > data gather 9,312（29.8%）> W gather 3,226（10.3%）。
规律：**每批 scatter = 2.0 × gather**（写吞吐为读的一半）。默认构建门禁复测 181,346 拍
与 P4.29 完全一致（不改行为）。

### 7.3 被下沉程序窗口级硬件利用率（P4.31，2026-12-28）

窗口 = 程序调用前后 perf 65-counter 差分（prof：`WL_WIFI_STAGE_PROF=1 WL_WIFI_WIN_PROF=0/1/2`，
`res[64..128]`；dump `build_tiled/wifi_11be_prof_{fft256,viterbi,ldpc}_dump.txt`）。

| 指标（窗口口径） | FFT256 | Viterbi | tiled LDPC |
|---|---:|---:|---:|
| 窗口拍数（perf_cycles） | 62,478 | 47,120 | 45,561 |
| 阵列 U_time | 19.9% | 29.9% | 18.6% |
| U_slot / U_pe_run | 99.4% / 99.4% | 99.7% / 99.7% | 98.9% / 98.9% |
| U_pe_all / MAC | 19.8% / 0% | 29.8% / 0% | 18.4% / 0% |
| runs / 均次拍 | 60 / 207 | 42 / 335 | 24 / 354 |
| AGU busy | 50.0%（31,212） | 42.0%（19,775） | 24.6%（11,220） |
| DMA busy | 1.3% | 0.8% | 0.0% |
| 标量（余量） | 28.8% | 27.3% | 56.8% |
| 总线 B/拍（%峰值 8B/拍） | 2.86（35.8%） | 2.23（27.8%） | 1.33（16.6%） |
| 平均 burst / agu_ar | 1.03 / 12,416 | 1.03 / 6,736 | 1.48 / 2,552 |
| bank 冲突 / word 冲突 | 0 / 0 | 0 / 0 | 0 / 0 |
| 三桶账本 / 窗口 | 100.6% | 100.8% | 99.8% |

未下沉 CPU 段（P4.32，WL_WIFI_WIN_PROF=3；estimate+equalise+demap）：窗口 31,403 拍，
阵列 0% / AGU 0 / DMA 0 / 总线 0 / 标量 100%（31,774）→ 判定「应软件下沉/向量化」。

判定：三个程序核内微码均到软件极限（U_slot 98.9~99.7%），但阵列只占窗口 18.6~29.9%；
FFT256 的 AGU 50.0%（scatter 59.8% 且 2×gather）→ 改硬件优先；Viterbi AGU 42.0%+标量 27.3%；
LDPC 标量 56.8% 最大 → 软件调度空间最大。

### 7.4 LTE / tiled-smoke 最大可优化点窗口利用率（P4.33，2026-12-28）

LTE：`WL_LTE_STAGE_PROF=1` + `WL_LTE_WIN_PROF=0/1/2`（0=decode 1=ofdm_mod 2=ofdm_demod），
窗口 65-counter 差分 → `RESULT_BASE[64..128]`。smoke：`WL_PROFILE=1` 构建，窗口 5-counter
子集（cycles/array_busy/state_dma/state_cpu/agu_busy）→ `RESULT_BASE[528..542]`。

| 指标（窗口口径） | LTE decode | LTE ofdm_mod | LTE ofdm_demod | NR lte_tick | NR [3] 噪声 | NR init |
|---|---:|---:|---:|---:|---:|---:|
| 窗口拍数 | 774,840 | 526,374 | 372,610 | 174,184 | 114,469 | 104,432 |
| 阵列 U_time | 22.4% | 17.1% | 24.2% | 0% | 0% | 0% |
| U_slot / U_pe_run | 99.8% | 99.1% | 99.1% | — | — | — |
| AGU busy % | 0% | 41.4% | 58.4% | 0 | 0 | 0 |
| DMA busy % | 13.1% | 0.2% | 0.3% | 0 | 0 | 0 |
| 标量 % | 64.6% | 41.3% | 17.1% | 100.0% | 100.2% | 100.0% |
| 总线 B/拍（%峰值） | 0.30（3.8%） | 2.29（28.6%） | 3.24（40.4%） | 0（0.0%） | 0（0.0%） | 0（0.0%） |
| 均 burst / agu_ar | 24.5 / 0 | 1.0 / 84,224 | 1.0 / 84,224 | — | — | — |
