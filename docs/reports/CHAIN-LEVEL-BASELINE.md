# 整链级基准与阶段分解（2026-12-27 初测；2026-12-28 P4.6b/P4.7 更新）

> **最新状态（2026-12-28，P4.5 + P4.6b + P4.7 完成后）**
> - **LTE PDSCH 整链**：**2,383,632 拍** vs CPU double 21,289,521 = **8.93×**
>   （P4.5 FFT4096 下沉 + P4.7 CPU 阶段优化，`docs/reports/P4.7-LTE-CPU-STAGES.md`）。
> - **WiFi 11be 整链**：**284,614 拍** vs 同源码 CPU 基线 1,261,552 = **4.43×**
>   （P4.6 FFT256 + Viterbi 下沉 + P4.6b 预缩核内化/Gold 优化，`docs/reports/P4.6-WIFI-TILED.md`）。
> - **tiled-smoke 296 字**：842,247 拍（P4.6 终树回归，本轮未重跑）vs 3,126,268 = 3.71×。
> - 历史：P4.5 后 LTE 2,656,646（8.00×）；P4.6 首版 WiFi 349,590（3.67×）；
>   P4.3 及更早 WiFi 931,698/1,285,287 为 `wifi_y` 双重 /256 退化口径（stale）。
> 目的：回答两个问题 —— ① **整链级**加速比是多少（不看块级）；
> ② 下沉之后，**整链最大可优化点**在哪里（阶段 × 拍数 × 占比 × 执行单元）。
> 数据均为 SoC（CVA6 + tiled CGRA 16 tile）实测 `rdcycle`；阶段剖分为 prof 构建测得
> （bench 保留 `WL_WIFI_STAGE_PROF`/`WL_FFT256_PROF`/`WL_LTE_STAGE_PROF` 宏开关）。
> 证据：`docs/reports/P4.6-wifi-tiled.log`、`docs/reports/P4.6-wifi-cpu-baseline.log`、
> `docs/reports/P4.6-wifi-prof-2026-12-28.txt`、`docs/reports/P4.7-lte-final.log`、
> `docs/reports/P4.7-lte-prof-2026-12-28.txt`、`docs/reports/P4.6-gates.log`。

## 1. 整链级基准（绝对拍数，CPU 基线实测）

| 整链（等级） | 当前拍数 | CPU 基线 | 加速比 | 下沉部分 | 结论 |
|---|---:|---:|---:|---|---|
| **LTE PDSCH 整链**（E2，2 符号 240RE QPSK / E=800 / CRC24A，crc_ok=1 tb_ok=1） | **2,383,632** | 21,289,521（同 bench 双精度 Turbo CPU 基线） | **8.93×** | Turbo + FFT4096 + CPU 小阶段优化（P4.2/P4.5/P4.7） | 已下沉 FFT/Turbo，CPU 拷贝/LLR 为剩余大头 |
| **WiFi 11be 整链**（E3，EHT SU 20MHz MCS0，7 符号） | **284,614** | 1,261,552（同源码关 tiled FFT/Viterbi，全 CPU LDPC 口径） | **4.43×** | FFT256 + Viterbi + LDPC（P4.6/P4.6b） | 已下沉 81.2% CPU 块 |
| **tiled-smoke 296 字**（E3 通用整链，samebin） | **842,247**（沿用 P4.6 回归） | 3,126,268 | **3.71×** | 数据面多算子，控制面仍 CPU | 本轮未重跑 |

> 历史演进：LTE 19,357,558（P4.4 前 1.10×）→ 2,656,646（P4.5 后 8.00×）→ **2,383,632（8.93×）**；
> WiFi 931,698（退化口径）→ 349,590（P4.6 3.67×）→ **284,614（4.43×）**。
> 同源码 CPU 基线随 CPU 侧优化小幅变化：WiFi 1,283,989 → 1,261,552（Gold 流式/成对提取）。

