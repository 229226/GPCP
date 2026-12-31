# 待用户确认的重大硬件修改决策

> 自动循环期间，任何需要改 RTL / SPAD / AGU / DMA / 阵列规模或改变 bit-exact 契约的方案，先记录在此，不得自行实施。用户确认后再执行。

## H-01 LDPC post 缓冲驻留（SPAD 扩容）

- 背景：LDPC 译码 post 缓冲 4,160×4B = 16.25KiB（16.6kB）> 当前 SPAD 8KiB，42 层只能逐层 gather→kernel→scatter；
  实测单迭代（`tmp/ldpc_prof0.log`，max_iter=1 / iters=1，total=54,237 拍）：scatter 27,455 拍（50.6%）、
  gather 3,031（5.6%）、kernel 5,260（9.7%）、硬判决+flush 6,458（11.9%）；多迭代稳态
  （`tmp/ldpc_prof_after.log`，iter2→3 增量 89,635 拍）：gather 30.1% + scatter 31.2% = 61.3%、kernel 7.4%。
- 收益预估：post 全驻留可消掉 42 层每层的 post gather/scatter，LDPC 窗口 51k 拍中约 20–25k 搬运可省
  （NR 整链约 −15~20k，实际 305,724 拍 / 8.58× → 约 290–286k 拍 / 9.0–9.2×）。
- 容量核算（重要）：16KiB = 4,096 字 < post 4,160 字，仅 post 就差 64 字；还要放本层 msg
  （最大 DEG10×80 = 800 字）+ 常量，实际最小 ≈ 4,160+800+96 ≈ 5,056 字 ≈ 20KiB。
  建议按 **20–24KiB（每 tile 2 bank×160~192 字）** 评估，16KiB 不够。
- 理论尺寸模型：`C_min = max( P×(2·w_page+w_const), S + P×(w_slice+w_const) )`，其中 P=16、
  w_page=64 字、w_slice≤50 字、w_const≈6、S(LDPC post)=4,160 字。代入得流式双缓冲 2,144≈2,048 字=8KiB
  （当前正好）、LDPC 状态驻留 5,056 字=20KiB；PE 数只决定带宽下限（≥P=16 banks），总容量由状态 S 主导：
  P=32/64 时总 SPAD 仍约 20–21KiB，仅每 PE 字数和 bank 深度下降。按现有 64×32 macro 拼装，
  2 bank×160 需 2.5 个 macro，最自然是每 bank 3×64=192 字 → **24KiB 是 macro 对齐后的最小实现**。
- 风险：SPAD 容量/布局属架构变更，影响面积/时序；地址位宽需同步改
  （host_spad_word 6→8 bit、dma_word 12→13 bit、bank 深度 64→160/192），
  需重综合+STA（nangate45/2ns，面积 ≤+5%、fmax ≥500MHz 门禁）；
  SPAD 存储粗估 +40~60k µm²（32 bank 按 fakeram45_64x32 1,240.6 µm²/bank 线性放大）。
- 建议：优先做 **20–24KiB SPAD** 的 macro/面积/时序评估（含 bank 组织与 fmax 影响），不要按 16KiB 立项。

## H-02 AGU 多层描述符/层队列

- 背景：小层每层固定 AGU 配置+轮询+描述符启动开销；AGU 忙但总线仅 40%，属逐层串行延迟而非带宽。
- 收益预估：多层合并（4 层/批，deg≤6 每层 1.9KB）可让 [6] 窗口 69k→50–55k，CGRA 41%→52–56%。
- 风险：AGU/DMA 硬件队列与序列器改动，需 RTL+综合 STA。
- 建议：软件可先做 4 层/批原型（用现有 AGU lane 表）；若受 lane 表 32 项限制再动硬件。

## H-04 FFT4096 单拍事务 burst 化（AGU/布局）

- 背景：LTE CGRA 单 beat 事务 299,520 笔（rd 168,448 + wr 131,072），占 CGRA 事务 99.6%、字节 90.5%；
  WiFi 同样 99.0% 事务 / 90.0% 字节为单 beat。LTE 单 beat 99.6% 来自 FFT4096（tiled FFT4096）
  的 AGU 逐拍搬运；DDR4-3200 Ramulator 重放下 8B 读 avg 69.1 拍 vs 64B 读 19.1 拍，
  8B 写 27.8 拍 vs 64B 写 18.4 拍（8 笔合 1 burst 等效延迟降 12–29×）。
- 地址证据：LTE 单 beat 写每 tile 512×8B 连续（8 次重复），64B 块 2,048；读每 tile 1,024×4B 连续
  （当前 8B@+4 重叠，4 次重复），64B 块 3,216。写已具备 8B 连续 burst 条件；读若实为 4B 需改 arsize=2。
