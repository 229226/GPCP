# GPCP 进度面板（文档维护版）

> 更新：2026-12-31 18:25（C10 B 路线方案 1 落地：SoC 4 KiB scratch + 内部 DMA；NR 同树 A/B 1,338,711→1,294,787，−3.28%，296/296 bit-exact；PPA 240,927 cells / 362,175 µm² / 545.48 MHz 不变；选链仍 NR）  
> 规则：四段结构 + 5 项利用率白名单 + 双口径（含仿真/实际运行）；指标一律表格，未采集写「未采集」，禁估算。文件规范见 `AGENTS.md` §2/§5。  
> **口径变更**：自 P4.68 起所有仿真默认 DDR4-3200 快速模型 **M 档**（rd8/wr6/single30/tail80@5%，CPU+CGRA 双侧；CPU 写 B 延迟已计入，H-05 修复）。下表 Table A/B 主口径 = DDR-M 含仿真；ideal 口径数字仅作历史存档。

## 0. 循环优化状态

- 按规则选链（实际运行 CGRA 利用率，C8 后重算）：**NR 5.23% < WiFi 6.89% < LTE 10.31%** → 下一轮仍选 **NR**（最大点 TX FFT64；C10 已把输出 WT store 改成 scratch+DMA，窗口 171,339→118,005，−31.1%）。
- 本轮（C10，B 路线方案 1：SoC 4 KiB scratch SRAM + 内部突发 DMA，用户批准 RTL）：① `gpcp_soc.sv` 加 `0x5100_0000` 窗口（512×64-bit，CPU 写无 DDR-M 延迟）、4 个 DMA 寄存器（src/dst/len/ctrl）与内部突发写回状态机（不碰 AXI 仲裁/CVA6/CGRA lane 表）；② HAL `hostgen.py` 模板新增 `cgracc_target_scr_dma_write()` 并重 emit，`cgracc_target.c` 实现；③ `wl_phy.c` TX 输出改写 scratch → 1 次 320-word DMA 写回 `s_fx_td_pair` → 1 次 `cgracc_target_dcache_sync`（`WL_TX_SCR_DMA=0` 回退，数值逐位不变）；④ 同树 A/B（NR smoke，296/296 PASS）：**1,338,711→1,294,787（−43,924，−3.28%）**，prof 输出段 `fx[4]` 115,707→68,332（−40.9%）、TX FFT64 窗口 171,339→118,005（−31.1%）；⑤ PPA 240,927 cells / 362,175.492 µm² / 545.48 MHz 不变（综合顶层 `cgra_top_tiled` 不含 `gpcp_soc`）；全门禁 PASS、pytest 420 passed/11 xfailed。详见 `C10-SCRATCH-DMA.md`。
- 前轮（C9d，B 路线可行性预探）：MMIO→SPAD 写 1,280 u32/调用输出段 84,575→50,803（−39.9%），但 SPAD 每 tile 仅 local 80..119 空闲、线性 DMA 会覆盖 FFT 常驻区，AGU scatter 会破坏 32 项 lane 表触发每次 reload → 零 RTL 不可行，转向 scratch SRAM + 内部 DMA（见 `C9d-B-MMIO-SPAD.md`）。
- 前轮（C9c，A 路线「减少/合并 store」实测排除，3 组只读变体）：V0 原版（步长 128B）84,575 拍 / 8,883 指令；V1 仅重排循环使 store 地址连续 16B（次数不变）**87,379（+3.3%）/ 22,855 指令（×2.57）**；V2 连续栈缓冲 + memcpy（store ×2）**180,940（×2.14）/ 14,077 指令**。三组结果区 `[0..309]` 逐字一致 → **CVA6 WT 无跨 store 合并能力**，纯 CPU 侧排连续/缓冲均无效；RISC-V 单次 store 最多 8B，1,792 次 double store 无法减少，A 路线关闭（见 `C9c-NR-STORE-COALESCE.md`）。
- 前轮（C9b，输出缩放慢因定性，6 组只读诊断变体）：M0 原版输出段 84,575 拍 / 8,883 指令（CPI 9.52）→ M1 不写 td 18,965（CPI 2.73）→ M2 只读 blk 13,584；**写 `s_fx_td_pair` = 65,610（77.6%；1,792 次 double store × 36.6 拍/store，DDR-M 写延迟）、读 blk 13,584（16.1%）、算术含 `ph_fx_invp2` 查表 5,381（6.4%）**。M4 预热 blk2 仅省 4,471（预热自身 16,500）、M5 跳过末尾 `rt_dcache_flush` 输出仅省 7,504（窗口 −20,981）→ **冷 D$ 与查表均非主因**，主因是 CVA6 D$ WT 写穿下逐 8B store 串行等 DDR-M（见 `C9b-NR-TXOUT-SLOWDOWN.md`）。
- 前轮（C9，只读先测）：NR TX FFT64 窗口 171,839 拍（prof 构建）中 core2 实测 155,500：**CPU 输出缩放写回 87,236（56.1%）** + 量化转置 13,220（8.5%） + maxabs+sc 6,102（3.9%） + 未归 2,440；设备侧 chain_run 46,502（29.9%：首次 init/reload 19,717 + gather 3,670 + 串链等待 9,775 + scatter+sync 7,975 + 其它 5,365）；窗口另含 perf 读数 16,339（9.5%，prof 开销）。详见 `C9-NR-TXF-GLUE.md`。
- 前轮（C8，H-06 tburst/spair dstbase）：RTL 给 tburst 的 gather 写 word 与 scatter 读 word 加 `dstbase[5:0]` 起始偏移（spair 原已有；dstbase=0 逐字不变）；编译器：`layout.py` 支持非仿射映射自动展开小循环 → 新布局 `wl_tslice_fft4x2_b2`/`wl_tslice_cmul16x8_b2`（a_q/b_q 配对 word 8+2q/9+2q，拍数不变 113/129）；`xfer_gen` 生成 stage1 scatter tburst 表；`viterbi_xfer` 生成 llr spair 表（1 lane × 16 beats，RAM 128..159 连续）；驱动 `WL_FFT256_S1SCT` / `WL_VIT_LLR_SP`（均默认开，=0 回退）。同树 A/B：WiFi 整链 681,734→**514,054（−167,680，−24.60%）**，Viterbi 284,520→230,715（−18.9%），FFT256+前端 269,394→156,088（−42.1%）；PPA 240,927 cells / 362,175.492 µm² / 545.48 MHz（面积 −0.15% / fmax ≥500 ✅）。详见 `C8-H06-DSTBASE.md`。
- 前轮（C7）：`cgracc/ldpc_rg.py` 的 `dispatch_steps` 生成每组 4 个派发控制字 `rg_step[ngroups][4]`（lane 表双 bank）与首迭代零源 `msg_zero[msg_words]`；驱动 `rg_iter_plan`（0x0400/0x0520 打包启动；kernel `run_row_async` 等待期预装下一组 lane 表到另一 bank）＋ `wl_tiled_rg_decision`（硬判决 8→1 64-bit store）；WiFi 同树 A/B（`WL_RG_PLAN=0/1`）779,286→685,285（−94,001，−12.06%），tiled LDPC 226,320→128,418（−43.26%），LDPC AGU 95,039→94,301（−0.78%），rtdesc 9/9 0 diff，无 RTL。详见 `C7-RG-DISPATCH.md`。
- 瓶颈判定：LTE FFT4096 单拍 C4 消除、WiFi LDPC post 单拍 C6 消除、LDPC 派发/清零/硬判决 C7 消除、WiFi FFT256 stage1 scatter 单拍与 Viterbi llr 单拍 C8 消除（WiFi AGU 引擎忙 460,802→287,436，−37.6%）；WiFi 剩余：Viterbi 230,715（AGU 157,405；npm 单拍 4 lanes×16 受 32 项 lane 表容量约束未 burst）、FFT256+前端 156,088、tiled LDPC 127,251（AGU 92,941；小 tiles 组 post burst 需 H-07）、CPU 前端 156,088 中 est+eq 约 70k。
- 前轮（C6）：tiled LDPC post burst 化——同树 A/B WiFi 901,220→790,279（−12.31%），LDPC 345,209→234,302（−32.13%），LDPC AGU −56.40%，TD-10 关闭。详见 `C6-LDPC-POST-BURST.md`。
- 前轮（C5）：Viterbi 非 pair 泛化——WiFi 同树 A/B 1,220,451→901,220（−26.16%），Viterbi AGU 543,464→215,773（−60.31%），CB-06 全部 done。详见 `C5-VITERBI-LANES.md`。
- AGU 占用率成分（P4.71）：LTE 12,750,913 = 单拍 gather 56.79% + 单拍 scatter 43.21%（299,520 笔 1 beat，42.6 拍/笔，95.3% 忙拍无握手）；WiFi 1,430,050 同构（55.65/43.31/1.04%，42.4 拍/笔，94.9%）。G_SHUF/G_BFP=0 → AGU ≈ 事务笔数×单拍 DDR 延迟，降它只能减少事务笔数。
- 新指标（P4.72）：总线事务占用率 = perf_bus_busy/拍数（AXI 在途全程，idx65@0x0204）。C8 WiFi 56.12%（纯数据 4.85%）、LTE 81.87%（2.10%）、NR 4.94%（1.95%）。
- 下一步：A 路线（CPU store 合并）与 C 路线（改 Q12，破坏 bit-exact）已排除；B 方案 1（scratch+DMA）已落地（NR −3.28%）。剩余：下游 `ph_conv_channel` 直接消费 scratch 免 DMA+flush（需改数据通路与一致性）；减 `rt_dcache_flush` 次数（M5 整窗口 −20,981，需硬件一致性方案待批）；H-07（RTL burst 分段按 TILES，WiFi LDPC −35~40k，待批）；Viterbi npm tburst（32 lane 表容量）；纯编译器 0x0530（−5~8k）、S6 校准重标。

