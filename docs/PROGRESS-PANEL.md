# GPCP 进度面板（文档维护版）

> 更新：2027-01-01 13:55（C13b：Turbo 驱动压缩（FASTDRV）——`download_launch`（0 STAT 读）+ fwd async 化；**LTE 3,276,939（C13a 3,289,973 → −13,034，−0.40%）**；**[3] 段 DMA 下界确认**（FASTDRV=0/1 逐拍一致，C12d −150~300k 估算证伪：MMIO 读实测 ~30-70 拍非 250，302.8k 大部分为必要串行）；三链门禁 PASS）  （C13a：Turbo LLR kernel 下沉（pair-bank 布局修复）**门禁 PASS**——新核 `wl_tslice_turbo_llr` 116 节点 146 拍 + `turbo_llr_xfer` 4 批搬运表生成 + 驱动批处理；**LTE 3,289,973 拍（同树 3,555,110 → −265,137，−7.46%；vs C4 3,536,504 → −246,531）**；crc_ok=1 tb_ok=1 stub_err=0、BER=0；NR/WiFi 门禁无回归；pytest 429 passed）  
> 规则：四段结构 + 6 项利用率白名单（原 5 项；C10 新增**内部 DMA 占用率**）+ 双口径（含仿真/实际运行）；指标一律表格，未采集写「未采集」，禁估算。文件规范见 `AGENTS.md` §2/§5。  
> **口径变更**：自 P4.68 起所有仿真默认 DDR4-3200 快速模型 **M 档**（rd8/wr6/single30/tail80@5%，CPU+CGRA 双侧；CPU 写 B 延迟已计入，H-05 修复）。下表 Table A/B 主口径 = DDR-M 含仿真；ideal 口径数字仅作历史存档。

## 0. 循环优化状态

- 按规则选链：**NR 5.23% < WiFi 8.20% < LTE 11.37%**（实际运行 CGRA 利用率；LTE 读数取自 C13a 后含仿真口径 373,952/3,289,973，实际运行口径窗口未重采）。LTE Turbo 的 LLR 下沉已落地（C13a：−265,137，−7.46%，门禁 PASS）；C13b 已收：[3] 段确认 DMA 下界绑定（FASTDRV 0/1 逐拍一致；可省仅 idle 读+确认圈 ~70 拍/块，已拿）；fwd sync run_row 已 async 化。NR 已探明：LDPC 行组化劣化 3 倍排除（210 组固定开销）、量化下推不可行（CGRA 无 FPU）、FFT64 CPU 胶水近下限——NR 剩余 <15k 级。
- 瓶颈判定（当前）：单拍/事务笔数类大项已逐轮消除（C4 FFT4096、C6/C7 LDPC post 与派发、C8 WiFi scatter/llr、C10 NR 输出写回、**C12 LDPC 小 tiles 组 post burst**）；C11 修正：NR LDPC 是 BG2/Zc=80 叶核路径（不走行组驱动），H-07 对 NR 无收益（实测 NR 不变佐证）。WiFi 剩余：Viterbi 227,135（npm 单拍，32 lane 表容量）、FFT256+前端 155,092（est+eq ~70k 纯 CPU）、tiled LDPC 49,625（post 全 burst，剩 kernel/派发）。
- AGU 占用率成分（P4.71）：LTE 单拍 gather 56.79% + scatter 43.21%；WiFi 同构。G_SHUF/G_BFP=0 → AGU ≈ 事务笔数×单拍 DDR 延迟，降它只能减少事务笔数。总线事务占用率 = perf_bus_busy/拍数（P4.72，idx65）。
- 历史轮次与各轮同树 A/B 明细：`docs/reports/NIGHT-RUN-STATE.md` 轮次表 + 各轮报告（C4–C12）。
- 下一步：Turbo 链 CPU 侧优化已收尽（[3]=DMA 下界、fwd/bwd 驱动已 async 化）；剩余杠杆仅 DMA burst 长度（S=12 重排评估 <1% 排除）与阵列拍数。建议转向 **WiFi Viterbi npm tburst**（需批 RTL lane 表扩容 32→48，用户已批过的 H 系候选）或回 NR/WiFi 选链复评。

## 1. 整链

### 表 A 加速比（DDR-M 口径，全部实测扣减）

