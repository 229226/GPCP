# 整链级基准与阶段分解（2026-12-27 初测；2026-12-28 P4.6 更新）

> **最新状态（2026-12-28，P4.5 + P4.6 完成后）**
> - **LTE PDSCH 整链**：**2,659,645 拍**（终树复测 2,656,646）vs CPU double 21,289,521 = **8.0×**
>   （P4.5 FFT4096 下沉；见 `docs/reports/P4.5-FFT4096-TILED.md`）。
> - **WiFi 11be 整链**：**349,590 拍** vs 同源码 CPU 基线 1,283,989 = **3.67×**
>   （P4.6 FFT256 + Viterbi 下沉；见 `docs/reports/P4.6-WIFI-TILED.md`）。
> - **tiled-smoke 296 字**：842,247 拍（P4.6 终树回归；原 841,989）vs 3,126,268 = 3.71×。
> - 下文 §2/§3 的旧阶段分解保留作**优化前基线**；P4.6 后的 WiFi 阶段表见 §3.2。
>   注：§3.1 旧 WiFi 数据（931,698/1,285,287）是在 `wifi_y` 双重 /256 缩放 bug
>   （h=0 → LLR 全 0，退化解码）下测得，已被 §3.2 取代，引用时标 stale。
> 目的：回答两个问题 —— ① **整链级**加速比是多少（不看块级）；
> ② 下沉之后，**整链最大可优化点**在哪里（阶段 × 拍数 × 占比 × 执行单元）。
> 数据均为 SoC（CVA6 + tiled CGRA 16 tile）实测 `rdcycle`；阶段剖分为临时插桩
> 一次测得（bench 已还原/保留宏开关）。
> 证据：`docs/reports/chain-lte-cgra-prof-2026-12-27.txt`、
> `docs/reports/chain-lte-cpu-baseline-2026-12-27.txt`、
> `docs/reports/P4.6-wifi-prof-2026-12-28.txt`、`docs/reports/P4.6-wifi-tiled.log`、
> `docs/reports/P4.6-wifi-cpu-baseline.log`、`docs/reports/P3.3-rx1-profile.log`。

## 1. 整链级基准（绝对拍数，CPU 基线实测）

| 整链（等级） | 当前拍数 | CPU 基线 | 加速比 | 下沉部分 | 结论 |
|---|---:|---:|---:|---|---|
| **LTE PDSCH 整链**（E2，2 符号 240RE QPSK / E=800 / CRC24A，crc_ok=1 tb_ok=1） | **2,659,645**（终树复测 2,656,646） | 21,289,521（同 bench 双精度 Turbo CPU 基线） | **8.00×** | Turbo + FFT4096（P4.2/P4.5） | 已下沉 FFT（原 93.3%） |
| **WiFi 11be 整链**（E3，EHT SU 20MHz MCS0，7 符号） | **349,590** | 1,283,989（同源码关 tiled FFT/Viterbi，全 CPU LDPC 口径） | **3.67×** | FFT256 + Viterbi + LDPC（P4.6） | 已下沉 81.2% CPU 块 |
| **tiled-smoke 296 字**（E3 通用整链，samebin） | **842,247** | 3,126,268 | **3.71×** | 数据面多算子，控制面仍 CPU | 终树回归 |

> LTE 终树复测（P4.6 回归）：Turbo 块级 850,458（原 854,055）、PDSCH 整链 2,656,646
> （原 2,659,645）、FFT4096 单次 274,391（原 274,415）——差异来自 re-emit 后代码/桩地址变化，
> 均 PASS；细节见 `docs/reports/P4.6-gates.log`。
> 历史：P4.3/P4.5 之前 LTE 整链 19,357,558（1.10×）、WiFi 931,698（1.38×，退化 LLR 口径）。

