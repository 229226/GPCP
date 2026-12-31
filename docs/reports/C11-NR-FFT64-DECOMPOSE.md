# C11：NR TX/RX FFT64 窗口 C10 后剩余构成（只读探针）

> 承接 C10（scratch+DMA 落地，NR −3.28%）。本轮只读探针重测两窗口剩余构成，确定下一个
> NR 大项。探针已 `git checkout` 还原，无功能/RTL 改动；**按提交节奏规则本轮不单独提交**，
> 报告与证据随下轮收尾一并入库。

## 1. TX FFT64（7 次调用，C10 后 core2 总 107,844 拍；窗口 119,921）

| 构成 | 拍数 | 占 core2 | 每次调用 | 说明 |
|---|---:|---:|---:|---|
| chain_run 总计 | **45,434** | 42.1% | 6,490 | 设备侧：gather 3,196 + 串链等待 9,636 + scatter+sync 8,362 + 首次 init/reload 18,850（一次性）+ 其它 5,390 |
| **scratch 写**（256 次 64-bit MMIO store/调用 ×7 = 1,792 次） | **33,948** | 31.5% | 4,849 | **18.9 拍/store**（64-bit 经 AXI 拆 2 beat；C9d V3 的 32-bit MMIO 交替写为 13.2 拍/笔） |
| 量化/转置（double→int32 写 blk） | 18,800 | 17.4% | 2,686 | RAM WT int32 store（~8 拍/笔）+ double 乘 |
| maxabs+sc | 5,875 | 5.4% | 839 | — |
| scratch DMA 写回（320 word） | 1,172 | 1.1% | 167 | 首拍 DDR-M 延迟 + 1 beat/字 |
| dcache flush | 783 | 0.7% | 112 | 32 KiB 全失效 |
| 窗口 perf 读数 | ~12,077 | — | — | 窗口 119,921 − core2（`WIN_TXF_PRE/ADD` 14 次 MMIO 读 ×7） |

## 2. RX FFT64（14 次调用，已有 `g_wl_prof_rxf` 细分；RX 整调用 105,053）

| 构成 | 拍数 | 占 RX | 说明 |
|---|---:|---:|---|
| 量化（纯，double→int32 写 blk） | **38,528** | 36.7% | 200 stores/调用 ×14 = 2,800 次 WT int32 store（~8 拍/笔）+ 512 double 乘/调用 |
| chain_run | 29,309 | 27.9% | 与 TX 同链（28 次调用合计 p2=6593/19212/14582） |
| 输出 Q12（int32 写 `s_fft_qre/qim`） | 28,668 | 27.3% | 256 int32 stores/调用 ×14 = 3,584 次（~8 拍/笔） |
| maxabs | 8,548 | 8.1% | — |

## 3. 结论与下一步

1. **两窗口的 CPU 胶水已接近该架构下限**：RAM WT store（int32 ~8 拍、double ~36 拍）、
   MMIO 写（32-bit ~13 拍、64-bit ~19 拍）都是每笔独立 AXI 事务且 CPU in-order 等待；
   C9c 已证无写合并。**RX 量化/输出迁 scratch 无收益**（MMIO 13 拍 > int32 WT 8 拍）。
2. TX scratch 写 18.9 拍/store 是 C10 路线的固有成本（已比原版 WT 36.6 快一半）；
   再降需减少 store 次数（如 scratch 侧 128-bit 写，需 RTL）或量化下推 CGRA（阵列定点无法
   直接吃 double，需新 double→Q12 转换核，收益 ≤33.9k，工作量中）。
3. chain_run 首次 init/reload 18.9k 为整链一次性；稳态 gather+串链+scatter ~21.2k/7 对 ≈
   3k/对，可用 0x0530 预挂串联压缩 ~5-8k（纯编译器，收益有限）。
4. **最大可挖项回到 LDPC 译码 AGU（51,103 / 54.2%）**：NR LDPC 与 WiFi 同用
   `wl_ldpc_tiled_rg` 驱动与 N648 生成表，12 个 11-tile 小行组 post element 单拍在两链同构
   存在 → **H-07（G_BURST 分段按 TILES）一次 RTL 小改同时吃下 NR 与 WiFi 两个窗口的大项**
   （NR LDPC 预估 −25~30k、WiFi LDPC −35~40k）。

**推荐下一步：H-07**（RTL 小改 + 重综合 STA + NR/WiFi 双链门禁 A/B）。

## 4. 证据

- 探针 dump：`docs/reports/data/C11-nr-decompose-dump.txt`（RESULT_BASE[608..621] 14 槽 +
  `RESULT_BASE[620]` 内部 DMA 忙拍 2,289）；日志 `docs/reports/logs/C11-nr-decompose.log`。
- 探针代码已还原；无功能/RTL 改动；门禁数字不变。
