# 整链级基准与阶段分解（2026-12-27 初测；2026-12-28 P4.15 更新）

> **最新状态（2026-12-28，P4.15 完成后）**
> - **LTE PDSCH 整链**：**1,930,155 拍** vs CPU double 21,289,521 = **11.03×**
>   （P4.5 FFT4096 + P4.7 CPU 阶段 + P4.8 融合核/小阶段 + P4.9 Turbo S=10 +
>   P4.10 equalise/map/demod + P4.12 ofdm_mod 展开 + P4.14 AGU 早发 AW + P4.15 AGU ready 启动，
>   `docs/reports/P4.15-DRIVER-TIGHTEN.md`）。
> - **WiFi 11be 整链**：**239,877 拍** vs 同源码 CPU 基线 1,243,679 = **5.18×**
>   （P4.6 FFT256+Viterbi 下沉 + P4.6b 预缩/Gold + P4.8 融合核/equalise + P4.10b Viterbi 偏移修正 +
>   P4.13 equalise 重排 + P4.14 AGU 早发 AW + P4.15 stage2 W 常驻 / Viterbi packed start / AGU ready，
>   `docs/reports/P4.15-DRIVER-TIGHTEN.md`）。
> - **tiled-smoke 296 字**：**841,706 拍**（P4.15 门禁）vs 3,126,268 = 3.71×。
> - 历史：P4.5 后 LTE 2,656,646（8.00×）→ P4.7 2,383,632（8.93×）→ P4.8 2,188,483（9.73×）
>   → 2,148,232（9.91×，P4.9）→ 2,120,078（10.04×，P4.10）→ 2,083,873（10.22×，P4.12）
>   → 1,953,441（10.90×，P4.14）→ **1,930,155（11.03×，P4.15）**；
>   WiFi P4.6 349,590（3.67×）→ P4.6b 284,614（4.43×）→ 275,896（P4.10b）→ 272,783（4.58×，P4.13）
>   → 254,003（4.92×，P4.14）→ **239,877（5.18×，P4.15）**；
>   更早 WiFi 931,698/1,285,287 为 `wifi_y` 双重 /256 退化口径（stale）。
> 目的：回答两个问题 —— ① **整链级**加速比是多少（不看块级）；
> ② 下沉之后，**整链最大可优化点**在哪里（阶段 × 拍数 × 占比 × 执行单元）。
> 数据均为 SoC（CVA6 + tiled CGRA 16 tile）实测 `rdcycle`；阶段剖分为 prof 构建测得
> （bench 保留 `WL_WIFI_STAGE_PROF`/`WL_FFT256_PROF`/`WL_LTE_STAGE_PROF`/`WL_FFT4096_PROF`）。
> 证据：`docs/reports/P4.15-lte.log`、`P4.15-lte-prof.txt`、`P4.15-wifi.log`、`P4.15-wifi-prof.txt`、
> `P4.15-wifi-cpu-baseline.log`、`P4.15-fft4096-probe.log`、`P4.15-gates.log`。

## 1. 整链级基准（绝对拍数，CPU 基线实测）

| 整链（等级） | 当前拍数 | CPU 基线 | 加速比 | 下沉部分 | 结论 |
|---|---:|---:|---:|---|---|
| **LTE PDSCH 整链**（E2，2 符号 240RE QPSK / E=800 / CRC24A，crc_ok=1 tb_ok=1） | **1,930,155** | 21,289,521（同 bench 双精度 Turbo CPU 基线） | **11.03×** | Turbo(S=10)+FFT4096 融合核+CPU 小阶段+AGU 早发 AW/ready（P4.2/4.5/4.7/4.8/4.9/4.10/4.12/4.14/4.15） | 已下沉 FFT/Turbo，CPU 拷贝/LLR 为剩余大头 |
| **WiFi 11be 整链**（E3，EHT SU 20MHz MCS0，7 符号） | **239,877** | 1,243,679（同源码关 tiled FFT/Viterbi，全 CPU LDPC 口径，P4.15 重测） | **5.18×** | FFT256+Viterbi+LDPC+AGU 早发 AW/ready+驱动收紧（P4.6/4.6b/4.8/4.10b/4.13/4.14/4.15） | 已下沉 FFT256/Viterbi/LDPC |
| **tiled-smoke 296 字**（E3 通用整链，samebin） | **841,706**（P4.15 门禁） | 3,126,268 | **3.71×** | 数据面多算子，控制面仍 CPU | P4.15 全量门禁 PASS |