- 现状：AGU CTRL[13] burst 路径按 tile 连续字打包（LDPC post 的 tstep=1/mod=80），FFT4096 的
  tstep=2 复数交错布局不直接兼容；需新增 strided burst 模式或每 tile 连续布局。
- 建议：先做 FFT4096 **写 scatter** burst 原型（低风险），再评估读 gather；同时检查 8B@+4 重叠读是否应改 4B。
- 风险：AGU RTL/微码改动，需重综合+STA；软件布局改动会影响全部 FFT 阶段 golden。

## H-03 FFT64 kernel 首装移入 boot（非硬件）

- 背景：TX/RX FFT64 窗口各含约 8k 拍 `wl_tslice_fft8_spad()`/cmul 首装。
- 方案：在 `wl_state_init`（boot，实际运行口径已排除）预装 FFT 串链。
- 风险：只改善「实际运行」口径会计，不改变含仿真门禁总拍数；需用户确认口径是否允许 boot 预装。
- 建议：若你认可 boot 预装语义，可实施（预计实际运行口径 −7~8k，门禁不变）。


## H-05 CVA6 WT D$ flush 在非零写 B 延迟下失效（硬件/软件一致性，2026-12-29 新发现）

- 背景：DDR 真实化实验给 CPU 写加 ≥1 拍 B 延迟后，LTE 整链 `crc_ok=0`（1 bit 翻转）、
  `wr=2` 时 `crc_ok=0,tb_ok=0`；最小门 `run-wlbench-lte-turbo-cgra` 1 次迭代即可复现 1 bit 错。
  详见 `docs/history/reports/P4.67-DDR-CPU-WRITE-LATENCY-RACE.md`。
- 证据：探针显示第 2 次 `siso_cgra` 调用 fwd 段刚下载的 `s_alpha_c` 行 CPU 读到的是新值（与基准一致），
  但 bwd 段 `llr_range` 读到的 `s_alpha_c` 行与基准全部不同（旧 D$ 行）→ `rt_dcache_flush()`
  （`csrw 0x7c1` 0→1 触发异步 FLUSH）未生效。加 8000 写延迟/4096 读延迟/`fence` 均不修复。
- 影响：真实 DDR 写 B 延迟 6–30 拍，该路径在真机上必现；当前 fast model 只能把 CPU 写按 posted（0 拍）处理。
- 选项：A) CVA6 CSR_DCACHE 重使能阻塞至 flush ack（推荐，仅显式 flush 路径）；B) 增加 flush-busy CSR 位由软件轮询；
  C) 软件绕行（代价大且无完成确认）。
- 风险：改 `third_party/cva6`（csr_regfile/controller）需 patch + 重编 + 重跑三链门；影响面积/时序需重综合。
- 建议：采纳 A 或 B；落地前所有 DDR 口径结果继续标注「CPU 写 posted」。
- **状态更新（2026-12-29）：已解决，但根因与上文判断不同**——不是 D$ flush 竞态，而是 CVA6 WT D$ 写缓冲
  对同址 8B 写的合并（coalescing）把 CGRA `TREG_SPAD_DATA(0x0138)` 自增端口连续写合并丢失
  （trace：init 8 笔只到 6 笔且首字被覆盖，alpha 平移常数 +0xFE5CC）。
  修复 = `cv64a6_imafdc_sv39_config_pkg.sv` 把 `[0, 0x8000_0000)` 配成非幂等区域（自动 `NonIdemPotenceEn=1`），
  wbuffer 对 NI 写串行化不合并；`patch_cva6.py` 已收录。最小 Turbo 门 wr1=base PASS；M 档三链门禁 PASS。
  详见 `docs/history/reports/P4.68-DDR-NI-MMIO-COALESCING-FIX.md`。

## H-04 状态更新（2026-12-29）：写 burst 原型需要 AGU strided-burst RTL

- 复核 `wl_tiled_fft4096.c` + `cgra_top_tiled.sv` burst_scatter（B_AR/B_W/B_B）：现有 CTRL[13]
  路径每拍推进 `g_tl_q/g_th_q += 2`，仅适用于 LDPC post 的连续字布局；FFT4096 每 tile 输出为
  16 个连续 SPAD 字（8 复数）但按 lane 分布在 16 个 tile 上，**不能**用现有 burst 微码直接拼出
  64B 连续写，需要新增 strided burst（源字步长/目标 beat 映射）或改 FFT4096 输出布局。