## 2. LTE PDSCH 整链阶段分解（优化前基线，CGRA Turbo 版，合计 19,358,133）

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 6 | `ofdm_modulate`（FFT4096 ×2 正向 + CP/重排） | **9,081,829** | **46.9%** | CPU 标量 `fft4096_cpu` | 未下沉（P4.5 已换） |
| 8 | `ofdm_demodulate`（FFT4096 ×2 反向 + RE 抽取） | **8,987,659** | **46.4%** | CPU 标量 `fft4096_cpu` | 未下沉（P4.5 已换） |
| 12 | `decode`（Turbo 8 iter × 2 SISO，tiled CGRA） | 869,833 | 4.5% | CGRA（tiled Turbo） | 已下沉（块级 3.74×） |
| 4 | `dmrs`（CRS 生成） | 98,448 | 0.51% | CPU | 未下沉 |
| 11 | `demap`（解扰 + 解速率匹配） | 88,179 | 0.46% | CPU | 未下沉 |
| 5 | `map_to_grid` | 81,178 | 0.42% | CPU | 未下沉 |
| 3 | `modulate`（QPSK 映射） | 73,144 | 0.38% | CPU | 未下沉 |
| 1 | `transport_block`（TB + CRC24A） | 28,281 | 0.15% | CPU | 未下沉 |
| 2 | `encode`（Turbo 编码 + 速率匹配 E=800） | 26,922 | 0.14% | CPU | 未下沉 |
| 10 | `equalise`（ZF 均衡） | 18,557 | 0.10% | CPU | 未下沉 |
| 9 | `estimate`（LS 估计） | 3,142 | 0.02% | CPU | 未下沉 |
| 0 | `setup` / `channel` | 961 | 0.005% | CPU | — |

**FFT4096 合计 18,069,488 拍 = 93.35%**；P4.5 完成后 4×FFT4096 ≈ 4×274k（单次 274,391）≈ 1.10M
（含 setup/AGU/调用开销约 1.37M），Turbo decode 约 850k，其余 CPU 阶段合计约 0.42M；
**LTE 整链 2.66M = FFT ≈ 1.37M（51.6%）+ Turbo ≈ 0.85M（32.0%）+ 其余 CPU ≈ 0.44M（16.4%）**。

## 3. WiFi 11be 整链阶段分解

### 3.1 旧口径（优化前，退化 LLR，仅作历史对照，stale）
FFT256 ×7 479,994（51.5%）+ Viterbi 276,625（29.7%）均为 CPU 标量；LDPC tiled 59,405（6.4%）；
dmrs 54,845 / equalise 31,635 / estimate 15,066 / demap 14,062；整链 931,698（1.38×，退化 LLR）。

### 3.2 P4.6 后（tiled FFT256 + Viterbi + LDPC；修复缩放后真实 LLR）
整链 **349,590 拍** = t_chain 219,535 + Viterbi 70,693 + tiled LDPC 59,362
（同源码 CPU 基线：t_chain 582,985 + Viterbi 281,259 + tiled LDPC 56,636 = 920,880；
全 CPU LDPC 口径 1,283,989）。阶段剖分（prof 构建，`P4.6-wifi-prof-2026-12-28.txt`）：

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 2 | `ofdm_demodulate`（**FFT256 ×7**，tiled 4×8×8） | **120,386** | **34.4%** | CGRA + CPU 预缩 | 已下沉 |
| — | — psc copy（(x+16)>>5，7×512 字） | 29,750 | 8.5% | CPU | 预缩 |
| — | — stage1 radix-4+cmul（14 批） | 28,734 | 8.2% | CGRA | |
| — | — stage2 radix-8+cmul（28 批） | 41,112 | 11.8% | CGRA | |
| — | — stage3 radix-8（14 批） | 20,088 | 5.7% | CGRA | |
| 6a | `Viterbi`（K=7，42 步，tiled `viterbi_acs`） | **70,693** | **20.2%** | CGRA | 已下沉（3.98×） |
| 6b | `decode` LDPC（N648，tiled） | 59,362 | 17.0% | CGRA | 已下沉（~7.1×） |
| 1 | `dmrs`（Gold QPSK LTF） | 42,367 | 12.1% | CPU | 未下沉 |
| 4+5 | `equalise`+`demap`（融合） | 35,624 | 10.2% | CPU | 未下沉 |
| 3 | `estimate`（LS） | 17,379 | 5.0% | CPU | 未下沉 |
| — | 其余（开销/对齐） | ~4,000 | 1.1% | — | — |