| 整链                       | 口径          |                    实测拍数 |                             CPU 基线 |       加速比 | 本轮 Δ                                          |
| ------------------------ | ----------- | ----------------------: | ---------------------------------: | --------: | --------------------------------------------- |
| NR 整链（tiled-smoke 296 字） | 含仿真（DDR-M）  |           **1,345,111** |             **7,667,147**（samebin） | **5.70×** | —                                             |
| NR 整链                    | 实际运行（DDR-M） | **837,997**（剔除 507,114） |    **7,159,540**（CPU 模式剔除 507,607） | **8.54×** | 补齐                                            |
| LTE 整链（PDSCH）            | 含仿真（DDR-M）  |          **3,289,973** | **20,290,447**（同源码 CPU-only，DDR-M） | **6.17×** | −265,137（−7.46%；同树 A/B 3,555,110→3,289,973；vs C4 3,536,504 → −246,531） |
| LTE 整链                   | 实际运行（DDR-M） |    **3,289,969**（剔除 4） |                     **20,290,447** | **6.17×** | −265,137（同树 A/B 3,555,106→3,289,969）                                     |
| WiFi 整链（11be）            | 含仿真（DDR-M）  |           **431,852** |  **2,615,388**（同源码 CPU-only，DDR-M） | **6.06×** | **−78,017（−15.3%；同树 A/B 509,869→431,852）** |
| WiFi 整链                  | 实际运行（DDR-M） |     **431,852**（剔除 0） |                      **2,615,388** | **6.06×** | **−78,017（−15.3%）** |

> 门禁 bit-exact PASS（当前值）：NR 296/296（C10 同树 A/B 1,338,711→**1,294,787**，`stub_err=0`；P4.75 记录 1,344,287）；WiFi 514,054 / 同树基线 681,734（`data_diffs=0 cw_diffs=0`、`sig_cpu_diff=0/42`、`h_nz=234/234`、magic=0x600d）；LTE **3,289,973**（C13a；同树基线 3,555,110 / C4 3,536,504；`crc_ok=1 tb_ok=1 stub_err=0`，`rx_info` BER=0）；NR 296/296、WiFi 431k 门禁 C13a 后复跑 PASS；rtdesc 3 码长×3 iter 9/9 `post_diffs=0`。  
> 各轮同树 A/B 明细（C4 −77.63% / C5 −26.16% / C6 −12.31% / C7 −12.06% / C8 −24.60% / C10 −3.28%）与日志见 `docs/reports/NIGHT-RUN-STATE.md` 轮次表及各轮报告；本轮 Δ 一律以同树 A/B 为准（树间 emit 微码布局抖动 ≤0.7%）。

### 表 B 整链硬件利用率（整链归一化，DDR-M 双口径；5 项白名单）

| 整链      | 口径          |  CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 |    总线事务占用率 |
| ------- | ----------- | --------: | ----------: | ------: | ------: | ---------: |
| NR 整链   | 含仿真（DDR-M）  |     3.26% |      99.72% |   5.45% |   1.95% |      4.90% |
| NR 整链   | 实际运行（DDR-M） | **5.23%** |      99.72% |   8.73% |   3.12% |  **7.85%** |
| LTE 整链  | 含仿真/实际运行 |     **0%** |                    0 | 未使用 scratch DMA |
| LTE 整链  | 实际运行（DDR-M） | **11.37%** |      99.32% |  13.27% |   6.14% | **16.96%** |
| WiFi 整链 | 含仿真（DDR-M）  | **8.20%** |      99.30% |  48.00% |   5.49% | **48.30%** |
| WiFi 整链 | 实际运行（DDR-M） | **8.20%** |      99.30% |  48.00% |   5.49% | **48.30%** |