- 估算（已有 Ramulator 重放）：LTE 写 131,072 笔 8B @27.8 拍 ≈ 3.64M DDR 周期 → 合并为 16,384 笔
  64B @18.4 拍 ≈ 0.30M（串行口径上限，实际可与阵列重叠）；读侧 168,448 笔 8B@+4 重叠 @69.1 拍
  更值得做，但需先确认是否可改 arsize=2/4B（当前为 8B@+4 重复读）。
- **P4.69 DDR-M 实测补强**：LTE `ofdm_modulate` / `ofdm_demodulate` 窗口 AGU 占用 **90.44% / 96.79%**、阵列仅 1.28%/1.37%；WiFi FFT256 窗口 AGU **94.20%**、阵列 1.27%；总线均 ~2.2%。同源码 CPU-only 下 LTE 整链 20,290,447 vs CGRA 15,739,959 = **1.29×**（ideal 口径 12.11×），说明单拍事务等 DDR 延迟已吃掉几乎全部 CGRA 收益。H-04 的 strided-burst 是 DDR-M 口径下最高结构性杠杆，建议立项评估。
- 结论：H-04 实现为 AGU RTL 改动（+ 重综合/STA）；本轮未改 RTL，待排期。

## H-06 tburst/spair scatter 增加 word 起始偏移（dstbase），用于 FFT256 stage1 scatter（2026-12-30 C3）

- 背景：P4.75 把 FFT256 stage1 的 data/W gather 改为 spair（8 lanes×16 beats），stage1 410,368→157,399 拍；
  剩余最大项是 scatter 129,676 拍（stage1 的 82.4%），仍是 16 lanes×16 tiles 单拍 4B（每批 256 笔）。
- 现状能力：tburst/spair 的 SPAD 读写 word 固定为 beat[3:0]（从 word 0 起），无 word 起始偏移；
  stage1 输出在 bank0 word 8..15（re）/ bank1 word 8..15（im），且 s_work 是 4 平面 × 2 batch × 16 tile × 4 words
  布局（每 tile 4 words 不连续），无法用现有 tburst/spair scatter 一次 8B/beat 写完。
- 最小改动：`g_dp_word_new = tburst ? (g_dstbase_q[3:0] + g_dp_beat_q[3:0]) : ...`（spair 同理由 dstbase 提供
  lane 固定 word 的基址），即给 tburst/spair 的 SPAD word 增加 4-bit 起始偏移；不改变现有模式 bit-exact 语义
  （dstbase=0 时逐字不变）。
- 收益预估：stage1 scatter 可拆成 4 个平面 run（每 run 16 tiles×2 beats×8B），129,676→约 8,000 拍，
  stage1 → ~36k，WiFi 整链预期 −9~10%（约 −115k 拍）。
- 风险：AGU RTL 小改（地址加法 + 1 个 4-bit 寄存器），需重综合+STA（面积/频率门限同 P4.74）。
- 建议：若同意，下一轮按 H-06 实施并跑 PPA；不同意则保持 scatter 现状（或走纯软件全链路 tile-major 重构）。

## H-04 状态更新（2026-12-31）：已由编译器规划解决，不需 RTL 改动

- `cgracc/fft4096_xfer.py` 复用 `xfer.plan_pairs` 从 LevelSpec 推导访问表，自动生成 L0–L2 `spair`（8 lanes×tiles beats）与 L3 `tburst`（16 lanes×8 beats）搬运表（`wl_fft4096_xfer_gen.inc`）；配合 `cgracc.layout` 生成的 `wl_tslice_fft8_tw_b3` 布局变体与 W-spair twiddle 区，直接使用现有 AGU `CTRL[13]|CTRL[19]/CTRL[20]` 模式达成 burst，**无需新增 strided-burst RTL**。
- 同树 RTL A/B（DDR-M，`WL_FFT4096_XFER=0/1`）：FFT4096 探针 3,296,999→227,903（14.47×，max_abs=2）；LTE PDSCH 整链 15,813,135→3,536,504（−77.63%，4.47×），`crc_ok=1 tb_ok=1 stub_err=0`；AGU 忙 80.7%→9.0%、AXI 在途事务 81.46%→12.31%。详见 `docs/reports/C4-FFT4096-BURST.md`。
- 结论：**关闭（编译器方案，无 RTL/PPA 变化）**；H-06 仍待批（FFT256 stage1 scatter 无对应软件布局变体）。

## H-07 AGU CTRL[13] lane-major burst 分段按 TILES（解锁小 tiles 组 post burst；2026-12-31 C6）

- 背景：C6 把 tiled LDPC 的 post gather/scatter 对 **tiles==16** 的行组切到 CTRL[13] burst（N648 12/24 组、
  N1296 36/48、N1944 60/72），N648 LDPC AGU 211,161→92,061（−56.40%）、WiFi 整链 901,220→790,279（−12.31%）。
  剩余小 tiles 组（N648 的 11-tile 12 组、N1296 的 6-tile、N1944 的 1-tile）只能用 element 单拍。
