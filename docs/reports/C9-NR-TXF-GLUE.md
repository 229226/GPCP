# C9：NR TX FFT64 窗口 CPU 胶水先测（只读探针）

> 背景：C8 后按选链规则改选 **NR**；面板 NR 实际运行最大点 **TX FFT64 窗口 165,469 拍**
> （C7 补测），但窗口 AGU 仅 6.19%、阵列 2.12%，疑似 CPU 胶水/等待。本轮按“先测”做只读探针：
> 拆 TX FFT64 窗口构成。**无功能/RTL 改动**；临时 rdcycle 探针已 `git checkout` 还原。

## 1. 方法

- 探针位置：`wlbench_cgra/core/wl_phy.c`
  - `ph_fft64_fx_core2`（TX 路径 `qre1 == 0`）4 个分界：maxabs+sc / 量化转置 / `ph_fx_chain_run` / 输出缩放；
  - `ph_fx_chain_run` 内：chain init+reload / gather / descriptor·array 等待 / scatter+sync；
  - 累计到 12 槽 `g_nr_txf_prof[12]`（仅 `WL_PROFILE`），bench 输出到 `RESULT_BASE[608..619]`。
- 构建：`make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile`（`WL_PROFILE=1`，DDR-M，独立 build
  `build/sw_cgra_tiled_prof`）；本轮 prof 构建 `cycles = 1,425,752`。
- TX 调用次数：`n_sym = 14` → **7 次** `ph_fft64_fx_core2`（每次 2 符号，`qre1 == 0` 写回 `s_fx_td_pair`）。
- 证据：dump `docs/reports/data/C9-nr-txf-probe-dump.txt`、日志 `docs/reports/logs/C9-nr-txf-probe.log`。

## 2. 结果（7 次 TX core2 调用）

窗口 perf 差分（同树 prof 构建）：**TX FFT64 窗口 171,839 拍**（比 C7 补测 165,469 高 3.8%，为构建/布局抖动；
窗口含 `WIN_TXF_PRE/ADD` 的 perf 读取），其中 AGU busy 10,168（5.92%）、array busy 3,505（2.04%）、
dma_beats 2,065、bus_busy 5,213（3.03%）。

`g_nr_txf_prof` 实测（rdcycle 累计，单位拍；分母 = core2 总 155,500）：

| 槽 | 项 | 拍数 | 占 core2 | 每次调用 |
|---|---|---:|---:|---:|
| 0 | maxabs+sc（2 符号 × 50 SC fabs/fmax + 除法） | 6,102 | 3.9% | 872 |
| 1 | 输入量化/转置（double→int32，写 blk 转置布局） | 13,220 | 8.5% | 1,889 |
| 2 | `ph_fx_chain_run` 总计 | 46,502 | 29.9% | 6,643 |
| 2a | ├ chain init/reload（首次 IMEM/W64/lane/uop 装载） | 19,717 | 12.7% | 2,817 |
| 2b | ├ gather（2×8 lane tburst，含 AGU 自旋等待） | 3,670 | 2.4% | 524 |
| 2c | ├ descriptor/array 等待（0x0540 串链 129 行） | 9,775 | 6.3% | 1,396 |
| 2d | ├ scatter+sync（2×8 lane + dcache_sync + spad_invalidate） | 7,975 | 5.1% | 1,139 |
| 2e | └ 其它（AGU 寄存器写、读 16 个 BFP shift 等） | 5,365 | 3.5% | 767 |
| 3 | **输出缩放/写回（`s_fx_fft_blk2` int32 × g → double 写 `s_fx_td_pair[j][cp..]`）** | **87,236** | **56.1%** | **12,462** |
| 4 | core2 总计（入口→出口） | **155,500** | 100% | 22,214 |
| — | 未归（`ph_fx_w64_init` 首次等） | 2,440 | 1.6% | — |
| 9 | TX 调用次数 | 7 | — | — |

- 窗口 171,839 − core2 155,500 = **16,339 拍** ≈ `WIN_TXF_PRE` + `WIN_TXF_ADD` 每对符号各读 7 个
  perf 计数器（7 对 ×14 次 × ~166 拍/次 MMIO 读）：属 prof 读数开销，非业务成本。
- **CPU 侧（0+1+3+未归）= 109,000 拍（70.1%）**；**设备侧 chain_run 46,502 拍（29.9%）**，其中
  首次 init 19,717 一次性，稳态 7 次约 26,785 拍（**3,826 拍/对**）。

## 3. 结论

1. TX FFT64 窗口**不是“等待”为主，而是 CPU 侧输出缩放写回占绝对大头**：**87,236 拍 / 56.1%**。
   `ph_fft64_fx_core2` 末尾把 16×16 定点结果（`s_fx_fft_blk2`，int32）逐项 `(double)v * g` 写成
   2 符号 × 64 复数的 double（256 个 double/对）到 `s_fx_td_pair[j][cp..]`。每次 12,462 拍 /
   256 元素 ≈ **48.7 拍/元素**，远超纯算术所需（2 次 double 乘 + 1 次 int→double），疑为 D$ 布局/
   写分配/逐项查 `ph_fx_invp2[sh+13]`/串行读写所致，存在压缩空间（需再细分确认）。
2. 输入侧 CPU 胶水：量化转置 **13,220（8.5%）** + maxabs+sc **6,102（3.9%）**。
3. 设备侧稳态很轻：gather 524 + 串链等待 1,396 + scatter+sync 1,139 + 其它 767 ≈ 3.8k/对；阵列忙
   3,505（占窗口 2.0%）。
4. 窗口 AGU 6.19% / 阵列 2.12% 的低占比主因 = **CPU 胶水 70%** + **prof 计数器读数 9.5%**；
   不是 AGU/阵列效率问题。

## 4. 下一步候选（供选择）

| # | 候选 | 空间（估） | 性质 |
|---|---|---:|---|
| A | **输出缩放 87k 只读细分**（读 blk / 算 / 写 td 三段 + 查 D$ 写分配与查表），再决定微优化 | 若找到慢因可降至 ~10k 级 → −60~75k（整链 −4~5%） | 只读探针 → CPU 代码（再判是否生成化） |
| B | 输出缩放 + 输入量化下沉 CGRA（stage2 后接 BFP/scale 核，Q12 直接 scatter 写 RAM；下游 `ph_conv_channel` 改 Q12 或边界转换） | ≥−100k（TX FFT64 窗口 −60%） | 新核 + 布局 + 生成（编译器优先）；改数值链，需全门禁 |
| C | RX FFT64 窗口 122,872 同法先测（对照 TX 构成，找共享的 CPU 胶水） | 未测 | 只读探针 |
| D | 其他（H-07 WiFi LDPC、Viterbi npm tburst、0x0530、S6 校准重标） | 见面板 | — |

**推荐 A**：先只读细分输出缩放段（低风险，判断 87k 能否纯 CPU 侧压到 ~10k 级；TX/RX 共用同一输出
路径，若 RX 同构还能连带 RX FFT64 窗口）。之后再决定是否走 B 下沉。

## 5. 说明

- 本轮无功能/RTL 改动，无门禁数字变化；面板 §2 窗口表 NR 行保持 C7 补测值（165,469 / 122,872 / 89,558），
  本轮 171,839 仅为本 prof 构建值（差 3.8% 为树间抖动），记于本报告。
- 探针改动（`wl_phy.c` / `wlbench_cgra_bm.c`）已还原，工作区仅新增本报告与 dump/日志。