> 分子（P4.72 门禁重测，新指标已入 dump；分母=整链拍数，实际运行行用净拍数）：  
> NR 43,805 / 698,896 / 73,129 / 26,177 / **65,752**（含仿真分母 1,342,608；实际运行分母沿用 P4.69 实测净拍 837,997，剔除段实测无 AXI 事务→分子不变）；  
> LTE **373,952 / U_slot 99.3% / 436,628 / 202,504 / 557,982**（C13a 门禁 dump；分母 3,289,973；实际运行 3,289,969，剔除段明细未重采、分子沿用）；
> WiFi **35,394 / 566,304·3,936 / 207,234 / 23,726 / 208,593**（C12 门禁 dump；分母 431,852；U_slot 99.30%；带宽 23,726×8 B / 431,852 = 0.44 B/拍 = 5.49% 峰值）。  
> 表 A 的 NR/LTE 拍数为 P4.69 记录（P4.72/P4.74 门禁复跑值 1,342,608→1,344,458 / 15,717,809→15,750,863，差 ≤0.21%，来自 bench 布局/emit 微码抖动；功能 PASS）；WiFi 为 C8 同树 A/B（base 681,734→514,054）。  
> 旧 ideal 口径（P4.65）已归档 `CHAIN-LEVEL-BASELINE.md`，不与 DDR-M 混用。

### 表 B-2 内部 DMA 占用率（第 6 指标，C10 新增：SoC scratch→RAM 内部 DMA 忙拍 / 整链拍数）

| 整链      | 口径          | 内部 DMA 占用率 | 分子（忙拍，0x5100_1020） | 分母（拍数）       |
| ------- | ----------- | ----------: | -------------------: | -------------: |
| NR 整链   | 含仿真（DDR-M）  |   **0.18%** |                2,289 | 1,259,708（prof run_to_end） |
| NR 整链   | 实际运行（DDR-M） |   **未采集** |          同分子 2,289 | 净拍未重采（沿用 837,997 需重采后计算） |
| LTE 整链  | 含仿真（DDR-M）  |     **11.37%** |      99.32% |  13.27% |   6.14% | **16.96%** |
| WiFi 整链 | 含仿真/实际运行 |     **0%** |                    0 | 未使用 scratch DMA |

> 口径：busy = start→done 全程（含首拍 DDR-M 写延迟）；7 次 TX 输出调用 × ~327 拍 ≈ 2,289。
> 分子由 NR bench prof 区 `RESULT_BASE[620]` 读取（`0x5100_1020` 只读累计）；窗口级差分未采集。

## 2. 最大可优化点（算子/函数级，DDR-M 口径）

### 各链周期占用前三 — 含仿真口径

| 链    | #1                                                                   | #2                                                                                               | #3                                         |
| ---- | -------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------ | ------------------------------------------ |
| NR   | `[2] TX IFFT+CP+信道卷积` 323,617 / 24.1%（含 ph_conv_channel 127,481 ✗仿真） | `[6] 解扰+RM+LDPC+CRC` 207,537 / 15.4%（拆：LDPC 译码 91,170 / RM 合并 89,169 / 解扰 15,302 / CRC24B 5,918） | `[3] RX 噪声+写 grid` 189,133 / 14.1%（✗仿真）    |
| LTE  | `Turbo 译码`（lte_decode）未采集（C13a 后未重采；C12c 值 1,577,189 / 44.6%）✓ | `ofdm_modulate`（FFT4096×2）959,719 / 27.1% ✓ | `ofdm_demodulate`（FFT4096×2）501,598 / 14.2% ✓（第 4 `map_to_grid` 370,501 / 10.5%） |
| WiFi | `Viterbi` 227,135 / 52.6% ✓                                          | `FFT256+前端` 155,092 / 35.9% ✓（FFT256 单独未重采） | `tiled LDPC` 49,625 / 11.5% ✓（C12 后，post 全 burst） |

### 各链周期占用前三 — 实际运行口径（算子级，剔除后重排）

| 链               | #1                                | #2                                  | #3                                                           |
| --------------- | --------------------------------- | ----------------------------------- | ------------------------------------------------------------ |
| NR（837,997）     | **TX FFT64** 166,936 / 19.9% ✓    | **RX FFT64** 118,964 / 14.2% ✓      | **LDPC 译码** 91,170 / 10.9% ✓（第 4 RM 合并 89,169 / 10.6%）       |
| LTE（3,536,500）  | **Turbo 译码** 未采集（C13a 后未重采；C12c 值 1,577,189 / 44.6%）✓ | **ofdm_modulate** 959,719 / 27.1% ✓ | **ofdm_demodulate** 501,598 / 14.2% ✓（第 4 map_to_grid 370,501 / 10.5%） |
| WiFi（431,852）   | **Viterbi** 227,135 / 52.6% ✓     | **FFT256+前端** 155,092 / 35.9% ✓ | **tiled LDPC** 49,625 / 11.5% ✓（C12） |

