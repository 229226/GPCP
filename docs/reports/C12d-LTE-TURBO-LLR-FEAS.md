# C12d：LTE Turbo LLR 下沉可行性评估 + DMA 等待细分（[3] 瓶颈修正）

> 日期：2027-01-01（候选 1 前置评估 + 候选 2 只读细分，C12c 后续）。
> 方法：候选 1 为纯静态评估（源码/生成器/IR/emit log 交叉核对）；候选 2 复用
> C12c PASS dump 中**已有**的整链 perf 计数器（零成本解码，无需新探针）。
> 解码证据 `docs/reports/data/C12d-dma-decompose.json`。

## 0. 结论摘要

1. **候选 1（LLR kernel 下沉）可行**，走 cgracc 编译链，无 RTL 需求；合并修复
   bwd 串联后 **LTE 整链预期 −700~900k（−20~25%）**。
2. **候选 2 的瓶颈定位被修正**：[3]（DMA 驱动段）318k 中 DMA 真实忙且等仅
   **15,637 拍（4.9%）**，其余 **~302.8k（95.1%）是 CPU 驱动开销**（MMIO 发射
   序列 + fill + 轮询读慢通道）——「DMA burst/队列深度」假设被排除；与 NR
   C9b/C9c 的 WT 慢通道结论同构。修复方向改为**减少驱动指令数**（批量
   download / 减轮询），估 −150~300k，与候选 1 正交。
3. 教训：per-块 TP 宏探针在 LTE 链上**时序敏感不稳定**（3 次构建 2 次异常，
   revert 后逐拍复现 PASS；疑似指令间距变化暴露 RTL race / D$ 对齐敏感）。
   整链互斥账本（perf 54/55/56）+ DMA 细分计数器（16..20/60/61）已足够支撑
   结论，无需 per-块探针。探针代码已全部 revert，门禁 bin 已按 sim 口径重建。

## 1. 候选 1：LLR kernel（wl_tslice_turbo_llr）可行性 —— 可行，走 cgracc

`llr_range`（wl_turbo_cgra.c:173）每 k 计算：读 alpha[k][0..7] + beta_rev 行
`bk[0..7]`（各 8×int32）+ sys/par/apr 标量，4 组 max-of-sums（16 add + 12 max）
→ post/ext/hard。k≥3 主路径 104/107 个 k 为纯 tmax32 算术。

| 检查项 | 结论 | 依据 |
|---|---|---|
| 数据通路 32-bit | ✅ | turbo fwd/bwd 切片核走 cgracc（emit log：492 节点 493 拍 Q0…Q0），int32 全宽 bit-exact 先例；TNEG=−2²⁸ 值域已有先例 |
| 运算集 | ✅ | lower.py：`max`/`min` 一等节点（`_binary("max")`）；tmax32 在无溢出域 = 数值 max（CPU 位技巧版已 bit-exact）；cmp 全宽掩码 + select 退化 `and`（lower.py:84）可复刻 DEAD 分支；clamp 用 max/min |
| 值域/溢出 | ✅ | alpha/beta ∈ [TNEG−g_max, TNEG+N·g_max] ⊂ int32；max 实参两两差 < 2³¹（emit outline-bound 先例 ±268435456） |
| 访存形态 | ✅ | 每 k 读 alpha 行 32B + beta 反转行 32B（均 64B 对齐连续，DMA 直落 RAM）；107 k × 16 字 = 1,712 字 lane-major burst gather + ext/hard ~540B scatter |
| SPAD 容量 | ✅ | 每 tile 128×64-bit（256 个 32-bit 单元）；turbo 核用 100 单元先例；LLR 核每 tile 装 8~10 个 k（128~160 单元）× 16 tile ≥ 107 k，**一轮跑完** |
| IMEM 规模 | ✅ | 每 k ~30-50 ops，估 40-80 行 ≪ 512 行 |
| DEAD 态（k<3） | ✅ | 两路皆可：(a) cmp-select 复刻 `a>=DEAD ? v : TNEG`（语义逐位等价：全不可达组 max = TNEG 初值 ✓）；(b) 简化：kernel 只做 k≥3，3 个边界 k 留 CPU（~2.8% llr 量，不伤收益） |
| 编译器优先（§1） | ✅ | 新核 cgracc 编译 + layout.py 生成 lane 表 + hostgen 驱动桩 + `workloads/lte_pdsch_chain.json` 登记 → 全量 re-emit；驱动层不写死参数 |

**预期收益测算**（C12c 构成：bwd 1,072,898 = llr 788,515 + array_wait 759,188 串联 +
发射/upload 145,694；fwd 333,917 同步 run_row）：

