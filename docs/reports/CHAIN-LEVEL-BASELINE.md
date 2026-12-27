# 整链级基准与阶段分解（2026-12-27 初测；2026-12-28 P4.14 更新）

> **最新状态（2026-12-28，P4.14 完成后）**
> - **LTE PDSCH 整链**：**1,953,441 拍** vs CPU double 21,289,521 = **10.90×**
>   （P4.5 FFT4096 + P4.7 CPU 阶段 + P4.8 融合核/小阶段 + P4.9 Turbo S=10 +
>   P4.10 equalise/map/demod + P4.12 ofdm_mod 拷贝 2× 展开 + P4.14 AGU 早发 AW，
>   `docs/reports/P4.14-AGU-EARLY-AW.md`）。
> - **WiFi 11be 整链**：**254,003 拍** vs 同源码 CPU 基线 1,250,074 = **4.92×**
>   （P4.6 FFT256+Viterbi 下沉 + P4.6b 预缩/Gold + P4.8 融合核/equalise + P4.10b Viterbi 偏移修正 +
>   P4.13 equalise 重排 + P4.14 AGU 早发 AW，`docs/reports/P4.14-AGU-EARLY-AW.md`）。
> - **tiled-smoke 296 字**：**841,706 拍**（P4.14 门禁）vs 3,126,268 = 3.71×。
> - 历史：P4.5 后 LTE 2,656,646（8.00×）→ P4.7 2,383,632（8.93×）→ P4.8 2,188,483（9.73×）
>   → 2,148,232（9.91×，P4.9）→ 2,120,078（10.04×，P4.10）→ 2,083,873（10.22×，P4.12）
>   → **1,953,441（10.90×，P4.14）**；
>   WiFi P4.6 349,590（3.67×）→ P4.6b 284,614（4.43×）→ 275,896（P4.10b）→ 272,783（4.58×，P4.13）
>   → **254,003（4.92×，P4.14）**；更早 WiFi 931,698/1,285,287 为 `wifi_y` 双重 /256 退化口径（stale）。
> 目的：回答两个问题 —— ① **整链级**加速比是多少（不看块级）；
> ② 下沉之后，**整链最大可优化点**在哪里（阶段 × 拍数 × 占比 × 执行单元）。
> 数据均为 SoC（CVA6 + tiled CGRA 16 tile）实测 `rdcycle`；阶段剖分为 prof 构建测得
> （bench 保留 `WL_WIFI_STAGE_PROF`/`WL_FFT256_PROF`/`WL_LTE_STAGE_PROF`/`WL_FFT4096_PROF`）。
> 证据：`docs/reports/P4.14-lte.log`、`P4.14-lte-prof.txt`、`P4.14-wifi.log`、`P4.14-wifi-prof.txt`、
> `P4.14-wifi-cpu-baseline.log`、`P4.14-fft4096-probe.log`、`P4.14-gates.log`、`P4.14-ppa.log`。

## 1. 整链级基准（绝对拍数，CPU 基线实测）

| 整链（等级） | 当前拍数 | CPU 基线 | 加速比 | 下沉部分 | 结论 |
|---|---:|---:|---:|---|---|
| **LTE PDSCH 整链**（E2，2 符号 240RE QPSK / E=800 / CRC24A，crc_ok=1 tb_ok=1） | **1,953,441** | 21,289,521（同 bench 双精度 Turbo CPU 基线） | **10.90×** | Turbo(S=10)+FFT4096 融合核+CPU 小阶段+AGU 早发 AW（P4.2/4.5/4.7/4.8/4.9/4.10/4.12/4.14） | 已下沉 FFT/Turbo，CPU 拷贝/LLR 为剩余大头 |
| **WiFi 11be 整链**（E3，EHT SU 20MHz MCS0，7 符号） | **254,003** | 1,250,074（同源码关 tiled FFT/Viterbi，全 CPU LDPC 口径） | **4.92×** | FFT256 + Viterbi + LDPC + AGU 早发 AW（P4.6/4.6b/4.8/4.10b/4.13/4.14） | 已下沉 FFT256/Viterbi/LDPC（搬运经 AGU 早发 AW） |
| **tiled-smoke 296 字**（E3 通用整链，samebin） | **841,706**（P4.14 门禁） | 3,126,268 | **3.71×** | 数据面多算子，控制面仍 CPU | P4.14 全量门禁 PASS |