- 根因：`cgra_top_tiled.sv` 的 `G_BURST` 分段逻辑写死 16 tiles（`g_bend_init`/`g_t1c`/`g_ovl_*` 用常数
  15/16，不看 `TILES`；`g_bwrap` 用 16 而非 tiles），因此 tiles<16 的组不满足硬件前提。
- 最小改动：把分段上界与回绕阈值从常数 16 改为 `min(16, TILES)`（tiles 寄存器已有；仅 `G_BURST` 路径）。
  `dstbase=0`/tiles=16 时逐字不变。
- 收益预估（模型，未实测）：N648 11-tile 组 ×2 方向 ≈ 3,864 笔单拍（~44k 拍）→ burst ~10k → LDPC 再
  −~35–40k（234k→~195k，WiFi ~750k，−5%）；N1296/N1944 同样受益（rtdesc 门禁 9 job 再快）。
- 风险：AGU RTL 小改，需重综合+STA（面积/频率门限同 P4.74）与三链门禁复跑。
- 建议：可与 H-06 一并排期（都属于 AGU 小改 + 重综合）；不批准则保持现状（element 单拍，正确性无影响）。

## H-06 状态更新（2026-12-31）：已批准并实施完成（关闭）

- 用户批准 H-06 并落地：`cgra_top_tiled.sv` 的 tburst gather 写 word `beat + dstbase[5:0]`、scatter 读 word 起点 `dstbase + beat`（B_AR 预读 `dstbase+1`）；spair 本已含 dstbase；`dstbase=0` 逐字不变。
- 编译器配合：`cgracc.layout` 非仿射映射自动展开小循环 → `wl_tslice_fft4x2_b2`/`wl_tslice_cmul16x8_b2`；`xfer_gen` stage1 scatter tburst 表；`viterbi_xfer` llr spair 表。驱动宏 `WL_FFT256_S1SCT` / `WL_VIT_LLR_SP`（默认开，=0 回退）。
- 同树 A/B（WiFi 11be，DDR-M）：681,734→**514,054（−24.60%）**；Viterbi 284,520→230,715；FFT256+前端 269,394→156,088；bit-exact PASS。PPA：240,927 cells / 362,175.492 µm² / 545.48 MHz（WNS +0.1667 ns，面积 −0.15%、fmax ≥500 ✅）。
- 未做：Viterbi npm tburst（32 项 lane 表容量不足：pm gather 16 + npm 16 已占满，dec/flags 无槽）；留待后续（可评估扩 lane 表或重构 gather/dec 后单独立项）。
- 详见 `docs/reports/C8-H06-DSTBASE.md`。

## H-07 状态更新（2026-12-31）：已批准并实施完成（关闭）

- 用户批准 H-07 并落地：`cgra_top_tiled.sv` 的 lane-major burst（CTRL[13]）分段参数由常数 15/16 改为按 TILES 寄存器（`g_tlast=tiles-1`，`g_bwrap` 加法、`g_bend0` clamp、段切换与预取组 6 处）；`tiles=16` 逐字兼容旧行为；spair/tburst/dpair/const-broadcast 路径不受影响。
- 编译器配合：`cgracc.ldpc_rg` `plan_post`/`post_burst_flags` 前提放宽为 `2<=tiles<=16 && z>=16`（1-tile 组实测 burst 反亏 +6k/迭代，保持 element）；重生成三码长 `grp_post_burst`/`rg_step` 与 `rd_post_burst_n648`（burst 组 24/24、48/48、60/72）。
- 结果：WiFi 11be 同树 A/B 509,869→**431,852（−15.3%）**，tiled LDPC 127,642→**49,625（−61.1%）**，AGU 引擎忙 −27.9%；rtdesc 每迭代 648 −65%、1296 −37%、1944 持平（1-tile element）；bit-exact 全 PASS。PPA：242,145 cells / 363,769.098 µm²（+0.44%）/ 545.01 MHz（WNS +0.1652）。
- 范围注记：NR LDPC 为 BG2/Zc=80 叶核路径（不走行组驱动），H-07 对 NR 整链无收益（C11 报告的 NR 预估 −25~30k 系误判，已修正）。
- 过程修复：`GPCP_RTL/sw/soc/Makefile` 的 `WWIFI_CORE2`/`WWIFI_RGC` 规则补 lane 表头依赖（此前缺失导致表更新后驱动 .o 不重编）。
- 详见 `docs/reports/C12-H07-TILES-BURST.md`。
