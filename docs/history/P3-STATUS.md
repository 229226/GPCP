# P3 进度表（EQ / demap / 位域收尾）

> **收尾报告**：`docs/reports/P3-FINAL-REPORT.md`（P3.0–P3.5 总结、提交与证据）。

> 来源：`docs/DEVELOPMENT-PLAN-2027.md` v3.3 §10.3；前置 P2 决策见 `docs/history/P2-DECISION.md`。
> 基线：NR 1 PRB W1 净基带 **641,195 拍**（`docs/reports/logs/P2.0-final-profile.log`）。
> **更新（2026-12-26）**：P2.R2.2 后 [5] 仍为 69,416 拍；P3.0 细分 max-log demap
> 44,005 拍（62.8%）；**P3.1 接链完成**：[5] 70,029 → **55,616 拍（−20.6%）**、
> demap 44,005 → **18,826 拍（−57.2%）**；P3.2 解扰 16,382→**7,332**、[6] 90,604→**77,102**；P3.3 [1] 61,802→**24,940**，
> 整链 **841,827 拍**、samebin **3.714×**。见 §5–§9。

## 1. 当前候选清单（按 W1 墙钟占比）

| 段 | 内容 | 当前拍 | 占比 | P3 候选 | 预期 |
|---|---|---:|---:|---|---|
| [2] | TX IFFT+CP+卷积 | 212,797 | 33.2% | 不在 P3（P2 天花板） | — |
| [9] | RX FFT | 134,272 | 20.9% | 不在 P3 | — |
| [5] | 均衡 + 解调（LLR） | 69,752 | 10.9% | EQ MRC/MMSE、demap QPSK/16/64 上阵列或块核批量 | −25~35k |
| [6] | 解扰/解速率匹配 + LDPC | 89,081 | 13.9% | LLR 解扰（约 38.5k）+ rate matching | −15~25k |
| [1] | 信道构建 + h_fft | 60,785 | 9.5% | CE LS/LMMSE + h_fft 批量化 | −15~25k |
| [0] | TX 载荷/CRC/LDPC 编码/速率匹配/加扰 | 40,863 | 6.4% | 位域小批（C1 生成器扩展） | −10~15k |
| [8] | QAM 映射/资源置换 | 20,650 | 3.2% | 整 slot 批量 map（已有 3 核） | −8~10k |
| [4]/[7]/[10] | 其他 | 7,504 | 1.2% | 低优先级 | — |

> 注：P3 的收益按"单段下降"粗估；实际整链受 Amdahl 与段间依赖约束，需逐项 E1/E2 验证。

## 2. 优先级（建议）

1. **P3.1 QAM demap 批量**：`wl_demap_*_sym_cgra` 叶核已有（QPSK/16QAM/64QAM），
   当前 `ph_cgra_demap` 走 `wl_demap_run_blk` CPU 块核（E2 已 1.87× 于通用 CPU）。
   下一步用 tiled AGU 批量喂叶核、按符号/整 slot 调度，目标 [5] −25k。
2. **P3.2 LLR 解扰 + rate matching**：E2 实测 LLR 解扰 74.3k（tiled 与 CPU 均 1.00×，
   因为目前都是标量），先做 32-bit 打包位核；目标 −20k。
3. **P3.3 CE / h_fft**：`h_fft` 已在 FFT 段内，先拆 [1] 的 channel build vs h_fft
   子计时，再决定是否上阵列。
4. **P3.4 位域小批**：QAM map 整 slot 批量（已有 3 核，C1 生成器）→ [8]；
   CRC/LDPC encode 已 4×+，不再优先。
5. **P3.5 E3 整链门**：coverage 已 70.3%（V1c 基线），P3 完成后目标 ≥85%；
   同二进制 A/B 主表沿用 `run-wlbench-cgra-samebin-ab`（2.959×）。

## 3. 入口与证据

