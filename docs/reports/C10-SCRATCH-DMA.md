# C10：B 路线 SoC scratch SRAM + 内部 DMA（NR 整链 −3.28%，bit-exact）

> 日期：2026-12-31；用户批准 B 路线方案 1（4 KiB scratch + 内部突发 DMA）。
> 承接 C9–C9d：NR TX FFT64 输出写回的 65.6k 拍来自 CVA6 WT 逐 8B store 等 DDR-M；
> 纯 CPU store 合并（C9c）与零 RTL 的 SPAD 复用（C9d）均已实测排除，故新增最小 SoC 侧硬件。
> **同树 A/B（NR smoke，DDR-M）：1,338,711 → 1,294,787（−43,924，−3.28%），296/296 bit-exact PASS。**

## 1. RTL（gpcp_soc.sv，+86 行）

- 新增 **4 KiB CPU 快速写 scratch**：`logic [63:0] scratch [0:511]`（512×64-bit），
  映射未用窗口 `0x5100_0000`（`R_SCR`）。CPU 写该区不经过 `mem_lat_calc`（仅 `R_RAM` 加 DDR-M
  延迟），单次 64-bit store 1 拍；综合 `gpcp_soc` 时可替换为 `fakeram45_512x64`（512×64 正好匹配）。
- 新增 4 个 DMA 编程寄存器（`0x5100_1000/1008/1010/1018` = src/dst/len/ctrl；
  ctrl 写 bit0 start，读 bit0 busy / bit1 done）。
- 新增 **SoC 内部突发 DMA 状态机**（集成在主 `always_ff` 内，避免 `ram[]` 多进程驱动）：
  按 64-bit 字把 `scratch[src+cnt]` 顺序写回 `ram[dst+cnt]`，首拍复用 `mem_lat_calc`
  DDR-M 写延迟模型，之后 1 beat/拍；**不碰 AXI 仲裁、不改 CVA6 内核、不改 CGRA AGU lane 表**。

## 2. 编译器/HAL 与驱动（§1 编译器优先）

| 层 | 改动 | 说明 |
|---|---|---|
| `cgracc/cgracc/hostgen.py` | HAL 模板增 `cgracc_target_scr_dma_write()` 声明 → 重 emit 生成 `cgracc/build/wb_cgra_tiled/cgracc_target.h` | 硬件能力由 HAL 暴露，驱动不直接写裸 MMIO 地址 |
| `GPCP_RTL/compiler/targets/gpcp_4x4_tiled/runtime/cgracc_target.c` | 实现 `cgracc_target_scr_dma_write(base, scr_word, ram_bytes, words)` | 写 4 寄存器 + fence + 轮询 done；参数校验（8B 对齐、≤512 words） |
| `wlbench_cgra/core/wl_phy.c` | `ph_fft64_fx_core2` TX 输出段：算 double → 拆位写 `scratch`（按 `s_fx_td_pair` 布局逐位对应）→ 1 次 `cgracc_target_scr_dma_write(..., 320)` → 1 次 `cgracc_target_dcache_sync` | `WL_TX_SCR_DMA=0` 回退原版 WT store；数值逐位不变 |
| `GPCP_RTL/sw/soc/Makefile` | `WCC_CFLAGS` 透传 `WL_TX_SCR_DMA`（默认 1，=0 回退） | 纳入 `WCC_FLAGS_SIG`，切换即重编 |

**手写兜底**：无新增手写 lane 表/特例；scratch 窗口地址常量仅在 HAL 内定义一次。

## 3. 同树 A/B（NR smoke，DDR-M，同一 emit 与仿真器）

| 配置 | 整链拍数 | 非 perf_work 296 字 | stub_err | 判据 |
|---|---:|---|---:|---|
| base（`WL_TX_SCR_DMA=0`） | 1,338,711 | 296/296 | 0 | PASS |
| **scr（`WL_TX_SCR_DMA=1`）** | **1,294,787** | **296/296** | 0 | **PASS** |

