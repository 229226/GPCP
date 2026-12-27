# 整链级基准与阶段分解（2026-12-27 初测；2026-12-28 P4.8 更新）

> **最新状态（2026-12-28，P4.13 完成后）**
> - **LTE PDSCH 整链**：**2,083,873 拍** vs CPU double 21,289,521 = **10.22×**
>   （P4.5 FFT4096 + P4.7 CPU 阶段 + P4.8 融合核/小阶段 + P4.9 Turbo S=10 +
>   P4.10 equalise/map/demod + P4.12 ofdm_mod 拷贝 2× 展开，`docs/reports/P4.12-LTE-10X2.md`）。
> - **WiFi 11be 整链**：**272,783 拍** vs 同源码 CPU 基线 1,250,074 = **4.58×**
>   （P4.6 FFT256+Viterbi 下沉 + P4.6b 预缩/Gold + P4.8 融合核/equalise + P4.10b Viterbi 偏移修正 + P4.13 equalise 重排，`docs/reports/P4.13-WIFI-EQUALISE.md`）。
> - **tiled-smoke 296 字**：842,247 拍（P4.6 终树回归，P4.8 门禁复测 PASS）vs 3,126,268 = 3.71×。
> - 历史：P4.5 后 LTE 2,656,646（8.00×）→ P4.7 2,383,632（8.93×）→ P4.8 2,188,483（9.73×）
>   → 2,148,232（9.91×，P4.9）→ 2,120,078（10.04×，P4.10）→ **2,083,873（10.22×，P4.12）**；
>   WiFi P4.6 349,590（3.67×）→ P4.6b 284,614（4.43×）→ **272,783（4.58×）**；
>   更早 WiFi 931,698/1,285,287 为 `wifi_y` 双重 /256 退化口径（stale）。
> 目的：回答两个问题 —— ① **整链级**加速比是多少（不看块级）；
> ② 下沉之后，**整链最大可优化点**在哪里（阶段 × 拍数 × 占比 × 执行单元）。
> 数据均为 SoC（CVA6 + tiled CGRA 16 tile）实测 `rdcycle`；阶段剖分为 prof 构建测得
> （bench 保留 `WL_WIFI_STAGE_PROF`/`WL_FFT256_PROF`/`WL_LTE_STAGE_PROF`/`WL_FFT4096_PROF`）。
> 证据：`docs/reports/P4.12-lte-final.log`、`P4.12-lte-prof.txt`、`P4.9-turbo-cgra.log`、
> `P4.8-wifi.log`、`P4.8-wifi-prof.txt`、`P4.8-fft4096-probe.log`、`P4.8-gates.log`（P4.9 回归另见 P4.9-gates.log）。

## 1. 整链级基准（绝对拍数，CPU 基线实测）

| 整链（等级） | 当前拍数 | CPU 基线 | 加速比 | 下沉部分 | 结论 |
|---|---:|---:|---:|---|---|
| **LTE PDSCH 整链**（E2，2 符号 240RE QPSK / E=800 / CRC24A，crc_ok=1 tb_ok=1） | **2,083,873** | 21,289,521（同 bench 双精度 Turbo CPU 基线） | **10.22×** | Turbo(S=10)+FFT4096 融合核+CPU 小阶段（P4.2/4.5/4.7/4.8/4.9/4.10） | 已下沉 FFT/Turbo，CPU 拷贝/LLR 为剩余大头 |
| **WiFi 11be 整链**（E3，EHT SU 20MHz MCS0，7 符号） | **272,783** | 1,250,074（同源码关 tiled FFT/Viterbi，全 CPU LDPC 口径） | **4.58×** | FFT256 + Viterbi + LDPC（P4.6/P4.6b/P4.8/P4.10b） | 已下沉 81.2% CPU 块 |
| **tiled-smoke 296 字**（E3 通用整链，samebin） | **842,247**（P4.6 回归） | 3,126,268 | **3.71×** | 数据面多算子，控制面仍 CPU | P4.8 门禁 PASS |