- 基线 profile：`docs/reports/logs/P2.0-final-profile.log`；
- E2 位域 A/B：`docs/history/P1.3-BITDOMAIN.md`（1.85×）；
- 同二进制 A/B：`docs/history/P1.0c-SAMEBIN-AB.md`（2.959×）；
- 检查：`python3 tools/check_truth.py` / `bash tools/p1_accept.sh`。

## 4. 状态

| 项 | 状态 |
|---|---|
| P3.0 [5] 细分 profile | ✅ 完成（2026-12-26）：e1 demap 44,005 / e2 硬判+EVM 16,758 / e0 EQ 7,184 / e3 预计算 638（`docs/reports/P3.0-RX5-PROFILE.md`） |
| P3.1 demap 批量 | ✅ **接链完成（2026-12-26）**：三核 + AGU burst 核主序接链，smoke 296/296、892,855 拍；[5] 70,029→55,616、demap 44,005→18,826；samebin 3.554×（`docs/reports/P3.1-DEMAP-CHAIN.md`） |
| P3.2 LLR 解扰/rate matching | ✅ **完成（2026-12-26）**：解扰 16,382→**7,332（−55.2%）**、RM 单遍 17,533→13,999、CRC24B 5,752→3,408；[6] 90,604→**77,102（−14.9%）**，smoke 296/296、876,319 拍、samebin **3.606×**（`docs/reports/P3.2b-RM-CRC.md`） |
| P3.3 CE/h_fft | ✅ **完成（2026-12-26）**：[1] 61,802→**24,940（−59.6%）**（ph_ch_build 只清有效抽头 + W64 表常量化）；smoke 296/296、841,827 拍、samebin 3.714×（`docs/reports/P3.3-CHANNEL-HFFT.md`） |
| P3.4 位域小批 | ⬜ 未开始 |
| P3.5 E3 整链门 | ✅ **完成（2026-12-26）**：同源码 CPU-FX 基线 2,764,374；pure-CGRA stage-level coverage **91.6%**（[2]+[6a]+[9]），保守计 [5] demap 可到 93.2%；smoke 296/296、841,827 拍、samebin 3.714×（`docs/reports/P3.5-CGRA-ATTRIBUTION.md`） |

## 5. P3.0 结果（2026-12-26）

`run-wlbench-cgra-tiled-profile`（1 PRB / 1 slot / simplified / 64QAM，R2.2 整链）：

| [5] 子段 | 拍数 | 占 [5] | 占 run |
|---|---:|---:|---:|
| e1 max-log demap | **44,005** | 62.8% | 5.54% |
| e2 硬判 + EVM 统计 | 16,758 | 23.9% | 2.11% |
| e0 EQ（ZF 均衡） | 7,184 | 10.3% | 0.90% |
| e3 sigma2 + invp 预计算 | 638 | 0.9% | 0.08% |
| 循环零头 | 1,444 | 2.1% | 0.18% |
| **[5] 合计（含计时开销）** | **70,029** | 100% | 8.81% |

- 结论：P3.1 先把 **max-log demap** 下沉（全部消除 → [5] ≈ 26k < 30k 目标）；
  硬判/EVM 统计合并或随后；EQ/预计算暂留 host。
- 证据：`docs/reports/P3.0-RX5-PROFILE.md` / `docs/reports/logs/P3.0-rx5-profile.log`；
  工具：`parse_chain_prof.py`（`pr[44..47]`）＋ `wl_phy.c` 的 `g_wl_prof_rx5[4]`。

## 6. P3.1 原型结果（2026-12-26，PASS；已接链，见 §7）

- 三组 tslice 核 `wl_tslice_demap64_g0/g1/g2`（每核实+虚两轴、每 tile 1 SC、
  16 tile = 16 SC）：**275 拍 / 3 段 / 235 节点**；`run-demap64` **1536/1536**
  逐字 bit-exact（对 `fx_demap_axis3` + `fx_llr_d2`），stub_err/sat=0。