> 演进：LTE 19,357,558（1.10×）→ 2,656,646（P4.5 8.00×）→ 2,383,632（P4.7 8.93×）
> → 2,188,483（P4.8 9.73×）→ 2,148,232（P4.9 9.91×）→ 2,120,078（P4.10 10.04×）
> → **1,953,441（P4.14 10.90×）**；WiFi 931,698（退化口径）→ 349,590（3.67×）→ 284,614（4.43×，Viterbi 回归期）
> → 275,138（错误口径）→ 275,896（P4.10b 修正后）→ 272,783（P4.13 4.58×）→ **254,003（4.92×，P4.14）**。
> 单次 FFT4096 探针：274,391 → 244,384（P4.8）→ **211,776 拍**（CPU 4,437,374 = **20.95×**，max_abs=2 LSB）。

## 2. LTE PDSCH 整链阶段分解（P4.14 后，prof 构建合计 1,953,623；正常门禁 1,953,441）

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 12 | `decode`（Turbo 8 iter × 2 SISO，S=10） | **792,746** | **40.6%** | CGRA + CPU LLR ~288k | 已下沉；CPU LLR 大 |
| 6 | `ofdm_modulate`（2×FFT4096 ~424k + CPU 拷贝 ~180k） | **603,941** | **30.9%** | CGRA + CPU | 已下沉；CPU 拷贝大 |
| 8 | `ofdm_demodulate`（2×FFT4096 ~424k + RE 抽取 ~12k） | **435,301** | **22.3%** | CGRA + CPU | 已下沉 |
| 11 | `demap`（解扰 + 解速率匹配） | 30,394 | 1.56% | CPU | 流式解扰 + 去取模 |
| 5 | `map_to_grid` | 23,207 | 1.19% | CPU | 64-bit 清零 + 分组 |
| 2 | `encode`（Turbo 编码 + 速率匹配） | 22,979 | 1.18% | CPU | 去 `%` |
| 3 | `modulate`（加扰 + QPSK） | 17,460 | 0.89% | CPU | 流式直写 sym |
| 10 | `equalise`（ZF 均衡） | 10,372 | 0.53% | CPU | int32 + 分组 |
| 4 | `dmrs`（CRS） | 8,591 | 0.44% | CPU | Gold 流式 |
| 1 | `transport_block`（TB + CRC24A） | 4,543 | 0.23% | CPU | CRC 半字节表 |
| 9 | `estimate`（LS） | 3,121 | 0.16% | CPU | — |
| 0/7 | `setup`/`channel`/`received` | 968 | 0.05% | CPU | — |

构成：**FFT4096 4 次 ≈ 4×211.8k = 847k（43.4%）**；**Turbo decode 793k（40.6%）**；
CPU ofdm 位反序拷贝 ~180k（9.2%）；其余 CPU 小阶段 ~132k（6.8%）。
FFT4096 单次引擎剖分（160 批）：scatter 74,986（2 拍/字 ×32,768 字 + 批开销）+ kernel 58,065 +
data gather 41,933 + W gather 31,872 + setup 3,117（sum 211,776）。

## 3. WiFi 11be 整链阶段分解（P4.14 后）

整链 **254,003 拍** = t_chain 132,644 + Viterbi 63,948 + tiled LDPC 57,411
（同源码 CPU 基线：t_chain 548,848 + Viterbi 281,623 + CPU LDPC 419,603 = 1,250,074）。
阶段剖分（prof 构建，`P4.14-wifi-prof.txt`，含 ~1k rdcycle 开销、t_chain 133,648）：

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 2 | `ofdm_demodulate`（**FFT256 ×7**，tiled 4×8×8） | **77,147** | **57.7%**（t_chain 内）/ 30.4%（整链） | CGRA | 已下沉 |
| — | — stage1 radix-4+cmul（14 批，含核内预缩） | 27,165 | 20.3% | CGRA | |
| — | — stage2 radix-8**融合**（28 批） | 32,533 | 24.3% | CGRA（gather+scatter 19,107 / kernel 11,686） | |
| — | — stage3 radix-8（14 批） | 16,974 | 12.7% | CGRA | |
| — | — setup + flush | 24 | 0.0% | HAL | |
| 6a | `Viterbi`（K=7，42 步，tiled `viterbi_acs`，sig_cpu_diff=0） | **63,948** | **25.2%**（整链） | CGRA | 已下沉（4.40×） |
| 6b | `decode` LDPC（N648，tiled） | 57,411（normal；prof 54,587） | 22.6% | CGRA | 已下沉（~7.3×） |
| 4+5 | `equalise`+`demap`（融合，k 外层复用 h/yoff） | 28,282 | 21.2%（t_chain） | CPU | 未下沉 |
| 3 | `estimate`（LS，倒数移位） | 17,944 | 13.4% | CPU | 未下沉 |
| 1 | `dmrs`（Gold QPSK LTF） | 10,273 | 7.7% | CPU | 流式 Gold |