> 演进：LTE 19,357,558（1.10×）→ 2,656,646（P4.5 8.00×）→ 2,383,632（P4.7 8.93×）
> → 2,188,483（P4.8 9.73×）→ 2,148,232（P4.9 9.91×）→ 2,120,078（P4.10 10.04×）
> → 2,083,873（P4.12 10.22×）→ 1,953,441（P4.14 10.90×）→ **1,930,155（P4.15 11.03×）**；
> WiFi 931,698（退化口径）→ 349,590（3.67×）→ 284,614（4.43×）→ 275,138（错误口径）
> → 275,896（P4.10b）→ 272,783（P4.13 4.58×）→ 254,003（P4.14 4.92×）→ **239,877（P4.15 5.18×）**。
> 单次 FFT4096 探针：274,391 → 244,384（P4.8）→ 211,776（P4.14）→ **205,947 拍**
> （CPU 4,437,374 = **21.55×**，max_abs=2 LSB）。

## 2. LTE PDSCH 整链阶段分解（P4.15 后，prof 构建合计 1,930,319；正常门禁 1,930,155）

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 12 | `decode`（Turbo 8 iter × 2 SISO，S=10） | **792,746** | **41.07%** | CGRA + CPU LLR ~288k | 已下沉；CPU LLR 大 |
| 6 | `ofdm_modulate`（2×FFT4096 ~412k + CPU 拷贝 ~180k） | **592,285** | **30.68%** | CGRA + CPU | 已下沉；CPU 拷贝大 |
| 8 | `ofdm_demodulate`（2×FFT4096 ~412k + RE 抽取 ~12k） | **423,653** | **21.95%** | CGRA + CPU | 已下沉 |
| 11 | `demap`（解扰 + 解速率匹配） | 30,394 | 1.57% | CPU | 流式解扰 + 去取模 |
| 5 | `map_to_grid` | 23,207 | 1.20% | CPU | 64-bit 清零 + 分组 |
| 2 | `encode`（Turbo 编码 + 速率匹配） | 22,979 | 1.19% | CPU | 去 `%` |
| 3 | `modulate`（加扰 + QPSK） | 17,460 | 0.90% | CPU | 流式直写 sym |
| 10 | `equalise`（ZF 均衡） | 10,372 | 0.54% | CPU | int32 + 分组 |
| 4 | `dmrs`（CRS） | 8,591 | 0.45% | CPU | Gold 流式 |
| 1 | `transport_block`（TB + CRC24A） | 4,543 | 0.24% | CPU | CRC 半字节表 |
| 9 | `estimate`（LS） | 3,121 | 0.16% | CPU | — |
| 0/7 | `setup`/`channel`/`received` | 968 | 0.05% | CPU | — |

构成：**FFT4096 4 次 ≈ 4×205.9k = 824k（42.7%）**；**Turbo decode 793k（41.1%）**；
CPU ofdm 位反序拷贝 ~180k（9.3%）；其余 CPU 小阶段 ~132k（6.9%）。
FFT4096 单次：P4.14 prof 分段 data gather 41,933 / W gather 31,872 / kernel 58,065 /
scatter 74,986 / setup 3,117；P4.15 将 448 次 AGU 启动改为 `run_lb_ready`（每次省 ~12 拍 busy 预轮询）
共 −5,829 → **205,947**。

## 3. WiFi 11be 整链阶段分解（P4.15 后）

整链 **239,877 拍** = t_chain 126,073 + Viterbi 59,270 + tiled LDPC 54,534
（同源码 CPU 基线 P4.15 重测：t_chain 548,800 + Viterbi 281,629 + CPU LDPC 413,250 = 1,243,679；
对象/链接布局变化使旧基线 1,250,074 降 6,395，故统一采用同轮基线）。
阶段剖分（prof 构建，`P4.15-wifi-prof.txt`，含 ~1k rdcycle 开销、t_chain 126,829）：

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 2 | `ofdm_demodulate`（**FFT256 ×7**，tiled 4×8×8） | **70,319** | **55.4%**（t_chain 内）/ 29.3%（整链） | CGRA | 已下沉 |
| — | — stage1 radix-4+cmul（14 批，含核内预缩） | 26,557 | 20.9% | CGRA | |
| — | — stage2 radix-8融合（28 批，W 常驻 spad16..31） | 26,654 | 21.0% | CGRA（gather+scatter 13,459 / kernel 11,718） | |
| — | — stage3 radix-8（14 批） | 16,633 | 13.1% | CGRA | |
| — | — setup + flush | 24 | 0.0% | HAL | |
| 6a | `Viterbi`（K=7，42 步，tiled `viterbi_acs`，packed start） | **59,270** | **24.7%**（整链） | CGRA | 已下沉（4.75×） |
| 6b | `decode` LDPC（N648，tiled） | 54,534（normal；prof 54,593） | 22.7% | CGRA | 已下沉（7.58×） |
| 4+5 | `equalise`+`demap`（融合，k 外层复用 h/yoff） | 28,291 | 22.3%（t_chain） | CPU | 未下沉 |
| 3 | `estimate`（LS，倒数移位） | 17,944 | 14.1% | CPU | 未下沉 |
| 1 | `dmrs`（Gold QPSK LTF） | 10,273 | 8.1% | CPU | 流式 Gold |