- 数值实现：int64 LLR 用 14-bit 分肢在 32-bit 上精确复刻（Python 30 万 + 边界 0 失配）。
- 约束：PE 16 寄存器下每个核最多 2 条独立 LLR 链（3 条链会耗尽→16 段 spill 结果错误）；
  IMEM 512 行硬限；桩逐 tile 搬运 ~14.7k 拍/调用（必须换 AGU burst）。
- 接链预估：27 调用/slot（144 SC）→ 核执行 7,425 拍；AGU 搬运估 ~17–22k；需重排
  [5] 两遍循环（EQ 先全算 → 批量 demap → 硬判/EVM）。
- 证据：`docs/reports/P3.1-DEMAP-PROTO.md`；TRUTH C-22 / P-34。

## 7. P3.1 / P3.1b 接链结果（2026-12-26，PASS）

- 方案：`wl_phy.c` [5] 三遍重排（EQ+转置打包 → 核主序批量 demap → 解包+硬判/EVM），
  144 SC = 9 批 × 16 tile，27 次 `_spad` 核调用 + AGU gather(4 lane)/scatter(2 lane)。
  核源迁入 `wlbench_cgra/core/wl_tslice_demap.c` 并纳入 tiled emit。
- profile（`docs/reports/logs/P3.1-chain-profile.log`）：

| [5] 子段 | P3.0 | P3.1（初版） | **P3.1b（最终）** |
|---|---:|---:|---:|
| e[0] EQ(ZF)+打包[+EVM] | 7,184 | 13,368 | **19,552** |
| e[1] demap（CGRA/CPU） | 44,005 | 19,028 | **18,826（−57.2%）** |
| e[2] 硬判+EVM（CPU 路径） | 16,758 | 17,591 | 0（已合并） |
| e[3] sigma2+invp | 638 | 658 | 648 |
| e[4] 解包[+硬判] / e[5] AGU 建立+同步 | — | 4,719 / 401 | 13,244 / 393 |
| **[5] 合计** | **70,029** | 58,688 | **55,616（−20.6%）** |

- 整链：`run-wlbench-cgra-tiled-smoke` **296/296**、stub_err/sat=0、exit 0x600D、
  **892,855 拍**（vs G1b 906,674，−1.52%）；`run-wlbench-cgra-samebin-ab` **3.554×**
  （892,855 vs 3,173,311）；`run-demap64-spad` 2160/2160，核主序 A **17,774 拍/120 SC**
  明显优于批主序 B（33,247）和每次重装 C（36,862）。
- 回归：tiled-ops / tiled-phy-ops / wifi-ldpc / ldpc-layers / demap64 / ldpc kernel map /
  TRUTH 全 PASS；cgracc pytest 11F/222P（无新增失败）。
- P3.1b：EVM 贴近 pass1 EQ（32-bit 精确切片）+ pass3 解包与 6-bit 展开硬判，
  删去 yr/yi/dst 三数组，[5] 再降 3,072 拍（58,688→55,616）；负结果：把 EVM 推迟
  到 pass3 与硬判合并反而回升到 63,569 拍。
- 下一步：**P3.2 第 2/3 项**（见 §8）：RM 合并+清零单遍、CRC24B 查表。
- 证据：`docs/reports/P3.1-DEMAP-CHAIN.md`；TRUTH C-23/C-24、P-35/P-36。

## 8. P3.2 [6] 内细分 profile（2026-12-26，完成）

- 方法：`wl_phy.c` 加 `g_wl_prof_rx6[8]`（仅 `WL_PROFILE`），bench 导出 `pr[52..59]`，
  tiled profile `--nwords 256`，`parse_chain_prof.py` 打印 s[0..6]。
- 结果：[6] **90,604 拍**（P3.1b 整链，run 11.60%）：