- **−43,924 拍（−3.28%）**；`bus_busy` 67,300→67,663（5.03%→5.23%，分母变小）。
- NR prof 构建（`WL_PROFILE=1`）子项：`fx[4]`（输出缩放）115,707→**68,332（−40.9%）**；
  TX FFT64 窗口 171,339→**118,005（−31.1%）**，窗口 AGU 8.55%、阵列 2.97%、总线事务 4.41%。
- 收益拆解：原版 256 double store/调用 × 7 = 1,792 次 WT 写穿等 DDR-M（~36 拍/store）；
  新路径每次调用 320 次 64-bit scratch 写（1 拍/次）+ 1 次 320-word DMA（~356 拍）
  + 1 次 `rt_dcache_flush`（~1k 拍）。

## 4. PPA（重综合 + OpenSTA）

| 项 | 本轮 | 前值（C8） | 门限 |
|---|---:|---:|---|
| cells | **240,927** | 240,927 | — |
| 面积 | **362,175.492 µm²** | 362,175.492 µm² | ≤+5%（0%）✅ |
| fmax（OpenSTA） | **545.48 MHz**（WNS +0.1667 ns） | 545.48 MHz | ≥500 MHz ✅ |

综合顶层 `cgra_top_tiled` 不含 `gpcp_soc`，故 scratch/DMA 不改变 CGRA PPA；仍完成全量综合+STA 验证。

## 5. 验证与复用

- 门禁全 PASS：NR smoke 296/296（`C10-nr-{base,scr}.log`）、LDPC 分层 42/42、WiFi 11be 510,476（PASS）、
  LTE PDSCH 3,555,110（`crc_ok=1 tb_ok=1 stub_err=0`）、NR prof（PASS）。
- emit PASS（65 调用 / 64 核，内核清单不变）；全量 pytest **420 passed, 11 xfailed**；
  `check_layout --refs --strict` 0/0/0；`check_contracts` P0.3 PASS。
- 复用性：scratch SRAM + 内部 DMA 是通用 SoC 能力，可供其它「CPU 批量写回 RAM」热点调用
  （如 RX FFT 输出、LDPC msg 初始化）；当前仅在 TX FFT64 输出段启用，其余路径后续按需迁移。

## 6. 过程修复

1. RTL `SCR_DMA_DST` 写寄存器误把已转字地址的 HAL 值再右移 3 位（首次功能 FAIL，BER 大幅偏移）
   → 改为 `core_req.w.data[22:0]` 后 296/296 PASS。
2. 驱动误用 `rt_dcache_flush()`（static inline 未在该编译单元可见，链接报 undefined）
   → 改用已声明的 `cgracc_target_dcache_sync(CGRA_TARGET_BASE)`。

## 7. 状态与后续

- C10 完成：NR 整链 −3.28%（同树 A/B），B 路线方案 1 落地；选链仍按实际运行 CGRA 利用率
  **NR 5.23% < WiFi 6.89% < LTE 10.31%** → 下一轮仍选 **NR**。
- 剩余空间：每次 TX 输出仍付 1 次 `rt_dcache_flush`（~7k 总）与 320-word DMA（~2.5k 总）；
  若要进一步省，可让下游 `ph_conv_channel` 直接消费 scratch（免 DMA + flush，需改数据通路与一致性）。
- 待批：H-07（CTRL[13] burst 分段按 TILES，WiFi LDPC −35~40k）；Viterbi npm tburst（32 lane 表容量）。

## 8. 证据

- A/B 日志：`docs/reports/logs/C10-nr-{base,scr}.log`、`C10-ab-summary.log`；
  dump：`docs/reports/data/C10-nr-{base,scr,prof}-dump.txt`；
  门禁：`docs/reports/logs/C10-{gates,wifi-11be,lte,emit,simbuild,pytest}.log`；
  PPA：`docs/reports/data/C10-synth_stat.txt`、`C10-sta_opensta.log`。
