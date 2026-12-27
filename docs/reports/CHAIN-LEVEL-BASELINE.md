# 整链级基准与阶段分解（2026-12-27 实测）

> **更新（2026-12-27，P4.5 完成后）**：LTE 整链已降至 **2,659,645 拍（8.0× vs CPU double 21,289,521）**，
> FFT4096 单次 **274,415 拍（16.2×）**；下文为优化前基线，保留作对照。见 `docs/reports/P4.5-FFT4096-TILED.md`。
> 目的：回答两个问题 —— ① **整链级**加速比是多少（不看块级）；
> ② 下沉之后，**整链最大可优化点**在哪里（阶段 × 拍数 × 占比 × 执行单元）。
> 数据均为 SoC（CVA6 + tiled CGRA 16 tile）实测 `rdcycle`；阶段剖分为临时插桩
> 一次测得（bench 已还原，未提交插桩）。
> 证据：`docs/reports/chain-lte-cgra-prof-2026-12-27.txt`（LTE 整链 CGRA 版各阶段）、
> `docs/reports/chain-lte-cpu-baseline-2026-12-27.txt`（LTE 整链 CPU double 基线）、
> `docs/reports/chain-wifi-cgra-prof-2026-12-27.txt`（WiFi 整链细分）、
> `docs/reports/P3.3-rx1-profile.log`（smoke 296 字 11 段分解）。

## 1. 整链级基准（绝对拍数，CPU 基线实测）

| 整链（等级） | 当前拍数 | CPU 基线 | 加速比 | 下沉部分占比 |
|---|---:|---:|---:|---:|
| **LTE PDSCH 整链**（E2，2 符号 240RE QPSK / E=800 / CRC24A，crc_ok=1 tb_ok=1） | **19,357,558** | 21,289,521（同 bench 去 CGRA Turbo，double SISO） | **1.10×** | Turbo 仅 **4.5%** |
| **WiFi 11be 整链**（E3，EHT SU 20MHz MCS0，7 符号） | **931,698** | 1,285,287 | **1.38×** | LDPC 仅 **6.4%** |
| **tiled-smoke 296 字**（E3 通用整链，samebin） | **841,989** | 3,126,268 | **3.71×** | 数据面多算子，控制面仍 CPU |

> 注：LTE 整链 CPU 基线 21,289,521 是本次实测（`chain-lte-cpu-baseline-2026-12-27.txt`，
> word1 low = `0x0144da31`）。CGRA 版减 CPU 版 = 1,931,963 拍 = Turbo 段（16×SISO）
> 换阵后的净收益。

## 2. LTE PDSCH 整链阶段分解（CGRA Turbo 版，阶段合计 19,358,133）

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 6 | `ofdm_modulate`（FFT4096 ×2 正向 + CP/重排） | **9,081,829** | **46.9%** | CPU 标量 `fft4096_cpu` | **未下沉** |
| 8 | `ofdm_demodulate`（FFT4096 ×2 反向 + RE 抽取） | **8,987,659** | **46.4%** | CPU 标量 `fft4096_cpu` | **未下沉** |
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

**FFT4096 合计 18,069,488 拍 = 93.35%**；其余所有阶段（含 Turbo）合计不到 6.7%。

## 3. WiFi 11be 整链阶段分解（CGRA LDPC 版，细分合计 931,632）

| # | 阶段 | 拍数 | 占比 | 执行单元 | 状态 |
|---:|---|---:|---:|---|---|
| 2 | `ofdm_demodulate`（FFT256 ×7 符号） | **479,994** | **51.5%** | CPU 标量 radix-2 | **未下沉** |
| 6a | `Viterbi`（K=7 BCC，SIG） | **276,625** | **29.7%** | CPU 标量 | **未下沉**（有 `wl_tslice_viterbi_acs` 核未接） |
| 6b | `decode` LDPC（N648，tiled） | 59,405 | 6.4% | CGRA（tiled LDPC） | 已下沉（7.24×） |
| 1 | `dmrs`（HE-LTF/STF） | 54,845 | 5.9% | CPU | 未下沉 |
| 4 | `equalise` | 31,635 | 3.4% | CPU | 未下沉 |
| 3 | `estimate` | 15,066 | 1.6% | CPU | 未下沉 |
| 5 | `demap` | 14,062 | 1.5% | CPU | 未下沉 |

**FFT256 + Viterbi 合计 756,619 拍 = 81.2%**，两个都是 CPU 标量。

## 4. tiled-smoke 296 字 阶段分解（P3.3 口径，841,479；当前门禁 841,989）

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

## 5. 整链最大可优化点（结论）

**排序 1（最大杠杆，LTE）**：`ofdm_modulate` + `ofdm_demodulate` 的 **4×FFT4096（CPU 标量）**，
**18,069,488 拍 = 整链 93.35%**，约 4.5M 拍/次。tiled 路径当前无 FFT4096 下沉
（`PROTO_CPU_ONLY` 强制走 `fft4096_cpu`；共享架构的 `fft4096()` 不可用于 tiled）。
- 若把 FFT4096 下沉 tiled CGRA 并做到 ~0.2M 拍/次：FFT 18.07M → 0.8M，
  **整链 19.36M → ~2.1M（vs CPU 21.29M ≈ 10×）**。
- 即使只做到 1M 拍/次：FFT → 4M，**整链 ~5.3M ≈ 4×**。
-（附加：`fft4096_cpu` 本身的 CPU 算法也可先救急——每蝶形 ~183 拍，明显可压。）

**排序 2（WiFi）**：`FFT256 ×7 符号` 479,994 拍（51.5%）+ `Viterbi` 276,625 拍（29.7%）
= **81.2%**，两者都是 CPU 标量。LDPC 已下沉只占 6.4%。
- FFT256 下沉/优化到 1/5 → 整链 931k → ~550k（整链 2.3×）。
- Viterbi 接现有 `wl_tslice_viterbi_acs`（334 行核，已在 emit 清单）→ 可再降 ~200k。

**排序 3（smoke）**：没有单一巨大块。若要继续：`lte_tick`（174k 控制面，20.7%）、
`[3]` RX 噪声/写 grid（113k，13.4%）、`init`（104k，12.4%）、
`[2]`/`[9]`（FFT8 链 host 侧转置+缩放 ~93k+57k 中 host 转置/缩放占大头）、
`[6]` 解扰/解匹配（77k，9.2%）。

**一句话**：下沉 Turbo / LDPC 只动了整链的 4.5% / 6.4% —— 整链加速比被**未下沉的
前端 FFT（LTE 93.3%、WiFi 51.5%）** 稀释。下一步的整链级最大收益在「**把 FFT 下沉**」，
而不是继续压已下沉的译码器块。

## 6. 复现

```bash
# 整链门禁（当前口径）
make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra   # 19,357,558
make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be         # 931,698
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke  # 841,989
```

阶段剖分做法（临时插桩，测完已还原）：LTE bench 在 `lte_setup`/各 `lte_*` 调用前后
各取一次 `rdcycle` 写入 `RESULT_BASE[16..31]`，`--nwords 32` 读回；WiFi bench 把
`wifi_dmrs/fft/estimate/equalise/demap` 各自计时写入 `RESULT_BASE[16..20]`，
`--nwords 12`。CPU 基线：同一 LTE bench 去掉 `#define LTE_TURBO_CGRA_SISO 1`
（回退默认 double `siso`）跑 `--nwords 6`。