## 2. LTE PDSCH 整链阶段分解（P4.7 后，prof 构建，合计 2,383,734）

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 6 | `ofdm_modulate`（2×FFT4096 + CPU 拷贝/CP） | **783,004** | **32.8%** | CGRA 548k + CPU ~235k | 已下沉；CPU 拷贝大 |
| 12 | `decode`（Turbo 8 iter × 2 SISO） | **870,926** | **36.5%** | CGRA + CPU LLR ~288k | 已下沉；CPU LLR 大 |
| 8 | `ofdm_demodulate`（2×FFT4096 + RE 抽取） | **561,354** | **23.5%** | CGRA 548k + CPU 13k | 已下沉 |
| 4 | `dmrs`（CRS） | 8,504 | 0.36% | CPU | Gold 流式后大降 |
| 5 | `map_to_grid` | 32,071 | 1.35% | CPU | 64-bit 清零 |
| 11 | `demap`（解扰 + 解速率匹配） | 32,483 | 1.36% | CPU | 流式解扰 + 去取模 |
| 3 | `modulate`（加扰 + QPSK） | 17,441 | 0.73% | CPU | 融合去 e_sc |
| 1 | `transport_block`（TB + CRC24A） | 28,170 | 1.18% | CPU | 未优化 |
| 2 | `encode`（Turbo 编码 + 速率匹配） | 27,002 | 1.13% | CPU | 未优化 |
| 10 | `equalise`（ZF 均衡） | 18,566 | 0.78% | CPU | 未优化 |
| 9 | `estimate`（LS） | 3,127 | 0.13% | CPU | 未优化 |
| 0/7/11 | `setup`/`channel`/`received` | 969 | 0.04% | CPU | — |

FFT4096 合计 4 次调用 ≈ 1.10M（单次 probe 274,391；含 AGU/调度开销 4×FFT ≈1.37M 口径；
本表按 prof 实测 2×FFT 调制 548k + 2×FFT 解调 548k 计）；Turbo decode 871k；
其余 CPU 小阶段合计约 168k（拷贝 ~235k 另计在 ofdm_modulate 内，另 ~13k 为抽取/调用开销）。

## 3. WiFi 11be 整链阶段分解（P4.6b 后）

整链 **284,614 拍** = t_chain 158,273 + Viterbi 69,668 + tiled LDPC 56,673
（同源码 CPU 基线：t_chain 548,918 + Viterbi 281,623 + CPU LDPC 431,011 = 1,261,552）。
阶段剖分（prof 构建，`P4.6-wifi-prof-2026-12-28.txt`，含 ~3.5k rdcycle 开销）：

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 2 | `ofdm_demodulate`（**FFT256 ×7**，tiled 4×8×8） | **93,760** | **58.0%**（t_chain 内） | CGRA | 已下沉 |
| — | — stage1 radix-4+cmul（14 批，含核内预缩） | 30,678 | 19.0% | CGRA | |
| — | — stage2 radix-8+cmul（28 批） | 42,557 | 26.3% | CGRA（gather 22,663 / kernel 17,937） | |
| — | — stage3 radix-8（14 批） | 20,057 | 12.4% | CGRA | |
| — | — setup + flush | 24 | 0.0% | HAL | |
| 6a | `Viterbi`（K=7，42 步，tiled `viterbi_acs`） | **69,668** | **24.5%**（整链） | CGRA | 已下沉（4.04×） |
| 6b | `decode` LDPC（N648，tiled） | 56,673 | 19.9% | CGRA | 已下沉（~7.2×） |
| 4+5 | `equalise`+`demap`（融合） | 39,537 | 13.9% | CPU | 未下沉 |
| 3 | `estimate`（LS） | 18,060 | 6.3% | CPU | 未下沉 |
| 1 | `dmrs`（Gold QPSK LTF） | 10,413 | 3.7% | CPU | 流式 Gold + 成对提取 |
| — | 其余（开销/对齐） | ~2,000 | 0.7% | — | — |

## 4. tiled-smoke 296 字 阶段分解（P3.3 口径，841,479；当前门禁 842,247，沿用）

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

## 5. 整链最大可优化点（2026-12-28 更新结论）

