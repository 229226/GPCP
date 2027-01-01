# 夜间自动循环运行状态（至 2026-12-29 09:30）

> 用户授权：2026-12-28 23:43，睡觉期间在本对话内自动连续循环优化，不停（非定时任务）；**重大硬件修改决策**需用户确认。

## 当前状态（每次运行前先读本文件）

- **C13b（2027-01-01 13:55）Turbo 驱动压缩（FASTDRV）+ [3] DMA 下界确认**：runtime 新增 `download_launch`（0 STAT 读）/`dma_wait2`（快路径），fwd sync `run_row`→async（阵列窗口被 CPU 段覆盖）；**LTE 3,289,973→3,276,939（−13,034，−0.40%）**，三链门禁 PASS；FASTDRV=0/1 逐拍一致 → [3] 段为 DMA 下界绑定，C12d −150~300k 估算证伪（MMIO 读实测 ~30-70 拍）；upload 前移排除（写口冲突）、S=12 排除（<1%）。详见 `docs/reports/C13b-TURBO-FASTDRV.md`。
- **C13a（2027-01-01 10:40）Turbo LLR kernel 下沉（pair-bank 修复后门禁 PASS）**：新核 `wl_tslice_turbo_llr` 116 节点 146 拍 3 段（K=2/tile、span 87、tburst 8B beat bank 配对布局）；`cgracc.turbo_llr_xfer` 生成 4 批搬运表 + `wl_llr_batch_t` 结构表（k∈[3,106]，cpu_ks=[0,1,2]）；驱动按表循环批处理 + 线性 post 收集。**LTE 3,289,973 拍（同树基线 3,555,110 → −265,137，−7.46%；vs C4 3,536,504 → −246,531）**，crc_ok=1 tb_ok=1 stub_err=0、`rx_info` BER=0；NR 296/296、WiFi 11be PASS 无回归；pytest 429 passed；布局/契约/技术债校验全绿。根因修复：tburst 8B beat 低字→bank0/高字→bank1（逻辑 +64）配对布局 + `N_TURBO` 108→107 对齐驱动 N；新增 TD-13。详见 `docs/reports/C13a-TURBO-LLR-SINK.md`。
- **C12d（2027-01-01 00:15）LLR 下沉可行性评估 + DMA 等待细分（只读，无代码改动）**：① LLR kernel（wl_tslice_turbo_llr）**可行**——int32 通路/max 一等节点/值域/访存/SPAD 全有解，走 cgracc 编译链无 RTL；合并 bwd 串联修复预期 **−700~900k（整链 −20~25%）**。② [3]=318,406 互斥账本细分：STATE_DMA_WAIT 仅 **15,637（4.9%）**，~302.8k 是 CPU 驱动开销（发射+fill+轮询 MMIO 读慢通道）——「DMA burst」假设排除，修正为批量 download 压缩驱动次数（−150~300k，与 LLR 下沉正交）。③ per-块 TP 宏探针在 LTE 链时序敏感不稳定（3 构建 2 异常，revert 逐拍复现 PASS），全部 revert、门禁按 sim 口径重建复跑 PASS（3,555,110）。详见 `docs/reports/C12d-LTE-TURBO-LLR-FEAS.md`。
- **C12c（2027-01-01 00:15）LTE Turbo 只读细分 + NR LDPC 行组化排除**：Turbo 1,577k 构成 = fwd 333.9k + bwd 1,072.9k（llr_range CPU 788.5k 与 array_wait 759.2k **串联未重叠**）+ 其它 ~170k；阵列忙仅 1.8%——bwd llr 下沉/流水化潜在 −500~700k（下一轮候选）；NR LDPC 行组化经规模分析劣化 3 倍排除（BG2 42 层×5 行组=210 组）、量化下推排除（无 FPU）。详见 `docs/reports/C12c-LTE-TURBO-DECOMPOSE.md`。
- **C12b（2026-12-31 23:45）跟进评估 + 校准重标**：est+eq 下沉与 0x0530 预挂均经实测/评估不立项（LDPC 派发构成探针：预挂可省 ~1.1k/迭代）；S6 校准升级 per-shape 比例模型并按 C12 实测重标（9 点 MAPE 0.745%，回灌 rtdesc est，makespan 锚点 +0.14%，合并 n=23 MAPE 1.46%）。详见 `docs/reports/C12b-FOLLOWUP-EVAL.md`、`C12b-CALIBRATION-REPORT.md`。
- **C12（2026-12-31 23:05）H-07 G_BURST 分段按 TILES**：RTL 6 处分段参数按 TILES（tiles=16 兼容）；`ldpc_rg` 前提放宽 `2<=tiles<=16`（1-tile burst 实测亏）；WiFi 同树 A/B 509,869→431,852（−15.3%）、tiled LDPC −61.1%、AGU −27.9%；rtdesc 648 −65%/1296 −37%；PPA 242,145 cells / 363,769.098 µm²（+0.44%）/ 545.01 MHz；全门禁 PASS。选链回 **NR**。详见 `docs/reports/C12-H07-TILES-BURST.md`。
- **C10（2026-12-31 18:25）B 路线方案 1**：SoC 4 KiB scratch SRAM + 内部突发 DMA 落地（用户批准 RTL）；NR 同树 A/B 1,338,711→1,294,787（−3.28%，296/296 bit-exact），TX FFT64 窗口 171,339→118,005（−31.1%）；PPA 240,927 cells / 362,175.492 µm² / 545.48 MHz 不变；全门禁 PASS。选链仍 **NR**。C4–C10 各轮明细见下方轮次表与 `docs/reports/C4..C10-*.md`。
- **P4.74（2026-12-29 23:50）编译器优先 C2**：`cgracc.layout` 自动生成 `wl_tslice_fft8_tw_b1` + stage2 spair（按 C1 规划）+ RTL spair scatter 步进修复 + CB-07 编译器级联 spill 修复；WiFi 同树 A/B 1,729,763→1,483,992（−14.21%），FFT256 stage 706,324→465,264；三链 PASS；PPA 242,048 cells / 364,492.09 µm²（+0.49%）/ 529.66 MHz。**选链已变为 LTE**（LTE 2.25% < WiFi 2.39% < NR 5.23%），下一步 LTE FFT4096/H-04（编译器 C4）。
- **P4.73（2026-12-29 21:30）编译器优先 C1**：规则 `AGENTS.md §4.2` + 路线 `COMPILER-ROADMAP.md` + 账本 `COMPILER-BACKLOG.md`；`cgracc/cgracc/xfer.py` 搬运代价模型（单拍 43.7 / 8-beat burst 43.0）+ 规划器（single/tburst/spair，单测 10 passed；stage3 预测 16,512 vs 实测 16,517，stage2 spair 预测 286,306→~34.5k）。无 RTL/生成物改动。下一步 C2：hostgen 接入 + `wl_tslice_fft8_tw_b1` 自动生成 + WiFi stage2 门禁/A-B。
- 最新版本：**P4.70b**（WiFi FFT256 stage3 tburst 打通，2026-12-29）。门禁（DDR-M 默认，bit-exact PASS）：
  NR **1,341,436**（296/296；P4.69 全口径 1,345,111/7,667,147=5.70×）；WiFi **1,740,631**（CPU-only 2,615,388 = 1.50×；
  A/B 旧路径 1,993,455 → −252,824，−12.68%）；LTE **15,704,487**（crc_ok=1/tb_ok=1；P4.69 全口径 15,739,959）。