（t_chain prof 合计 126,829 = 10,273+70,319+17,944+28,291+2。）

## 4. tiled-smoke 296 字 阶段分解（P3.3 口径；当前 P4.15 门禁 841,706）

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

## 5. 整链最大可优化点（2026-12-28 P4.15 更新结论）

**LTE PDSCH 整链（1.930M，11.03×）**：
1. **FFT4096 引擎 4×205.9k ≈ 824k（42.7%）**：P4.14 scatter 早发 AW（3→2 拍/字）+ P4.15 ready 启动后
   单次 205.9k；剩余 scatter ~73k（2 拍/字=单字 AXI 写协议下限）+ kernel 58k + data/W gather ~73k；
   进一步需 burst scatter/平面化布局改写（level2 8 tile 半利用）或层融合。
2. **Turbo decode 793k（41.1%）**：SISO 阵列/DMA ~505k + CPU LLR ~288k（~168 拍/k，16 加载 +
   14×4 指令 max；alpha/beta 行冷加载占大头）；IMEM 近上限（fwd 493/bwd 489），下一步 LLR 下阵列
   或 CPU LLR 预取/合并。
3. **ofdm_modulate CPU 拷贝 ~180k（9.3%）**：成对 16B D$ 行 + 2× 展开后接近带宽下限；可试 rev8 相邻
   索引减算（k/k+1 的 rev 差 512）再压几个 k。
4. **ofdm_demodulate 423.7k（22.0%）**：FFT 412k + 抽取 12k，与 1 同源受益。
5. 其余 CPU 小阶段 ~132k（demap 30k / map 23k / encode 23k / modulate 17.5k / equalise 10.4k…）。

**WiFi 11be 整链（239.9k，5.18×）**：
1. **t_chain 126.1k（52.6%）**：FFT256 70.3k（s2 26.7k / s1 26.6k / s3 16.6k）；equalise+demap 28.3k；
   estimate 17.9k（LTF ±2000 乘法可用符号化化简）；dmrs 10.3k。
2. **Viterbi 59.3k（24.7%）**：42 步 ×1,411，核 334；scatter 288/步 + gather ~225 + packed start 轮询；
   下一步可考虑决策槽/搬运合并或状态布局削减 mirror 写。
3. **tiled LDPC 54.5k（22.7%）**：24 组 ×2.27k，小码块复用 LTE 大层链。
4. **CPU 侧 56.5k（23.6%）**：equalise+demap 28.3k、estimate 17.9k、dmrs 10.3k。

**tiled-smoke 296 字（3.71×，841,706）**：无单一巨大块。`lte_tick` 174k（20.7%）、`[3]` 113k（13.4%）、
`init` 104k（12.4%）、`[2]`/`[9]` FFT8 链 host 转置/缩放 93k+57k。

**一句话**：P4.14 AGU 早发 AW + P4.15 驱动收紧（stage2 W 常驻 / Viterbi packed start / AGU ready）
把 LTE 推到 11.03×、WiFi 推到 5.18×；当前最大可优化点回到 **LTE FFT4096 批调度（824k）**、
**LTE Turbo CPU LLR（288k）**、**LTE ofdm 拷贝（180k）** 与 **WiFi t_chain CPU estimate/equalise（46k）**。

## 6. 复现

```bash
# LTE 整链（P4.15 后 1,930,155）
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra
# WiFi 整链（P4.15 后 239,877）
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be
# tiled-smoke
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke
# FFT4096 探针
make -C GPCP_RTL/sim/soc run-wlbench-fft4096-probe
# 同源码 CPU 基线（WiFi）：WL_WIFI_NO_TILED_FFT=1 WL_WIFI_NO_TILED_VIT=1 构建 wlbench_wifi_11be
```

阶段剖分：LTE `WL_LTE_STAGE_PROF=1`（`RESULT_BASE[16..29]`，`--nwords 16`）；
WiFi `WL_WIFI_STAGE_PROF=1` + `WL_FFT256_PROF=1`（`RESULT_BASE[20..32]`，`--nwords 17`）；
FFT4096 `WL_FFT4096_PROF=1`（`RESULT_BASE[7..14]`）。