> 演进：LTE 19,357,558（1.10×）→ 2,656,646（P4.5 8.00×）→ 2,383,632（P4.7 8.93×）
> → **2,083,873（10.22×）**；WiFi 931,698（退化口径）→ 349,590（3.67×）→ 284,614（4.43×，Viterbi 回归期）
> → 275,138（错误口径）→ 275,896（P4.10b 修正后）→ **272,783（4.58×，P4.13）**。单次 FFT4096 探针：274,391 → **244,384 拍**（CPU 4,437,374 = **18.16×**，
> max_abs=2 LSB）。

## 2. LTE PDSCH 整链阶段分解（P4.12 后，prof 构建合计 2,084,177；正常门禁 2,083,873）

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 12 | `decode`（Turbo 8 iter × 2 SISO，S=10） | **792,746** | **38.0%** | CGRA + CPU LLR ~288k | 已下沉；CPU LLR 大 |
| 6 | `ofdm_modulate`（2×FFT4096 ~488k + CPU 拷贝 ~181k） | **669,157** | **32.1%** | CGRA + CPU | 已下沉；CPU 拷贝大 |
| 8 | `ofdm_demodulate`（2×FFT4096 ~488k + RE 抽取 ~13k） | **500,517** | **24.0%** | CGRA + CPU | 已下沉 |
| 5 | `map_to_grid` | 23,207 | 1.11% | CPU | 64-bit 清零 |
| 11 | `demap`（解扰 + 解速率匹配） | 30,394 | 1.46% | CPU | 流式解扰 + 去取模 |
| 2 | `encode`（Turbo 编码 + 速率匹配） | 22,979 | 1.09% | CPU | 去 `%` |
| 10 | `equalise`（ZF 均衡） | 10,372 | 0.50% | CPU | int32 |
| 3 | `modulate`（加扰 + QPSK） | 17,460 | 0.79% | CPU | 流式直写 sym |
| 4 | `dmrs`（CRS） | 8,591 | 0.39% | CPU | Gold 流式 |
| 1 | `transport_block`（TB + CRC24A） | 4,542 | 0.21% | CPU | CRC 半字节表 |
| 9 | `estimate`（LS） | 3,121 | 0.15% | CPU | — |
| 0/7 | `setup`/`channel`/`received` | 969 | 0.05% | CPU | — |

FFT4096 合计：4 次调用 ≈ 4×244k = **978k（46.3%）**；Turbo decode 794k（37.6%）；
CPU 拷贝/抽取 ~221k；其余 CPU 小阶段合计 ~120k。

## 3. WiFi 11be 整链阶段分解（P4.13 后）

整链 **272,783 拍** = t_chain 143,340 + Viterbi 69,954 + tiled LDPC 59,489
（同源码 CPU 基线：t_chain 548,848 + Viterbi 281,623 + CPU LDPC 419,603 = 1,250,074）。
阶段剖分（prof 构建，`P4.13-wifi-prof.txt`，含 ~1k rdcycle 开销、t_chain 144,344）：

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 2 | `ofdm_demodulate`（**FFT256 ×7**，tiled 4×8×8） | **87,843** | **60.8%**（t_chain 内） | CGRA | 已下沉 |
| — | — stage1 radix-4+cmul（14 批，含核内预缩） | 30,735 | 21.3% | CGRA | |
| — | — stage2 radix-8**融合**（28 批） | 36,089 | 25.0% | CGRA（gather 22,663 / kernel 11,686） | |
| — | — stage3 radix-8（14 批） | 20,544 | 14.2% | CGRA | |
| — | — setup + flush | 24 | 0.0% | HAL | |
| 6a | `Viterbi`（K=7，42 步，tiled `viterbi_acs`，sig_cpu_diff=0） | **69,954** | **25.6%**（整链） | CGRA | 已下沉（4.03×） |
| 6b | `decode` LDPC（N648，tiled） | 59,489（normal；prof 56,663） | 21.8% | CGRA | 已下沉（~7.0×） |
| 4+5 | `equalise`+`demap`（融合，k 外层复用 h/yoff） | 28,282 | 19.6%（t_chain） | CPU | 未下沉 |
| 3 | `estimate`（LS，倒数移位） | 17,944 | 12.4% | CPU | 未下沉 |
| 1 | `dmrs`（Gold QPSK LTF） | 10,273 | 7.1% | CPU | 流式 Gold |
| — | 其余（开销/对齐） | ~1,000 | 0.7% | — | — |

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