- llr 下沉：CPU llr 788k 全消，bwd 墙钟/块 ≈ [3] ~11.4k + [1] ~5.2k + llr kernel
  （阵列 ~1-2k）≈ 17-18k × 14 块 ≈ **bwd 1,072k → ~245k**；
- fwd 段同步 run_row（候选 3，同套改造 async 化）→ ~160k；
- 合计 Turbo ≈ 1,577k → **~600-750k，LTE 整链 −700~900k（−20~25%）**。

**风险**：DEAD 语义逐位复刻（bit-exact 门禁兜底）；layout 双 bank 冲突生成时
验证；[3] 轮询段不随之消失（见 §2，需同轮或下一轮压缩）。

## 2. 候选 2：DMA 等待细分 —— 瓶颈修正（铁证）

C12c dump 的整链 perf 计数器解码（`C12d-dma-decompose.json`）：

| 项 | 值 | 说明 |
|---|---:|---|
| [3] DMA 驱动段墙钟 | **318,406** | 28 块 download_async+fill+wait_fast |
| STATE_DMA_WAIT（perf 55） | **15,637** | 互斥账本「DMA 忙且 CPU 等」——**真实等待** |
| STATE_DMA（54） | 117,740 | DMA 引擎占用（全链，3.3%） |
| DMA AR/AW/B/DATA 等待 | 1,113/660/6,992/6,872 | 引擎侧等待合计 15.6k，占 busy 13.3% |
| STARTS/WORDS/BURSTS | 404 / 44,968 / 14,748 | 均 3.05 字/握手、12.3 beat/次 |
| 账本核对 | 54+55+56 = CYCLES−ARRAY | 3,229,389 ✓ |

**判定**：[3] 的 318k 中 **DMA 侧只贡献 15.6k（4.9%）**——每块真实 DMA 等待
仅 ~558 拍（与 kernel 489 拍同量级）。其余 **~302.8k（95.1%）是 CPU 开销**：
download_async 发射（4×MMIO 写 + fence + ≤16 读确认圈）、fill_meas（设计重叠
段 ~200 拍/块）、wait_fast 轮询（每笔 MMIO 读的 CVA6 WT/NR_NI 慢通道）。

- **排除**：「DMA burst 大小/队列深度」（引擎不慢）；「DMA 吞吐」。
- **修正方向**：压缩 CPU 驱动开销——(a) 批量 download（两块并一次，发射+轮询
  次数减半，需 SPAD 布局配合）；(b) 减少轮询读次数（拉长轮询间隔→延迟感知，
  收益有限）；(c) run_row_async 排队与 download 重叠（WAR 约束见源码注释，
  需布局配合）。估 **−150~300k**。
- 与候选 1 正交：LLR 下沉消 788k CPU，[3] 压缩再省 150~300k，可同轮做。

## 3. 探针教训（过程记录）

为细分 [3] 曾加 per-块 TP 宏探针（tprof[0]/[4]/[15]），3 次构建 2 次异常
（结果区全垃圾、tb 提前断/超时），revert 后逐拍复现 PASS（3,569,456）；
口径无关（含一次漏 `WL_BSS_CLEAR=0` 的混口径误判，已修正重试）。仅加纯软件
计时宏（无 MMIO 读）仍异常 → 疑似指令间距变化暴露 RTL race 或 D$ 对齐敏感，
**per-块探针在该链不可靠**。已全部 revert，改用整链互斥账本细分（§2，零成本
且铁证）。门禁 bin 已按 sim 口径（`WL_BSS_CLEAR=0`、无 PROF）重建并复跑门禁。

> 构建口径备忘：`make BUILD=../../build/sw_cgra_tiled_smoke WCC_TILED=1
> WL_BSS_CLEAR=0 [WL_TURBO_PROF=1] wlbench_lte_pdsch_cgra_bm`（sim/soc/Makefile
> 门禁命令同款）；漏 `WL_BSS_CLEAR=0` 会与既有 .o 混链导致 .bss 初始化路径
> 不一致 → 全局数据垃圾/跑飞（本次实测确认）。

## 4. 下一步建议

**立项 C13 = Turbo LLR kernel 下沉（候选 1 实施）+ [3] 驱动压缩（批量
download）**，一轮合并交付：cgracc 新核 + layout lane 表 + hostgen 桩 +
lte_pdsch_chain.json 登记 + re-emit + VP 对账 + LTE 门禁 A/B + 综合/OpenSTA
（无 RTL 改动，纯编译器/驱动/生成物）。