- DDR-M **实际运行** CGRA 利用率（WiFi 本轮重测）：**WiFi 2.00% < LTE 2.25% < NR 5.23%**；
  三链实际运行加速比 NR 8.54×（P4.69 口径）/ LTE 1.29× / WiFi 1.50×。
- 最新补充（P4.72）：新增第 5 指标 **总线事务占用率 = perf_bus_busy/拍数**（含地址/等待，idx65@0x0204）；三链整链 4.90（实际 7.85）/ 81.96 / 82.20，对比数据带宽 1.95/2.10/2.30。
- 下一轮仍选 **WiFi**，实际运行最大可优化点 **FFT256（706,324 / 40.6%，窗口 AGU 93.56%）**：
  stage3 已 tburst 化（268,518→16,517），下一步 **stage2 spair（286,306，复用 spair RTL + 新 fft8_tw_b1）** →
  stage1（417,344，需 2-beats/tile 变体 + fft4x2_b1/cmul16x8_b1）。
- 每轮门禁命令不变（默认即 DDR-M）；重测 ideal 需显式 `--mem-rd-base 0 --mem-wr-base 0 --mem-single-extra 0 --mem-tail-add 0 --mem-tail-pct 0`。

## 每轮流程（严格按用户 2026-12-28 23:28 规则；唯一权威源 `AGENTS.md`）