**LTE PDSCH 整链（2.384M，8.93×）**：
1. **FFT4096 引擎 1.10M（4×274k，占 46%）**：每批 3 次 AGU run + 2 次核切换/常量重传 +
   TSTEP/常量开销；融合 `fft8+twiddle` 单核 + data/W 32-lane 合并 gather + twiddle 移近数据
   （≤64K 字内）可压引擎开销 25–35%（整链 ≈2.0M / 10.6×）。
2. **`ofdm_modulate` CPU 拷贝 ~235k**：f 按 bit-rev 读跨 4KB 冲突（~29 拍/复点）；
   FFT 输出序重排 / AGU 重排可再省 ~150k。
3. **Turbo decode 871k（36.5%）**：阵列 SISO + 传输开销外，CPU LLR ~288k（~168 拍/k，
   16 加载 + 28 次 max）；LLR 搬阵列或压缩算术可再省 100–200k。
4. **`ofdm_demodulate` 561k**：其中 FFT 548k，与 1 同源受益。
5. 其余 CPU 小阶段 ~174k（transport 28k / encode 27k / demap 32k / map 32k / equalise 18.6k…），单项 <2%。

**WiFi 11be 整链（284.6k，4.43×）**：
1. **FFT256 引擎 93.8k（32.9%）**：stage2 42.6k（gather 22.7k + kernel 17.9k）、stage1 30.7k、
   stage3 20.1k；融合核 + 合并 data/W gather + 减少常量重传可压 ~30k。
2. **Viterbi 69.7k（24.5%）**：42 步 ×1.66k，核仅 334，AGU/配置 ~1.3k；恒定 TSTEP 布局/减少配置
   可压 ~10–15k；进一步需 2 步/core 或跨步流水。
3. **tiled LDPC 56.7k（19.9%）**：N648 小码块复用 LTE 大层链（24 组×~2.36k），专用调度可压 ~20k。
4. **CPU 侧 68k（23.9%）**：equalise+demap 39.5k、estimate 18.1k、dmrs 10.4k；可微优化或下沉。

**tiled-smoke 296 字（3.71×）**：无单一巨大块。若要继续：`lte_tick` 174k（20.7%）、
`[3]` 113k（13.4%）、`init` 104k（12.4%）、`[2]`/`[9]` FFT8 链 host 转置/缩放 ~93k+57k。

**一句话**：两个大整链的“未下沉大块”都已被拿下；当前最大可优化点回到
**FFT 引擎自身的搬运/核切换开销（LTE 1.10M、WiFi 93.8k）**、**LTE ofdm_modulate 的 bit-rev CPU 拷贝 235k**、
**Turbo CPU LLR 288k** 与**已下沉引擎的 AGU/Viterbi/LDPC 调度开销**。

## 6. 复现

```bash
# LTE 整链（P4.7 后 2,383,632）
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra
# WiFi 整链（P4.6b 后 284,614）
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be
# tiled-smoke
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke
# WiFi 同源码 CPU 基线（关 tiled FFT/Viterbi）：
#   make -C GPCP_RTL/sw/soc BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 \
#        WL_WIFI_NO_TILED_FFT=1 WL_WIFI_NO_TILED_VIT=1 wlbench_wifi_11be
#   然后同 run-wlbench-wifi-11be 的 Vgpcp_soc 命令（--nwords 10）
```

阶段剖分做法：LTE bench `WL_LTE_STAGE_PROF=1` 写 `RESULT_BASE[16..29]`（先存局部数组避免
与 .bss 的 `yim` 重叠，末尾搬出），`--nwords 16`；WiFi bench `WL_WIFI_STAGE_PROF=1` 写
`RESULT_BASE[20..24]`，FFT 引擎 `WL_FFT256_PROF=1` 写 `g_fft256_prof[8]` 到
`RESULT_BASE[25..32]`（[6]/[7]=stage2 gather/kernel），`--nwords 17`；FFT4096 probe 用
`WL_FFT4096_PROF=1` 写 `RESULT_BASE[7..14]`。