## 1. 整链

### 表 A 加速比（DDR-M 口径，全部实测扣减）

| 整链                       | 口径          |                    实测拍数 |                             CPU 基线 |       加速比 | 本轮 Δ                                          |
| ------------------------ | ----------- | ----------------------: | ---------------------------------: | --------: | --------------------------------------------- |
| NR 整链（tiled-smoke 296 字） | 含仿真（DDR-M）  |           **1,345,111** |             **7,667,147**（samebin） | **5.70×** | —                                             |
| NR 整链                    | 实际运行（DDR-M） | **837,997**（剔除 507,114） |    **7,159,540**（CPU 模式剔除 507,607） | **8.54×** | 补齐                                            |
| LTE 整链（PDSCH）            | 含仿真（DDR-M）  |          **3,536,504** | **20,290,447**（同源码 CPU-only，DDR-M） | **5.74×** | 3,536,504（同树 A/B 15,813,135→3,536,504，−77.63%，4.47×） |
| LTE 整链                   | 实际运行（DDR-M） |    **3,536,500**（剔除 4） |                     **20,290,447** | **5.74×** | 3,536,500（C4）                                     |
| WiFi 整链（11be）            | 含仿真（DDR-M）  |           **514,054** |  **2,615,388**（同源码 CPU-only，DDR-M） | **5.09×** | **−167,680（−24.60%；同树 A/B 681,734→514,054）** |
| WiFi 整链                  | 实际运行（DDR-M） |     **514,054**（剔除 0） |                      **2,615,388** | **5.09×** | **−167,680（−24.60%）** |