### 窗口硬件利用率（DDR-M 实测，最大可优化点）

| 最大可优化点                             |      窗口拍数 | CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 |    总线事务占用率 |
| ---------------------------------- | --------: | -------: | ----------: | ------: | ------: | ---------: |
| NR 实际-TX FFT64（C10 后重采）        |   118,005 |    2.97% |     100.00% |   8.55% |   1.75% | **4.41%** |
| NR 实际-RX FFT64（C10 后重采）        |   120,442 |    2.77% |     100.00% |   6.80% |   0.93% | **2.15%** |
| NR 实际-LDPC 译码（C10 后重采）       |    94,475 |   30.33% |      99.57% |  54.74% |  21.31% | **56.75%** |
| LTE 实际-ofdm_modulate（FFT4096×2）    |   958,863 |    9.98% |      98.86% |  16.41% |   7.91% | **16.56%** |
| LTE 实际-ofdm_demodulate（FFT4096×2）  |   500,387 |   19.12% |      98.86% |  32.28% |  15.15% | **32.57%** |
| LTE 实际-Turbo 译码（decode 窗口，C13a 后未重采） | 未采集 | 未采集 | 未采集 | 未采集 | 未采集 | 未采集 |
| WiFi 实际-FFT256（C8 后）             |   未采集 |   未采集 |      未采集 |  未采集 |  未采集 |   未采集 |
| WiFi 实际-Viterbi（C8 后）            |   未采集 |   未采集 |      未采集 |  未采集 |  未采集 |   未采集 |
| WiFi 实际-tiled LDPC（C8 后）         |   未采集 |   未采集 |      未采集 |  未采集 |  未采集 |   未采集 |
| WiFi 实际-est+eq+demap（CPU，C8 后）   |   未采集 |   未采集 |      未采集 |  未采集 |  未采集 |   未采集 |

判定：窗口表来源——NR 三窗口 C10 prof 实测、LTE 三窗口 C7 实测、WiFi 四窗口 C7 实测（`C7-wifi-win*-dump.txt`，C8/C10 后未重采，标未采集）。C11 细分：NR TX core2 107,844 = chain_run 45,434（42.1%，含一次性 init 18,850）+ scratch 写 33,948（31.5%，1,792 次 × 18.9 拍）+ 量化 18,800 + maxabs 5,875 + DMA 1,172 + flush 783；RX 整调用 105,053 = 量化 38,528 + chain 29,309 + 输出 Q12 28,668 + maxabs 8,548——CPU 胶水已近架构下限，剩余大项为 LDPC AGU（H-07）。细分见 `C11-NR-FFT64-DECOMPOSE.md`、`C9-NR-TXF-GLUE.md`、`C9b-NR-TXOUT-SLOWDOWN.md`、`C9c-NR-STORE-COALESCE.md`、`C9d-B-MMIO-SPAD.md`、`C10-SCRATCH-DMA.md`。下一轮按排序选 **NR**。

## 3. 编译器/下沉能力

held-out 35/48 = 72.9%；tiled emit 核 **65**（C13a 新核 `wl_tslice_turbo_llr`）；覆盖矩阵 26✅/31；核归属 🔧/✋/🏗/🧪。

- 能力清单（S0–S6 + C4–C10）：`xfer.plan_pairs` 复用算子 = FFT256 stage3 / FFT4096 L3 / Viterbi pm gather；`cgracc.layout` 变体 8 个；`cgracc/ldpc_rg.py` 生成三码长 LDPC 表 + post 模式 + 派发计划 + 零源；`fft256_s1sct` / `viterbi llr spair` 生成表；C4 `fft4096_xfer`、C5 `viterbi_xfer`；C10 新增 SoC scratch SRAM + 内部 DMA 硬件能力与 HAL `cgracc_target_scr_dma_write()`（hostgen 模板生成）；C13a 新增 `cgracc.turbo_llr_xfer`（LLR 批处理 lane 表 + 批结构表 + cpu_ks 生成）与新核 `wl_tslice_turbo_llr`（emit 第 65 核）。手写剩余：CB-09 部分（MemPlan 未接真实驱动）、CB-10 部分（双缓冲受 IMEM 约束）、CB-13（编译级在环 DSE）。
- 账本：`docs/reports/COMPILER-BACKLOG.md`（CB-01/02/04/05/06/07/08/11/12/14 done；CB-09/10 部分；CB-03 draft；CB-13 open）；`docs/reports/TECH-DEBT.md`（13 条：open 9 / closed 4，C13a 新增 TD-13；C6 关闭 TD-10；TD-05 C4 关闭）。

