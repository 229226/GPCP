# GPCP 项目状态总览（2026-12-28 02:10）

> 一页纸看全项目。所有数字以 `docs/TRUTH.md` 为准；本文只做索引与状态汇总。

## 1. 阶段状态

| 阶段 | 状态 | 验收 |
|---|---|---|
| **P0 口径/账本/阶梯/契约** | ✅ 完成 | `bash tools/p0_accept.sh` → PASS 7/7；tag `baseline-2026-12-24` |
| **P1 基线 + LDPC + C1 + B2** | ✅ 完成（9/9） | `bash tools/p1_accept.sh` → PASS 9/9 |
| **P2 FFT 族** | ✅ R2.2 完成（**专用参考，封存**） | `bash tools/p2_accept.sh` → PASS 5/5；R2.2 的 151,126 为 `G_BFP` 专用配置，不计入通用基线；见 `docs/history/P2-GENERALITY-PLAN.md` |
| **P2.G 通用性专项** | ✅ **完成（G0–G4）** | held-out **35/48 = 72.9%**（门 ≥60%）；G3 `docs/reports/P2.G3-KERNELS.md`；G4 `docs/reports/P2.G4.md`；`G_BFP` 默认关闭（`CGRA_DSP_EXT`） |
| **P3 EQ/demap/位域** | ✅ **完成（P3.0–P3.3、P3.5；P3.4 暂缓）** | [5] 70,029→**55,616**、demap −57.2%；[6] 90,604→**77,102**；[1] 61,802→**24,940**；coverage **91.6%**；smoke 296/296、**841,827 拍**、samebin **3.714×**；`docs/reports/P3-FINAL-REPORT.md` |
| **P4 多制式** | ✅ **完成（P4.0–P4.6 收口，2026-12-28）** | `run-soc-suite` PASS（5g+14c）；**BG1 tiled 46/46 行全阵列**（deg19 双 bank），416k 拍/2iter（6 配置 0 diff，vs CPU 15.0×）；**LTE Turbo tiled + PDSCH 整链**（854k→850,458→Turbo S=10 810,334→P4.14 805,419/8iter；整链 P4.5 2,656,646 → P4.7 2,383,632 → P4.8 2,188,483 → P4.9 2,148,232 → P4.12 2,083,873 → P4.14 1,953,441 → P4.15 1,930,155 → P4.16 1,917,168 → P4.17 1,895,312 → P4.18 1,890,280 → P4.19 1,886,381 → P4.20 1,881,623 → P4.23 1,876,324 → P4.24 1,843,618 → P4.26 后 **1,762,951 拍 = 12.08×** vs CPU）；**WiFi 11be 349,590 → P4.6b 284,614 → P4.13 272,783 → P4.14 254,003 → P4.24 后 190,360 拍 → P4.25 后 **181,232 拍（5.58× vs -O3 同源码 CPU 1,010,731；旧 931,698 为退化 LLR 口径）****；矩阵 **26✅/31**；`bash tools/p4_accept.sh` **11/11 PASS**；`docs/reports/P4-FINAL-REPORT.md` |

## 2. 当前主指标（口径：NR 1 PRB / 1 slot / seed=1）

| 指标 | 值 | 证据 |
|---|---:|---|
| 严格同二进制 A/B（CGRA vs CPU） | **3.714×**（841,827 vs 3,126,268） | `docs/reports/P1.0c-samebin-ab.md` |
| CGRA 整链拍数 | **841,827** | `run-wlbench-cgra-tiled-smoke`（P3.1，通用基线） |
| [5] 均衡+解调（含 demap 接链） | **55,616**（demap 18,826） | `docs/reports/logs/P3.1-chain-profile.log` |
| CPU 整链拍数 | **3,174,816** | 同 ELF 开关 bit0+bit1=1 |
| FFT 段 [2]+[9] | **151,126** | `docs/reports/logs/P2.R2.2-profile.log`（专用扩展参考，G_BFP） |
| FFT 链核心（通用基线，G_BFP 关闭） | **1333 拍/2 符号**（1047+286） | `docs/reports/P2.G3-KERNELS.md` |
| LDPC 1 iter / 8 iter 稳态 | 51,621 / 82,803~82,890 拍 | `docs/TRUTH.md` |
| 位域 E2 加速比 | **1.85×**（563,888 vs 1,043,082） | `docs/history/P1.3-BITDOMAIN.md` |
| PPA（cgra_top_tiled，含 ISA v2 + P4.14 AGU 早发 AW） | 240,454 cells / 362,378 µm² / 524.91 MHz（WNS +0.0949 ns，≥500 MHz PASS） | `docs/TRUTH.md` |
| 覆盖率（同源码 CPU-FX 基线） | offload **91.6%** / runtime **53.4%** | `docs/history/COVERAGE-LEDGER.md` |

## 3. 关键结论（写给决策）

1. **P1 已达成**：严格同二进制 2.959×、C1 生成器 4 核、位域 E2 1.85×、LDPC 编码
   BG1/BG2×Zc20/64 8/8 逐位一致。