> 门禁 bit-exact PASS：NR 296/296（1,344,287，P4.75）；WiFi PASS（C8 514,054 / 同树基线 681,734，`data_diffs=0 cw_diffs=0`、`sig_cpu_diff=0/42`、`h_nz=234/234`、magic=0x600d、stub_err=0）；LTE PASS（C4 3,536,504 / 基线 15,813,135，`crc_ok=1 tb_ok=1 stub_err=0`）。rtdesc 门禁 C7 复跑 PASS（3 码长×3 iter 9/9 `post_diffs=0`）。  
> **本轮 C8 WiFi 同树 A/B（`WL_FFT256_S1SCT=0/1` × `WL_VIT_LLR_SP=0/1`，同一 emit）**：base（双关）681,734 → Viterbi-only 627,048 → **全开 514,054（−167,680，−24.60%）**；Viterbi 284,520→230,715（−18.9%，llr-only 229,250）；FFT256+前端 269,394→156,088（−42.1%）；tiled LDPC 127,820→127,251；AGU 引擎忙 460,802→287,436（−37.6%）；`agu_ar` 3,995→2,693；DMA bursts 12,109→8,503。日志 `docs/reports/logs/C8-wifi-{base,vit,h06}.log`，报告 `C8-H06-DSTBASE.md`。  
> 前轮 C7 同树 A/B（`WL_RG_PLAN=0/1`）：整链 779,286→685,285（−94,001，−12.06%）；tiled LDPC 226,320→128,418（−43.26%）；日志 `docs/reports/logs/C7-wifi-{base,plan}.log`。  
> 前轮 C6 同树 A/B（`WL_RG_POST_BURST=0/1`）：整链 901,220→790,279（−12.31%）；tiled LDPC 345,209→234,302（−32.13%）；LDPC AGU 211,161→92,061（−56.40%）；日志 `docs/reports/logs/C6-wifi-{base,burst}.log`。  
> 前轮 C4 同树 A/B（`WL_FFT4096_XFER=0/1`）：FFT4096 探针 3,296,999→227,903（14.47×，max_abs=2）；LTE 整链 15,813,135→3,536,504（−77.63%，4.47×）；AGU 80.7%→9.0%；日志 `docs/reports/logs/C4-{lte,probe}-*.log`。  
> 回归附注：P4.74 NR/LTE 较 P4.72 记录 +0.14%/+0.21%（emit 重跑/修复后微码布局抖动；功能 PASS，双口径明细未重采，沿用 P4.72 采集值）；C4 后 LTE 实际运行净拍按剔除 4 拍登记（剔除段明细未重采）；C7 相对 C6 的 790,279 差含树间布局漂移（同树基线 779,286），本轮 Δ 以同树 A/B 为准。