1. 从 NR/LTE/WiFi 三链中选「实际运行口径 CGRA 利用率」最低者。
2. 取该链「实际运行口径最大可优化点」（算子级 top3 按拍数降序第一个 ✓；已下沉/部分下沉也算 ✓）。
3. 执行优化（软件优先），跑该链门禁：
   - NR：`make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke`（296/296 + stub_err/sat=0 + exit 0x600D）
   - LTE：`make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra`
   - WiFi：`make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be`
4. 更新 `docs/PROGRESS-PANEL.md`、`docs/reports/CHAIN-LEVEL-BASELINE.md`、`.workbuddy/memory/MEMORY.md`、当日日志；提交 git。
5. 重算三链 CGRA 利用率，继续下一轮（不要停下等待）。

## 重大硬件修改决策（需用户确认，不得自行实施）

出现以下情况时：**写入 `docs/reports/PENDING-HW-DECISIONS.md`，记录背景/收益/风险/建议，跳过该点，继续做其它软件可优化点或下一条链**：
- RTL 修改（尤其影响 cgra_top_tiled 面积/fmax/时序，需要重新综合 + OpenSTA）
- SPAD 容量/端口、AGU 硬件队列/带宽、DMA 位宽、阵列规模等硬件架构变更
- 任何需要改 golden 数值契约、改变 bit-exact 语义的方案

## 夜间轮次记录（自动追加）