## 4. tiled-smoke 296 字 阶段分解（P3.3 口径，841,479；当前门禁 842,247）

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

**LTE PDSCH 整链（2.66M，8.0×）**：
1. **FFT4096 引擎 ~1.37M（51.6%）**：已下沉但每批 AGU/调度开销占大头（4 次 FFT × 28 批×4 级），
   进一步降需减少 AGU run 数（融合同批 gather/W、减少每符号级切换）或复用到多符号批处理；
   参考量级：若 FFT 引擎再 −50%，整链 ≈ 1.95M（≈10.9×）。
2. **Turbo decode 0.85M（32.0%）**：S=8 流水后剩余 CPU LLR ≈288k（168 拍/k）+ SISO 循环；
   把 LLR 合并下沉到阵列可再压 ~0.25M（整链 ≈2.4M）。
3. **其余 CPU 阶段 ~0.44M（16.4%）**：dmrs 98k、demap 88k、map 81k、modulate 73k 等小阶段，
   单项 <0.6%，可批量 CPU 微优化或按阶段下沉。

**WiFi 11be 整链（349.6k，3.67×）**：
1. **FFT256 引擎 120k（34.4%）**：CPU 预缩 29.8k + stage2 41.1k + stage1 28.7k + stage3 20.1k；
   最大子项是 stage2（4 批/符号、仅 8 tile 利用）与 CPU 预缩（8.3 拍/字）；
   可再降 30–50k（如改 4×4×4×4 / 融合同批收发 / 优化预缩循环）。
2. **Viterbi 70.7k（20.2%）**：42 步 × ~1.68k（核 334 + 2 次 AGU run + 配置）；
   AGU 仍占约 60%，进一步降需减少每步 sweep 数（如 2 步合一/更宽核）。
3. **tiled LDPC 59.4k（17.0%）**：N648 复用 LTE 大层链（353 拍/层组），对小码块利用率不高；
   专门 N648 调度/减少重装可压到 ~30k。
4. **CPU 侧 95k（27.2%）**：dmrs 42.4k、equalise+demap 35.6k、estimate 17.4k。

**tiled-smoke 296 字（3.71×）**：无单一巨大块。若要继续：`lte_tick` 174k（20.7%）、
`[3]` 113k（13.4%）、`init` 104k（12.4%）、`[2]`/`[9]` FFT8 链 host 转置/缩放 ~93k+57k。

**一句话**：两个大整链的“未下沉大块”都已被拿下（LTE FFT 93.3%→已下沉、WiFi 81.2%→已下沉）；
当前最大可优化点回到**已下沉引擎自身的搬运/调度开销**（LTE FFT 1.37M、WiFi FFT256 120k + Viterbi 71k）
与少量 CPU 侧中小阶段。

## 6. 复现

```bash
# LTE 整链（P4.5 后 2,659,645；终树 2,656,646）
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra
# WiFi 整链（P4.6 后 349,590）
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be
# tiled-smoke
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke
# WiFi 同源码 CPU 基线（关 tiled FFT/Viterbi）：
#   make -C GPCP_RTL/sw/soc BUILD=../../build/sw_wifi_tiled WCC_TILED=1 WL_BSS_CLEAR=0 \
#        WL_WIFI_NO_TILED_FFT=1 WL_WIFI_NO_TILED_VIT=1 wlbench_wifi_11be
#   然后同 run-wlbench-wifi-11be 的 Vgpcp_soc 命令（--nwords 10）
```

阶段剖分做法：LTE bench 在 `lte_setup`/各 `lte_*` 前后各取 `rdcycle` 写入
`RESULT_BASE[16..31]`；WiFi bench `WL_WIFI_STAGE_PROF=1` 写 `RESULT_BASE[20..24]`，
FFT 引擎 `WL_FFT256_PROF=1` 写 `g_fft256_prof[8]` 到 `RESULT_BASE[25..32]`，`--nwords 18` 读回。
