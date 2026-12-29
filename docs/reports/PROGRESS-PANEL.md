# GPCP 进度面板（文档维护版）

> 更新：2026-12-29 19:20（P4.70b：WiFi FFT256 stage3 tburst 打通，整链 1,993,455→1,740,631，−12.7%；三链 PASS）  
> 规则：见唯一权威源 `AGENTS.md`（四段结构 + 4 项利用率白名单；双口径含仿真/实际运行；指标一律表格，未采集写「未采集」，禁估算；D1–D8 产物卫生）。  
> **口径变更**：自 P4.68 起所有仿真默认 DDR4-3200 快速模型 **M 档**（rd8/wr6/single30/tail80@5%，CPU+CGRA 双侧；CPU 写 B 延迟已计入，H-05 修复）。下表 Table A/B 主口径 = DDR-M 含仿真；ideal 口径数字仅作历史存档。

## 0. 循环优化状态

- 按规则选链（实际运行 CGRA 利用率最低）：**WiFi 2.00% < LTE 2.25% < NR 5.23%** → 仍选 **WiFi**。
- DDR-M 实际运行最大可优化点：**WiFi FFT256 706,324 / 40.6%**（✓已下沉，窗口 AGU 93.66%；stage3 已 tburst 化，剩 stage1 417k + stage2 286k 单拍）；NR TX FFT64 166,936 / 19.9%；LTE ofdm_modulate 7,073,648 / 44.9%（窗口 AGU 90.44%）。
- 瓶颈判定：WiFi FFT256 stage3 tburst 后 stage 268,518→16,517（−93.8%）；剩余瓶颈仍是 stage1/stage2 单拍 8B 事务等 DDR 延迟（AGU 占整链 82.16%、窗口 AGU 93.66%），总线仅 2.29%——非阵列/带宽瓶颈。
- 下一步：WiFi FFT256 stage2 spair（复用 spair RTL + 新 `fft8_tw_b1`）→ stage1（新 2-beats/tile 变体 + `fft4x2_b1`/`cmul16x8_b1`）。

## 1. 整链

### 表 A 加速比（DDR-M 口径，全部实测扣减）

| 整链                       | 口径          |                    实测拍数 |                             CPU 基线 |       加速比 | 本轮 Δ      |
| ------------------------ | ----------- | ----------------------: | ---------------------------------: | --------: | --------- |
| NR 整链（tiled-smoke 296 字） | 含仿真（DDR-M）  |           **1,345,111** |             **7,667,147**（samebin） | **5.70×** | —         |
| NR 整链                    | 实际运行（DDR-M） | **837,997**（剔除 507,114） |    **7,159,540**（CPU 模式剔除 507,607） | **8.54×** | 补齐        |
| LTE 整链（PDSCH）            | 含仿真（DDR-M）  |          **15,739,959** | **20,290,447**（同源码 CPU-only，DDR-M） | **1.29×** | 补齐 CPU 基线 |
| LTE 整链                   | 实际运行（DDR-M） |    **15,739,955**（剔除 4） |                     **20,290,447** | **1.29×** | 补齐        |
| WiFi 整链（11be）            | 含仿真（DDR-M）  |           **1,740,631** |  **2,615,388**（同源码 CPU-only，DDR-M） | **1.50×** | **−252,824（−12.68%）** |
| WiFi 整链                  | 实际运行（DDR-M） |     **1,740,631**（剔除 0） |                      **2,615,388** | **1.50×** | **−252,824（−12.68%）** |

> 门禁全部 bit-exact PASS：NR 296/296；WiFi PASS（magic=0x600d、iters=1、sig_cpu_diff=0/42）；LTE `crc_ok=1 tb_ok=1`。  
> 本轮 WiFi A/B（同树，`WL_FFT256_TBURST=0`）：1,993,455 → 1,740,631（−12.68%，t_chain 1,039,759→784,909）；日志 `docs/reports/logs/P4.70b-*.log`，报告 `P4.70b-FFT256-TBURST-STAGE3.md`。  
> 回归附注：本轮 NR 1,341,436 / LTE 15,704,487（较 P4.69 记录 −0.27%/−0.23%，重 emit 微码布局漂移；功能 PASS，NR/LTE 双口径明细未重采，沿用 P4.69 全量采集值）。

### 表 B 整链硬件利用率（整链归一化，DDR-M 双口径；4 项白名单）