| 轮次 | 时间 | 链 | 目标算子 | 结果 | 门禁 | commit |
|---|---|---|---|---|---|---|
| P4.49 | 2026-12-28 23:28-23:40 | NR | TX FFT64 | 54,291→49,046（−9.7%） | 652,778 PASS | 3acd652 |
| P4.50 | 2026-12-29 00:00-00:20 | NR | LDPC 平台验证 → RX 链 scatter 子集 + TX 符号 hoist | RX 47,284→46,958；TX 49,046→48,753 | 650,798 PASS | ba949de |
| P4.51 | 2026-12-29 00:09-00:15 | NR | TX 行指针 + RX gbase（未采纳） | gate 651,091（+293 抖动/回归）→ 已回退 | — | — |
| P4.52 | 2026-12-29 00:20-00:50 | NR | TX FFT 平台确认 + QAM double LUT | [8] 16,936→15,984 | 649,336 PASS | 2418b73 |
| P4.53 | 2026-12-29 00:50-01:00 | NR | RM 拷贝 8×64-bit 展开 | rx6[2] 8,805→7,037 | 648,067 PASS | 19f752a |
| P4.54 | 2026-12-29 01:00-01:25 | NR | ZF 预乘 + QAM 特化 + 信息位展开 | rx5[0] −941、[8]→15,394 | 646,127 PASS | ea9dd8f |
| P4.55 | 2026-12-29 01:25-01:50 | NR | pass3 全局 16-SC 分块 | rx5[4] 13,901→11,461 | 642,796 PASS | eff91e5 |
| P4.56 | 2026-12-29 01:50-02:10 | NR | TX 网格预清零跳过 | [8] 15,555→14,206 | 642,313 PASS | e167b5b |
| P4.57 | 2026-12-29 02:10-02:30 | NR | LDPC 编码 bit-packing 64-bit 加载 | tx[4] 11,953→9,024 | 638,923 PASS | 592817d |
| P4.58 | 2026-12-29 02:30-02:40 | NR | info 存储 64-bit（未采纳） | rx6[7] −611 但 gate +182 → 回退 | — | — |
| P4.59 | 2026-12-29 02:40-02:50 | NR | RX5 pack 成对写（未采纳） | rx5[7] −369 但 gate +1,801 → 回退 | — | — |
| P4.60 | 2026-12-29 02:50-03:10 | NR | ZF 均衡 2-SC 展开 | rx5[0] 24,371→24,110 | 638,264 PASS | b152b21 |
| P4.61 | 2026-12-29 03:10-03:40 | NR | wl_log 16 项展开+预置倒数 | gate −27,353 | 610,911 PASS | e2b4811 |
| P4.62 | 2026-12-29 03:40-04:05 | NR | wl_exp 18 项展开 | gate −10,851 | 600,060 PASS | eb1ea3d |
| P4.63 | 2026-12-29 04:05-04:30 | NR | wl_exp 除法→倒数乘 | gate −8,314 | 591,746 PASS | 6281b93 |
| P4.64 | 2026-12-29 04:30-05:00 | NR | wl_sin_cos 双 Taylor 展开 | gate −35,711 | 556,035 PASS | 5d67b37 |
| P4.65 | 2026-12-29 05:00-05:30 | NR | wl_sqrt bit-hack+6 Newton | gate −15,562 | 540,473 PASS | dfd59df |
| P4.66 | 2026-12-29 02:45-03:05 | NR | RM 选择表 / Gold 扩展表（均未采纳） | tx[5] 3.2k→19.2k、tx[2] 6.4k→23.7k → 均回退 | — | — |
| C10 | 2026-12-31 17:30-18:25 | NR/B 路线 | SoC 4 KiB scratch SRAM + 内部突发 DMA（用户批准方案 1）；HAL scr_dma_write + TX 输出 scratch 化 | NR 1,338,711→1,294,787（−3.28%）bit-exact；TX FFT64 窗口 −31.1%；PPA 不变 | PASS | 318a021 |
| C9d | 2026-12-31 17:26-17:30 | NR/B 预探 | MMIO→SPAD 写通路验证（−39.9%）；零 RTL 受 SPAD 常驻区与 lane 表限制不可行 | 探针已还原 | — | — |
| C9c | 2026-12-31 17:10-17:25 | NR | A 路线排除：CPU store 合并/连续写（V1 +3.3%、V2 ×2.14；三组逐字一致） | CVA6 WT 无跨 store 合并 | — | 2edaa7e |
| C9b | 2026-12-31 17:00-17:10 | NR | 输出缩放慢因定性：WT 逐 8B store 65,610 / 77.6%（排除查表/冷 D$） | 6 组诊断变体 | — | 94b70f5 |
| C9 | 2026-12-31 16:35-17:00 | NR | TX FFT64 窗口先测：CPU 胶水 70.1%（输出缩放写回 56.1%） | 窗口 171,839 构成 | — | caf5828 |
| C8 | 2026-12-31 15:20-16:20 | WiFi | H-06 tburst/spair dstbase（RTL）+ fft4x2_b2/cmul16x8_b2 布局 + llr spair | WiFi 681,734→514,054（−24.60%）；PPA 545.48 MHz | PASS | e45df3c |
| C7 | 2026-12-31 14:10-15:05 | WiFi | LDPC 行组派发计划生成化（rg_step/msg_zero/rg_iter_plan/硬判决 64-bit） | WiFi 779,286→685,285（−12.06%）；LDPC −43.26%；无 RTL | PASS | ff3f07c |
| C6 | 2026-12-31 11:30-14:00 | WiFi | LDPC post burst（cgracc.ldpc_rg 生成 grp_post_burst，TD-10 关闭） | WiFi 901,220→790,279（−12.31%）；LDPC −32.13% | PASS | ba6d836 |
| C5 | 2026-12-31 09:30-11:30 | WiFi | Viterbi 非 pair 泛化（layout 非仿射/仿射映射 + llr/npm/dec/flags 生成表） | WiFi 1,220,451→901,220（−26.16%）；CB-06 done | PASS | 481b6f1 |
| C4 | 2026-12-31 08:00-09:30 | LTE | FFT4096 burst（fft4096_xfer + route_cap 单核覆盖 + W-spair dstbase=0） | LTE 15,813,135→3,536,504（−77.63%）；FFT4096 探针 14.47× | PASS | de6da4b |
| P4.74 | 2026-12-29 22:10-23:50 | WiFi/编译器 | C2：stage2 spair（C1 规划）+ layout.py 自动生成 fft8_tw_b1 + CB-07 spill 修复 + RTL spair 步进 | WiFi 1,729,763→1,483,992（−14.21%）；FFT256 stage 706,324→465,264；NR/LTE PASS；PPA 通过 | PASS | 选链转 LTE：FFT4096/H-04（C4）；C2b hostgen xfer 代码生成 |
| P4.73 | 2026-12-29 21:10-21:30 | 全局/编译器 | 编译器优先规则+路线+C1 搬运规划器（cgracc.xfer） | 单测 10 passed；stage3/stage2 预测与实测吻合；无 RTL/生成物改动 | — | C2：hostgen 接入 + stage2 spair；无 RTL 改动 |
| P4.72 | 2026-12-29 20:15-21:10 | 全局 | 新增第 5 指标「总线事务占用率」：RTL perf_bus_busy(idx65) + 三链 bench/checker/面板/AGENTS 白名单 | 三链门禁 PASS（NR 1,342,608 / LTE 15,717,809 / WiFi 1,739,634）；新指标 NR 4.90（实际 7.85）/ LTE 81.96 / WiFi 82.20；窗口 WiFi/LTE 已测、NR 窗口未采集；PPA 通过 | PASS | NR 窗口扩 7-counter；WiFi stage2 spair |
| P4.70b | 2026-12-29 17:00-19:20 | WiFi | FFT256 stage3 tburst 打通（修 6 处：CTRL[13]、B_R、AW 死锁、tburst 布局、读预取、dpair 31） | WiFi 1,993,455→1,740,631（−12.68%）；NR 296/296、LTE crc/tb ok；PPA 通过 | PASS | stage2 spair → stage1 |
| P4.70a | 2026-12-29 15:00-16:50 | WiFi | FFT256 burst 化第一轮：RTL spair/tburst + fft8_b1 | RTL/runtime/host 就绪（默认关）；b1 接入破坏基准 → 回退微码，基准三链 PASS | PASS | b1 接入二分（P4.70b） |
| P4.69 | 2026-12-29 14:00-14:40 | 全局 | DDR-M 双口径全量实测补齐 | NR 实际 837,997 / 8.54×；LTE CPU 基线 20,290,447 / 1.29×；三链前三表 + 10 窗口利用率 | PASS | — |
| P4.68 | 2026-12-29 13:00-14:00 | 全局 | H-05 修复（MMIO 非幂等区域）+ 默认切 DDR-M | 三门禁 PASS：NR 1,345,111 / WiFi 1,983,815 / LTE 15,739,959；samebin 5.70× | PASS | — |