### 表 B 整链硬件利用率（整链归一化，DDR-M 双口径；5 项白名单）

| 整链      | 口径          |  CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 |    总线事务占用率 |
| ------- | ----------- | --------: | ----------: | ------: | ------: | ---------: |
| NR 整链   | 含仿真（DDR-M）  |     3.26% |      99.72% |   5.45% |   1.95% |      4.90% |
| NR 整链   | 实际运行（DDR-M） | **5.23%** |      99.72% |   8.73% |   3.12% |  **7.85%** |
| LTE 整链  | 含仿真（DDR-M）  |     10.31% |      99.30% |   9.02% |   5.11% | **12.34%** |
| LTE 整链  | 实际运行（DDR-M） | **10.31%** |      99.30% |   9.02% |   5.11% | **12.34%** |
| WiFi 整链 | 含仿真（DDR-M）  | **6.89%** |      99.30% |  55.92% |   4.85% | **56.12%** |
| WiFi 整链 | 实际运行（DDR-M） | **6.89%** |      99.30% |  55.92% |   4.85% | **56.12%** |

> 分子（P4.72 门禁重测，新指标已入 dump；分母=整链拍数，实际运行行用净拍数）：  
> NR 43,805 / 698,896 / 73,129 / 26,177 / **65,752**（含仿真分母 1,342,608；实际运行分母沿用 P4.69 实测净拍 837,997，剔除段实测无 AXI 事务→分子不变）；  
> LTE **364,544 / 5,832,704−40,448 / 318,932 / 181,032 / 436,404**（C4 门禁 dump；分母 3,536,504；实际运行 3,536,500，剔除段明细未重采、分子沿用）；  
> WiFi **35,394 / 566,304·3,936 / 287,436 / 24,934 / 288,507**（C8 门禁 dump；分母 514,054；U_slot = (566,304−3,936)/566,304 = 99.30%；带宽 24,934×8 B / 514,054 = 0.39 B/拍 = 4.85% 峰值）。  
> 表 A 的 NR/LTE 拍数为 P4.69 记录（P4.72/P4.74 门禁复跑值 1,342,608→1,344,458 / 15,717,809→15,750,863，差 ≤0.21%，来自 bench 布局/emit 微码抖动；功能 PASS）；WiFi 为 C8 同树 A/B（base 681,734→514,054）。  
> 旧 ideal 口径（P4.65）已归档 `CHAIN-LEVEL-BASELINE.md`，不与 DDR-M 混用。