| 整链      | 口径          |  CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 |
| ------- | ----------- | --------: | ----------: | ------: | ------: |
| NR 整链   | 含仿真（DDR-M）  |     3.26% |      99.72% |   5.50% |   1.95% |
| NR 整链   | 实际运行（DDR-M） | **5.23%** |      99.72% |   8.83% |   3.12% |
| LTE 整链  | 含仿真（DDR-M）  |     2.25% |      99.47% |  81.14% |   2.10% |
| LTE 整链  | 实际运行（DDR-M） | **2.25%** |      99.47% |  81.14% |   2.10% |
| WiFi 整链 | 含仿真（DDR-M）  |     **2.00%** |      99.36% |  82.16% |   2.29% |
| WiFi 整链 | 实际运行（DDR-M） |     **2.00%** |      99.36% |  82.16% |   2.29% |



> 分子沿用各链 perf 计数器（array_busy / issued−nop / agu_busy / dma_beats），分母=整链拍数（实际运行行用净拍数）：  
> NR 43,805 / 698,896 / 74,032 / 26,177；LTE 353,536 / — / 12,771,153 / 330,848；WiFi **34,770 / 556,320−3,552 / 1,430,050 / 39,928**（P4.70b 门禁 dump；分母 1,740,631）。  
> 旧 ideal 口径（P4.65）已归档 `CHAIN-LEVEL-BASELINE.md`，不与 DDR-M 混用。

## 2. 最大可优化点（算子/函数级，DDR-M 口径）

### 各链周期占用前三 — 含仿真口径

| 链    | #1                                                                   | #2                                                                                               | #3                                      |
| ---- | -------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------ | --------------------------------------- |
| NR   | `[2] TX IFFT+CP+信道卷积` 323,617 / 24.1%（含 ph_conv_channel 127,481 ✗仿真） | `[6] 解扰+RM+LDPC+CRC` 207,537 / 15.4%（拆：LDPC 译码 91,170 / RM 合并 89,169 / 解扰 15,302 / CRC24B 5,918） | `[3] RX 噪声+写 grid` 189,133 / 14.1%（✗仿真） |
| LTE  | `ofdm_modulate`（FFT4096 IFFT+AGU 单拍写+CPU 拷贝）7,073,648 / 44.9%        | `ofdm_demodulate`（FFT4096 FFT+AGU 单拍读）6,595,181 / 41.9%                                          | `Turbo 译码` 1,575,314 / 10.0%            |
| WiFi | `FFT256` 706,324 / 40.6% ✓                                           | `Viterbi` 606,464 / 34.8% ✓                                                                      | `tiled LDPC` 337,879 / 19.4% ✓          |

### 各链周期占用前三 — 实际运行口径（算子级，剔除后重排）

| 链               | #1                                | #2                                  | #3                                                     |
| --------------- | --------------------------------- | ----------------------------------- | ------------------------------------------------------ |
| NR（837,997）     | **TX FFT64** 166,936 / 19.9% ✓    | **RX FFT64** 118,964 / 14.2% ✓      | **LDPC 译码** 91,170 / 10.9% ✓（第 4 RM 合并 89,169 / 10.6%） |
| LTE（15,739,955） | `ofdm_modulate` 7,073,648 / 44.9% | `ofdm_demodulate` 6,595,181 / 41.9% | `Turbo 译码` 1,575,314 / 10.0%                           |
| WiFi（1,740,631） | **FFT256** 706,324 / 40.6% ✓      | **Viterbi** 606,464 / 34.8% ✓       | **tiled LDPC** 337,879 / 19.4% ✓                       |

### 窗口硬件利用率（DDR-M 实测，最大可优化点）

| 最大可优化点                            |      窗口拍数 | CGRA 利用率 | CGRA 运行中利用率 | AGU 占用率 | 总线带宽占用率 |
| --------------------------------- | --------: | -------: | ----------: | ------: | ------: |
| NR 实际-TX FFT64                    |   166,936 |    2.10% |     100.00% |   5.95% |   1.24% |
| NR 实际-RX FFT64                    |   118,964 |    2.80% |     100.00% |   7.27% |   0.94% |
| NR 实际-LDPC 译码                     |    91,170 |   31.43% |      99.57% |  54.25% |  22.08% |
| LTE 实际-ofdm_modulate（FFT4096×2）   | 7,054,869 |    1.28% |      99.15% |  90.44% |   2.14% |
| LTE 实际-ofdm_demodulate（FFT4096×2） | 6,595,237 |    1.37% |      99.15% |  96.79% |   2.29% |
| LTE 实际-Turbo 译码                   | 1,578,404 |   10.97% |      99.80% |   0.00% |   1.86% |
| WiFi 实际-FFT256（P4.70b stage3 tburst） |   708,985 |    1.72% |      99.31% |  93.66% |   2.71% |
| WiFi 实际-Viterbi                   |   618,387 |    2.28% |      99.70% |  88.45% |   2.12% |
| WiFi 实际-tiled LDPC                |   340,474 |    2.50% |      98.87% |  60.96% |   2.22% |
| WiFi 实际-est+eq+demap（CPU）         |    74,305 |    0.00% |           — |   0.00% |   0.00% |