> 数据搬运分工（C10 更新）：kernel 布局变体由 `layout.py` 生成（8 个）；FFT256/FFT4096/Viterbi-pm 全部 lane 表/参数宏由 `xfer.plan_pairs` 规划生成；WiFi LDPC 三码长 lane 表 + post 模式 + 行组派发计划/零源由 `cgracc/ldpc_rg.py` 生成；`rtdesc`/`socsched` 生成物经校准表回灌（`--calibration`）；CPU 批量写回 RAM 走 SoC scratch SRAM + 内部 DMA（HAL `cgracc_target_scr_dma_write`）；`MemPlan`→C 头（`memplan_gen`）尚未接真实驱动（CB-09）。


## 4. 本轮状态

- 本轮：**C13b Turbo 驱动压缩（FASTDRV）+ [3] DMA 下界确认**。① runtime 新增 `download_launch`（0 STAT 读发射）+ `dma_wait2`（快路径 done&&!busy 即返），hostgen 模板同步。② 驱动 fwd 段 sync `run_row` → `array_wait+run_row_async`（阵列 493 拍被 launch+fill+wait2 ~800 拍覆盖，零裸等）；bwd 段 launch/wait2 化；`WL_TURBO_FASTDRV` 默认 1、=0 回退（两版逐拍一致 3,276,939 = DMA 下界证据）。③ **LTE 3,289,973 → 3,276,939（−13,034，−0.40%）**，crc_ok=1 tb_ok=1 stub_err=0、BER=0；NR 296/296、WiFi PASS 无回归。④ C12d 估算证伪：MMIO 读实测 ~30-70 拍（非 250），[3] 302.8k 大部分为必要串行；upload 前移排除（RTL 写口冲突）、S=12 重排排除（<1%）。⑤ 过程坑：软件探针再次触发 rx 全 0（C12d 同款），分解改用 v0/v1 差分+计数器。详见 `C13b-TURBO-FASTDRV.md`。。① 新核 `wl_tslice_turbo_llr`（gen_turbo_tslice.py → cgracc emit：116 节点 146 拍 3 段 [33,53,60]、输入 87 字/tile、K=2/tile）。② 搬运生成器 `cgracc.turbo_llr_xfer`（新模块）：`plan_batches()`（k∈[3,106] → 4 批 16/16/16/4 tile + cpu_ks=[0,1,2]）+ 强制 tburst（beat≤16）+ bank-pair 布局 → `wl_turbo_llr_xfer_gen.inc`（`wl_llr_batch_t` 表）。③ 驱动：bwd 删 CPU llr_range（3 处）→ `llr_batch_all` 按表 4 批 + 线性 `s_llr_post[k-3]` 收集；CPU 只算 k<3。④ **性能**：LTE 3,289,973（同树 3,555,110 → **−265,137，−7.46%**；vs C4 3,536,504 → −246,531）；perf：ARRAY_BUSY 373,952（11.37%）/ AGU 436,628（13.27%）/ DMA 122,738（3.7%）/ BUS_BUSY 557,982（16.96%）/ U_slot 99.3%；crc_ok=1 tb_ok=1 stub_err=0、BER=0。⑤ 根因修复：tburst 8B beat 低字→bank0/高字→bank1（逻辑 +64）pair 布局（v1 连续索引 57 bit 错）+ `N_TURBO` 108→107 对齐驱动 N；imemsim 证三目微码=真值 max。⑥ 回归：NR 296/296、WiFi 11be PASS；pytest **429 passed** + 11 xfailed；layout/contracts/techdebt/calibrate 全绿；新增 TD-13（cgracc 位技巧 max 误识别 min）。详见 `C13a-TURBO-LLR-SINK.md`；证据 `data/C13-lte-llr-dump.txt`、`logs/C13-lte-llr.log`。