## 2. 最大可优化点（算子/函数级，DDR-M 口径）

### 各链周期占用前三 — 含仿真口径

| 链    | #1                                                                   | #2                                                                                               | #3                                         |
| ---- | -------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------ | ------------------------------------------ |
| NR   | `[2] TX IFFT+CP+信道卷积` 323,617 / 24.1%（含 ph_conv_channel 127,481 ✗仿真） | `[6] 解扰+RM+LDPC+CRC` 207,537 / 15.4%（拆：LDPC 译码 91,170 / RM 合并 89,169 / 解扰 15,302 / CRC24B 5,918） | `[3] RX 噪声+写 grid` 189,133 / 14.1%（✗仿真）    |
| LTE  | `Turbo 译码`（lte_decode）1,577,189 / 44.6% ✓ | `ofdm_modulate`（FFT4096×2）959,719 / 27.1% ✓ | `ofdm_demodulate`（FFT4096×2）501,598 / 14.2% ✓（第 4 `map_to_grid` 370,501 / 10.5%） |
| WiFi | `Viterbi` 230,715 / 44.9% ✓                                          | `FFT256+前端` 156,088 / 30.4% ✓（C8 后；FFT256 单独未重采） | `tiled LDPC` 127,251 / 24.8% ✓（C8 后，AGU 92,941） |

### 各链周期占用前三 — 实际运行口径（算子级，剔除后重排）

| 链               | #1                                | #2                                  | #3                                                           |
| --------------- | --------------------------------- | ----------------------------------- | ------------------------------------------------------------ |
| NR（837,997）     | **TX FFT64** 166,936 / 19.9% ✓    | **RX FFT64** 118,964 / 14.2% ✓      | **LDPC 译码** 91,170 / 10.9% ✓（第 4 RM 合并 89,169 / 10.6%）       |
| LTE（3,536,500）  | **Turbo 译码** 1,577,189 / 44.6% ✓ | **ofdm_modulate** 959,719 / 27.1% ✓ | **ofdm_demodulate** 501,598 / 14.2% ✓（第 4 map_to_grid 370,501 / 10.5%） |
| WiFi（514,054）   | **Viterbi** 230,715 / 44.9% ✓     | **FFT256+前端** 156,088 / 30.4% ✓ | **tiled LDPC** 127,251 / 24.8% ✓（AGU 92,941） |

### 窗口硬件利用率（DDR-M 实测，最大可优化点）

