# 整链级基准与阶段分解（2026-12-27 初测；2026-12-28 P4.26 更新）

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
| **LTE PDSCH 整链**（E2，2 符号 240RE QPSK / E=800 / CRC24A，crc_ok=1 tb_ok=1） | **1,762,951** | 21,289,521（同 bench 双精度 Turbo CPU 基线） | **12.08×** | Turbo(S=10)+FFT4096 融合/直启/W 常驻+CPU 小阶段+AGU 早发 AW/ready+ofdm rev 化简+常表+demap 收集+热点 -O3（P4.2..P4.26） | 已下沉 FFT/Turbo，CPU 拷贝/LLR 为剩余大头 |
| **WiFi 11be 整链**（E3，EHT SU 20MHz MCS0，7 符号） | **181,232** | 1,010,731（同源码关 tiled FFT/Viterbi，同 -O3 构建，全 CPU LDPC 口径） | **5.58×** | FFT256(6符号)+Viterbi+LDPC+AGU ready/直启+LTF 常表+rg packed msg+跳过训练符号+热点 -O3+LDPC 驱动/调度 -O3（P4.6..P4.25） | 已下沉 FFT256/Viterbi/LDPC |
| **tiled-smoke 296 字**（E3 通用整链，samebin） | **841,706**（P4.17 门禁） | 3,126,268 | **3.71×** | 数据面多算子，控制面仍 CPU | P4.19 全量门禁 PASS |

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
# LTE 整链（P4.26 后 1,762,951）
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra
# WiFi 整链（P4.25 后 181,232）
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
