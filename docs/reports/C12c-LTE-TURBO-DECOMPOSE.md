# C12c：LTE Turbo 译码只读细分（bwd 阶段 llr/array 未重叠是主瓶颈）

> 日期：2027-01-01（候选 1 先测）。方法：`WL_TURBO_PROF=1` 构建（`wl_turbo_cgra.o` /
> LTE bench 透传宏），`g_tprof[0..15]` → `RESULT_BASE[16..31]`；跑 LTE PDSCH 门禁
> （1 TB，整链 3,570,168 拍）；探针为 `#ifdef` 保护，默认构建零影响。
> dump `docs/reports/data/C12c-lte-turbo-dump.txt`、日志 `logs/C12c-lte-turbo-prof.log`。

## 1. 构成（门禁实测）

| 段 | 拍数 | 占 Turbo | 说明 |
|---|---:|---:|---|
| **bwd 阶段总墙钟**（[14]） | **1,072,898** | **~68%** | 13 块 × {download_async + dma_wait_fast + upload_meas + run_row_async(489) + llr_range + array_wait} |
| ├ llr_range（CPU 算 LLR，[5]） | **788,515** | ~50% | 8 状态枚举（tmax32 链）纯 CPU，每块 ~60k |
| ├ array_wait（[2]） | **759,188** | ~48% | **与 llr_range 串联、几乎零重叠**（设计意图为并行） |
| ├ run_row 发射 + upload（[1]） | 145,694 | ~9% | FWD/BWD 共槽 |
| **fwd 阶段总墙钟**（[6]） | **333,917** | ~21% | 同步 run_row（FWD_CYCLES=493/块）+ DMA |
| ├ dma_wait（[3]，fwd+bwd 共槽） | 318,406 | ~20% | download/upload DMA 等待 |
| init/交织/LLR 更新/hard（[8..13] 主循环段） | ~170,000 | ~11% | CPU 量化/perm/累加 |

Turbo 总 ≈ 1,577k（与 C7 窗口口径一致）；kernel 本体每半迭代仅 13×~490 ≈ 6.4k 拍
（**阵列忙 1.8%**）——90% 时间在 CPU/DMA/等待，与窗口观测（AGU 0%、阵列 10.96%）一致。

## 2. 关键发现：bwd 的 llr_range 与阵列未重叠

`run_row_async` → `llr_range`（CPU ~60k/块）→ `array_wait`——设计意图是 llr 期间
阵列并行跑 bwd kernel（489 拍/块），但实测 array_wait ≈ llr_range（759k vs 788k，
**串行**）。llr_range 是重访存 CPU 循环（读 s_alpha_c/s_brev 数组 + tmax32 枚举），
其 AXI 流量与阵列/DMA 竞争，且 llr 时长（60k）≫ kernel（489）——即使完全重叠，
节省上限也受 llr 本身限制。

## 3. 可挖项排序（下一步候选）

1. **bwd 的 llr 下沉/重叠修复**（最大项）：llr_range 是确定性 8 状态枚举算术，可做
   tiled LLR kernel（与 fwd/bwd 同管线）或修 bwd 流水使 llr 与阵列真并行 →
   潜在 **−500~700k（LTE 整链 −14~20%）**；需新内核/驱动改造，工作量中-大。
2. DMA 等待压缩（[3] 318k）：download_async 与 fill_meas 重叠已做（P4.18），
   残余 318k 需细分 DMA 时序（burst 大小/队列深度），估 −100~150k。
3. fwd 阶段同步 run_row（333.9k 中 kernel 仅 6.4k）：fwd 也改 async+llr 重叠 →
   与 1 同一套改造，合并做。

## 4. 结论

- "Turbo 是阵列密集不可挖"的假设**被推翻**：阵列忙仅 1.8%，瓶颈是 **bwd 的 CPU
  llr 计算与阵列/DMA 未重叠（llr 788k + 等待 759k 串联）**。
- 推荐下一轮：**Turbo bwd 的 llr 下沉/流水化**（候选 A，需评估 LLR kernel 可行性：
  llr 读的 alpha/beta 行在 SPAD/RAM 的分布与 CGRA 访存形态）或先做 **DMA 等待细分**
  （候选 B，只读，快）。