| 最大可优化点                             |      窗口拍数 | CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 |    总线事务占用率 |
| ---------------------------------- | --------: | -------: | ----------: | ------: | ------: | ---------: |
| NR 实际-TX FFT64（C10 后重采）        |   118,005 |    2.97% |     100.00% |   8.55% |   1.75% | **4.41%** |
| NR 实际-RX FFT64（C10 后重采）        |   120,442 |    2.77% |     100.00% |   6.80% |   0.93% | **2.15%** |
| NR 实际-LDPC 译码（C10 后重采）       |    94,475 |   30.33% |      99.57% |  54.74% |  21.31% | **56.75%** |
| LTE 实际-ofdm_modulate（FFT4096×2）    |   958,863 |    9.98% |      98.86% |  16.41% |   7.91% | **16.56%** |
| LTE 实际-ofdm_demodulate（FFT4096×2）  |   500,387 |   19.12% |      98.86% |  32.28% |  15.15% | **32.57%** |
| LTE 实际-Turbo 译码（decode 窗口）     | 1,580,272 |   10.96% |      99.80% |   0.00% |   1.86% | **7.21%** |
| WiFi 实际-FFT256（C8 后）             |   未采集 |   未采集 |      未采集 |  未采集 |  未采集 |   未采集 |
| WiFi 实际-Viterbi（C8 后）            |   未采集 |   未采集 |      未采集 |  未采集 |  未采集 |   未采集 |
| WiFi 实际-tiled LDPC（C8 后）         |   未采集 |   未采集 |      未采集 |  未采集 |  未采集 |   未采集 |
| WiFi 实际-est+eq+demap（CPU，C8 后）   |   未采集 |   未采集 |      未采集 |  未采集 |  未采集 |   未采集 |

判定：C8 已消除 WiFi 最大两项单拍（FFT256 stage1 scatter、Viterbi llr）；WiFi 窗口计数为 C7 实测（`C7-wifi-win*-dump.txt`），C8 后未重采（表内标未采集）。C8 后 AGU 阶段剖分（`C8-wifi-h06.log`）：fft256 37,090 拍、viterbi 157,405 拍（AGU 占该阶段 68.2%）、ldpc 92,941 拍（73.0%）。剩余 WiFi 最大点 Viterbi npm 单拍（4 lanes×16，32 项 lane 表容量受限）；NR/LTE 窗口保持不变（C7 实测）。下一轮按排序选 **NR**。C9/C9b 先测（同 prof 构建，窗口 171,839）：NR TX FFT64 窗口构成 = **CPU 胶水 70.1%**（输出缩放写回 87,236 / 56.1%、量化转置 13,220 / 8.5%、maxabs+sc 6,102 / 3.9%）+ 设备侧 chain_run 29.9%（首 init/reload 19,717 一次性；稳态 gather 3,670 + 串链等待 9,775 + scatter+sync 7,975 ≈ 3.8k/对）+ perf 读数 16,339（9.5%）；低 AGU/阵列占比主因是 CPU 胶水（其中输出写回 77.6% 为 WT 逐 8B store 等 DDR-M，非查表/冷 D$），不是 AGU 效率（详见 `C9-NR-TXF-GLUE.md`、`C9b-NR-TXOUT-SLOWDOWN.md`、`C9c-NR-STORE-COALESCE.md`）。C10 已按 B 方案 1 消除输出写回 65.6k 中的主体：NR TX FFT64 窗口 171,339→**118,005（−31.1%）**，prof 输出段 `fx[4]` 115,707→68,332（−40.9%），NR 同树整链 −3.28%（296/296 bit-exact）；C10 窗口表已按本轮 prof 实测更新，LTE/WiFi 窗口仍为 C7 实测。

## 3. 编译器/下沉能力

held-out 35/48 = 72.9%；tiled emit 核 **64**（C4/C5 新增 b3、viterbi_acs_b1；C8 新增 fft4x2_b2、cmul16x8_b2）；覆盖矩阵 26✅/31；核归属 🔧/✋/🏗/🧪。