| 子段 | 拍数 | 占 [6] | 归属 |
|---|---:|---:|---|
| s[3] LDPC 译码 | **51,164** | **56.47%** | CGRA |
| s[0] LLR 解扰 | 16,382 | 18.08% | host |
| s[2] 速率匹配合并+限幅 | 11,534 | 12.73% | host |
| s[4] CRC24B+info 回写 | 6,597 | 7.28% | host |
| s[1] `llr_cb` 清零 | 4,272 | 4.71% | host |
| s[6] AGU/flags + 循环零头 | 520 | 0.57% | host |

- P3.2a（第 1 项）：位打包扰码 `p->scr` 320 KB→40 KB + `wl_neg4_sat16` 4 通道 SWAR
  取负，解扰 16,382→7,341（−55.2%）；中间负结果：32-bit 双通道逐元素取负只到 13,487。
- P3.2b（第 2 项）：`ph_rm_store_cb` 单遍写 llr_cb（覆盖区间直接写 + 其余区间 64-bit 清零），
  清零+RM 17,533→13,999。P3.2c（第 3 项）：`ph_crc_bits_cpu` 8 字节 64-bit 收集乘法，
  CRC24B 5,752→3,408（−40.8%）。
- **P3.2 完成**：[6] 90,604→**77,102（−14.9%）**，smoke 296/296、**876,319 拍**、samebin **3.606×**。
- 证据：`docs/reports/P3.2a-DESCRAMBLE-PACKED.md`、`P3.2b-RM-CRC.md`、`P3.2-rx6-profile.log`。

## 9. P3.3 [1] 信道构建 + h_fft（2026-12-26，完成）

- `[1]` 细分（`g_wl_prof_p1[4]`，bench `pr[60..63]`）：

| 子段 | 优化前 | 优化后 | Δ |
|---|---:|---:|---:|
| c[0] `ph_ch_build` | 24,614 | **8,264** | −66.4% |
| c[1] h_fft 补零 | 537 | 535 | — |
| c[2] 64 点定点 FFT | 34,278 | **13,782** | −59.8% |
| c[3] h_true+hpow/nstd | 1,256 | 1,260 | — |
| **[1] 合计** | **61,802** | **24,940** | **−59.6%** |

- 改动：① `ph_ch_build` 只清 `h[0..lmax)`（原每 slot 清 64 KB）；② `ph_fx_w64_init` 的 32 次 `wl_sin_cos` 换成与 `wl_sin_cos` 逐位一致的 Q15 静态表（`-ffp-contract=off` 生成）。
- 整链：smoke **296/296、841,827 拍**（P3.2b/c 876,319，−3.94%）；samebin **3.714×**（841,827 vs 3,126,268）。
- 证据：`docs/reports/P3.3-CHANNEL-HFFT.md`、`docs/reports/logs/P3.3-rx1-profile.log`；TRUTH P-40。

## 10. P3.4 / P3.5 状态（2026-12-26）

- **P3.4 位域小批（[8] QAM map）**：试做 64QAM 6-bit→复电平 64 项 LUT，
  [8] 从 20,434 反而升至 **21,713（+6.3%）** —— `wl_ph_c` 双精度结构复制 +
  索引提取不如现有 Q15 逐 RE 计算，已回退。结论：CPU 映射路径已较优，
  P3.4 暂不推进（若后续做整 slot 批量，需把 map 核与 IFFT 输入打包 fused，
  不是单纯 LUT 化）。
- **P3.5 E3 整链门（2026-12-26 完成）**：E0 复现 **8/8 PASS（410.3s）**；
  samebin **3.714×**；coverage 账本已改同源码 CPU-FX 基线（2,764,374），
  pure-CGRA stage-level **91.6%**（accelerated=[2],[6a],[9]），保守计 [5] demap
  可到 93.2% → **≥85% PASS**。关键修正：`run-wlbench-cgra-cpufft-profile` 并非
  CPU 对照（仍走硬件链），有效 CPU-FX 是 `run-wlbench-cgra-v1cfx-cpu-profile`
  （runtime switch bit0=1）；[2]/[9] CGRA 净加速 2.40×（362,943→151,205）。