判定：DDR-M 下 AGU 单拍等待主导（LTE FFT 窗口 AGU 90.44%/96.79%，WiFi FFT256 窗口 AGU 94.20%→93.66% 仍高，stage3 已 tburst 化）；下一轮继续 WiFi FFT256 stage2 spair。

## 3. 编译器/下沉能力

held-out 35/48 = 72.9%；tiled emit 核 56；覆盖矩阵 26✅/31；核归属 🔧/✋/🏗/🧪（本轮无改动）。

## 4. 本轮状态

- 本轮（19:20）：**P4.70b WiFi FFT256 stage3 tburst 打通**。修复 6 处：① host 缺 CTRL[13] burst 位（新路径从未激活）；② gather `B_R` 只认 `g_dpair_q`；③ scatter `g_sburst_awvalid` B_B 提前 AW 未排除 `g_dp_new` → AXI 死锁（看门狗定位 `bs=B_AR dir=1 awv=1 awr=0`）；④ 布局纠错：stage3 输入为每 tile 连续 16 字 → gather/scatter 均为 **tburst**（非 spair gather）；⑤ scatter 读流水预取 word=1；⑥ dpair 终止恢复 31。收益：WiFi 整链 **1,993,455→1,740,631（−252,824，−12.68%）**、t_chain −24.51%、FFT256 stage 975,845→706,324（stage3 268,518→16,517）；门禁 PASS（WiFi 1,740,631 / NR 296/296 1,341,436 / LTE 15,704,487 crc/tb ok）；`WL_FFT256_TBURST` 默认开。详见 `P4.70b-FFT256-TBURST-STAGE3.md`。
- 前序（16:50）：**P4.70a WiFi FFT256 burst 化第一轮**。① RTL 新增 AGU spair（CTRL[19]，lane-major 同 tile 双 bank 定字）与 tburst（CTRL[20]，tile-major burst）两种 burst 变体 + `run_lb_mode` runtime，默认关闭，lint 通过。② trace+prof 定位 stage3 布局：输入=stage2 转置（tile t 复数 j @ word 16j+2t）→ gather=spair；输出交错（128t+2j）→ scatter=tburst；`wl_tslice_fft8_b1` kernel（im→bank1）已写。③ **受阻**：带 b1 重 emit 后 WiFi 基准 FAIL（NR PASS 排除 RTL/模型），回退重 emit 后基准全 PASS（NR 296/296、WiFi 1,983,815 不变、LTE 15,704,487 PASS）——新增 kernel 改变编译器全局微码生成，接入方案待二分（P4.70b）。详见 `P4.70a-FFT256-TBURST-WIP.md`。
- 前序（14:40）：**P4.69 DDR-M 全口径采集补齐**（此前所有「未采集」项已实测）：NR 实际运行 837,997 / CPU 7,159,540 = **8.54×**、利用率 5.23/99.72/8.83/3.12；LTE 同源码 CPU-only 基线 **20,290,447**（crc_ok=1/tb_ok=1，阵列 0 拍）→ 1.29×，实际运行 15,739,955；WiFi 实际运行 1,983,815 = 1.32×；三链双口径前三表与 10 个算子窗口利用率表全部重测。按实际运行 CGRA 利用率选链：**WiFi 1.76% < LTE 2.25% < NR 5.23%** → 下一轮 WiFi FFT256（AGU 94.20%）。详见 `P4.69-DDR-M-FULL-PROFILE.md`，10 份 dump 归档 `docs/reports/data/P4.69-*`。
- 前序（14:00）：**H-05 修复 + 全线切 DDR-M 默认**。① 真根因：CVA6 WT 写缓冲合并同址 MMIO 写（CGRA `TREG_SPAD_DATA` 自增口连续写被合并丢笔，init 8 笔只到 6 笔且首字被覆盖 → alpha 平移常数 0xFE5CC）；P4.67 的「D$ flush 竞态」判断作废（已在报告更正）。② 修复：`cv64a6_imafdc_sv39_config_pkg.sv` 把 `[0,0x8000_0000)` 配成非幂等区域（自动 `NonIdemPotenceEn=1`），wbuffer 对 NI 写串行化不合并；`patch_cva6.py` 幂等收录（并修 RVFI marker）。③ `gpcp_soc.sv` 删除 CPU 写 posted 特例，写 B 延迟真实生效。④ `tb_soc.cpp` 默认 = DDR4-3200 M 档（rd8/wr6/single30/tail80@5%，CPU/CGRA 全开）；ideal 用显式 `--mem-*=0` 复现。⑤ 三门禁 bit-exact PASS：NR 1,345,111（296/296）、WiFi 1,983,815、LTE 15,739,959（crc_ok=1/tb_ok=1）；NR samebin CPU 7,667,147=5.70×；WiFi CPU-only 2,615,388=1.32×。详见 `P4.68-DDR-NI-MMIO-COALESCING-FIX.md`。
- 前序（12:55）：DDR 真实化收尾①：提交 DDR 快模型与 H-04。② 定位 CPU 写 B 延迟失效根因——CVA6 WT D$ \`rt_dcache_flush()\` 异步 FLUSH 在非零 B 延迟下未生效，bwd 读 \`s_alpha_c\` 命中旧 D$ 行（最小 Turbo 门 1 bit 复现；探针 fwd 一致/bwd 全不同）；报告 `P4.67`、决策项 H-05；③ H-04 复核为 AGU strided-burst RTL 改动，记录计划未改 RTL。三链门禁不变。
- 前序（12:12）：全量重建完成并验证三门禁：NR 540,473 PASS（296/296，LDPC 分层 4/4 PASS）、WiFi 181,346 PASS、LTE 1,764,509 PASS；Ramulator 2 重编成功。修复 `run-wlbench-ldpc-layers` 冷启动缺 `cgra-stubs-tiled` 的依赖。面板数值仍为 P4.65。
- 前序（11:42）：文件放置整理——追踪 `tools/ddr` 与 DDR 证据；两份 P4 计划移入 `docs/reports/`；`docs/reports/` 按类型分为 `logs/`（216）、`data/`（50）、`traces/`；28 份阶段文档归入 `docs/history/`；`GPCP_RTL/scripts/` 并入 `GPCP_RTL/tools/`；共重写 328 处引用，校验 0 断链，D2 白名单=115。面板数值仍为 P4.65。
- 前序（11:25）：规则权威源迁至根 `AGENTS.md`（README 回归项目简介/资产/工具快查/基线事实；删 `docs/contracts/WORKFLOW-RULES.md`；其余文档指针已切换）。面板数值仍为 P4.65。
- 前序（11:20）：合并全部规则、Makefile 增加 `housekeeping / prune-old / prune-cache`，`clean` 覆盖全部分散输出目录。已用 `make -n` 校验，D2 白名单=115。
- 前序（10:59）：磁盘瘦身第一档完成——删除 6,450.5 MB 无引用产物（旧 oss-cad-suite-20250420、tmp/、lmt.elf、trace_hart_0.dasm、vp/ldpc-vp5 与 build_t17\_*、type_exp/results*、archive/stale）；项目 15.84→9.39 GB。第二档构建缓存被批量删除安全确认拦截，待交互确认后执行。门禁仿真器 build_tiled 与 PPA 基线均保留。
- 前序（10:20）：git 清理——557 个实验/生成产物移出索引（commit 8b299be），`.gitignore` 补 `/vp/build_t17_*/`、`/vp/ldpc-vp5/`、`/archive/2026-12-24-stale/`、`/docs/reports/traces/*.trace`；追踪文件 2,223→1,666，工作区追踪体积 232.7→46.18 MB；本地文件全保留，默认门禁不变（NR 540,473）。
- 前序（09:50）：DDR4-3200 快速延迟模型（5 旋钮，默认关闭）回灌 RTL；三链 DDR 敏感性（ideal / base / L / M / H）+ burst-scatter 评估；默认门禁不变（NR 540,473）。详见 `docs/reports/traces/*_ddr_*_dump.txt` 与回复。
- 前序（09:00）：完成 MEM trace 采集 + Ramulator 2 DDR4-3200 参考模型；trace 观测默认不影响门禁（NR smoke 540,473 / 296/296 PASS）。面板数值仍为 P4.65。
- 前序（08:35）：DDR 真实产品建模可行性评估，**无代码改动**。
- 标签：🚀 循环第 14 轮（P4.65，NR wl_sqrt Newton6；P4.61-65 数学库系列优化）。
- 门禁：NR PASS **540,473**（296/296，samebin 5.280×，same_results=True）；WiFi PASS 181,346；LTE PASS 1,764,509。
- 改动：`wlbench_cgra/core/wl_math.h`（wl_log/wl_exp/wl_sin_cos 展开、wl_sqrt Newton6）。
- 未决：TX 加扰 6.3k / LDPC enc core 6.8k / CRC24B 3.4k；负结果 P4.58/59/66 已回退。
- 下一步：NR 小算子档继续（TX 加扰 / CRC / enc core）；数学库路径已优化完毕。