2. **P2 转 RTL 结构改造**：纯软件两次下沉均负收益（+83.7k/+44.4k）；R1c 中间级
   下沉再次否决（+11.4k）；2026-12-25 用户选择**纯 CGRA** 路线，R1d-0/R1d-1 完成
   **AGU `addr_mode=2` SPAD shuffle**（tile→tile，不经 RAM）：8×8 复转置 **66 拍**、
   4×4 18 拍，乒乓链式逐字 PASS；PPA 337,090µm²（+1.83%）/ fmax 507.62MHz。
   R2 双符号乒乓模型 **158.4k**（160k 可守住但无余量）；R2-alt 专用引擎降为备选。
   **R2.0 全流水软件原型已 PASS**（8 符号 512 字 bit-exact，数据面 995 拍/2 符号）；
   **R2.1 已完成**：0x0540 阶段表 + shuffle uop，一笔描述符跑完 2 符号，
   8 符号 bit-exact、链核心 1047 拍/2 符号（`run-fft-chain` PASS，PPA 336,502µm²/507.62MHz）。
   **R2.2 已完成（2026-12-25）**：BFP 硬件 + 主机胶水压缩整链接入，`[2]+[9]`
   151,126 拍（−56.96%，≤160k），整链 906,518、samebin 3.502×，smoke 296/296，
   E0 7/7（419.8s），PPA 346,133µm²（+4.56%）/531.84MHz。
   **19:34 用户决策（v3.9）**：不做算子专用 RTL 深化；R2.2 的 `G_BFP` 封存为
   "专用扩展参考"（默认关闭），先执行 **P2.G 通用性专项**。**G0 已完成**：
   48 个 held-out 函数 **22/48 = 45.8%** 可直接编译；existing 4/17 (24%)、new 18/31 (58%)；
   主要 blocker 是 **存储/ABI（10）> 控制流（4）> 分析（3）> ISA（7）**，G1 先修
   i16/u8/全局表/指针索引，再补 ABS/变量移位/CLZ。见 `docs/reports/P2.G0-GENERALITY-AUDIT.md`。
   **G1a 原型（T1–T6）已完成**：i8/i16 GEP、`load i16`、`trunc i32→i8`、hostgen i8*、
   `__builtin_assume` 区间 + `wl_map_*` 位下标契约、`--shape` 静态特化落地；
   复测 **29/48 = 60.4%**（bitfield 6/15、comm 8/14、dsp 7/10），达到 G4 ≥60% 门。
   **G1b ISA v2 已完成**：5-bit op（bit46）+ ABS/SHLV/SHRV/CLZ/POPC/BSWAP/OR；
   E0 `run-isa-v2` **208/208**；held-out **35/48 = 72.9%**；tiled-ops/smoke/LDPC/WiFi
   全 PASS；PPA 240,454 cells / 362,378 µm² / 524.91 MHz（P4.14）。见 `docs/history/P2.G1b-ISA-V2.md`、
   `docs/reports/P2.G1b-REGRESSION.md`。
   **G3 通用核迁移已完成（2026-12-26）**：BFP16 纯 CGRA（ISA v2 通用 op，max 67 +
   apply 219 = **286 拍/批**）**136/136 PASS**，vs `G_BFP` 277/278 拍 = **1.03×**
   （≤1.15× 门槛）；跨算子 FIR8 运行期增益（SHRV）：旧 ISA 不可编译 → ISA v2
   **190 拍、1024/1024 PASS**；**通用基线 FFT 链核心 1333 拍/2 符号**（1047+286，
   vs 专用 1324 +0.68%）；**`G_BFP` 默认关闭**（封存 `CGRA_DSP_EXT` 可选参考）。
   见 `docs/reports/P2.G3-KERNELS.md`。
   **G4 通用性验收已完成（2026-12-26）**：重跑冻结 48 函数 **35/48 = 72.9%**
   （门 ≥60% PASS）；覆盖矩阵 `COVERAGE-MATRIX-P1.md` §5、`generality-matrix.md` §3.2
   与 TRUTH C-21 已更新；剩余 13 失败主 blocker：CONTROL 6 / ANALYSIS-Q 2 / SHAPE 1 /
   MEMORY 全局指针 1 / RESOURCE 1 / OTHER 1 / Q 格式 1。见 `docs/reports/P2.G4.md`。
   **P3.0/P3.1 已完成（2026-12-26）**：[5] 细分 max-log demap 44,005 拍（62.8%）；
   P3.1 三组 tslice 核（275 拍/核、1536/1536 bit-exact）经 AGU burst 核主序接链，
   [5] 70,029 → **58,688 拍**、demap 44,005 → **19,028 拍（−56.8%）**，
   smoke 296/296、**841,827 拍**、samebin **3.714×**（含 P3.2 全部三项 + P3.3）。见 `docs/reports/P3.1-DEMAP-CHAIN.md`、
   `docs/history/P3-STATUS.md`；下一步 P3.1b（硬判+EVM 17.6k）与 P3.2（LLR 解扰）。
3. **P3 机会明确**：[5] EQ/demap 69.8k、[6b] LLR 解扰 38.5k、[0] 位域 40.9k、
   [8] QAM map 20.7k，合计约 170k 的 CPU 段可逐步下沉（`docs/history/P3-STATUS.md`）。

## 4. 已知红区（不得引用为 PASS）

- `run-soc-suite`（共享架构旧用例）：当前树 FAIL（≥6 case），见 `docs/history/TECH-DEBT-LEGACY-2026-12-25.md`；
- `verify.sh smart`：在 `wifi_vn` 黄金处 FAIL，见 `docs/history/TECH-DEBT-LEGACY-2026-12-25.md`；
- 3GPP/802.11be 官方外部测试向量：仍缺（现有独立 Python 模型 8/8 过渡）；
- `run-new-kernels` / 旧共享架构 bring-up：已知 red，不在 E0 验收内。

## 5. 一页入口

- 文档索引：`docs/INDEX.md`
- 早间汇总：`docs/history/MORNING-REPORT-2026-12-25.md`
- P1 总结：`docs/history/P1-FINAL-REPORT.md`
- P2 决策：`docs/history/P2-DECISION.md`
- P3 候选：`docs/history/P3-STATUS.md`
- 技术债：`docs/reports/TECH-DEBT.md`（S6 结构化账本；旧版归档 `docs/history/TECH-DEBT-LEGACY-2026-12-25.md`）
