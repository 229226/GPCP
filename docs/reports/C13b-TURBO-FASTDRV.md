# C13b：Turbo bwd/fwd 驱动压缩（FASTDRV）——[3] 段 DMA 下界确认，−13.0k

> 日期：2027-01-01（C12d 立项的候选 2 实施；C13a 后续）。
> 改动：runtime HAL 新增 `download_launch`/`dma_wait2`；驱动 fwd/bwd 热循环
> 重排（`WL_TURBO_FASTDRV=1` 默认，`=0` 回退）。无 RTL / 无生成物变化。

## 0. 结论摘要

1. **门禁 PASS**：LTE 3,289,973 → **3,276,939（−13,034，−0.40%）**，
   `crc_ok=1 tb_ok=1 stub_err=0`、`rx_info` BER=0；NR 296/296、WiFi 11be PASS。
2. **C12d 的 −150~300k 估算被实测证伪**：其前提是「MMIO 读 ~250 拍慢通道」，
   实测 CGRA 窗口读仅 **~30-70 拍**——[3] 的 302.8k「CPU 驱动开销」中绝大部分
   是**必要串行时间**（发射写/fence/fill/轮询与 DMA 交叠），不是纯开销。
3. **决定性证据**：FASTDRV=1 与 =0 两版**逐拍一致**（3,276,939）——CPU 序列
   时长由 DMA 时长下界决定，fill（366 拍）已覆盖 DMA（~350 拍/块），发射段
   里可省的只有 idle 读+确认圈（~70 拍/块）。**[3] 段已到 DMA 下界**。
4. 拍数差来源（计数器口径）：STATE_CPU −25.1k（省掉的 STAT 读），
   DMA_WAIT +12.6k（bwd 段 CPU 等 DMA 时间在互斥账本中从 STATE_CPU 重归类），
   净 −13.0k。DMA_BUSY +12.4k 为同一次重归类（busy 与 wait 分账更准）。

## 1. 改动清单

| 层 | 改动 |
|---|---|
| runtime `cgracc_target.c` | 新增 `cgracc_target_download_launch`（校验+3 写+fence，**0 次 STAT 读**；原 `download_async` 有 idle 读+确认圈 ~3-5 读）与 `cgracc_target_dma_wait2`（2-phase：先判 done&&!busy 快路径返回，再等 BUSY→done）；`hostgen.py` 模板补声明 |
| 驱动 `wl_turbo_cgra.c` | fwd 段：同步 `run_row` → `array_wait`(收上一块) + `run_row_async`（发射 1 写），块序 `array_wait → launch → fill(下一块) → wait2 → upload → run_async`；bwd 段：`download_async→launch`、`wait_fast→wait2`（run_async 结构 C13a 已有）；全部 `#if WL_TURBO_FASTDRV` 保护，默认 1 |

**WAR 安全时序**（对齐 RTL 语义）：

- DMA drain（SPAD→RAM）走独立读口 raddr3、不占写口 → fill（写 RAM）与 DMA
  并行安全；upload（MMIO 写 SPAD）与 DMA drain 共享同 tile 写口（RTL mux：
  `dma_sel_tile` 优先，MMIO 写会被丢弃）→ **upload 必须在 wait2 之后**。
- fwd 阵列 493 拍由下一块 `array_wait→launch→fill→wait2`（~800 拍 CPU 段）
  完全覆盖 → 阵列窗口零裸等；`upload` 在 `array_wait` 后 → 无 meas WAR。

## 2. 过程记录（两次返工）

1. **v1 +55.7k 回归**：`dma_wait2` phase1 残留循环在「fill 已覆盖 DMA」的
   快路径上空转 16 读（done&&!busy 未即时返回）→ 修为先判快路径（v2）。
2. **软件探针再次复现 C12d 坑**：per-块 TP 宏（纯软件计时，无 MMIO 读）使
   rx 全 0、stub_err=−1536（每 SISO 96 次搬运失败模式）——与 C12d 记录一致，
   **该链禁用 per-块软件探针**；本轮分解改用 v0/v1 差分 + 计数器账本。
3. upload 前移（藏进 DMA 窗口）经 RTL 分析排除（写口冲突）；S=10→12/20
   分块评估排除（span 128 限制 → S=12 span 120 可行但每块变大，净省 <1%）。

## 3. [3] 段最终构成（DMA 下界账本，每块 ~7.2k 拍 × 44 块）

| 分量 | 拍/块 | 可压缩性 |
|---|---:|---|
| DMA 本体（80 字 × ~4.4 拍/字） | ~350 | 引擎时长，不可压（除加大 burst） |
| fill（10×64-bit WT store） | ~366 | 已被 DMA 覆盖（重叠计费） |
| 发射 3 写 + fence | ~40 | 已最小化（launch） |
| idle 读+确认圈（旧） | ~70 | **已省**（launch+wait2 快路径） |
| wait 尾差 + upload 22 写 | ~600 | upload 与 drain 写口冲突，必须串行 |

结论：Turbo 递推驱动的 CPU 侧优化空间已收尽；后续该链的杠杆只剩
**DMA burst 长度**（S=12 重排 <1%）与 **阵列拍数**（微码已接近极限）。

## 4. 证据

- `data/C13b-fastdrv-dump.txt`（FASTDRV=1 门禁 dump，3,276,939）
- `logs/C13b-lte-fastdrv.log`（sim 门禁 OK 行）、`logs/C13b-gate-nr.log`、
  `logs/C13b-gate-wifi.log`（回归）
- 计数器差分（C13a→C13b-v2）：CYCLES −12.4k / STATE_CPU −25.1k /
  DMA_WAIT +12.6k / DMA_BUSY +12.4k / AGU −5.1k（分块减少）