## 5. 整链最大可优化点（2026-12-28 P4.8 更新结论）

**LTE PDSCH 整链（2.084M，10.22×）**：
1. **FFT4096 引擎 4×244k ≈ 977k（44.1%）**：已从 274k/次压到 244k；probe 分段
   scatter 107.6k（44%，2 拍/word SPAD 读）+ kernel 58k + data gather 42k + W gather 32k；
   进一步需减 scatter 轮数/批量（level2 8 tile 半利用）或融合 level2+3（spad 容量限制）。
2. **Turbo decode 794k（37.6%）**：S=10 块数 14→11 已省 40k；剩余 SISO 阵列/传输 ~506k +
   CPU LLR ~288k（~168 拍/k，16 加载 + 14×4 指令 max）；IMEM 已近上限（fwd 493/bwd 489 行），
   再降需 LLR 下阵列（新核+负步长 gather）或减每块搬运开销。
3. **ofdm_modulate CPU 拷贝 ~181k（8.7%）**：成对 16B D$ 行 235k→207k，2× 展开再降 26k；
   剩余主要是每复点 1 次行读 + 写带宽，硬下界 ~150k（16B 行/32KB 工作集）。
4. **ofdm_demodulate 515k（23.4%）**：FFT 488k + 抽取 27k，与 1 同源受益。
5. 其余 CPU 小阶段 ~147k（map 32k / demap 30k / encode 23k / equalise 18.6k / modulate 17.5k…）。

**WiFi 11be 整链（272.8k，4.58×）**：
1. **FFT256 引擎 87.9k（31.9%）**：stage2 36.2k（gather 22.7k + kernel 11.7k）、stage1 30.7k、
   stage3 20.6k；stage1 融合核（fft4x2_tw）受 cgracc 16-bit 乘操作数限制未做。
2. **Viterbi 70.2k（25.4%）**：42 步 ×1.67k，核仅 334；AGU/配置 ~1.3k/步（l0/l1 偏移已修正）。
3. **tiled LDPC 56.6k（20.5%）**：24 组 ×2.36k，小码块复用 LTE 大层链。
4. **CPU 侧 56.5k（20.7%）**：equalise+demap 28.3k、estimate 17.9k、dmrs 10.3k。

**tiled-smoke 296 字（3.71×）**：无单一巨大块。`lte_tick` 174k（20.7%）、`[3]` 113k（13.4%）、
`init` 104k（12.4%）、`[2]`/`[9]` FFT8 链 host 转置/缩放 93k+57k。

**一句话**：P4.8 把 FFT8+twiddle 融合核接入 LTE/WiFi 两个整链并清掉 LTE/WiFi 侧多个 CPU 小阶段；
当前最大可优化点回到 **LTE FFT4096 scatter/批调度（977k）**、**Turbo LLR（288k）**、
**ofdm 拷贝（181k）** 与 **WiFi FFT256 stage1/stage2 gather + Viterbi 配置开销**。

## 6. 复现

```bash
# LTE 整链（P4.12 后 2,083,873）
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra
# WiFi 整链（P4.13 后 272,783）
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be
# tiled-smoke
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke
# FFT4096 探针
make -C GPCP_RTL/sim/soc run-wlbench-fft4096-probe
# 同源码 CPU 基线（WiFi）：WL_WIFI_NO_TILED_FFT=1 WL_WIFI_NO_TILED_VIT=1 构建 wlbench_wifi_11be
```

阶段剖分：LTE `WL_LTE_STAGE_PROF=1`（先存 `lte_prof` 后搬 `RESULT_BASE[16..29]`，`--nwords 16`）；
WiFi `WL_WIFI_STAGE_PROF=1` + `WL_FFT256_PROF=1`（`RESULT_BASE[20..32]`，`--nwords 17`）；
FFT4096 `WL_FFT4096_PROF=1`（`RESULT_BASE[7..14]`）。