（t_chain prof 合计 133,648 = 10,273+77,147+17,944+28,282+2。）

## 4. tiled-smoke 296 字 阶段分解（P3.3 口径；当前 P4.14 门禁 841,706）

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

## 5. 整链最大可优化点（2026-12-28 P4.14 更新结论）

**LTE PDSCH 整链（1.953M，10.90×）**：
1. **FFT4096 引擎 4×211.8k ≈ 847k（43.4%）**：已从 274k→244k（P4.8 融合核）→212k（P4.14 scatter 2 拍/字）；
   probe 分段 scatter 75.0k（35%，2 拍/字=单字 AXI 写协议下限）+ kernel 58.1k + data gather 41.9k +
   W gather 31.9k + setup 3.1k；进一步需 burst scatter/布局改写（level2 8 tile 半利用、平面化布局）或融合层。
2. **Turbo decode 793k（40.6%）**：SISO 阵列/DMA ~505k + CPU LLR ~288k（~168 拍/k，16 加载 + 14×4
   指令 max；alpha/beta 行冷加载占大头）；IMEM 近上限（fwd 493/bwd 489 行），下一步为 LLR 下阵列
   （新核 + 负步长 gather）或 CPU LLR 预取/合并。
3. **ofdm_modulate CPU 拷贝 ~180k（9.2%）**：成对 16B D$ 行 + 2× 展开后接近带宽下限
   （每复点 1 行读 + 双流写，32KB 工作集）。
4. **ofdm_demodulate 435k（22.3%）**：FFT 424k + 抽取 12k，与 1 同源受益。
5. 其余 CPU 小阶段 ~132k（map 23k / demap 30k / encode 23k / modulate 17.5k / equalise 10.4k…）。

**WiFi 11be 整链（254.0k，4.92×）**：
1. **FFT256 引擎 77.1k（30.4%）**：stage2 32.5k（gather+scatter 19.1k + kernel 11.7k）、stage1 27.2k、
   stage3 17.0k；stage2 的 W 因子只依赖 tile（与 group/符号无关）可常驻 spad16..31 省 28 次 W gather；
   stage1 融合核 fft4x2_tw 受 cgracc 乘操作数界限制未做。
2. **Viterbi 64.0k（25.2%）**：42 步 ×1,522，核仅 334；scatter 288/步（9 lane×16 tile×2 拍）、gather ~176；
   其余 ~700/步在 tstep/shape/lane 配置与轮询 → 可用 AGU 队列 0x0520/0x0530 预挂配置。
3. **tiled LDPC 57.4k（22.6%）**：24 组 ×2.39k，小码块复用 LTE 大层链。
4. **CPU 侧 56.5k（22.2%）**：equalise+demap 28.3k、estimate 17.9k、dmrs 10.3k。

**tiled-smoke 296 字（3.71×，841,706）**：无单一巨大块。`lte_tick` 174k（20.7%）、`[3]` 113k（13.4%）、
`init` 104k（12.4%）、`[2]`/`[9]` FFT8 链 host 转置/缩放 93k+57k。

**一句话**：P4.14 的 AGU 单字 scatter 早发 AW（3→2 拍/元素）同时压缩两整链 FFT/Viterbi/LDPC 搬运，
LTE 达 10.90×、WiFi 达 4.92×；当前最大可优化点回到 **LTE Turbo CPU LLR（288k）/ FFT4096 批调度（847k）**、
**ofdm 拷贝（180k）** 与 **WiFi FFT256 stage2 W gather / Viterbi 每步配置开销**。

## 6. 复现

```bash
# LTE 整链（P4.14 后 1,953,441）
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra
# WiFi 整链（P4.14 后 254,003）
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