- **本轮（C10，B 路线方案 1：SoC scratch SRAM + 内部 DMA）**：① `gpcp_soc.sv` 增 4 KiB `scratch`（`0x5100_0000`，512×64-bit，CPU 写无 DDR-M 延迟）+ 4 DMA 寄存器 + 内部突发写回状态机（复用 `mem_lat_calc` 首拍延迟，不改 AXI 仲裁/CVA6/CGRA lane 表）；② `hostgen.py` HAL 模板增 `cgracc_target_scr_dma_write()`（重 emit 64 核不变）、`cgracc_target.c` 实现；③ `wl_phy.c` TX 输出写 scratch → 1 次 320-word DMA → 1 次 `cgracc_target_dcache_sync`（`WL_TX_SCR_DMA=0` 回退，bit-exact 保持）；④ 同树 A/B NR 1,338,711→**1,294,787（−3.28%）**，输出段 115,707→68,332（−40.9%）；全门禁 PASS、pytest 420 passed/11 xfailed；⑤ PPA 240,927 cells / 362,175.492 µm² / 545.48 MHz 不变；⑥ 过程修复：DMA dst 寄存器多右移 3 位、驱动误用 `rt_dcache_flush`。详见 `C10-SCRATCH-DMA.md`。
- 前轮（C8，H-06 tburst dstbase）：① RTL `cgra_top_tiled.sv`：tburst gather 写 word = `beat + dstbase[5:0]`、scatter 读 word 起点 = `dstbase+beat`（B_AR 预读 `dstbase+1`）；`dstbase=0` 逐字不变。② `cgracc.layout`：非仿射逐点映射自动展开 `for` 小循环（块作用域）→ 新变体 `wl_tslice_fft4x2_b2` / `wl_tslice_cmul16x8_b2`（a_q 对 @ word 8+2q、b_q 对 @ 8+2q+1，拍数不变 113/129）。③ `cgracc.xfer_gen`：stage1 scatter tburst 表 `wl_fft256_s1sct_tab[16]`（16 lanes×2 beats，dstbase 宏 8/步长 2）；`wl_tiled_fft256.c` `WL_FFT256_S1SCT`（默认开，=0 回退）：b2 核 + 4 平面 tburst scatter + 批末 dstbase 复位。④ `cgracc.viterbi_xfer`：llr 单拍 2×16 → spair 1 lane × 16 beats（RAM 128..159 连续）；`wl_tiled_viterbi.c` `WL_VIT_LLR_SP`（默认开，=0 回退）。⑤ 同树 A/B 681,734→**514,054（−24.60%）**，Viterbi 284,520→230,715（−18.9%），FFT256+前端 269,394→156,088（−42.1%），bit-exact PASS；PPA 240,927 cells / 362,175.492 µm² / 545.48 MHz（+0.1667 ns，面积 −0.15%）。⑥ 未做：Viterbi npm tburst（32 项 lane 表容量不足：pm16+npm16 已占满），WiFi 窗口 prof 未重采。详见 `C8-H06-DSTBASE.md`。
- 前轮（C7，行组派发计划生成化）：① `cgracc.ldpc_rg.dispatch_steps()` 生成每组 4 个派发控制字 `{pre}rg_step[ngroups][4]`（pg/mg/ps/ms，lane 表双 bank 0/16，post burst 位按 C6 规划）＋ 首迭代零源 `{pre}msg_zero[msg_words]` → `wl_wifi{,_1296,_1944}_lanes.h`；desc/rtdesc 加 `.grp_plan`/`.msg_zero`；② `wl_ldpc_tiled_rg.c` 新增 `rg_iter_plan()`（0x0400/0x0520 打包启动、对偶 `0x0410` 设 tstep/mod、kernel `run_row_async` 等待期预装下一组 16 条 lane 表到另一 bank、`array_wait`）、`wl_tiled_rg_iter_ex()`（首迭代 msg 读零源，免入口清零）、`wl_tiled_rg_decision()`（硬判决 8×int32 符号拼 1×64-bit store）；`WL_RG_PLAN=0` 回退旧路径；③ 同树 A/B 779,286→685,285（−12.06%），tiled LDPC 226,320→128,418（−43.26%），LDPC 非 AGU/阵列残余 122,809→25,645（−79.1%），无 RTL；④ 三码长 rtdesc 9/9 0 diff（每迭代 648/1296/1944 均 ~120k）；⑤ 无 RTL，PPA 不变；新增单测 2 条（全量 417 passed, 11 xfailed）。详见 `C7-RG-DISPATCH.md`。
- 编译器改动/自动生成（S0–S6 + C4–C8）：`xfer.plan_pairs` 复用算子 = FFT256 stage3 / FFT4096 L3 / Viterbi pm gather（3 个）；`cgracc.layout` 变体 8 个（+b2×2）；`cgracc/ldpc_rg.py` 生成三码长 LDPC 表 + post 模式 + 派发计划 + 零源；`fft256_s1sct` / `viterbi llr spair` 生成表；C4 `fft4096_xfer`、C5 `viterbi_xfer`。手写剩余：CB-08 done（C8 stage1 scatter）；CB-09 部分（MemPlan 未接真实驱动）、CB-10 部分（双缓冲受 IMEM 约束）、CB-13（编译级在环 DSE）；CB-14 done（C6+C7）。
- 账本：`docs/reports/COMPILER-BACKLOG.md`（CB-01/02/04/05/06/07/08/11/12/14 done；CB-09/10 部分；CB-03 draft；CB-13 open）；`docs/reports/TECH-DEBT.md`（12 条：open 8 / closed 4，C6 关闭 TD-10；TD-05 C4 关闭）。

