# P3 进度表（EQ / demap / 位域收尾）

> 来源：`docs/development-plan-2027.md` v3.3 §10.3；前置 P2 决策见 `docs/P2-DECISION.md`。
> 基线：NR 1 PRB W1 净基带 **641,195 拍**（`docs/reports/P2.0-final-profile.log`）。
> **更新（2026-12-26）**：P2.R2.2 后 [5] 仍为 69,416 拍（R2.2 profile）；P3.0 细分完成，
> max-log demap 占 44,005 拍（62.8%）为 P3.1 主目标。见 §5。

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

- 基线 profile：`docs/reports/P2.0-final-profile.log`；
- E2 位域 A/B：`docs/P1.3-BITDOMAIN.md`（1.85×）；
- 同二进制 A/B：`docs/P1.0c-SAMEBIN-AB.md`（2.959×）；
- 检查：`python3 tools/check_truth.py` / `bash tools/p1_accept.sh`。

## 4. 状态

| 项 | 状态 |
|---|---|
| P3.0 [5] 细分 profile | ✅ 完成（2026-12-26）：e1 demap 44,005 / e2 硬判+EVM 16,758 / e0 EQ 7,184 / e3 预计算 638（`docs/reports/P3.0-RX5-PROFILE.md`） |
| P3.1 demap 批量 | 🟡 原型完成（2026-12-26）：三组 tslice 核 g0/g1/g2 bit-exact **1536/1536**、每核 **275 拍**/3 段；待 AGU 接链（`docs/reports/P3.1-DEMAP-PROTO.md`） |
| P3.2 LLR 解扰/rate matching | ⬜ 未开始 |
| P3.3 CE/h_fft | ⬜ 未开始 |
| P3.4 位域小批 | ⬜ 未开始 |
| P3.5 E3 整链门 | ⬜ 等 P3.1–P3.4 |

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
- 证据：`docs/reports/P3.0-RX5-PROFILE.md` / `docs/reports/P3.0-rx5-profile.log`；
  工具：`parse_chain_prof.py`（`pr[44..47]`）＋ `wl_phy.c` 的 `g_wl_prof_rx5[4]`。

## 6. P3.1 结果（2026-12-26，原型 PASS，待接链）

- 三组 tslice 核 `wl_tslice_demap64_g0/g1/g2`（每核实+虚两轴、每 tile 1 SC、
  16 tile = 16 SC）：**275 拍 / 3 段 / 235 节点**；`run-demap64` **1536/1536**
  逐字 bit-exact（对 `fx_demap_axis3` + `fx_llr_d2`），stub_err/sat=0。
- 数值实现：int64 LLR 用 14-bit 分肢在 32-bit 上精确复刻（Python 30 万 + 边界 0 失配）。
- 约束：PE 16 寄存器下每个核最多 2 条独立 LLR 链（3 条链会耗尽→16 段 spill 结果错误）；
  IMEM 512 行硬限；桩逐 tile 搬运 ~14.7k 拍/调用（必须换 AGU burst）。
- 接链预估：27 调用/slot（144 SC）→ 核执行 7,425 拍；AGU 搬运估 ~17–22k；需重排
  [5] 两遍循环（EQ 先全算 → 批量 demap → 硬判/EVM）。
- 证据：`docs/reports/P3.1-DEMAP-PROTO.md`；TRUTH C-22 / P-34。
