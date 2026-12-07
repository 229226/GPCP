# NR 满带宽性能基线（实测）

> 目的：把「放大到 NR 满带宽后默认 `--slots` 该取多少」从拍脑袋改成有数据支撑的决策
> （PRD P0-3 / 上节 A7）。本文记录**机器、编译器、优化档、样本数、每 slot 耗时**，
> 以及据此反推的 `slots_default` 与 `gate_slots`。
> 复现命令：`make perf`（包装 `tools/perf_probe.c`）。

---

## 1. 测什么

| 指标 | 口径 |
|---|---|
| `link` | `wl_phy_link()` 整条链路：TX（CRC/CB 分割/LDPC 编码/速率匹配/加扰/QAM/映射/IFFT+CP）+ TDL 多径 + AWGN + RX（FFT/CE/MMSE/LLR/解扰/解速率匹配/LDPC 译码/两级 CRC） |
| `tx` | `wl_phy_prepare()`：TX + 信道 + AWGN，产出静态激励（计时区外生成） |
| `rx` | `wl_phy_rx()`：只跑 DUT 侧（CE/均衡/LLR/LDPC/CRC），即后端在计时区内的工作量 |
| `每 slot 墙钟` | `wlbench_host --preset X --slots N` 的进程总墙钟 ÷ N（含 MAC 调度 + 全部 PHY 链路） |

一次 `link` 对应「1 个 slot 里的 1 条链路」。slot 内链路数由 MAC 调度决定，
因此 slots 反推统一按 host 实测的**每 slot 墙钟**折算（下文 §4），per-link 数据用于
判断算力构成。

工作点（`--preset nr-full`）：**273 PRB / 4096 点 FFT / LDPC BG2 Zc=80 / qm=2 /
rate 0.19**，实测 info 14938 bits、20 个码块、coded 78624 bits。

---

## 2. 实测环境

| 项 | 值 |
|---|---|
| CPU | AMD Ryzen 7 5825U（8 核 / 16 线程，Radeon Graphics） |
| 运行环境 | WSL2，kernel `6.18.58.1-microsoft-standard-WSL2`，Ubuntu 22.04 |
| 编译器 | `gcc (Ubuntu 12.3.0-1ubuntu1~22.04.3) 12.3.0` |
| 编译选项 | `-std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off`，优化档 `-O2`（基线）与 `-O3` |
| 计时 | 主机 `clock_gettime(CLOCK_MONOTONIC)`，见 `tools/perf_probe.c` |
| 样本 | 预热 50 次不计，随后 300 次；SNR 每 RE，seed 逐次递增（1..300） |
| 说明 | 共享/虚拟化主机，跨轮次绝对耗时会有 ±10% 漂移；同一轮内 sd 约 1.3 ms（-O2） |

---

## 3. 每链路耗时（单链路 = slot 内 1 条链路）

单位 ms。-O2，300 样本：

| 段 | SNR 6 dB（近阈值，迭代最多） | SNR 10 dB | SNR 30 dB（理想） |
|---|---:|---:|---:|
| `link` mean / p50 / p95 / p99 | 28.268 / 28.421 / 29.669 / 31.693 | 27.052 / 26.868 / 28.291 / 33.066 | 26.539 / 26.313 / 27.450 / 34.353 |
| `tx` mean（TX+信道+AWGN） | 22.686 | 22.671 | 22.940 |
| `rx` mean（**DUT 侧**） | 6.837 | 5.366 | 4.632 |
| LDPC 迭代 / 链路 | 86.7（= 4.3 次/码块） | 52.4（2.6 次/码块） | 43.3（2.2 次/码块） |
| LDPC 译码 ops / 链路 | 1.37 M（迭代×边数） | 0.83 M | 0.68 M |

`-O3` 同一工作点（300 样本）：`rx` mean 5.37→4.51 ms、`tx` 22.7→19.5 ms；
但 `link` 的 p95 波动到 44 ms（虚拟机抢占导致），故**基线以 -O2 数据为准**，
`-O3` 只作为「编译器档位敏感性」参考。

小工作点对照（`--preset default`：4 PRB / 128 点 FFT / 1 码块）：
`link` mean 0.544 ms / p95 0.668 ms，`rx` 0.567 ms。

### 3.1 构成结论（重要）