> 数据搬运分工（C8 更新）：kernel 布局变体由 `layout.py` 生成（8 个）；FFT256/FFT4096/Viterbi-pm 全部 lane 表/参数宏由 `xfer.plan_pairs` 规划生成；WiFi LDPC 三码长 lane 表 + post 搬运模式 + 行组派发计划/零源由 `cgracc/ldpc_rg.py` 生成；`rtdesc`/`socsched` 生成物经校准表回灌（`--calibration`）；`MemPlan`→C 头（`memplan_gen`）尚未接真实驱动（CB-09）。


## 4. 本轮状态

- 本轮：**C10 B 路线方案 1（用户批准 RTL；scratch SRAM + 内部突发 DMA）**。① RTL `gpcp_soc.sv`：4 KiB CPU 快速写 scratch（`0x5100_0000`，512×64-bit，仅 `R_RAM` 加 DDR-M 延迟）+ 4 个 DMA 寄存器 + 内部突发 DMA 写回 `ram[]`（复用 `mem_lat_calc` 首拍延迟，不碰 AXI 仲裁/CVA6/CGRA lane 表）；② 编译器/HAL：`hostgen.py` 模板增 `cgracc_target_scr_dma_write()` 并重 emit（64 核不变），`cgracc_target.c` 实现；③ 驱动 `wl_phy.c` TX 输出段：double 按位写 scratch → 1 次 320-word DMA 写回 `s_fx_td_pair` → 1 次 `cgracc_target_dcache_sync`（`WL_TX_SCR_DMA=0` 回退，数值逐位不变）；④ 同树 A/B（NR smoke，DDR-M）：1,338,711→**1,294,787（−43,924，−3.28%）**，非 perf_work 296/296 逐字一致、`stub_err=0`；prof 输出段 `fx[4]` 115,707→68,332（−40.9%）、TX FFT64 窗口 171,339→118,005（−31.1%）；⑤ PPA 240,927 cells / 362,175.492 µm² / 545.48 MHz（WNS +0.1667）不变（综合顶层 `cgra_top_tiled` 不含 `gpcp_soc`）；⑥ 全门禁 PASS（LDPC 42/42、WiFi 11be 510,476、LTE 3,555,110、NR prof）；pytest 420 passed/11 xfailed、layout 0/0/0、contracts PASS；⑦ 过程修复 2 处（DMA dst 写寄存器多右移 3 位致 BER 偏移；驱动误用 `rt_dcache_flush` 改 `cgracc_target_dcache_sync`）。详见 `C10-SCRATCH-DMA.md`；证据 `docs/reports/logs/C10-*`、`docs/reports/data/C10-*`。
