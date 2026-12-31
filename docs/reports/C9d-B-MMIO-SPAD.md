# C9d：B 路线可行性预探（MMIO→SPAD 写通路与零 RTL 边界）

> 用户批准 B（RTL/一致性，针对 65.6k WT store 阻塞与每次 `rt_dcache_flush`）。动手改 RTL 前
> 先自查：能否**零 RTL** 复用已有「CPU 写 `R_CGRA` MMIO 无 DDR-M 延迟 + CGRA SPAD/DMA」绕开 WT store？
> **结论：MMIO 写通路确实快（−39.9%），但零 RTL 路线被 SPAD 常驻区与 AGU lane 表冲突关闭；
> 需按批准范围新增最小 SoC 侧硬件（scratch SRAM + 内部 DMA）。** 探针已还原，无功能/RTL 改动。

## 1. V3 探针（CPU→SPAD MMIO 写速度）

- 变体：TX 输出段按原算式逐位得到 double，拆 2×uint32，直接写 `0x0130`（SPAD SEL）/
  `0x0138`（SPAD DATA）到各 tile 空闲区 `local 80..119`（16×40 = 640 words = 1,280 u32/调用），
  共 2,560 次 MMIO 写/调用；**不执行写回 RAM**（仅测写通路速度）。
- 实测（7 次调用累计，DDR-M，prof 构建）：

| 变体 | out_cyc | vs V0 | out_inst | TX FFT64 窗口 |
|---|---:|---:|---:|---:|
| V0 原版（WT double store 写 RAM） | 84,575 | — | 8,883 | 171,339 |
| **V3 MMIO→SPAD（2,560 次 MMIO 写）** | **50,803** | **−33,772（−39.9%）** | 24,325（×2.74） | 131,364 |

- 折算 ≈ **2.83 拍/MMIO 写**（含 FPU 计算与拆字），证实 `decode_region == R_CGRA` 的写
  无 `mem_lat_calc` DDR-M 延迟（仅 `R_RAM` 加 wr6/single30/tail）。

## 2. 为什么零 RTL 不可行

1. **SPAD 无连续 640 字空闲区**：FFT 串链常驻每 tile `local 0..79`
   （0..15 数据、16..21 fft8 常量、22..38 W64、39..54 spill、64..79 stage1 副本），
   仅 `local 80..127`（48 字/tile）空闲。线性 DMA（`TREG_DMA_CTRL`，flat word 连续）
   无法从 SPAD 写回 640 字而不覆盖常驻区。
2. **AGU scatter 会破坏 lane 表**：改用 AGU scatter（lane 表可任意 dst_off 分散写回）
   必须改写 FFT 串链依赖的 32 项 lane 表（0..15 copy、16..23 shuffle、24..31 gather/scatter）；
   下一对符号 `ph_fx_chain_run` 检测到 `s_fch_cfg_valid=0` 就调用 `ph_fx_chain_reload()`
   （C9b 首次 init/reload 19,717 拍；若每次重载，7 次累计将吃掉全部收益）。

## 3. 待用户确认的最小 RTL 方案（B 路线具体化）

**方案 1（推荐）：SoC 侧 4 KiB scratch SRAM + 内部突发 DMA**（`gpcp_soc.sv`）
- 例化 `fakeram45_512x64`（512×64-bit = 4 KiB，项目 PDK 已有该宏），映射未用窗口 `0x5100_0000`；
  CPU 写 scratch 走 `R_SCR` 区，无 DDR-M 延迟（1 拍/64-bit store，1,792 次 ≈ 1.8k 拍/调用）。
- CPU 编程 4 个 MMIO 寄存器（src/dst/len/start），SoC 内部状态机按 burst 把 scratch
  顺序写到 RAM 的 `s_fx_td_pair`（640 words，复用 `mem_lat_calc` 首拍延迟 + 1 beat/字），
  **不碰 AXI 仲裁、不改 CVA6 内核、不改 CGRA AGU lane 表**。
- HAL 增 `cgracc_target_scr_dma_write()`；驱动 TX 输出段：算 double → 写 scratch →
  一次 DMA 写回 → 一次 `rt_dcache_flush()`（CPU 读 td 前必需）。
- 预估输出段 84,575 → **~24k 拍**（1.8k 写 scratch + ~1k DMA + ~1k flush + 计算），
  **整链 −~60k（−4.4%）**；数值逐位一致（bit-exact 保持）。
- 综合顶层 `cgra_top_tiled` 不含 `gpcp_soc`，故 PPA 门限不受影响（仍跑综合+OpenSTA 确认）。

**备选 RTL 方案**（对比）：
- 方案 2：AXI 互联/CVA6 D$ snoop 自动失效，免每次 `rt_dcache_flush`，M5 实测整窗口 −20,981
  （整链 −1.5%）；需改第三方 CVA6 内核，风险高。
- 方案 3：SoC CPU 写路径加同 cache line 写合并缓冲，预估 −50k（整链 −3.7%）；
  需改 CVA6/SoC AXI 写通道，风险中。

## 4. 证据与状态

- V3 dump：`docs/reports/data/C9d-mmio-spad-dump.txt`；探针已 `git checkout` 还原；
  无功能/RTL 改动，门禁数字不变（TX FFT64 窗口仍按 C7 实测 165,469 登记于面板）。
- 下一步：用户确认方案 1（或 2/3）后实施 RTL + HAL/驱动 + 综合 STA + 全链门禁 A/B。