1. **单链路成本被激励生成主导**：`tx`（TX+AWGN）占 85%，`rx` 只占 15%。
   AWGN 的 Box-Muller 每 RE 两次采样（39 312 RE → 78 624 次），是主要项。
   这也是 `wl_phy_prepare`/`wl_phy_rx` 分离存在的原因：**被测后端只应计入 `rx`**。
2. **LDPC 是 RX 内的主导项**：阈值附近（6 dB）每码块 4.3 次迭代，译码 ops 1.37 M，
   占 RX 的主要部分；SNR 升高后迭代数下降到 2.2 次/码块，RX 从 6.84 ms 降到 4.63 ms。
3. **4096 点 FFT 不是瓶颈**：28 次 4096 点变换（14 符号 × IFFT/FFT）合计
   约 0.7 M 蝶形/链路，量级远小于 LDPC 的边更新数。
4. 分项精确占比需要周期计数器（`WL_PROFILE` 用 RISC-V `rdcycle`），主机侧只能做到
   「TX / RX / 整链路」三段拆分；这里不虚构更细的数字。

---

## 4. host 每 slot 墙钟与默认 slots 决策

`wlbench_host --preset X --slots N --seed 1 --quiet`，`/usr/bin/time` 实测：

| preset | N | 墙钟 | 每 slot |
|---|---:|---:|---:|
| default（6 PRB PHY 上限，8 UE） | 200 | 1.26 s | **6.3 ms** |
| overload（16 UE，8 WiFi） | 200 | 0.88 s | **4.4 ms** |
| nr-full（273 PRB，1 UE，≈2 链路/slot） | 20 | 1.00 s | **50.0 ms** |
| nr-full | 50 | 2.44 s | **48.8 ms** |

按设计文档 §6.4 公式（预算：默认单次 ≤60 s，留 20% 余量 → 48 s；gate 10 s）：

```
slots_default = clamp(floor(48 / T_slot), 1, 500)
gate_slots    = clamp(floor(10 / T_slot), 2, 50)
```

| 判定项 | T_slot | 公式结果 | clamp 后 | 单次运行墙钟 |
|---|---:|---|---:|---:|
| slots_default（default preset） | 0.0063 s | 7619 | **500** | 3.2 s（实测 500 槽） |
| slots_default（nr-full 最重） | 0.0488 s | 983 | **500** | 24.4 s |
| gate_slots（default preset） | 0.0063 s | 1587 | **50** | 0.3 s/次 |
| gate_slots（nr-full，若用于 gate） | 0.0488 s | 204 | **50** | 2.4 s/次 |

**结论**：

- `--slots` 默认值**保持 500**，但现在有依据：最重的 `nr-full` 工作点跑 500 槽
  约 24.4 s，仍在 48 s 预算内，无需下调；default preset 只需 3.2 s。
- `make gate` 的 `--slots 50` **保持不变**，依据是 `floor(10/0.0063)=1587` 与
  `floor(10/0.0488)=204` 都远大于 50，取 clamp 上限 50。gate 由两段组成：
  (1) default/overload × 2 seeds × 50 槽 + 重负载（约 1.8 s）；
  (2) **nr-full 满带宽冒烟** 5 槽 × 1 seed + `--repeat 2` 确定性校验（约 0.25 s）。
  实测 gate 全流程 **2.4 s**，仍在 10 s 预算内。
- 若后续工作点再放大到单 slot > 48 s，必须先优化 LDPC/激励生成或扩 CB 上限，
  **不允许**靠降低工作点来凑预算。

落地位置：`src/wl_config.c::wl_config_default().slots`（500）、
`Makefile` 的 `SLOTS=200`（`eval/score.py` 归一化用）与 `gate` 目标的 `--slots 50`、
`eval/multiseed.py` 的 `--slots` 默认 200。

---

## 5. 复现方式

```bash
# 单链路三段计时（默认 -O2，nr-full 工作点，300 样本）
make perf PROBE_RUNS=300 PROBE_WARM=50
# 指定优化档 / SNR / 量化阶
make -B build/perf_probe PROBE_OPT=-O3 && build/perf_probe --runs 300 --warm 50 --snr 6 --qm 8
# host 端每 slot 墙钟
/usr/bin/time -f "real %e" build/wlbench_host --preset nr-full --slots 50 --seed 1 --quiet
```

`tools/perf_probe.c` 同样不申请动态内存：样本缓冲是 `PROBE_MAX_RUNS` 定容的
文件级 static 数组，激励 `wl_stim`（1.53 MiB）与上下文 `wl_phy_ctx`（≈3.8 MiB）
一律落 `.bss`。
