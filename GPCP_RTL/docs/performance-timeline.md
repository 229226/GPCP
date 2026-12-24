# 性能时间线：周期数 × 频率（新口径）

> 口径切换说明（2026-12-18，用户指定）：主指标从「周期数」改为
> **执行时间 = cycles / fmax**。fmax 取 nangate45 实际综合（Yosys flat +
> 扇出缓冲修复 + OpenSTA 2ns 约束），不用固定目标频率。
> 判定规则：净时间改善即接受（允许拿频率换周期数）。
> **工具链分界（2026-12-22）**：此前历史数据为 Yosys 0.52+63 / OpenSTA
> 2.0.17；当前及以后为 oss-cad-suite 2026-12-21（Yosys 0.72+34）/
> OpenSTA 3.2.0，见文末「开源 EDA 工具链升级」。

## LDPC 单次译码（Zc=80 / BG2 / 1 iteration）

| commit | 硬件/软件变化 | cells | 面积 µm² | fmax MHz | cycles | 时间 ms |
|---|---|---|---|---|---|---|
| `8725e26` | MAC 内部两级流水（阵列 511→808 旧口径），**尚无 AGU/性能计数器** | 32,374 | 84,010 | **1,061.7** | —¹ | — |
| `75f0adc` | + 性能计数器 + HAL 分核统计 + LDPC 基准 | 40,419 | 100,964 | **1,063.3** | 4,503,080 | **4.235** |
| `223b103` | + AGU 地址生成引擎（串行状态机，小层接入） | 46,997 | 115,371 | **689.5** | 3,521,715 | **5.108** ⚠ |
| `e5ffb38` | + AGU 流水化（gather 2 拍/元素、scatter 3 拍）+ IMEM 自增装载 + 多核常驻 | 47,367 | 115,998 | **538.2** | 892,608 | **1.659** |
| `bea5a7a` | + lane 基址启动（64 位 start 携带 SRC） | 47,496 | ~116,200 | **534.0** | 826,273 | **1.547** |
| `fd4405f` | + ldpc6 四段合一（纯软件，不动 RTL） | 47,496 | ~116,200 | **534.0** | 797,427 | **1.493** |
| `286e831` | + LDPC tiled 调度优化（lane 表常量化/复用、大层直接打包、末轮跳伴随式） | 47,496 | ~116,200 | **534.0** | 611,335 | **1.145** |
| `7f86d96` | + IMEM DMA（拷贝引擎 RAM→IMEM 直写，不再逐槽 MMIO） | 47,919 | 116,959 | **547.7** | 548,425 | **1.001** |
| `d0e1e11` | + 大层中间结果常驻 SPAD（去 `g_big_w` 往返）+ 常量区 16-tile 广播 | 47,819 | 116,906 | **554.3** | **430,705** | **0.777** |
| `171c389` | + 小层/大层 AGU 表常驻批处理 + `ldpc6` 核重写（硬件 MIN，346→160 拍） | 47,819 | 116,906 | **554.3** | **350,043** | **0.631** |
| `c9b26b7` | + 精简 `_spad` 直通桩、AGU 就绪态启动（省预读 busy）、8 字 64 位硬判决打包 | 47,819 | 116,906 | **554.3** | **322,889** | **0.582** |
| 当前 | + AGU 小函数同单元内联（直接 MMIO 寄存器写）+ 小层 msg 表按 deg 缓存 | 47,819 | 116,906 | **554.3** | **310,773** | **0.561** |

¹ `8725e26` 时 LDPC 的 tiled 路径还不存在（42 层尚未上阵列），没有可比的
端到端周期数；它的 fmax 作为「加入 AGU 之前」的硬件基线。

## 关键结论

1. **频率换周期的交易总体是赚的**：相对 `75f0adc`，周期数 **-93.1%**、
   fmax **-47.9%**，净执行时间 **-86.8%**（4.235 → 0.561 ms，7.55×）。
2. **`223b103` 是唯一一次「时间退步」**：周期数当时看是 -21.8%，但 AGU 串行
   状态机把关键路径拖长，fmax 从 1,063 跌到 689（-35%），
   时间反而 **+20.6%**（4.235 → 5.108 ms）。只看周期数的口径会把它误判为进步
   ——这正是引入新指标的直接价值。
3. **两次降频都发生在 AGU 相关改动上**：
   - `223b103`（串行 FSM 接入）：1,063 → 689 MHz；
   - `e5ffb38`（FSM 流水化 + FIFO 解耦）：689 → 538 MHz，但周期数 -74.6%，
     时间由 5.108 → 1.659 ms，是全程最大的一次净收益；
   - `bea5a7a`（lane 基址）：538 → 534 MHz（-0.8%），无实质影响。
4. 面积从 84,010 → 约 116,906 µm²（+39.2%），主要为性能计数器、AGU 与
   IMEM 常驻/冲突驱逐逻辑；相对 7.27× 的时间收益，代价可接受。
5. 2026-12-19 LDPC tiled 调度优化：AGU lane 表改为编译期常量（不再每次
   gather/scatter 在 CPU 上重算/打包）、小层 gather msg→post→kernel→scatter
   复用 post 配置、大层 helper 直接传打包表、末轮跳过伴随式检查；
   797,427 → **611,335 拍**（-23.3%），fmax 不变（纯软件），时间 **1.493 → 1.145 ms**。
6. 2026-12-19 IMEM DMA：拷贝引擎增加 RAM→IMEM 目标（0x0150 bit14），一个
   64-bit AXI beat 直接写一个 IMEM 槽（槽 k → tile k%16、row base+k/16），
   `load_segment` 大段不再由 CPU 逐槽写 0x108。IMEM 装载 **73,407 → 13,803 拍**
   （-81.2%），单次译码 **611,335 → 548,425 拍**（-10.3%）；RTL 重综合后
   47,919 cells / 116,959 µm²、fmax **547.7 MHz**（WNS +0.174ns @2ns），
   时间 **1.145 → 1.001 ms**。
7. 2026-12-19 大层 SPAD 常驻 + 常量广播：DEG8/10 层的 st4/st2/stats/merge/apply
   中间结果按 [A 0..10 / B 40..50 / C 64..70] 常驻每 tile 的 SPAD，去除
   `g_big_w` 的 11/7 字 buffer 往返；tslice 常量区改为 16-tile 广播写
   （0x0130 bit15）。单次译码 **548,425 → 430,705 拍**（-21.5%），
   47,819 cells / 116,906 µm²、fmax **554.3 MHz**（WNS +0.196ns @2ns），
   时间 **1.001 → 0.777 ms**（-22.4%）。
8. 2026-12-19 小层/大层 AGU 表常驻批处理 + `ldpc6` 核重写（纯软件，fmax 不变）：
   - 小层：32 项 lane 表里常驻 msg 表与 post 的 c=0..3 表（c=4 复用 c=0 槽），
     每层只装一次表，5 个 c 仅切 TSTEP + `run_lb`；msg 的 c 偏移折进 SRC。
   - 大层：A/B/C 三块 post/msg 合并为单张 lane 表一次 gather；msg 表常驻
     lane 16..，每 c 只重写 post 表；每 c 的 AGU setup 从 6~9 次降到 1 次。
   - `wl_tslice_ldpc6` 用 `a<b?a:b` 触发硬件 OP_MIN，out_k 用“其余 5 边最小”
     的共享 min 树替代嵌套 if（掩码 select 展开）；微码 **346 → 160 拍**（2 段），
     IMEM 装载随之 5,536→2,560 槽。单次译码 **430,705 → 350,043 拍**（-18.7%），
     array_busy 74,080→38,740，fmax 不变 554.3 MHz，时间 **0.777 → 0.631 ms**。
9. 2026-12-19 主机桩/HAL 直通与硬判决优化（纯软件，fmax 不变）：
   - hostgen 为切片核生成精简 `*_spad` 直通桩：内联常量属主检查 + IMEM 常驻位图
     + `run_row`，不再绕完整桩与 `spad_only` 保存恢复（每次调用省 ~45 拍；
     契约检查器对完整桩/直通桩重复的装载与 run 条目去重）；同步修复 emit stamp
     误用 git HEAD 导致每次提交都触发全量 re-emit 的问题。
   - 新增 `cgracc_target_gather_run_lb_ready`（调用方保证上次已完成，省启动前
     busy 预读）；硬判决改 8 字一打包成 64 位（2 个 int32 符号位并成字节）。
   - 实测单次译码 **350,043 → 322,889 拍**（-7.8%），时间 **0.631 → 0.582 ms**；
     arc 计数不变（38,740），stub_err/sat=0；smoke 7,019,953 拍 PASS。

## 复现

```bash
# 当前 RTL 综合 + STA（nangate45，500 MHz 约束）
make -C GPCP_RTL/syn syn DESIGN=cgra_top_tiled CLK_FREQ_MHZ=500
make -C GPCP_RTL/syn buf DESIGN=cgra_top_tiled CLK_FREQ_MHZ=500
python3 GPCP_RTL/syn/ppa/fix_netlist_concat.py \
    GPCP_RTL/build/syn/cgra_top_tiled-500MHz/cgra_top_tiled.netlist.buf.v
NETLIST=GPCP_RTL/build/syn/cgra_top_tiled-500MHz/cgra_top_tiled.netlist.buf.v \
TOP=cgra_top_tiled PERIOD=2.0 \
LIB=GPCP_RTL/third_party/pdk/nangate45/lib/NangateOpenCellLibrary_typical.lib \
MACRO_LIB=GPCP_RTL/third_party/pdk/nangate45/lib/fakeram45_512x64.lib \
GPCP_RTL/third_party/eda/opensta/bin/sta -no_splash -threads 1 -exit GPCP_RTL/syn/ppa/sta_opensta.tcl

# 周期数
make -C GPCP_RTL/sim/soc run-wlbench-ldpc-perf
```

历史快照（`8725e26`/`75f0adc`/`223b103`/`e5ffb38`）用同一流程测量：把该
commit 的 `cgra_pkg.sv`、`cgra_desc_pkg.sv`、`cgra_pe_p3.sv`、
`spad_bank_bb64.sv`、`cgra_top_tiled.sv` 取到临时目录后跑上述脚本。

## CPU（CVA6 / cpu_top）综合频率

口径：Yosys flat + `insert_buffers.py`（24 fanout，含 escaped-name 修复）+
OpenSTA 2.0.17（2ns 约束），nangate45，pre-layout，存储单独记账。

| 版本 | 关键路径 | cells | 面积 µm² | WNS @2ns | fmax MHz |
|---|---|---:|---:|---:|---:|
| 旧基线（默认 LCU） | 3.787 ns（FPU FMA：`inp_pipe_op_q[1]` → `mid_pipe_sum_q[82]`） | 312,266 | 485,508 | -1.829 | **261.2** |
| Kogge-Stone LCU + 默认 ABC | 2.597 ns（FPU FMA：`inp_pipe_op_q[1]` → `mid_pipe_sum_q[149]`） | 341,741 | 515,334 | -0.636 | **379.4** |

- **+45.3% fmax，面积 +6.1%，cell +9.4%**（261.2 → 379.4 MHz）。
- 基线关键路径的 40+ 级 `NAND3/NOR3` 链实际落在 **FPU FMA** 内部，不是整数 ALU；
  Kogge-Stone 的收益来自 FMA 内的前缀加法器/LZC 逻辑。新的关键路径仍在
  **FPU FMA**：`i_fma.inp_pipe_op_q[1]` → `i_fma.mid_pipe_sum_q[149]`。再往上
  需要 FPU FMA/DivSqrt 微架构优化（FMA 块单改 `NumPipeRegs` 3→6 只有约 3% 收益）。
- 注意：`abc -fast` 只有 188 MHz，不能用于正式 PPA；正式流程必须用默认 ABC
  （`retime,{D},-M,6;dch,-f;map,-p,-M,1,{D},-f;...`），单次 ABC 约 29 分钟。
- 快速迭代：`PRE_ABC_ONLY=1 make -C GPCP_RTL/syn syn DESIGN=cpu_top CLK_FREQ_MHZ=500`
  生成 `cpu_top.pre_abc.il`，再用 `GPCP_RTL/syn/cpu_top_abc.tcl` 只重跑 ABC。

## 2026-12-19 晚：调度器 AGU HAL 内联与 msg 表缓存

纯软件改动（未动 RTL，fmax 保持 554.32 MHz）：

- **AGU 小函数同编译单元内联**：`wl_ldpc_cgra.c` 里 `wl_agu_shape/tstep/load/run`
  直接写 CGRA 窗口 0x400 段寄存器（64 位写：`0x408 TILES/LANES`、`0x410
  MOD/TSTEP`、`0x418 DSTB/TDST`、`0x420+8l lane`、`0x400 CTRL/SRC`），不再
  每次调 `cgracc_target_gather_*` 外部函数（每次搬运几次 MMIO 写 + 函数调用
  开销，几百次搬运累计约 1.3 万拍）。`wl_agu_shape` 按 lanes 缓存，只在
  lanes 变化时写 TILES/TDST。
- **小层 msg 表缓存**：msg 表内容只依赖 `(zero_msg, deg)`（同 deg 的层表
  相同）。`g_small_msg_id` 记录当前槽 0..5 已装的表（-1/0/deg），同表不再
  每层重写 6 条 lane（每层 6×12 拍）；大层入口重写 lane 0..deg-1（post 表）
  时置 -1 失效。多迭代路径（need_msg_out=1）写回真表/切回 msgz 时同步更新。
- 结果：**322,889 → 310,773 拍（-3.75%）**，时间 **0.582 → 0.561 ms**，
  cells/面积/fmax 不变；`stub_err=0`、退出码 0x600D。

### 本轮未采用：小层 A/B 双缓冲 + 内核与 AGU 并行（已回退）

做了一个实验分支：新增 `wl_tslice_ldpc6_b`（数据偏移 58 的内核变体，spad
布局与 A 版不重叠）、hostgen 常量常驻位图+覆盖掩码、小层流水让 scatter 与
下一 c 的 kernel 并行（SPAD 1R1W+多读口允许）。微基准证明 AGU scatter 与
kernel 真并行（`max(263,237)` 拍/次），整解码实测从 310,773 只降到 300,840
（-3.2%，比预期 40k+ 小很多），且第二次调用新路径出现固定 8 个 post 错；
isolate 发现清 host 侧 IMEM/常量位图后恢复，但时间原因未定位到根因，按
“正确性优先”回退该分支（hostgen/wl_tslice/Makefile/cgracc_target.c 全部
还原，wl_ldpc_cgra.c 只保留上述内联+缓存）。

## 2026-12-20：面积/频率口径修正（存储黑盒 + PERF_EN）

旧综合流程（`IMEM_MACRO=0` 且 `SYNTHESIS` 下 `spad_bank_bb64` 为空壳）会删掉
IMEM 数组，让 `inst_q`/`spad_rdata` 变成无驱动 → x；综合把 PE 的译码/执行数据
通路当成 don't-care 折叠。旧记录 "47,819 cells / 116,906 µm² / 554.32 MHz" 是
折叠后的假值（ABC 前 23,308 gates；真实约 194,978 gates）。

修正内容：
- `spad_bank_bb64.sv` 的 `` `ifdef SYNTHESIS `` 分支加 `(* blackbox *)`（只影响
  综合；Verilator 仿真行为不变）；
- `cgra_top_tiled_syn.tcl` 固定 `-DIMEM_MACRO` + `fakeram45_512x64.lib`；
- `PERF_EN`：仿真/bench 默认 1（perf_* 计数器保留）；PPA 综合默认 0
  （tcl 传 `-DPERF_DISABLE`），`PERF_EN=1 make -C syn syn ...` 可综合含 perf 版本。

nangate45（pre-layout；逻辑面积不含存储宏；OpenSTA 2 ns）：

| 版本 | cells | 面积 µm² | 时序 µm² | WNS @2ns | fmax |
|---|---:|---:|---:|---:|---:|
| 旧口径（折叠，作废） | 47,819 | 116,906 | 63,925 | +0.196 | 554.32 |
| 黑盒口径 + perf | 187,650 | 310,831 | 86,389 | -0.052 | 487.30 |
| **黑盒口径，无 perf（正式）** | **190,441** | **298,180** | **75,856** | **+0.133** | **535.67** |

- 关键路径（无 perf）：DFFR_X1 → … → DFFR_X1，1.867 ns。
- 存储另计：IMEM 16×17,301 = 276,823 µm²；SPAD 32 个 64×32 bank 若按
  fakeram45_64x32（1,240.6 µm²/个）估 ≈39,700 µm²（3 读口需读口复制，仅量级）。
- LDPC：310,773 拍 / 535.67 MHz ≈ **0.580 ms**（旧假口径 0.561 ms）；
  smoke 296/296 PASS（stub_err=0）；perf 裁剪净省 12.7k µm²（-4.1%）、
  fmax +48.4 MHz（+9.9%，1,980 个计数器 DFF 与递增/读 mux 不再压时序）。
- PERF_EN=0 时 perf 读窗口（0x100..）读回 0，仿真/bench 不受影响。

## 2026-12-20：LDPC 加速比与周期账本（同平台 CVA6 对照）

新增 `sw/soc/bench/wlbench_ldpc_cpu.c`：与 `wlbench_ldpc_perf.c` 完全同负载
（Zc=80、BG2、1 次迭代、layered min-sum、同确定性 LLR），但译码走 wlbench 的
纯 C `wl_ldpc_decode()`，在同一 CVA6 SoC 仿真里用 rdcycle 计时。

| 项 | 数值 |
|---|---:|
| CPU-only 译码（CVA6） | 4,065,440 拍 |
| tiled CGRA 全流程（含 host/DMA/AGU） | 310,773 拍 |
| **周期加速比（同频）** | **13.08×** |
| CPU@379.4 / CGRA@535.67 的时间加速比 | **18.47×**（10.72 ms vs 0.580 ms） |
| 其中 array_busy | 38,740 拍（12.5%） |
| CPU / host 时间 | 259,545 拍（83.5%） |
| DMA busy | 13,033 拍（4.2%） |

- HAL 细分：`cyc_run` 51,902（320 次 run，平均 162 拍/次 = 121 阵列 + 41 启动）、
  `cyc_imem` 13,943（9,824 槽 / 10 次装载）、`cyc_up` 11,650（708 字 MMIO /
  131 次）；其余约 182k 拍是 host C 代码（每层/每 c 的调度与 AGU 表计算）。
- 阵列指令构成：ALU 58.6% / LD 22.2% / ST 18.9%；每 PE 活跃 / array_busy 99.76%。
- 上限：若 host 与 DMA 开销归零，38,740 拍阵列对应 4.07M/38.7k ≈ **105×**
  （同频周期比）——全流程加速比的瓶颈在 host 编排，不在阵列算力。
- 复现：`make -C GPCP_RTL/sim/soc run-wlbench-ldpc-cpu`（纯 CPU 对照）与
  `run-wlbench-ldpc-perf`（CGRA）。

## 2026-12-20：LDPC 分阶段 profile（rdcycle 打点）

`wlbench_ldpc_prof.c` + `-DWL_LDPC_PROFILE=1`（独立 `BUILD=build/sw_ldpc_prof`，
不污染正式产物；打点版总 316,581 拍 vs 正常 310,773，差 ~1.9% 为 rdcycle 开销）：

| 阶段 | 拍数 | 占比 |
|---|---:|---:|
| gather（AGU gather 等待） | 89,233 | 28.2% |
| 阵列 kernel 等待 | 88,456 | 27.9% |
| scatter（AGU scatter 等待） | 67,620 | 21.4% |
| 层外 host（LLR 拷贝/硬判决/dcache flush） | 36,045 | 11.4% |
| AGU lane 表装载 | 16,180 | 5.1% |
| 层内 host（地址计算/循环） | 14,630 | 4.6% |

- **AGU 搬运（gather + scatter）= 156.9k 拍（49.5%）是第一瓶颈**；阵列 kernel
  等待 88.5k（其中 array_busy 38.7k，320 次调用的启动/轮询开销约 50k）。
- host C 代码实际只有约 51k 拍（层内 + 层外，16%）；此前按 HAL 账本推断的
  “CPU 83.5%”主要是 CPU 在轮询等待 AGU/阵列，不是纯计算。
- 下一步优先级：AGU 流水化 / 合并 burst（-50~80k）→ 减少 run 次数 / 桩开销
  （-30k）→ 层外 host（-20k）→ 微码 LD/ST（-5~10k）。
- 复现：`make -C GPCP_RTL/sim/soc run-wlbench-ldpc-prof`。

## 2026-12-20：AGU scatter 读侧 3→2 拍（RTL）

`cgra_top_tiled.sv`：scatter 读侧原为 `SC_R_SET → SC_R_WAIT → SC_R_CAP` 三拍，
改为 SET 拍组合给出 SPAD 读地址（`g_rd_word_c` 直接选 `g_dword`），WAIT 拍数据
有效即推 FIFO，去掉 CAP 拍（2 拍/元素）。改动约 10 行，面积 +559 µm²（+0.19%）。

| 指标 | 改前 | 改后 |
|---|---:|---:|
| LDPC cycles（1 iter） | 310,773 | **308,873（-0.61%）** |
| fmax（OpenSTA 2ns） | 535.67 MHz | **542.15 MHz（+1.21%）** |
| 单次译码时间 | 0.580 ms | **0.570 ms（-1.8%）** |
| 面积 | 298,180 µm² | 298,739 µm²（+0.19%） |

- smoke 296/296 PASS（stub_err=0）。
- 收益小于预期（scatter 67.6k 只降到约 65.7k）：scatter 的瓶颈在**写侧 AXI
  单 beat 事务**（每元素 AW→W→B 三拍、64-bit 总线只写 32-bit），不是读侧状态机。
  要再压需做 **64-bit 打包/多 beat burst**（每 beat 两个 SPAD word）或换线性 DMA。
- 复现：`make -C GPCP_RTL/syn syn DESIGN=cgra_top_tiled` + `buf` + OpenSTA（见上）。

### 追加：删除 init 的整片 D$ flush（软件，2026-12-20）

CPU 侧 LLR init 后原调用 `rt_dcache_flush()`（32 KiB D$ ≈ 4k 拍）。CVA6 D$ 是 WT
写穿，CPU 写已到 RAM，只需 `fence` 排空 store buffer；删除后 **308,873 → 306,080
拍（-0.90%）**，fmax 不变（542.15 MHz），时间 0.570 → **0.565 ms**；smoke
296/296 PASS。profile 也细分为 init / 硬判决+flush 子桶（见
`run-wlbench-ldpc-prof`：init 14.1k→约 11k、硬判决+flush 21.1k）。

### 软件微优化：AGU 表装载展开 + 硬判决 2× 展开（2026-12-20）

- `wl_agu_load` 对 n=6/8/10 分支展开为连续 64-bit MMIO 写，去掉循环开销；
- 硬判决循环每迭代处理 16 个 int32（8 个 64-bit 输入 → 2 个 64-bit 输出），
  指针步进替代下标乘法。
- 实测 **306,080 → 305,566 拍（-0.17%）**，smoke 296/296 PASS；收益远低于预期，
  说明 -O2 已基本展开，AGU 表装载/硬判决的剩余成本主要是 MMIO/ALU 本身。

## 2026-12-20：AGU gather AR 预取 + const 16-tile 广播（RTL）

`cgra_top_tiled.sv` + `gpcp_soc.sv` + `wl_ldpc_cgra.c`：把 gather 的非 const
元素从 2 拍/元素压到 1 拍/元素，并把首迭代全 const 的 msg gather 改成 16-tile
广播写。

1. **Gather AR 预取**：当前元素等 R 时，AGU 用下一 (tile,lane) 的源地址发下一
   个 AR；`gpcp_soc.sv` 的 CGRA AXI slave 增加 1 项读地址队列，允许在 A_RD 期间
   接收下一笔 AR，单 beat 结束时直接 bypass 启动下一笔，消除 A_IDLE 气泡。
2. **lane 表寄存化**：32×64-bit lane 表打包为 `g_lane[]`，`g_lane_q/g_lane_n`
   寄存当前/下一 lane 表项；最后一个 lane/tile 的索引在 start 时锁存
   (`g_lend_q/g_tend_q`)，运行期只做等值比较，避免 `g_li_q` 索引 mux 进入关键路径。
3. **const gather 广播**：CTRL[12]=1 时 AGU const lane 一次写全部 16 个 tile
   (`dma_we_oh=16'hFFFF`)；首迭代 zero-msg gather 用 `wl_agu_run_bcast`，
   从 16 tile × lane 拍降到 lane 拍。

| 指标 | 改前（305,566 拍基线） | 改后 |
|---|---:|---:|
| LDPC cycles（1 iter） | 305,566 | **275,326（-9.90%）** |
| OpenSTA fmax @2ns | 542.15 MHz | **502.35 MHz（-7.34%）** |
| 单次译码时间 | 0.5636 ms | **0.5481 ms（-2.76%）** |
| 面积 | 298,739 µm² | 309,719 µm²（+3.68%） |
| cells | 190,441 | 198,962 |

- profile：gather 89.2k → **57.6k 拍（-35.4%）**；总 profile 282.5k（含打点开销）。
- 同平台加速比更新：CPU-only 4,065,440 拍 / 275,326 拍 = **14.77× 同频**；
  CPU@379.4 / CGRA@502.35 时间加速比 **19.55×**（10.72 ms vs 0.548 ms）。
- smoke 296/296 逐字一致、stub_err=0；LDPC 275,326 拍、stub_err=0。
- 注意第一版直接复制 `ti*tstep` 乘法器做下一地址，fmax 掉到 427.65 MHz；
  改为相对 `g_saddr` 差值 + 寄存 lane 表后才恢复到 502 MHz。面积增加主要来自
  128 个 lane 表预取寄存器和 64-bit lane 表打包 mux。

### 增量：SPAD 广播自增 + init 拷贝 16× 展开（2026-12-20）

- `gpcp_soc.sv`：`0x130` bit14 打开 SPAD local word 自增；`cgracc_target_upload_bcast`
  改为“一次选择 + 连续写数据”，`cyc_up` **11,759 → 9,649 拍（-17.9%）**。
- `wl_ldpc_cgra.c`：LLR init 拷贝从 4×uint64 展开到 16×uint64。
- 结果：**275,326 → 271,889 拍（-1.25%）**，fmax 不变 **502.35 MHz**（CGRA 顶层
  未改，fmax 沿用 309,719 µm² 的版本）；时间 **548.1 → 541.2 µs（-1.25%）**。
- smoke 296/296 PASS、stub_err=0。累计相对 305,566 拍基线：**-11.02% 拍**，
  时间 563.6 → 541.2 µs（**-3.97%**）。
- 注意：第一次广播自增在 0x138 写脉冲前就递增地址，导致字偏移，smoke 295/296
  （word[242]）失败；改为在 `t_spad_we` 写脉冲拍之后递增后修复。

## 2026-12-20：SoC AXI 给 CGRA 优先（CPU 让总线）

`gpcp_soc.sv`：CGRA 有在途/待发 AXI 请求（`cg_arvalid/cg_awvalid/cg_wvalid`
或 `astate != A_IDLE`）时，CPU 暂缓接收新请求（`ar_accept/aw_accept` 屏蔽）。
之前 CPU 的 AGU 轮询/取指会不断插入总线，gather/scatter 每拍都被打断；
让 CGRA 连续完成一笔 burst 后：

- **271,889 → 259,977 拍（-4.38%）**，fmax 不变 **502.35 MHz**（只改 SoC
  仲裁，CGRA 顶层 RTL 未变）；单次译码 **517.5 µs**（vs 上版 541.2 µs，**-4.38%**）。
- profile：gather 57.7k→55.2k，scatter 67.6k→60.5k，kernel 86.1k→83.8k；
  total profile 280.1k→268.3k。
- smoke 296/296 PASS，stub_err=0。
- 累计相对 305,566 拍基线：**-14.9% 拍、-8.18% 时间**。

## 2026-12-20：post gather lane-major burst（AR 事务 -58%，253.9k）

在 259,977 拍基线（15ba354）上重新实现 post gather 的 lane-major burst，并用
新增的 perf[62] `agu_ar`（AGU 发起的 AXI AR 握手计数）直接验证 AR 事务数。

- **RTL**（`cgra_top_tiled.sv`）：AGU 新增 `G_BURST`（CTRL[13]）：每个非 const
  lane 一次 `arsize=2`、`arlen=15` 的 16-beat AXI 读（16 个连续 32-bit word），
  R beat 依次写 tile 0..15 的同一 dst word；const lane 在 B_AR 拍一次 16-tile
  广播写（1 拍，替代普通模式 16 拍）；`g_ti_q` 复用为 beat 号。perf[62]
  `agu_ar` 统计 `g_busy && arvalid && arready`。
- **SoC**（`gpcp_soc.sv`）：AXI slave 支持 `arsize=2` 读（`a_size_q`，数据按
  `a_addr_q[2]` 选 64-bit RAM word 的高低半、地址步长 4B）；`cg_arsize` 从 CGRA
  接入，1 项读地址队列保存 `a_q_size`。
- **host**（`wl_ldpc_cgra.c` + `gen_ldpc_lanes.py`）：`g_small_post_burst` /
  `g_big_post_burst` 由生成器按 `shift+16<=80`（mod=80、tstep=1 不跨边界）预生成
  （实际使用 137/210 张表可 burst）；不可 burst 的表继续普通 per-element gather。
  控制位编进 `lane_base` 参数空闲高位：bit6→CTRL[12]（bcast）、bit7→CTRL[13]
  （burst），`wl_agu_run_flags` 去掉 flags 参数/掩码（66B，比基线 76B 更短），
  `wl_agu_run` 为纯尾跳转。调用点只多一次 `lbu + or`。

| 指标 | 改前（15ba354） | 改后 | 变化 |
|---|---:|---:|---:|
| AGU AR 事务数 (perf 62) | 15,760 | **6,580** | **-58.2%** |
| AXI AR+AW 总事务 (perf 61) | 31,837 | **22,657** | **-28.8%** |
| LDPC cycles（1 iter） | 259,977 | **253,893** | **-2.34%** |
| OpenSTA fmax @2ns | 502.35 MHz | **507.14 MHz** | +0.95% |
| 单次译码时间 | 517.5 µs | **500.6 µs** | **-3.26%** |
| 面积 | 309,719 µm² | 309,952 µm² | +0.08% |
| cells | 198,962 | 199,415 | +453 |

- 验证：tiled smoke 296/296 逐字一致 PASS、stub_err=0（burst 版）；LDPC 基准
  253,893 拍、stub_err=0、退出码 0x600D。
- 关键教训（host 侧对每调用几条指令极敏感）：同代码只改 `.rodata` 标志表的
  A/B 显示 burst 本身省 5,981 拍（265,169→259,188）；但最初把标志作为第 4 个
  args/谓词传入时，`wl_agu_run_flags` 每次调用多 6 条移位/或指令（840 次调用）
  几乎吃光收益（净 -345）。改用 lane_base 高位编码后拿到完整 -6,084 拍。
  另：单表探针实测 deg4/deg3 小层表 burst 省 42~58 拍/表，deg6 基本持平，
  deg8/10 大层 +12 拍/表（大层无 const padding，仅多 1 拍 AR/ lane）。
- 同平台加速比：CPU-only 4,065,440 拍 vs CGRA 253,893 拍 = **16.01× 同频**；
  按各自 fmax 时间加速比 **21.40×**（10.72 vs 0.501 ms）。

## 2026-12-20：scatter post lane-major burst（253.9k → 236.4k，465.7 µs）

与 gather burst 对称，给 scatter 写侧加 lane-major 16-beat AXI 写 burst：

- **RTL**（`cgra_top_tiled.sv`）：`G_BURST` 在 `dir=1` 时走写 burst：每个非 const
  lane 一次 `awsize=2`、`awlen=15` 的 16-beat 写（tile 0..15 同一 dst word）。
  W beat 数据直接从 SPAD 流式读出（B_W 每拍发一拍、同时把读地址按 `tdst` 累加，
  `wready=0` 时保持地址），用锁存字 `g_rd_word_q` 选择 bank 寄存输出（本拍数据属于
  上一拍地址）；32-bit beat 放在地址对应的字节 lane（`wstrb=0F/F0`）。读地址不走
  `ti*tdst` 乘法器（B_AR 用 `dstbase+lane_dst`，B_W 累加），避免乘法链进入 D 端。
- **SoC**（`gpcp_soc.sv`）：AXI slave 支持 `awsize=2` 写（`a_wsize_q`，地址步长 4B，
  按字节 strobe 写 RAM）；`cg_awsize` 从 CGRA 接入。
- **host**（`wl_ldpc_cgra.c`）：`WL_POST_SCAT` 复用 `g_*_post_burst` 标志表
  （137/210 张可 burst 表，与 gather 相同）。

| 指标 | 改前（0ed0043） | 改后 | 变化 |
|---|---:|---:|---:|
| LDPC cycles（1 iter） | 253,893 | **236,403** | **-6.89%** |
| scatter（profile） | 57,597 | **41,278** | **-28.3%** |
| AXI AR+AW 总事务 (perf 61) | 22,657 | **13,477** | **-40.5%** |
| OpenSTA fmax @2ns | 507.14 MHz | **507.62 MHz** | +0.09% |
| 单次译码时间 | 500.6 µs | **465.7 µs** | **-6.98%** |
| 面积 | 309,952 µm² | 311,760 µm² | +0.58% |
| cells | 199,415 | 200,482 | +1,067 |

- 验证：tiled smoke 296/296 逐字一致 PASS、stub_err=0；LDPC 基准 236,403 拍、
  stub_err=0、退出码 0x600D。
- 调试中修掉的两个真问题：① `g_burst_const` 未排除 dir=1，scatter burst 的 const
  padding lane 误触发 SPAD 广播写（smoke 295/296 word[242]）；② 32-bit W beat 需
  按 AXI 语义放在地址对应的 lane 组（`wstrb 0F/F0`），且 SPAD 读数据是寄存输出，
  tile/bank 选择必须用上一拍锁存的地址字，否则第二个 tile 起数据错位。
- 同平台加速比：CPU-only 4,065,440 拍 vs CGRA 236,403 拍 = **17.20× 同频**；
  按各自 fmax 时间加速比 **23.01×**（10.72 vs 0.466 ms）。

## 2026-12-20：常量池重定位 + 常驻位图（236.4k → 226.8k，-9.6k）

LDPC 大层 8 个切片核的 SPAD 常量池原本都落在数据块后面的空洞里（A 族
11..16、B 族 51..56、C 族 71..76），不同核在同一地址放不同常量，所以每次
换核（每 c 8 个核交替）都要重传常量：一迭代 131 次 upload ≈ 9.0k 拍。

- **微码常量池重定位**：`cgracc/cgracc/tiled_big.py` 在 emit 后改写
  `kernels.h` 里 8 个核的直接寻址 LD/ST imm，把常量池搬到 bank1 空闲区
  80..121（互不重叠、也不与 A/B/C 数据块和 ldpc6 常量区冲突）；hostgen 的
  常量数组/上传基址同步改为新基址。`CGRACC_TILED_BIG_CHAIN=1` 只在 tiled
  emit 口径打开（`GPCP_RTL/sw/soc/Makefile` 的 `WLKB_EMIT_ENV`）。
- **常量常驻位图**：`wl_tslice_ldpc6` + 8 个大层核共用
  `cgracc_const_loaded`（互不冲突，上传一次长期有效）；任何完整桩/非白名单
  核或 `cgracc_spad_invalidate*` 都会清 0，避免被别的核常量/动态区覆盖。
- **结果**：131 次常量重传 → 9 次；cyc_up 9,008 → 743；总周期
  236,403 → **226,792**（-4.07%）；smoke 296/296 PASS、stub_err=0；
  无 RTL 改动，fmax 仍 507.62 MHz；时间 465.7 → 446.8 µs。

## 2026-12-20：大层 8 核微码链合并（226.8k → 217.1k，-9.7k）

常量池搬到互不重叠区之后，8 个核的微码区间（固定 IMEM 基址分区）可以按
`st4_b → st2_c → st4 → merge_ab → merge_abc → ap4 → ap4_b → ap2_c` 串成一条
链，一次 `run_row(0, 454)` 连续跑完（每 c 的 8 次 run → 1 次，110 次 run 调用
/轮询消失）：

- **微码跳转**：`tiled_big.patch_kernels_h(chain=True)` 给前 7 个核最后一行的
  40-bit 指令置 `jmp`（bit34）+ `jtgt`（bits 45:35）= 链上下一个核的基址行
  （`st4_b@0 → st2_c@66 → st4@424 → merge_ab@333 → merge_abc@359 → ap4@92 →
  ap4_b@187 → ap2_c@282`），首核在 base row 0，总计 454 拍，不越 512 行。
  链序满足依赖且不用重排 IMEM 固定分区。
- **DEG8 跑同一条 8 核链**：DEG8 的 C 块原本空着，若直接跑 st2_c/merge_abc
  会用垃圾统计破坏 A/B 结果。`gen_ldpc_lanes.py` 给 DEG8 的 post/msg 表各加
  2 条 const lane（post=32000, msg=0 → dst 64..67），st2_c 算出
  (min1=32000, min2=32000, sign=0) = merge_abc 的恒等元，于是 DEG8 也跑全 8
  核而 A/B 结果不变。`wl_tiled_layer_big` 统一 `wl_agu_shape(10)` + 一次
  `wl_tslice_ldpcbig_spad()`。代价：DEG8 每 c 多 106 拍阵列（20 c 共 +1.1k）。
- **链桩**：hostgen 生成 `wl_tslice_ldpcbig_spad()`：8 个 `STAT_CALL` + 一次
  const 掩码检查（不全则调 8 个 prime）+ 一次 IMEM 掩码检查（缺则按原冲突
  掩码逐个装）+ 一次 `run_row(0, 454)`；`check_stub_contract.py` 识别
  `CHAIN-ROOT` 标记并校验成员/拍数/起始行。
- **结果**：总周期 226,792 → **217,076**（M1+M2 相对 236,403 共 **-8.18%**）；
  array_runs 320 → 210（大层 130 → 20）；smoke 296/296 PASS、stub_err=0；
  cgracc pytest 与基线一致（11 failed + 203 passed + 98 subtests）。
  profile（含 M1+M2）：kernel 84,211→68,144、gather 49,557→49,153、
  scatter 41,278→41,156、AGU load 13,388→13,144、层内 host 14,739→14,453。
- 无 RTL 改动：fmax 仍 **507.62 MHz**（OpenSTA @2ns），面积 311,760 µm²；
  单次译码 465.7 → **427.6 µs**（-8.18%）。
- 同平台加速比：CPU-only 4,065,440 拍 vs CGRA 217,076 拍 = **18.73× 同频**；
  按各自 fmax 时间加速比 **25.06×**（10.72 vs 0.428 ms）。

## 2026-12-20：RTL 动态 per-lane burst 分段 + init16 成组拷贝（217.1k → 200.6k，396.6 µs）

之前 burst 只对 `shift+16<=80`（不跨 mod 80）的表启用（137/210 张），其余 73 张
post 表退回逐元素 gather/scatter（AR/AW 事务多）。现在 RTL 在 burst 状态机里
按 lane 动态分段，所有 post 表都走 burst：

- **RTL（`cgra_top_tiled.sv`）**：新增 `g_bend_q[4:0]`（当前段末 tile）、`g_seg2_q`
  （本 lane 是否还有第二段）。组合逻辑：
  `g_bwrap = (mod>=16) && (shift+16>mod)`（post 表 tstep=1/mod=80 下 16 个 tile
  的源地址最多跨一次 mod 边界），`g_bend_init = bwrap ? (mod-shift-1) : 15`；
  AXI `arlen/awlen = g_barlen = (ti==0) ? bend_init : (15-ti)`，`wlast = (ti==bend_q)`。
  跨 mod 时拆两段：tile 0..bend（地址 `shift..mod-1`）发一笔，再 tile bend+1..15
  （地址回绕 `0..`）发第二笔；B_AR 按 `ti==0` 装 `bend/seg2`，否则装 `15/0`。
  - gather R beat 写各 tile 同 dst 不变；第二段 B_AR 的 `g_rd_word_c` 用
    `(ti==0) ? dword0 : rd_word_q` 保持 SPAD 读地址连续累加。
  - scatter W 侧 SPAD 读地址继续按 tile 累加（`g_sb_next = rd_word_q + tdst`），
    AXI 地址回绕只影响 `g_saddr`；B_B 收到 bvalid 后若 `g_seg2_q` 则 ti+1 回 B_AR
    发第二笔写。
- **host（`wl_ldpc_cgra.c`）**：`WL_POST_GATHER/WL_POST_SCAT` 去掉 flags 参数，
  固定 `|0x80`（bit7→CTRL[13] 全表 burst）；不再查 `g_*_post_burst` 标志表
  （生成器仍产出，暂留未删）。init 拷贝改成先连续取 16 个 uint64 再成组写回
  （避免 ld→sd 成对调度时后 load 等前 store 的数据依赖），init 桶省 ~1.9k 拍。
- **结果**：总周期 217,076 → **200,551**（-16,525，**-7.61%**）；
  `agu_ar` 6,580 → **1,082**（-83.6%，所有 post 表全 burst）。
  profile（M2 → 本次，total 226,420 → 209,850）：scatter 41,156→**30,304**
  （-10,852）、gather 49,153→**46,242**（-2,911）、init 13,710→**11,785**
  （-1,925）、kernel 68,144→67,862（-282）、AGU load 13,144→12,943、
  层内 host 14,453→14,082、硬判决+flush 21,694。
- **综合/STA（nangate45, 2ns, PERF_DISABLE）**：cells 200,482 → 201,516；
  面积 311,760 → **312,711.7 µm²**（+0.31%）；WNS +0.030 → **+0.0226 ns**；
  fmax 507.62 → **505.70 MHz**（-0.38%）。
- 验证：tiled smoke 18 核契约 PASS、296/296 逐字一致、exit 0x600D、
  stub_err=0；LDPC 基准 200,551 拍。
- 按主指标时间：427.6 → **396.6 µs**（**-7.25%** 净时间改善，cycles -7.61% 抵消
  fmax -0.38%）；同平台加速比 CPU 4,065,440 拍 vs CGRA 200,551 拍 =
  **20.27× 同频** / **27.02× 时间**（10.72 vs 0.397 ms）。

## 2026-12-20：AGU host helper 强制内联（200.6k → 188.1k，371.9 µs，-6.23%）

WCC core 为弱符号替换统一加了 `-fno-inline`，导致 `wl_ldpc_cgra.c` 里本意
“直接内联绕过 HAL 跨 TU 调用”的 static inline helper（`wl_agu_shape/tstep/
load/run/run_flags/run_bcast`）全被编译成真正的函数调用：每次 run 嵌套 2~3 层
call/ret + 寄存器保存，几百次搬运累计上万拍。给这些 helper（及 profile 用的
`wl_prof_rd`）加 `__attribute__((always_inline))`（文件顶部 `WL_AI` 宏）：

- **改动**：仅 `wlbench_cgra/core/wl_ldpc_cgra.c` 一行宏 + 7 个函数标记，
  不改算法、不改 RTL。
- **结果**：总周期 200,551 → **188,059**（-12,492，**-6.23%**）；
  无 RTL 改动，fmax 仍 505.70 MHz（WNS +0.0226 ns，面积 312,711.7 µm²）；
  单次译码时间 396.6 → **371.9 µs**（**-6.23%**）。
- **profile（total 209,850 → 191,242）**：gather 46,242→**38,400**（-7,842）、
  scatter 30,304→**25,730**（-4,574）、AGU load 12,943→**9,668**（-3,275）、
  层内 host 14,082→**11,529**（-2,553）、kernel 67,862→66,885、
  init 11,785→11,528、硬判决+flush 21,694→22,981（代码布局/缓存抖动）。
- 验证：tiled smoke 18 核契约 PASS、296/296 逐字一致、exit 0x600D、
  stub_err=0；LDPC 基准 188,059 拍。
- 同平台加速比：CPU 4,065,440 拍 vs CGRA 188,059 拍 = **21.62× 同频** /
  **28.81× 时间**（10.72 vs 0.372 ms）。
- 同期试过并回退：① 首迭代跳过 `rt_dcache_flush`（WT 写不分配+64B 对齐
  g_post_cgra）：200,801 拍无收益（flush 开销很小，+250 为布局噪声）；
  ② init 用拷贝引擎 DMA 做 RAM→SPAD→RAM 整块复制：194,648 拍更慢
  （6 次 DMA + 轮询开销 > CPU 64-bit 成组拷贝的 11.5k）。

## 2026-12-20：AGU burst 改 64-bit beat 打包（188.1k → 172.8k，335.3 µs，-9.8%）

post gather/scatter 的 AXI burst 原为 arsize=2（32-bit beat，每拍 1 个字）。
把段内连续源字按 8 字节对齐成 64-bit beat（arsize=3/awsize=3），一拍搬两个
相邻 tile 的字：

- **RTL（`cgra_top_tiled.sv`）**：
  - 分段/拍数组合逻辑重写：`p0 = g_sword[0]`（段首字地址奇偶）、
    `t1c = ti==0 ? bend_init : 15`、`lenc = (t1c - ti + p0) >> 1`（总拍数）、
    `g_barlen = lenc`。新增 `g_tl_q/g_th_q`（当前 beat 低/高字所属 tile，16=
    该半无效）、`g_t1_q`（段末 tile）。
  - gather B_AR：按 `p0` 装 `tl/th`（奇段首拍低半无效，th=ti）；B_R 每拍按
    `g_lastbeat`（下一低字 > t1）推进：`tl_valid` 时 `tl/th += 2`，否则
    `tl = th+1, th += 2`；段末按 `g_seg2_q` 回 B_AR（`ti = bend_q+1`）。
  - scatter B_W 同步用 `g_tl_q/g_th_q` 推进；`m_axi_wdata = {pair_hi, pair_lo}`，
    `pair_lo/hi = tile_dma_rd[tl/th]`（所有 tile 共享同一局部字地址，16 个 tile
    并行输出），`wstrb = {{4{g_th_valid}}, {4{g_tl_valid}}}`，
    `wlast = g_lastbeat`。`m_axi_awaddr/araddr = {g_sword[29:1], 3'b000}`。
  - gather 写 SPAD：`g_burst_pair` 时 `dma_we_oh` 同时置 tl/th 两位，写数据
    高字用 `host_dma_data_hi = m_axi_rdata[63:32]`（per-tile 用 `th_sel_tile`
    选高半）。
  - 约束：`tdst[6:0] == 0`（LDPC 固定 128），保证各 tile 局部字地址一致。
- **host**：无需改动（`WL_POST_GATHER/SCAT` 仍 `|0x80` 走 burst）。
- **结果**：总周期 188,059 → **172,779**（-15,280，**-8.13%**）；
  `agu_ar` 1,082 不变；profile（total 191,242 → 175,962）：gather
  38,400→**30,760**（-7,640）、scatter 25,730→**18,090**（-7,640）、
  kernel 66,885、host 11,529、init 11,528、硬判决+flush 22,981、AGU load 9,668。
- **综合/STA（nangate45, 2ns, PERF_DISABLE）**：cells 204,826；面积
  312,711.7 → **317,360.1 µm²**（+1.49%）；WNS +0.0226 → **+0.0593 ns**；
  fmax 505.70 → **515.27 MHz**（+1.89%）。
- 验证：tiled smoke 18 核契约 PASS、296/296 逐字一致、exit 0x600D、
  stub_err=0；tiled conformance 8 passed/0 failed/4 skipped；cgracc pytest
  11 failed（基线）+ 203 passed + 98 subtests。
- 按主指标时间：371.9 → **335.3 µs**（**-9.83%** 净时间改善，cycles -8.13%
  + fmax +1.89%）；同平台加速比 CPU 4,065,440 拍 vs CGRA 172,779 拍 =
  **23.53× 同频** / **31.96× 时间**（10.72 vs 0.335 ms）。

## 2026-12-20：硬判决改逐字节 sb（172.8k → 166.7k，323.6 µs，-3.49%）

硬判决原来把 8 个 64-bit 输入（16 个 int32）的符号位"摊开"拼成两个 64-bit
输出字：每字要 `(x | (x>>24)) & 0x101` 才能把 bit32 的符号挪到 bit8，再按
16/32/48 移位合并，循环体 61 条指令 / 16 元素。

改成"符号位直接按字节存"：`(w >> 31) & 1` 与 `(w >> 63) & 1` 各一条指令
（`srliw 31` / `srli 63`），后面直接 `sb`。CVA6 是单发射顺序核，硬判决本来就
是 1 IPC 指令受限，指令数即拍数：

- **改动**：仅 `wlbench_cgra/core/wl_ldpc_cgra.c` 的硬判决块；去掉 8/4 字节
  对齐的两级回退（`sb` 不要求 cw 对齐，只要求 `g_post_cgra` 8 字节对齐，
  该数组本就 `aligned(8)`），保留非对齐标量回退。
- **指令数**：61 → **43** 条 / 16 元素（8 ld + 16 srl + 16 sb + 3 循环）。
- **结果**：172,779 → **166,740** 拍（**-6,039，-3.49%**），stub_err=0、
  exit 0x600D；profile（total 175,962 → 169,294）：硬判决+flush
  22,981 → **16,981**（-6,000），其余桶不变（布局噪声 ±100）。
- 无 RTL 改动，fmax 沿用 **515.27 MHz**、面积 317,360.1 µm² 不变。
- 按主指标时间：335.3 → **323.6 µs**（**-3.49%**）；同平台加速比
  CPU 4,065,440 拍 vs CGRA 166,740 拍 = **24.38× 同频** / **33.13× 时间**
  （10.72 vs 0.324 ms）。
- 验证：tiled smoke 18 核契约 PASS、**296/296 逐字一致**（硬判决输出 cw 被
  smoke 逐字比对，这是本次改动正确性的硬证据）、exit 0x600D、stub_err=0；
  tiled conformance 8 passed/0 failed/4 skipped；cgracc pytest 11 failed
  （基线）+ 203 passed + 98 subtests。
- 备注（研究阶段踩过的坑）：曾试过"64-bit SWAR 直拼"（`x0 | x1<<16 | ...`）
  得到 166,577 拍，但语义错误——`(p>>31)&0x0000000100000001` 的符号位在
  bit0/bit32，直接 `<<16` 会错位；LDPC 基准只统计不校验 cw，所以测不出来，
  只有 smoke 的 296/296 能抓到。

## 2026-12-20：AGU 配置+启动合并写（0x0520），去掉逐次 fence（166.7k → 151.5k，297.8 µs）

**动机**：每次 AGU run 前都有一条 `fence iorw, iorw`，作用是让前面的 TSTEP/LANE
表写先于 start 到达 AGU。实测 630 次 run 合计约 8.8k 拍（≈14 拍/次），但真正
贵的是一次层入口的表装载（30~40 条 store 排队）——实测总收益 15.3k。

- **RTL（`cgra_top_tiled.sv`）**：
  - 新增写寄存器 `0x0520`（lane 表 0x0420..0x051F 之后的空闲地址）：
    `[63:32]` SRC、`[31:16]` TSTEP、`[15]=1` 表示 MOD=80、`[13]` burst、
    `[12]` bcast、`[11:6]` lane 基址、`[1]` dir、`[0]` start。**TSTEP/MOD 与
    start 同一笔 64 位写到达，天然有序**，不再依赖主机侧 fence。
  - 地址生成改用运行值 `g_tstep_r/g_mod_r`：`0x0410` 写（旧路径）与 `0x0520`
    写都更新它们，`0x0400` 旧启动路径行为完全不变（向后兼容）。
  - 注意踩过的坑：最初把新寄存器放在 `0x0438`，那正好是 **lane 3** 的表项地址，
    lane 3 再也写不进去 → smoke 只差 1 个字（LDPC 校验和）。改到 `0x0520`
    （> 0x051F）后 296/296 PASS。
- **host（`wl_ldpc_cgra.c`）**：新增 `wl_agu_run_tm(dir, lb, src, tstep, mod)`
  （一笔写+轮询）与 `wl_agu_fence()`；小层 5 个 c 的 msg/post/scatter、大层
  每 c 的 post gather/scatter 全走合并写；fence 只保留在 lane 表装载之后
  （层入口 1 次、c==4 重载 1 次、msg 表换表时）。
  - **大层的 msg gather/scatter 仍保留旧路径**（`0x0410` + `0x0400` + fence）：
    换合并写后 smoke 稳定差 1 个字（校验和），已确认与 lane 地址、burst 标志、
    tstep 编码都无关，原因未定位，先按已知可用组合落地（40 次 run 的 fence
    成本很小）。
- **结果**：166,740 → **151,478** 拍（**-15,262，-9.16%**），stub_err=0、exit 0x600D；
  profile（total 169,294 → 161,562）：gather 30,090 → **22,440**（-7,650）、
  scatter 18,090 → **16,991**（-1,099）、AGU load 9,850 → 10,304（+454，
  层入口 fence 记入 load 桶）。
- **综合/STA（nangate45, 2ns, PERF_DISABLE）**：cells 205,238；面积
  317,360.1 → **317,859.4 µm²**（+0.16%）；WNS +0.0593 → **+0.0346 ns**；
  OpenSTA fmax 515.27 → **508.79 MHz**（-1.26%）。
- 验证：tiled smoke 18 核契约 PASS、**296/296 逐字一致**、exit 0x600D、
  stub_err=0；tiled conformance 8 passed/0 failed/4 skipped；cgracc pytest
  11 failed（基线）+ 203 passed + 98 subtests。
- 按主指标时间：323.6 → **297.8 µs**（**-7.9%** 净时间改善，cycles -9.16% 抵消
  fmax -1.26%）；同平台加速比 CPU 4,065,440 拍 vs CGRA 151,478 拍 =
  **26.84× 同频** / **36.0× 时间**（10.72 vs 0.298 ms）。相对本轮起点
  335.3 µs 累计 **-11.2%**。

## 2026-12-20：层内核 run 快路径（151.5k → 148.7k，292.2 µs）

同一层内 5 个 c 用的是同一个核，常量/IMEM 位图检查与桩函数调用开销可以省：
`c == 0` 仍走完整桩（首次装载/检查），`c > 0` 直接
`cgracc_target_run_row(CGRA_TARGET_BASE, row, cycles)`。

- **改动**：仅 `wlbench_cgra/core/wl_ldpc_cgra.c`；行号/拍数取自 hostgen 的
  固定基址布局（`wl_tslice_ldpc6_spad` → row 264 / 160 拍，`wl_tslice_ldpcbig_spad`
  → row 0 / 454 拍），并加了 `extern uint32_t cgracc_stub_err` 用于失败计数。
  基址若变，smoke 会逐字失败兜底。
- **结果**：151,478 → **148,666** 拍（**-2,812，-1.86%**），stub_err=0、exit 0x600D。
- 无 RTL 改动，fmax 沿用 **508.79 MHz**、面积 317,859.4 µm² 不变。
- 按主指标时间：297.8 → **292.2 µs**（**-1.9%**）；加速比 CPU 4,065,440 拍 vs
  CGRA 148,666 拍 = **27.35× 同频** / **36.7× 时间**（10.72 vs 0.292 ms）。
  相对本轮起点 335.3 µs 累计 **-12.9%**。
- 验证：smoke 296/296 PASS + 18 核契约 PASS；conformance 8/0/4；pytest 11 failed
  （基线）+ 203 passed + 98 subtests。

## 2026-12-21：大层 msg 合并写的“差 1 个字”根因修复（148.7k → 148.2k，291.3 µs）

**现象**：09bd333 把 AGU 的 TSTEP/MOD 折进 0x0520 合并写后，大层 msg 的
gather/scatter 仍走旧的 `0x0410`+`0x0400`+fence 路径。尝试把它们也换成
`wl_agu_run_tm`（0x0520 一笔写）时，tiled smoke 稳定只有 1 个字不同：
`word[242]`（= `phy_post_ber_ppm`，LDPC 译码后误比特率）得到 0x00083009，
golden 是 0x00069b1f。`phy_tb_ok/fail`、所有 CRC/校验和字都相同，所以这不是
链路坏了，而是 LDPC 内部 msg 数据被轻微污染、译码结果变差。

**定位过程（每一步都是实跑 smoke）**：
| 配置 | smoke |
|---|---|
| msg gather 新 + msg scatter 新（无 fence） | **FAIL**（295/296，word242） |
| msg gather 旧（fence）+ msg scatter 新 | PASS |
| msg gather 新 + msg scatter 旧（fence） | PASS |
| 任意配置 + `run_tm` 里加 fence（写前或写后） | PASS |
| 任意配置 + 写后读**同一个** 0x0520 地址轮询 | PASS |

**根因**：`cgra_top_tiled` 的 0x0520 是 write-only，而 `wl_agu_run_tm` 原来写
0x0520 后去读 **0x0400** 的 busy/done。CVA6 的 `NrNonIdempotentRules=2` 但
`NonIdempotentAddrBase/Length` 全是 0（等于没有 NR_NI 区间），因此对 MMIO 的
load 可以越过还在写缓冲里的 store。于是 0x0520 的 start 写还没到 CGRA 时，
轮询读到的是**上一轮 run 的 done=1**，函数提前返回；下一笔 run 被当成已完成
（如果 AGU 还 busy 则 start 直接被丢弃），造成偶发漏搬/串行化错误。旧
`wl_agu_run_flags` 写 0x0400 后读的也是 0x0400（**同地址**），RISC-V 同地址
store→load 保序，所以旧路径一直是对的；09bd333 里 `wl_agu_run_tm` 的
0x0520→0x0400 组合是第一个踩到这个坑的。

**修复（`cgra_top_tiled.sv` + `wl_ldpc_cgra.c`）**：
- RTL：在 0x0520 增加读回（`{62'b0, g_done_q, g_busy}`）。只加一个读 mux
  分支，综合面积 317,859.4 → **317,684.6 µm²**（-0.055%，属噪声量级），
  WNS 保持 **+0.0346 ns**、OpenSTA fmax 保持 **508.79 MHz**。
- 软件：新增 `wl_agu_run_tm_same`（写 0x0520 后轮询 **0x0520**），只用于
  大层 msg gather/scatter；其余 run 保持原 `wl_agu_run_tm`。这样大层 msg
  不再走 `0x0410` 单独写 + fence，仍能省一笔配置写。

**结果**：148,666 → **148,226 拍**（-440，-0.30%），stub_err=0、exit 0x600D；
smoke 296/296 逐字一致（cycles 6,880,064 → 6,880,370，+0.004% 属噪声）。
按 fmax 508.79 MHz：292.2 → **291.3 µs**；同平台加速比
CPU 4,065,440 拍 vs 148,226 = **27.43× 同频** / **36.8× 时间**。
- 验证：tiled smoke 18 核契约 PASS + 296/296；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（基线）+ 203 passed + 98 subtests。

**重要遗留**：`wl_agu_run_tm`（0x0400 轮询）在理论上仍存在同类窗口，只是
09bd333 之后的所有实测路径（小层 msg/post、大层 post）都没有触发。若后续
再出现“偶发差 1 个字”，优先把对应调用换成 `wl_agu_run_tm_same`（约
13 拍/次的代价），不要用“多跑几次就过”掩盖。

## 2026-12-21：IMEM 16-tile 广播装载 + 数组 run 同地址轮询（148.2k → 134.9k，265.3 µs，-8.97%）

**背景**：profile 里 `kernel` 桶 66,614 拍中有 `cyc_imem` 11,644（9,824 个 IMEM 槽）
和 `cyc_run` 52,362（210 次 run，其中 array_busy 39,690，差 12,672 为启动/轮询开销）。
两部分都可以用“16 tile 微码完全相同”这个事实和同地址 MMIO 保序来压。

**1) IMEM 广播装载（`cyc_imem 11,644 → 2,356`，-9,288 拍）**
- 所有 `wl_tslice_*` 核的 16 tile 微码**逐行完全相同**（emitter 按单 PE 程序广播）。
- `kernels.h` 新增紧凑数组 `*_prog_b`：每行只保留 tile0 的一个 64-bit 槽
  （原 `*_prog` 仍是 [row][tile] 16 份副本，保持旧接口/契约不变）。
- 新 HAL `cgracc_target_load_segment_bcast(base, seg_b, rows, word_offset)`：
  `rows >= 32` 时用拷贝引擎，一行一个 AXI beat，RTL 同时写 16 个 tile；
  小段走 MMIO 广播（0x0100 SEL bit15=1）。hostgen 对所有 `wl_tslice_*` 的
  IMEM 装载改用它。
- RTL/SoC：`cgra_top_tiled` 的 host IMEM 写口新增 `host_imem_bcast`
  （`imem_we_oh=16'hFFFF`）；拷贝引擎新增 `dma_imem_bcast`（0x0150 bit15），
  DMA 一个 beat 写一整行到 16 tile。SoC tiled 桥接 SEL[15]/CTRL[15] 透传。
- 效果：9,824 槽 → 614 行；`cyc_imem` **11,644 → 2,356 拍**。

**2) 数组 run 同地址轮询（`cyc_run 52,362 → 48,501`，-3,861 拍）**
- `t_run_row_impl` 原来写 0x0004 启动后 `t_fence()` 再读 0x0000 状态；
  和 AGU 的 0x0520→0x0400 是同一类问题（CVA6 NR_NI 规则为空，不同地址
  load 可越过 pending store），fence 每次约 14 拍 × 210 run。
- RTL 把 0x0004 的读回改为 `{62'b0, done, busy}`（与 start 写同地址），
  `t_run_row_impl` 写 0x0004 后轮询 0x0004，去掉 fence。每 run 省约 18 拍。

**结果**：
- 拍数 **148,226 → 134,926**（**-13,300，-8.97%**），stub_err=0、exit 0x600D。
- profile（total 150,839 → 137,395）：kernel **66,614 → 53,367**
  （其中 cyc_imem 11,644→2,356、cyc_run 52,362→48,501），其余桶基本不变
  （gather 13,306→12,298、scatter 14,931→15,581 为布局噪声）。
- 综合/STA（nangate45, 2ns, PERF_DISABLE）：cells 205,238→204,265；面积
  **317,684.6 → 316,495.3 µm²**（-0.37%）；WNS **+0.0340 ns**；OpenSTA fmax
  **508.64 MHz**（相对 508.79 仅 -0.03%，视为持平）。
- 按主指标时间：291.3 → **265.3 µs**（**-8.94%**）；同平台加速比
  CPU 4,065,440 拍 vs 134,926 拍 = **30.13× 同频** / **40.4× 时间**
  （10.72 vs 0.265 ms）。相对本轮起点 335.3 µs 累计 **-20.9%**。
- 验证：tiled smoke 18 核契约 PASS、**296/296 逐字一致**；conformance
  8 passed/0 failed/4 skipped；cgracc pytest 11 failed（基线）+ 203 passed
  + 98 subtests。contract checker 已支持 `load_segment_bcast` / `*_prog_b`
  的归属与字数核算（广播按 rows×16 计）。

**备注**：IMEM 广播只对 `_is_tslice(name)` 的核启用（单 PE 程序广播生成，
16 tile 相同）；CRC/其它核仍走原 `load_segment`，不受影响。

## 2026-12-21：硬判决下放 CGRA 切片核（134.9k → 126.6k，248.9 µs，-6.17%）

**背景**：profile 里"硬判决 + flush"桶 16,981 拍（硬判决本体 ≈16.9k：CPU 1 IPC
约 11k 条指令 + 读 post/cw 的冷 D$ 行填充 ≈5.5k），是当时 CPU 侧最大单项。
把 `cw[i] = post[i] < 0` 的符号位打包交给 16 个 tile 的切片核并行做。

**新内核 `wl_tslice_signpack`（`wlbench_cgra/core/wl_tslice.c`）**：
- 每 tile 输入 `data[0..95]`（96 个 int32）→ 输出 24 个 32-bit 打包字，
  每字 4 字节分别是 4 个 int32 的符号位（0/1，小端），与主机 `post[j] < 0`
  逐字节一致；输出原地写到 `data[4*i]`（只覆盖本组 4 个输入字的第一个，
  写依赖本组 4 个 ld 的数据依赖，与其它组地址不相交，调度乱序也安全）。
- 4 个掩码常量（1 / 256 / 65536 / 16777216）走 hostgen 常量池
  （`spad[100,103,106,109]`，`const_span=14`，不碰动态区 0..95）。
- 单 PE 顺序调度 388 拍 / 388 行（24×16 条数据通路 + 4 条常量 ld），
  SPAD 用量 0..95 数据 + 96..109 常量，无溢出/无段间中转。

**编译器（`cgracc/cgracc/frontend/lower.py`、`llvm.py`）**：
- `lshr_bits` 的 `(x>>k) & M1` 与紧随其后的常数 `& M2` 合并成单条 `and`
  （按位与可结合；否则 `(w>>31)&1` 降成 `shr+and+and` 三拍，24 字多 48 拍）。
  符号位打包 24 字从 484 节点/拍降到 388。
- 仅对 `wl_tslice_signpack*` 清理合并后变成死常量的 `lang.consts/scales`
  （否则常量池被 511/131071/… 等死掩码占满，spad 装不下）。
- 已核对 9 个既有切片核的段行数逐字不变（ldpc6 160、st4 66、…、merge 29）。

**主机侧（`wlbench_cgra/core/wl_ldpc_cgra.c`：`wl_signpack_cgra` + 解码分支）**：
- 按 cw 的 16-tile 字块组织数据：每块 16 个连续 cw 字 = 64 元素，字块 l 对
  tile t 是 cw 字 `W0+16l+t`，装元素 `E+64l+4t+0..3`。
  3 个 pass：24 / 24 / 17 块（1536+1536+1088=4160 元素，65 块=1040 字）。
- **上传**：AGU gather（非 burst，tstep=4）。统一 32 条 lane 表
  （`src_off=64*(k/4)+k%4`、`shift=0`、`dst_off=k`）；每 8 块一次 run
  （改 base=E+512r、dstbase=32r、TILES lanes=32；pass2 尾块 4 lane），
  共 9 次 run 搬 4160 字。相比 48 次逐 tile DMA（每次约 94 拍握手，
  实测 cyc_up 9,141）省到 ~5k 拍。
- **计算**：`wl_tslice_signpack_spad()`（精简直通 stub，首次装常量+IMEM，
  之后只 run_row），每 pass 一次共 3×388 拍。
- **输出**：AGU burst scatter（64-bit beat 打包相邻两 tile）。lane l 的
  `shift=16*l`、`dst_off=4*l`，每 pass 一次 run 按 tile 对写 16 字
  （24/24/17 lane，520 beats），比非 burst scatter（3.17 拍/字，实测
  3.3k 拍）省约 2.5k。
- 直接写 TILES/TDST（0x408/0x418）并在每次 start 前 `fence`；开始前把
  `g_agu_lanes/g_small_msg_id` 置 -1（lane 0..31 被覆盖，下轮层必须重装）。
- 对齐：要求 post 8 字节、cw 4 字节对齐（`g_lc_cw`/bench cw 加
  `aligned(8)`）；不满足或 HAL/核失败则 `rt_dcache_flush()` 后回退原 CPU
  硬判决。成功路径在 CGRA 写完 cw 后调用一次 `rt_dcache_flush()`。

**结果**：
- 拍数 **134,926 → 126,603**（**-8,323，-6.17%**），stub_err=0、exit 0x600D。
- profile（total 129,326）：硬判决+flush **16,981 → 8,919**（-8,062），
  其余桶基本不变。
- 无 RTL 改动：fmax 沿用 **508.64 MHz**、面积 316,495.3 µm²、WNS
  +0.0340 ns 不变（按软件改动沿用当前 fmax 口径）。
- 按主指标时间：265.3 → **248.9 µs**（**-6.17%**）；同平台加速比
  CPU 4,065,440 拍 vs 126,603 拍 = **32.11× 同频** / **43.1× 时间**
  （10.72 vs 0.249 ms）。
- 验证：tiled smoke 19 核契约 PASS、**296/296 逐字一致**；conformance
  8 passed/0 failed/4 skipped；cgracc pytest 11 failed（既有基线）+ 203
  passed + 98 subtests。
- 实测排除的变体：①逐 tile DMA 上传（48 次小 DMA）总 9,141 拍，太贵；
  ②非 burst scatter 3.17 拍/字；③unroll 17/24/32 项 lane 表装载反而
  +1.1k 拍（已回退）；④自检：perf 数据上 CGRA cw 与 CPU 参考逐字节 0 差异。

## 2026-12-21：小层双 bank 流水 + 原地 LLR + 两个旧基线正确性修复（126.6k → 97.8k，193.6 µs，-22.3%）

**改动**：
- **RTL（cgra_top_tiled）**：新增寄存器 `0x0528` = PE 端 SPAD bank 翻转 bit0，
  只作用于 PE 的 ld/st 地址 bit6（bank 选择）；host/AGU/DMA 仍用物理 bank
  （`0x418` DSTB bit6）。为小层 c 迭代双 bank 流水提供硬件支持。
- **RTL（gpcp_soc，旧基线 bug）**：tiled 外设写只按 `cgra_wr_addr[8:0]` 译码，
  而 AGU lane 表在 `0x420..0x518`；lane 28/29（`0x500`/`0x508`）的低 9 位
  正好是 `0x100`/`0x108`，每次装 post 表都会被误当成 IMEM_SEL/DATA 写进某个
  tile 的 IMEM 一行（覆盖微码一条指令，个别 tile 少做一次更新）。限定
  `cgra_wr_addr[16:9] == 0` 窗口后修复；单层探针 16 tile 结果一致。
- **软件（wl_ldpc_cgra）**：
  - 小层双 bank 流水：`bank(c)=c&1`，G(c)→K(c) 异步启动，K(c) 运行期间在另一
    bank 上做 S(c-1) 与 G(c+1)，c=4 表在 S(0) 后重载；PE 用 `0x0528` 切 bank。
  - `wl_agu_run_tm` 轮询改读 `0x0520` 同地址（修旧基线“190 次里 129 次 AGU
    仍 busy 就返回”的隐藏问题）；`wl_agu_shape`/`wl_agu_set_bank` 带 DSTB bank。
  - 原地 LLR：`wl_ldpc_decode_cgra_inplace`（跳过 4160 字 init 拷贝，fence 保留），
    `wl_ldpc.c` tiled 路径与 perf/prof 基准改调 inplace。
  - signpack 每次硬判决先自上传常量池 `g_spk_const[14]`（多迭代/多码块掩码被
    大层常量覆盖问题）；bank1 常量 80/83 单独写避免盖大层常量区。
  - **修复 c=0 msg gather 漏加 lbase 偏移**（首迭代 zero_msg 掩盖，多迭代
    才暴露；已用 Python 参考对比正/混合 LLR 1/2 迭代逐字一致）。
- **编译器（cgracc，旧基线 bug）**：大层 8 核微码链周期 = 成员行数之和少 8 拍；
  每条链内 `jmp` 多 1 拍取指气泡，实际需 462 拍。`tiled_big.chain_plan` 的
  total 改为 `sum + len(BIG_CHAIN)`，`check_stub_contract.py` 允许含气泡周期。
  454 拍时最后一个核 `ap2_c` 尾部 8 条指令被截断，大层最后一列静默不写回。

**综合/STA（带 `0x0528` 的 cgra_top_tiled）**：cells 204,822；面积
**318,065.2 µm²**（+0.49% vs 316,495.3）；WNS **+0.0200 ns**；OpenSTA fmax
**505.06 MHz**（-0.70% vs 508.64）。

**结果**：
- perf（rdcycle 墙钟）：**97,795 拍**（基线 126,603 → **-22.8%**），
  stub_err=0、exit 0x600D、迭代数 1；仿真总周期 1,472,308。
- 按主指标时间：248.9 → **193.6 µs**（**-22.2%**）；相对 134,926/265.3 µs
  的基线为 **-27.0%**。
- profile（total 103,521）：层内 host 11,706；AGU load 9,986；gather 26,374；
  kernel 18,489；scatter 21,980；层外 host 997；init 60；硬判决+flush 9,121。
- 验证：tiled smoke 19 核契约 PASS + **296/296 逐字一致**、stub_err/sat=0；
  conformance 8 passed/0 failed/4 skipped；cgracc pytest 11 failed（既有基线）
  + 203 passed + 98 subtests；正/混合 LLR 1/2 迭代硬件与 Python 参考逐字一致
  （fnv 0xc1520745 / 0x369ca906 / 0x4b50c0f3）。


## 2026-12-21：小层 lane 表 shift 自动步进 + 大层入口统一预热（97.8k → 87.8k，174.7 µs，-10.2%）

**改动**：
- **RTL（cgra_top_tiled）**：AGU start 的 CTRL[14]（`lane_base` 参数 bit8，锁存
  `g_step_q`）= 本次 run 完成后把所用 lane（`g_lbase_q..g_lend_q`）的 shift
  自动 +16 mod 80。shift 恒为 0..79，模 80 加 16 不改变低 4 位（80=5×16），
  只需对 `shift[6:4]`（`g_lane[k][38:36]`）做 3-bit mod5 递增；`g_run_finish`
  覆盖 gather/scatter 的 const、非 burst、burst（B_AR/B_R/B_B）与 G_SCAT 全部
  完成分支，与 `g_done_q` 同拍生效，不进地址生成乘法路径。
- **软件（wl_ldpc_cgra.c）**：
  - 小层 post 不再装 4 张表（lanes 6..29）+ S(0) 后重载 c=4 表：只把
    `g_small_post[li][0]` 各装一张到 lanes 6..11（gather 表）和 lanes 12..17
    （scatter 表），5 次 G(0..4) / S(0..4) 都带 `0x100`（CTRL[14]）自动步进
    （post 表跨 c 仅 shift 差 +16c mod 80，const/src/dst 不变）。每层 post
    lane 写 30→12 条（连同 msg 表最多 36→18 条），并去掉一次 reload + fence。
  - 大层新增 `big_ready`（类比小层 `small_ready`）：进入大层区第一层的 c=0
    走一次 `wl_tslice_ldpcbig_spad()`（首次装常量/IMEM，且该次内核就是本层
    c=0 的计算本身，不是空跑），同区后续大层 c=0 与 c>0 一样直接
    `cgracc_target_run_row`；每迭代少 3 次进桩检查/统计。小层分支清
    `big_ready`（若层序再遇大层会重新预热）。

**结果**：
- perf（rdcycle 墙钟）：97,782 → **87,783 拍**（**-9,999，-10.23%**），
  stub_err=0、exit 0x600D、迭代数 1；仿真总周期 1,472,308 → 1,406,801。
- profile（total 103,521 → 92,395）：层内 host 11,706 → 8,668；AGU load
  9,986 → 6,224；gather 26,374 → 25,589；kernel 18,489 → 19,347（AGU 变快
  后等待内核的占比自然变大）；scatter 21,980 → 17,756；层外 host 993；
  init 61；硬判决+flush 9,141。
- **综合/STA（nangate45, 2ns, PERF_DISABLE）**：cells 204,822 → 204,610；
  面积 318,065.2 → **316,739.5 µm²**（-0.42%）；WNS +0.0200 → **+0.0099 ns**；
  OpenSTA fmax 505.06 → **502.49 MHz**（-0.51%）。
- 按主指标时间：193.6 → **174.7 µs**（**-9.77%**）；同平台加速比 CPU
  4,065,440 拍 vs 87,783 拍 = **46.31× 同频** / **61.4× 时间**
  （10.72 vs 0.175 ms）。
- 验证：LDPC 分层差分门 PASS（42/42 层、1/2/1 迭代 post/cw 0 diff，
  9,057,290 拍）；tiled smoke **296/296 逐字一致** + 19 核契约 PASS、
  stub_err=0/sat=0（6,816,919 拍）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 215 passed + 98 subtests。


## 2026-12-22：大层双 bank 流水 + scatter B/AW 重叠 + signpack dpair burst 上传（87.8k → 78.5k，155.6 µs，-10.9%）

**1) 大层双 bank 流水 + post 表自动步进（kernel 19,347→13,956，AGU load 6,224→4,811）**
- **RTL `cgra_top_tiled`**：`0x0528` 增加 bit1 `pe_flip32` 模式——`pe_bank_flip`
  只作用于 SPAD 逻辑地址 0..31（大层数据区），>=32 的常量池不随 bank 翻转；
  小层仍用旧全范围模式（bit1=0）。
- **数据区压缩**：大层每 c 数据由 A[0..10]/B[40..50]/C[64..70] 压缩到
  0..28（A 0..10、B 11..21、C 22..28），`tiled_big.py` 新增 `_data_reloc`
  重写 8 个核微码的 LD/ST 数据地址；`gen_ldpc_lanes.py` 同步改 big post/msg
  的 dst。常量池 `CONST_RELOC` 改到 32..59 与 96..109（避开双 bank 数据区
  0..28 / 64..92，且 >=32 不受 flip32 影响）。
- **软件**：大层 lane 布局改为 0..9 post gather、10..19 msg、20..29 post
  scatter，post 两张表都装 c=0、run 带 CTRL[14] 自动 +16 mod 80 步进（去掉
  每 c 重装 10 条 + fence）；5 个 c 在双 bank 上异步流水（与内核 K(c) 在
  另一 bank 上先 S(c-1) 再 G(c+1)，内核用 0x0004 row_start/row_wait 异步），
  首个大层 c=0 仍走同步桩兼作常量/IMEM 预热与当次计算。zero_msg 迭代的
  msg scatter 临时换真 msg 表写完再换回（修复 2 迭代路径）。
- **结果**：profile kernel 19,347→13,956（-5,391）、AGU load 6,224→4,811
  （-1,413）。

**2) AGU burst scatter B 响应与下一 AW 重叠（scatter 17,756→17,041，-715）**
- **RTL `gpcp_soc`**：`cg_awready` 在 `A_B` 拍且 B 握手（`cg_bvalid&&cg_bready`）
  时也开放；`A_B` 同拍若收到 AW 则直接锁存新参数进 `A_WR`，否则回 `A_IDLE`。
- **RTL `cgra_top_tiled`**：B_B 等 B 的同一拍用组合 next 信号（`g_ovl_*`）
  提前给下一笔 AW——同 lane 跨 mod 第二段（ti=bend+1）或下一非 const lane
  （ti=0）；AWADDR/AWLEN 走 mux；B+AW 同拍握手成功则 B_B 直接进 B_W 并
  同步装载下一 lane/段寄存器、tl/th 与 SPAD 读地址预取（`g_rd_word_c` 提前
  一拍给 `g_ovl_dword0`）；const 后继/末 lane 走原 B_B 路径。

**3) signpack 上传 dpair burst（硬判决+flush 9,141→6,496，-2,645）**
- **RTL**：AGU 新增 CTRL[2]（`g_dpair_q`）burst gather 模式：每 lane 一个
  64 元素块，AR 32×64-bit beat；beat j 把低/高 32 位写到同一 tile
  （tile=j>>1）的 bank0/bank1 同一 word（word 基址每 2 拍 +1，`g_dpair_word`
  = dst_off + beat[0]），一次写双 bank（SPAD 写口按双 bank 分别使能），
  32 拍搬 64 字（2 字/拍）。
- **编译/布局**：`tiled_big.py` 新增 signpack 地址重定位 `_spk_addr`：旧
  4i+b → b0 bank0 word2i（兼输出字）、b1 bank1 word2i、b2 bank0 word2i+1、
  b3 bank1 word2i+1；常量池 96..109 迁到 112..125（`SIGNPACK_CONST_BASE`，
  hostgen 布局同步覆盖）。数据占 bank0/bank1 words0..47。
- **软件**：lane 表每 lane 对应 1 个 block（src_off=64l、dst_off=2l），
  pass 内一次 dpair run 上传（3 pass 共 3 次 run vs 原 9 次）；输出 scatter
  lane 的 dst_off 改 2l；常量池手动上传改 112。

**综合/STA（nangate45, 2ns, PERF_DISABLE）**：cells 204,610→**211,078**；
面积 316,739.5→**323,081.7 µm²**（+2.00%）；WNS +0.0099→**+0.0187 ns**；
OpenSTA fmax 502.49→**504.71 MHz**（+0.44%）。

**结果**：
- perf（rdcycle 墙钟）：87,783 → **78,521 拍**（**-9,262，-10.55%**），
  stub_err=0、exit 0x600D、迭代数 1；仿真总周期 1,406,801→1,344,583。
- profile（total 92,395→82,261）：层内 host 8,648；AGU load 4,811；
  gather 25,618；kernel 13,956；scatter 17,041；硬判决+flush 6,496。
- 按主指标时间：174.7 → **155.6 µs**（**-10.9%**）；相对 97.8k/193.6 µs
  基线 **-19.6%**；同平台加速比 CPU 4,065,440 拍 vs 78,521 拍 =
  **51.78× 同频** / **68.9× 时间**（10.72 vs 0.156 ms）。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代 post/cw 0 diff，
  9,021,175 拍）；tiled smoke **296/296 逐字一致** + 19 核契约 PASS、
  stub_err=0/sat=0（6,808,064 拍）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 215 passed + 98 subtests。
- 坑：大层双 bank 流水后 zero_msg 迭代 msg scatter 必须把 msg 表从
  const-0 广播表换回真表再写回（原同步实现自带 swap，重写时漏掉导致
  2 迭代解码 post 全错；差分门立即定位）。
\n

## 2026-12-22：iter0 no-msg 核 + 小层 lane 表双缓冲预装 + bank 控制折进启动字（78.5k → 70.0k，141.6 µs，-9.0%）

**1) iter0 小层 no-msg 变体 `wl_tslice_ldpc6_i0`（gather 25,618→17,345，-8,273）**
- 背景：perf 口径 iter0 `zero_msg=1`，原实现每 chunk 仍需做一次 const-0 msg
  广播 gather（190 次/解码，约 8.3k 拍，占 16% 墙钟）才能让 ldpc6 的
  `x = post - msg` 读到 0。
- 新增 `wl_tslice_ldpc6_i0`（`wl_tslice.c` + Makefile outline-bound）：pass1
  直接 `x = post`（不读 data[6..11]），pass2 仍写 `data[K]=post+e` 与
  `data[6+K]=e`（多迭代时继续 scatter msg）；常量池与 ldpc6 完全相同
  （spad[12..19]，复用 `wl_ldpc6_const_both` 的双 bank 上传），IMEM base 0。
- 小层按 `zero_msg` 选核：iter0 用 i0（row 0, **148 拍**），iter>=1 用 ldpc6
  （row 264, 160 拍）；iter0 预热调 `wl_tslice_ldpc6_i0_spad()`。小层 G(0)/
  G(c+1) 在 zero_msg 时完全跳过 msg gather/msg 表装载。
- 坑：初版 i0 仅删 msg 读后调度器寄存器压力变大，生成 198 拍（3 段，spill
  LD/ST 比 160 拍版多约 40 对）；把 min 树改成左深链共享子树后降到 **148 拍**
  （比原 ldpc6 还快 12 拍，2 段 [66,82]），语义不变（其余 5 条边最小）。

**2) 小层 post lane 表双缓冲 + 在 K4 等待期预装下一层（load 4,811→2,063）**
- lane 布局：0..5 msg；buf0 gather 6..11 / scatter 12..17；buf1 gather 18..23 /
  scatter 24..29（`g_small_tab_li/buf`）。
- 当前层 c=4 时 S3 已完成、AGU 空闲、K4 还在跑：把下一小层 c=0 的 post 表写进
  另一缓冲槽并 fence；下一层入口命中 `g_small_tab_li==li` 直接跳过装载。大层
  与 signpack 重写 lane 时置 `g_small_tab_li=-1` 失效。profile 中该装载时间
  从 AGU load 桶移到层内 host 桶（与 K4 重叠），总墙钟仍下降。

**3) PE/AGU bank 控制折进启动字（host 11,658 / 控制写开销）**
- RTL `cgra_top_tiled`：packed row start（0x0004）新增 bit27=apply、bit16=bank、
  bit26=flip32；启动内核同拍更新 `pe_bank_flip/pe_flip32`（bit27=0 的旧启动/
  stub 仍走 0x0528 旧语义）。AGU CTRL 新增 [3]=bank、[4]=bank apply：启动同拍
  把 bank 写进 `g_dstbase_q[6]`（flop 更新，地址路径无额外组合门；旧主机不置
  bit4 时仍用 0x0418 DSTB 语义）。
- 软件：`wl_row_start(row,cycles,bank,flip32)` 带 PE bank/mode；小/大层快路径
  不再每 c 写 0x0528；AGU run helpers 带 CTRL[3]/[4]，`wl_agu_set_bank` 只改
  缓存、`wl_agu_shape` DSTB 固定 0，不再每 c 写 0x0418。
- 综合/STA（nangate45, 2ns, PERF_DISABLE）：cells 211,078→**211,247**；面积
  323,081.7→**322,624.0 µm²**（-0.14%）；WNS +0.0187→**-0.0213 ns**；
  OpenSTA fmax 504.71→**494.72 MHz**（-1.98%），净时间仍降 9.0%。

**结果**
- perf（rdcycle 墙钟）：78,521 → **70,030 拍**（**-8,491，-10.81%**），
  stub_err=0、exit 0x600D、迭代数 1；仿真总周期 1,344,583→1,284,470。
- profile（total 82,261→74,512）：层内 host 11,658；AGU load 2,063；
  gather 17,345；kernel 13,470；scatter 17,152；层外 host 814；init 57；
  硬判决+flush 6,511。硬件计数器：array_busy 41,178→38,886（55.3% of
  perf_cycles），array_runs 214，AXI beat 19,749。
- 按主指标时间：155.6 → **141.6 µs**（**-9.0%**）；相对 97.8k/193.6 µs
  基线 **-26.9%**；同平台加速比 CPU 4,065,440 拍 vs 70,030 拍 =
  **58.05× 同频** / **75.7× 时间**（10.72 vs 0.1416 ms）。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代 post/cw 0 diff，
  8,925,524 拍）；tiled smoke **296/296 逐字一致** + 20 内核契约 PASS、
  stub_err=0/sat=0（6,805,020 拍）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 215 passed + 98 subtests。


## 2026-12-22：LDPC 层调度零 RTL 精简 + 大层冷加载合并 + DEG8 短链（70.0k → 64.5k，130.4 µs，-7.9%）

**1) 层调度零 RTL 精简（软件 + 生成头）**
- `wl_tiled_layer` / `wl_tiled_layer_big` 改 `static inline WL_AI`，参数直接传
  `deg/lbase`（不再按 88B 层结构体指针解引用）；原型实测内联单项 70,030→68,288
  （-1,742 拍，decode 体 0.9KB→3.9KB），最终随本批一起落地。
- 层序固定（前 4 层 DEG8/10 大层、后 38 层 DEG<=6 小层）拆两段循环，去掉逐层
  `deg<=6` 查表与 `small_ready/big_ready` 状态；生成头 `wl_ldpc_lanes.h` 输出
  `WL_LDPC_BIG_COUNT/SMALL_COUNT/BIG_FIRST` 并用 `#error` 静态守卫（首大层
  c=0 仍走桩；小层段前统一预热一次）。
- lane 表压缩：post 只输出 c=0 一张（其余 c 由 RTL CTRL[14] 自动 +16 步进）：
  `g_small_post0[42][6]`（2KB，原 `g_small_post[42][5][6]` 10KB）与
  `g_big_post0[4][10]`，删除未用的 burst 标志表；新增紧凑
  `g_layer_deg/lbase[42]` 元数据（84B×2，原结构体表 3.7KB）。
- 小层预热：先 `cgracc_spad_invalidate_keep_imem()` 强制 i0/ldpc6 桩传 bank0
  常量，再 `wl_ldpc6_const_b1()` 单次 8 字广播补 bank1 76..83（原 `const_both`
  8 字 bank0 + 两次单字 80/83）；`_both` 也改为 12/76 两次广播。
- signpack：删除手动 112 常量广播（由首次桩上传），第 2/3 pass 直调
  `cgracc_target_run_row(0, 388)`（省重复桩检查/常量上传；硬判决+flush
  6,511→6,397）。

**2) 编译器 / 运行时 / 桩：大层冷加载合并 + DEG8 短链**
- **IMEM 合并装载**：`tiled_big.add_chain_prog_array` 在 kernels.h 生成
  `wl_tslice_ldpcbig_prog_b[490]`（按 hostgen 固定基址 0..489 拼接各成员
  `prog_b`，空洞行填 0）；链桩从 8 次逐核 `load_segment_bcast`（5 DMA + 3 MMIO）
  改为 1 次 `load_segment_bcast(...,490,0)`，并在成功后按冲突并集清位 + 置 8 核
  位图。HAL：imem_calls 11→4、cyc_imem 2,860→1,658、dma_starts 8→4。
- **常量池合并上传**：hostgen 把连续重定位区 [32..59) 28 字、[96..109) 14 字
  合成 `cgracc_const_wl_tslice_ldpcbig_0/1`，8 次 prime upload→2 次
  `upload_bcast`；HAL：up_calls 14→5、cyc_up 1,200→698。
- **DEG8 5 核短链**：`BIG_CHAIN` 重排为
  `st4_b→st4→merge_ab→st2_c→merge_abc→ap2_c→ap4→ap4_b`（默认全链
  DEG10 仍 462 拍；ap4_b 为链尾）。新增 HAL
  `cgracc_target_patch_imem_row_bcast(base,row,word)`（`0x100 SEL[15]|row` +
  `0x108 DATA64` 广播写一行）与桩函数 `wl_tslice_ldpcbig_patch(deg)`：DEG8
  把 merge_ab 末行的 jmp 目标改到 ap4，跳过 C 块三核（st2_c/merge_abc/ap2_c），
  5 核链 = 348 行 + 5 气泡 = **353 拍**（取指模拟与单测校验）。driver 按
  deg 选 353/462；首大层 c=0 仍走默认 8 核链桩（DEG8 由 C 块恒等元保证正确），
  随后 patch 到本层 deg 再跑 c>=1；后续大层直接 patch 后异步启动。
- `check_stub_contract.py`：CHAIN-ROOT 注释加 `span/bases`；校验合并数组长度
  与每个成员片段逐字等于 `prog_b`、load `offset == row*16`、合并数组
  load 覆盖全部成员；新增 2 个单测（合并数组拼接、DEG8 353 拍取指覆盖）。

**结果**
- perf（rdcycle 墙钟）：70,030 → **64,498 拍**（**-5,532，-7.90%**），
  stub_err=0、exit 0x600D、迭代数 1；仿真总周期 1,284,470→1,262,849。
  硬件计数器：array_busy 38,886→37,905（DEG8 9 个异步 chunk×109=981 阵拍），
  array_runs 214，AXI beats 19,749→19,866，HAL cyc_imem 2,860→1,658、
  cyc_up 1,200→698、dma_starts 8→4，per-kernel const/imem 统计保持 10 核。
- profile（total 74,512→68,402）：层内 host 10,958；AGU load 1,825；
  gather 16,789；kernel 13,470→10,763；scatter 17,145；层外 host 814→2,129
  （小层预热从层内未记账移到层外桶）；硬判决+flush 6,397；
  （profile 比 perf 多约 3.9k 打点开销）。
- **无 RTL 改动**：fmax 沿用 **494.72 MHz**（面积/WNS 不变）。按主指标时间：
  141.6 → **130.4 µs**（**-7.9%**）；相对 97.8k/193.6 µs 基线 **-32.7%**；
  同平台加速比 CPU 4,065,440 拍 vs 64,498 拍 = **63.03× 同频** /
  **82.2× 时间**（10.72 vs 0.1304 ms）。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代 post/cw 0 diff，
  8,926,650 拍）；tiled smoke **296/296 逐字一致** + 21 核契约（含合并链桩）
  PASS、stub_err=0/sat=0（6,802,400 拍）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 217 passed + 98 subtests。


## 2026-12-22：小层 i0 核按度数特化（DEG4/3/5）+ 小层常量池固定 bank1 布局（64.5k → 63.8k，128.9 µs，-1.14%）

**1) 新增小层 iter0 特化核**
- `wl_tslice.c` 新增 `wl_tslice_ldpc4_i0`（95 拍，2 段 [44,51]）、
  `wl_tslice_ldpc3_i0`（48 拍，1 段）、`wl_tslice_ldpc5_i0`（121 拍，
  2 段 [52,69]）：pass1 只读 deg 条有效边（padding 不读），pass2 仍写
  `data[K]=post+e`、`data[6+K]=e`（供多迭代 msg scatter）；语义与
  `ldpc6_i0` 的 padding=32000 恒等元完全一致。`GPCP_RTL/sw/soc/Makefile`
  增加对应 outline-bound。
- driver `wl_tiled_layer` 在 `zero_msg` 时按 deg 选核：deg3→row243/48、
  deg4→row148/95、deg5→row291/121、deg6→row0/148；iter>=1 仍用 ldpc6
  （row264/160）。`wl_tslice_ldpc6_i0_spad` 等 4 个变体在小层段入口一次
  预热（IMEM 4 个变体共 412 行，互不重叠）。

**2) 小层常量池固定 bank1 布局 + pe_flip32**
- `tiled_big.CONST_RELOC` 增加小层 5 个核：`wl_tslice_ldpc6`→88..95、
  `ldpc6_i0`→96..103、`ldpc4_i0`→104..109、`ldpc3_i0`→110..117、
  `ldpc5_i0`→118..123（均 fixed bank1，避开各核 spill 33..58）。
- `patch_kernels_h` 的常量重定位支持非大层链的多段小核：只改常量地址，
  禁用 `_data_reloc`（否则会把 spill 40..46 误映射到 11..17）。
- 小层行启动改用 `pe_flip32` 模式（bit26=1，只翻数据地址 0..31）：数据
  0..11 随 bank 翻转，常量 88..123 和 spill 33..58 固定 bank0/bank1 地址；
  一张常量表两个 bank 共用，不再需要 bank1 副本，也去掉了每轮小层的手工
  常量广播。`wl_tiled_preheat_small` 只保留 `wl_tslice_ldpc6_spad()`。

**结果**
- perf（rdcycle 墙钟）：64,498 → **63,760 拍**（**-738，-1.14%**），
  stub_err=0、exit 0x600D、迭代数 1；硬件 array_busy 37,905→**28,657**
  （**-24.4%**），array_runs 217，AXI beats 20,130。
- profile（total 69,456）：kernel 10,763→**8,595**、层外 host 2,129→4,446
  （4 个变体预热/常量装载的一次性开销）、gather 16,741、scatter 17,156、
  层内 host 10,976、AGU load 2,057、硬判决+flush 6,421。
- 无 RTL 改动：fmax 沿用 **494.72 MHz**。按主指标时间：130.4 → **128.9 µs**
  （**-1.14%**）；相对 97.8k/193.6 µs 基线 **-33.4%**；同频加速比
  CPU 4,065,440 拍 vs 63,760 拍 = **63.76× 同频** / **83.2× 时间**
  （10.72 vs 0.1289 ms）。
- 说明：小层当前是 AGU-bound（每 chunk S+G≈154 拍 > 最短 kernel 48 拍），
  kernel 缩短只兑现 K4 尾部等待，且 4 个变体一次性预热有固定开销，所以
  墙钟收益小于 array_busy 的 24% 降幅；这为后续 AGU gather 预取/命令队列
  留出了 kernel 余量。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代 post/cw 全 0 diff，
  8,949,604 拍）；tiled smoke **296/296 逐字一致** + 24 核契约 PASS、
  stub_err=0/sat=0（6,792,216 拍）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 217 passed + 98 subtests。


## 2026-12-22：AGU 0x0530 预挂命令队列 + burst gather AR 预取（63.8k → 61.1k，123.0 µs，-4.56%）

**1) AGU 命令队列（0x0530，深度 1）**
- RTL `cgra_top_tiled`：新增 `0x0530` 预挂命令寄存器/队列项，捕获启动所需的
  `SRC/TSTEP/MOD/bank/tiles/lanes/tdst`；当前 run 完成当拍（或状态机 IDLE）
  自动接续，主机可在 0x0520 写完第一笔后立即写 0x0530 第二笔。
  `0x0520/0x0530` 读回 busy 都包含队列项（`g_busy || g_cmd_q_valid`），
  done=`g_done_q && !g_cmd_q_valid`，避免最后一笔完成前 done 误脉冲；
  0x0530 读与写同地址，保证 CVA6 store→load 保序。
- 软件：新增 `WL_G_NEXT=0x0530`、`wl_agu_post_tm`/`wl_agu_post_next_tm`/
  `wl_agu_wait_next`；小层 `zero_msg && !need_msg_out` 快路径把 c=1..3 的
  `S(c-1)+G(c+1)` 两笔连续下发，只在 0x0530 轮询一次（perf 口径 114 对/解码）。

**2) burst gather 跨 lane/段 AR 预取**
- RTL：`g_gp_arvalid` 在 burst gather 最后一个 R beat 同拍，用已有
  `g_ovl_*`（段/lane 选择、`g_ovl_sword`、`g_ovl_barlen`、`g_ovl_t1c`、
  `g_ovl_tl_next/th_next`）给下一段/下一非 const lane 发 AR；SoC AXI slave
  的 1 项读地址队列在 A_RD 最后一拍直接接住，下一拍继续 R，省掉每段一次
  B_AR 往返。dpair 模式（signpack 上传）不参与（`!g_dpair_q`），避免其
  每拍双 bank 写地址公式与 burst 段逻辑冲突。

**结果**
- perf（rdcycle 墙钟）：63,760 → **61,091 拍**（**-2,669，-4.56%**），
  stub_err=0、exit 0x600D、迭代数 1；硬件 array_busy 28,657（阵列计算量
  不变），array_runs 217；dma_ar_wait 79。
- profile（total 66,682）：层内 host 14,635、AGU load 1,837、gather 6,402、
  kernel 8,144、scatter 21,458、层外 host 4,709、硬判决+flush 6,392
  （快路径把 S+G 两笔合并后 timer 分摊在 scatter 桶，gather 偏小，仅作总量参考）。
- 综合/STA（nangate45, 2ns, PERF_DISABLE）：cells **218,492**（映射后）；
  面积 **333,184.7 µm²**（+3.27%）；WNS **-0.0134 ns**；OpenSTA fmax
  **496.68 MHz**（**+0.39%**）。
- 按主指标时间：128.9 → **123.0 µs**（**-4.56%**）；相对 97.8k/193.6 µs
  基线 **-36.5%**；同频加速比 CPU 4,065,440 拍 vs 61,091 拍 =
  **66.55× 同频** / **87.2× 时间**（10.72 vs 0.1230 ms）。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代 post/cw 全 0 diff，
  8,975,151 拍）；tiled smoke **296/296 逐字一致** + 24 核契约 PASS、
  stub_err=0/sat=0（6,794,756 拍）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 220 passed + 98 subtests。


## 2026-12-22：开源 EDA 工具链升级（Yosys 0.72 / OpenSTA 3.2.0）

**新的默认工具链**
- `third_party/eda/oss-cad-suite`：2025-04-20 → **2026-12-21**
  （Yosys **0.52+63 → 0.72+34**，Verilator **5.035 → 5.055**，
  Icarus Verilog **13.0 → 14.0**）；`tools/fetch_eda.sh` 的 `YOSYS_TAG` 已同步 pin。
- OpenSTA：Ubuntu 2.0.17（2019 包）→ **3.2.0**（parallaxsw 官方 master
  commit `796cda403f12824da342c81c8297b3b1f08adf50`，2026-12-22），源码
  构建于 `third_party/eda/opensta`，依赖 CUDD 3.0.0（`third_party/eda/cudd`）。
- iEDA 保持现有 2025-07 二进制：上游无新 release，且仅作第二 STA/功耗口径。

**为适配新版做的必要修改（均不改变 RTL 逻辑）**
- Yosys 0.72 删除了 `renames` pass：`cgra_top_syn.tcl` /
  `cgra_top_tiled_syn.tcl` 改 `yosys rename -wire`（Tcl 里裸 `rename`
  会撞 Tcl 内建命令）；`cgra_top_syn.tcl` 同时补读 `cgra_buf.sv` /
  `cgra_dff.sv`，并在 `read_slang` 前先读标准单元 liberty（显式
  BUF_X16/DFFR_X1 黑盒），加 `--ignore-initial` 跳过 `$value$plusargs`
  仿真初始化块。
- Yosys 0.72 自带的 `synth` 内部 ABC 改用 `&nf` new flow，先把网表映射一遍
  会吃掉约 15% fmax（实测默认流程 new STA 只有 451.7 MHz）。改为
  `synth -top $DESIGN -flatten -noabc`，让脚本后面的显式 ABC 从 generic
  gates 直接映射；面积/时序同时恢复并优于旧版。
- OpenSTA 3.2 把 `report_checks -group_count` 改为 `-group_path_count`，
  `sta_opensta.tcl` / `cpu_top_sta.tcl` 已更新。
- Verilator 5.055 按 IEEE 1800-2023 6.5 严格检查 use-before-declare：
  `cgra_top_tiled.sv` 的 `g_cmd_q_*` 声明移到 config always_ff 之前；
  各仿真 Makefile 增加 `-Wno-USEBEFOREDECL`（历史 RTL 的声明顺序，不改逻辑）。

**A/B 结果（cgra_top_tiled，nangate45，2 ns 约束，PERF_DISABLE）**

| 流程 | cells | 面积 µm² | WNS @2ns | OpenSTA fmax |
|---|---:|---:|---:|---:|
| 旧工具链（Yosys 0.52 + OpenSTA 2.0.17） | 218,492 | 333,184.7 | -0.0134 | **496.68 MHz** |
| 旧网表 + 新 OpenSTA 3.2.0（只看 STA 影响） | 218,492 | 333,184.7 | +0.1273 | 533.99 MHz |
| 新 Yosys 默认 synth（内部 ABC 预映射）+ 新 STA | 216,042 | 325,086.8 | -0.2140 | 451.68 MHz（回归，不采用） |
| **新 Yosys `-noabc` + 新 OpenSTA（新默认）** | **218,006** | **331,928.4** | **+0.3228** | **596.23 MHz** |

- 新默认相对旧工具链：fmax **+20.0%**（496.68 → 596.23），面积 **-0.38%**
  （333,184.7 → 331,928.4），cells -0.22%；按 61,091 拍计算，单次译码时间
  **123.0 → 102.5 µs（-16.7%）**。
- 注意：fmax 是「综合网表 + STA 工具」联合结果，不能把 20% 全归给 RTL；
  其中约 7.5% 来自 OpenSTA 3.2 的新延时计算（同一旧网表 496.68 → 533.99），
  其余来自 Yosys 0.72 + `-noabc` 的映射差异。历史 123.0 µs 及更早数字保留
  旧工具链口径，不与新基线直接混算。
- 复现：`make -C GPCP_RTL/syn syn DESIGN=cgra_top_tiled CLK_FREQ_MHZ=500`
  → `make -C GPCP_RTL/syn buf ...` → 新 `third_party/eda/opensta/bin/sta`
  跑 `syn/ppa/sta_opensta.tcl`（`syn/ppa/run_dp_ppa.sh` 已默认项目内 OpenSTA）。
- 新工具链验证：tiled smoke **296/296 逐字一致** + 24 核契约 PASS、
  stub_err=0/sat=0（6,794,756 拍）；分层差分门 PASS（42/42 层 + 1/2/1 迭代
  post/cw 全 0 diff，8,975,151 拍）；perf **61,091 拍**（与旧工具一致，
  Verilator 5.055 不改周期语义）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 220 passed + 98 subtests。


## 2026-12-22：小层 iter0 快路径 lane shape 按 deg 收缩（61.1k → 58.7k，98.5 µs）

**改动（纯软件，无 RTL）**
- `wl_tiled_layer` 的 iter0 单迭代快路径（`zero_msg && !need_msg_out`）把
  `wl_agu_shape(6u)` 改为 `wl_agu_shape(deg)`：i0 专用核（ldpc6/4/3/5_i0）
  只读前 deg 条真实 lane，原来的 6-deg 条 padding/const lane 每个 c 的
  gather/scatter 都被 AGU 走了一遍，属于纯浪费。
- 多迭代（iter>=1）仍保持 shape=6：`ldpc6` 需要 padding 边填
  0/32000 恒等元，不能省；分层差分门的 2 迭代 case 已覆盖这一点。

**结果**
- perf（rdcycle 墙钟）：61,091 → **58,705 拍**（**-2,386，-3.91%**）；
  stub_err=0、exit 0x600D、迭代数 1。
- fmax / 面积/RTL 不变：沿用 EDA 升级后的 **596.23 MHz**、331,928.4 µm²、
  218,006 cells；按主指标时间 102.5 → **98.5 µs**（-3.9%）。
- profile（total 66,682→64,784）：scatter 21,458→19,519、gather 6,402→6,015、
  AGU load 1,837→2,472（shape 切换的额外 0x0408/0x0418 写）、
  kernel 8,144→8,598、层内 host 14,635→14,025、层外 host 4,613、
  硬判决+flush 6,430。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代 post/cw 全 0 diff，
  8,948,991 拍）；tiled smoke **296/296 逐字一致** + 24 核契约 PASS、
  stub_err=0/sat=0（6,793,427 拍）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 220 passed + 98 subtests。


## 2026-12-22：小层 iter0 调度全展开 + burst gather 同 bank 背压（58.7k → 56.5k，96.6 µs）

**关于「小层 post 两两批量搬移」的结论**
- 先按提议评估 G/S 两两合并：5 个 c 固定占双 bank 流水（K(c) 在 bank c&1，
  S(c-1)+G(c+1) 在另一 bank）。把 G(c)、G(c+1) 或 S(c-1)、S(c) 合成一笔
  需要同时占两个 bank，之后 kernel 必须等两笔都完成才能启动，窗口重叠全部
  丢失；按实测单 run ~65 拍的模型推演，多数 deg 反而变慢（deg4 约 +0，
  deg6 +60/层），因此**不采用**「把 10 个 run 并成 6 个」的结构。
- 改为做等价的「批量省开销」：把 iter0 单迭代快路径 5 个 c 完全展开，去掉
  循环里的 c 判断、bank 计算与 zero_msg/need_msg_out 分支；S(4) 的 scatter
  用 0x0520 发出后，在它执行期间把下一层的 LANES shape 预先写入（下一层
  入口直接命中缓存）。

**RTL：burst gather 同 bank 写口背压（关键使能）**
- 小层 i0 核的 spill 区固定在物理 bank0（地址 33..58，flip32 不翻 >=32），
  奇数 c 的 kernel（pe flip=1）仍会写 bank0；原调度靠时间错开，展开后 host
  变快，G(2)/G(4) 的 burst R 拍会与 spill ST 撞同一 bank，host 写被 PE
  优先级吞掉（`tile_bank_conf` 断言可复现）。
- `cgra_top_tiled.sv`：新增 `g_burst_beat_ok = !(tile0_spad_we &&
  (tile0_pe_wbank == g_dword[6]))`。冲突时拉低 `m_axi_rready`、冻结 burst
  状态机与 `g_wr_en/g_burst_pair`，让 AXI 保持该 R 拍下一拍再写。dpair
  只在阵列空闲时用，不受影响。
- 该修复同时消除了原设计里「PE spill 与 burst gather 同 bank 写口竞争」
  的潜在数据丢失窗口。

**结果**
- perf（rdcycle）：58,705 → **56,499 拍（-2,206，-3.76%）**。
- 综合（Yosys 0.72 `-noabc`）：**217,977 cells / 331,219.5 µm²**
  （原 218,006 / 331,928.4，-0.21%）；OpenSTA 3.2：WNS **+0.2910 ns**，
  fmax **585.13 MHz**（原 596.23，-1.86%）。
- 主指标：98.46 → **96.56 µs（-1.93%）**；相对 EDA 升级时 61,091 拍 /
  596.23 MHz 的 102.5 µs 累计 -5.8%。
- profile（total 60,125，带打点开销）：层内 host 14,025→7,968、
  AGU load 2,472→2,083、gather 6,015→7,416、kernel 8,598→10,010、
  scatter 19,519→18,301、层外 host 4,588、硬判决+flush 6,413。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代 post/cw 全 0 diff，
  8,948,991 拍）；tiled smoke **296/296 逐字一致** + 24 核契约 PASS、
  stub_err=0/sat=0（6,788,136 拍）；conformance 8 passed/0 failed/4 skipped；
  cgracc pytest 11 failed（既有基线）+ 220 passed + 98 subtests。


## 2026-12-22：小层 AGU 硬件序列器（56.5k → 51.4k，93.0 µs）

**动机**：小层 iter0 的 5 个 c 双 bank 流水是固定模式（10 次 post run +
5 次内核起停）；主机侧每次 run/轮询的 MMIO 往返占约 8k 拍。把这套固定
顺序做成硬件微序列，主机每层只写一笔描述符、轮询一次。

**RTL**
- `cgra_top_tiled.sv` 新增 0x0540 小层序列器：21 条微码（G0,K0,G1,waitK0,
  K1,S0,G2,waitK1,K2,...,S4）。描述符 64 位：
  [15:0] kcyc、[24:16] krow、[30:25] lanes、[31] lane 表 buffer、
  [61:32] post_src[31:2]、[62] start；读回低两位 {done,busy}。
- 序列器内部发 AGU burst run（固定 tstep=1/mod=80/step=1）与 packed 内核
  start（同拍写 PE bank/flip32），每笔 AGU run 的 bank 在 start 同拍写
  DSTB bit6，地址路径不加运行期 mux。
- 顺带修复 burst gather 预取的真实竞争：`g_gp_arvalid` 现在要求
  `g_burst_beat_ok`（最后 R beat 本拍真被接收）才发下一 lane/段 AR。
  否则 PE 同 bank 写冲突拉低 RREADY 时，SoC 会先收下预取 AR，AGU 下拍
  又在 B_AR 重发同一 AR，形成无人接收的第二个读 burst，SoC 卡在 A_RD，
  scatter 的 AW 永远等不到 ready。`g_run_finish` 的 gather 项也补上
  `g_burst_beat_ok`，避免最后 beat 未被接收就提前 done。

**软件**
- `wl_seq_start/wl_seq_wait`（0x0540）：每层一笔描述符 + 一次轮询；
  启动后立刻把下一层 lane 表预装到另一缓冲槽（与整层执行重叠）。
- 小层 iter0 快路径整体改走序列器；`g_pe_bank=2`（K4 以 bank0/flip32 结
  束）保持缓存一致。

**结果**
- perf：56,499 → **51,442 拍（-8.95%）**。
- 综合：**218,868 cells / 332,949.0 µm²**（原 217,977 / 331,219.5，
  +0.41% / +0.52%）；OpenSTA 3.2：WNS **+0.1914 ns**，
  fmax **552.92 MHz**（原 585.13，-5.5%，序列器控制逻辑代价）。
- 主指标：96.56 → **93.04 µs（-3.65%）**。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代 post/cw 全 0 diff）；
  tiled smoke **296/296 逐字一致** + 24 核契约 PASS，stub_err=0/sat=0
  （6,786,115 拍）。

### 2026-12-22 附：post 16-bit 数据通路评估（未采用）

- 完整实现了 RTL `CTRL[15]` p16 模式（burst gather 4×int16→4 tile、
  burst scatter 4 tile→4×int16、dpair、overflow sticky）和软件
  `wl_ldpc_decode_cgra_inplace_i16` 入口（补丁保存在 `tmp/p16_v2.patch`）。
- 单看 42 层译码循环：p16 **41.1k 拍 vs 44.9k 拍**（快 3.8k）。
- 但 int16 硬判决没有对应的 CGRA signpack 核：3 个 pass 的 dpair 输入布局
  是 int32 字，p16 下只能回退 CPU 逐元素符号打包（约 +10k 拍），整帧
  **58.0k 拍 > 51.4k**；且 p16 的地址/打包 mux 会增加关键路径延迟。
- 结论：**不采用**。下一步要做 post16，必须先做 int16-aware signpack 内核
  （或等价的可加载 int16 布局），否则净时间退步。


## 2026-12-22：LDPC 专化清理（0x0540 可编程微任务引擎 + 旋转表可选域扩展）

**0x0540：固定 21 步微码 → 可编程微任务 RAM**
- `cgra_top_tiled.sv` 不再包含 `G0,K0,G1,...S4` 的 LDPC 小层调度常量：
  改为 32 槽 × 16-bit uop RAM（0x0600..0x06FF，每槽 8 字节）。每条 uop：
  `[1:0] op`（END/AGU/KROW/WAIT_ROW）、`[2] bank`、`[3] dir`、
  `[9:4] lane_base`、`[10] step`、`[11] flip32`。
- 描述符格式不变（kcyc/krow/lanes/prog/post_src/start）；`[31]` 改为程序
  槽选择，槽的 `lane_off` 与 `tstep/mod` 由 0x0548/0x0550 配置。LDPC 的
  bank 顺序、lane 基址、flip32 全部在 `wl_ldpc_cgra.c` 的 21 条微程序里。
- 软件新增 `wl_seq_init()`：一次性下载 21 条 uop + 两个表槽配置；
  `wl_seq_start()` 仍每层一笔描述符。RTL 已无 LDPC 调度常量。

**旋转表：从通用路径隔离为可选域扩展**
- `cgra_array` 新增 `CYC_EXT` 参数（默认 1），关闭时 PE 地址直通，不消耗
  每 bank 循环偏移/读零/写抑制逻辑；`cgra_top` 同步增加参数并传给阵列。
- `cgra_pe_p3.sv` 删除 tiled 路径从未使用的 `spad_rot` 端口；
  `cgra_top_tiled` 删除对应悬空线网。tiled 基线不再带 LDPC 旋转语义。
- `cgra_pkg` 的 REG_ROT_* 注释改为“结构化稀疏码的可选扩展”，不再把
  CN/BN 语义写进通用寄存器说明。

**结果**
- perf：51,442 → **51,738 拍（+0.58%）**；综合 **217,940 cells /
  331,033.0 µm²**（-928 cells / -0.58%）；OpenSTA 3.2 WNS **+0.1908 ns**，
  fmax **552.74 MHz**（-0.03%）；主指标 93.04 → **93.60 µs（+0.61%）**。
  这是为“RTL 不认识 LDPC 调度”付出的小幅固定开销，换来后续换制式只换
  微程序。
- 验证：分层差分门 PASS（42/42 层 + 1/2/1 迭代全 0 diff）；tiled smoke
  **296/296 逐字一致**、stub_err=0/sat=0（6,787,710 拍）；PDSCH BN1
  旋转扩展回归 PASS（520 values，0 errors）；conformance 8 passed/0 failed/
  4 skipped；cgracc pytest 11 failed（既有基线）+ 220 passed + 98 subtests。


## 2026-12-23：更多算子下沉 CGRA（tiled 非 LDPC 块核：FFT8 + FIR8）

**动机**：此前 tiled CGRA 路径上只有 LDPC min-sum（及 CRC/bitops）；
「通用通信处理器」验证缺口是只压测到单算子形态。先补两类与 LDPC 不同的
访存/计算块核，并给一条独立的逐字门禁（不触碰 PHY 链 golden）。

**新增 `wl_tslice_*` 核**（`wlbench_cgra/core/wl_tslice.c`，同 16 tile 切片通道，
自动获得 host 切片桩；`%0` 数据区间由 `--outline-bound` 钉为 `[-8192,8192]`）：
- `wl_tslice_fft8`：8 点 radix-2 DIF 定点 FFT，每 tile 1 块（re 0..7/im 8..15），
  16 tile = 128 点/调用；Q14 旋转因子 c=11585，仅 W8^1/W8^3 走 OP_MUL，
  W8^2=-j 用交换取负；每级 >>1（整体 /8）；**172 拍 / 2 段 [82,90] / 16 字**。
- `wl_tslice_fir8`：8 抽头 FIR，每 tile `x[0..14] + h[16..23]` → 覆盖
  `data[0..7]` 为 `sum(x*h)>>12`；系数随数据动态传入；**182 拍 / 2 段 [84,98] /
  24 字**；16 tile = 128 输出/调用。

**门禁**：`GPCP_RTL/sw/soc/bench/wl_tiled_ops_bm.c` +
`GPCP_RTL/tools/checks/check_tiled_ops.py`，目标 `run-wlbench-tiled-ops`：
- FFT8 随机输入 16×16=256 字 + 两个解析锚点（单位冲激 → 全 bin 512；
  全 1 实部 → bin0=4096、其余 0），与 host 参考 C **0 diff**；
- FIR8 16×8=128 输出与 host 参考 C **0 diff**；
- stub_err=0、stub_sat=0；仿真 **99,391 拍**（3 次 FFT8 + 1 次 FIR8 调用 +
  host 造数/搬运）。
- 契约检查：`check_stub_contract` PASS（26 个内核调用序列），manifest 25 核
  （新增 `wl_tslice_fft8`/`wl_tslice_fir8` 追加在尾部，既有核顺序/基址不变）。

**回归**（RTL 无改动，无需重新综合/STA；LDPC 主指标维持 51,738 拍 / 93.60 µs）：
- LDPC 分层差分门：42/42 层 + 解码 1/2/1 迭代全 0 diff，stub_err=0；
- tiled 整链 smoke：**296/296 逐字一致**、stub_err=0/sat=0、6,778,050 拍
  （代码布局微变导致与旧 6,787,710 差 -0.14%，结果不变）。


## 2026-12-23 续：Viterbi ACS 块核 + FFT8/FIR8 进真实 PHY 链数据门禁

**1) `wl_tslice_viterbi_acs`（第三类算子：状态比较/判决）**
- `wlbench_cgra/core/wl_tslice.c` 新增：每 tile 4 连续状态（16 tile = 64 状态/调用），
  `data[0..7]`=前驱 pm[8*(t&7)..+7]，`[8]=l0` `[9]=l1`，`[10]`=16 位 trellis 符号
  标志，输出 `[11..14]=npm`、`[15]=4 位判决`。无乘法（加法/选择/比较），
  `--outline-bound=-1e9:1e9`；**349 拍 / 2 段 [170,179] / 输入 16 字**。
- 块核门禁 `run-wlbench-tiled-ops` 扩展：Viterbi 参考跑 24 步、初始 pm 同
  `WL_VIT_NULL=-1e9`，每步 64 状态 pm 与 64 位判决逐字比对：**pm_diff=0、
  dec_diff=0**（1536 状态）；FFT8 256 字+锚点、FIR8 128 输出仍 0 diff。
  仿真 740,882 拍，stub_err/sat=0。

**2) PHY 链真实数据门禁 `run-wlbench-tiled-phy-ops`**
- 新增 `sw/soc/bench/wlbench_cgra_tiled_phy_ops_bm.c` + `check_tiled_phy_ops.py`：
  用 `wl_bench_prepare`/`wl_bench_run` 走与整链 smoke 同参的 1 PRB/simplified
  CP-OFDM 链（n_fft=64, n_sc=12, n_sym=14），**不改默认 296 字 golden 链**，
  只消费真实链路数据做算子验证：
  - FFT 路径：每个符号的频域 grid → FP64 IFFT 得时域 → 两级 FFT8 块核做 64 点
    固定点 FFT（自适应缩放 ±8192，2 次块核调用/64 点）→ 与频域参考逐 bin 比：
    **rel_rms = 756 ppm（7.56e-4）≤ 2e-3**；
  - FIR 路径：RX LS 信道估计 `h_ls` → PHY 的 [1/4,1/2,1/4] 平滑经 FIR8 块核
    （h Q12=1024/2048/1024）→ 与 FP64 参考逐 SC 比：**rel_rms = 66 ppm ≤ 2e-3**；
  - 真链路完整性：`prepare_rc=0`、`rx_ok=1`（CRC ACK）、stub_err=0/sat=0；
    仿真 15,908,636 拍。

**回归**（RTL 无改动，无需重新综合/STA；LDPC 主指标仍 51,738 拍 / 93.60 µs）：
- LDPC 分层差分门：42/42 层 + 1/2/1 迭代 0 diff，PASS（8,920,102 拍）；
- tiled 整链 smoke：**296/296 逐字一致**、stub_err/sat=0、6,774,082 拍；
- 契约：27 个内核调用序列 PASS，manifest 26 核（新增 `wl_tslice_viterbi_acs`
  追加尾部，既有核顺序/基址不变）。


## 2026-12-23 续 2：整链分段 profile 门禁 + LDPC 编码器去 build/位打包（-29% run）

**新增整链 profile 工具（不进正式口径）**
- 目标 `run-wlbench-cgra-tiled-profile`（独立 BUILD=sw_cgra_tiled_prof，WL_PROFILE=1）：
  `wlbench_cgra_bm.c` 在结果区 32-bit 偏移 384 写三段（init / run_to_end /
  pack）与 `wl_phy.c` 的 `PROF_MARK` 11 段 + bucket0 8 个细分 + 编码器内部
  3 段；`tools/checks/parse_chain_prof.py` 输出表格。
- 基线（优化前，6,760,115 拍总仿真）：
  - **init = 3,295,571（48.8%）**（`wl_state_init` 显式清零 12MB state）；
  - run_to_end = 3,450,000；pack 0.01M；
  - 运行段：bucket0 TX 编码链 1.366M（39.6%）、未入 11 段（MAC/调度等）0.404M
    （11.7%）、TX IFFT+CP+卷积 0.408M、RX 噪声+grid 0.375M、RX FFT 0.231M、
    descramble/解速率匹配 0.285M、eq+demap 0.162M、map 0.095M、h_fft 0.086M、
    LDPC 译码+CRC 0.036M（1.0%，已 CGRA）；FFT/IFFT 合计 0.64M（18.7%）。
  - bucket0 细分：**LDPC 编码 1,058,341（30.6% run）**、CB info+CRC24B 104k、
    TX Gold 加扰 92.8k、速率匹配 select 37.5k、info+CRC24A 36k、enc 拷贝 25k。

**修复：`wl_ldpc_encode` 误触发全图构建 + Zc=80 位打包编码**
- 实测 `wl_ldpc_encode` 内 1.058M 拍中 **~860k 是 `wl_ldpc_build`**：编码只用
  `wl_bg2_shift` 移位表，根本不需要 CSR 图（注释早有“叶核路径不 build”）。
  改为 `zc_ok()` 校验；解码/伴随式仍各自按需 build。
- 新增 `ldpc_encode_z80`：52 块 × 80-bit 用 `(lo,hi)` 64 位字表示，移位异或
  都是字操作，末尾拆回 0/1 字节；与标量实现逐位一致（200 随机向量 ×
  zc=80 + zc=208 回退对照 0 差异）。内部耗时：pack 7.7k + core/rows 16.5k +
  unpack 29.4k = 53.6k 拍（1 次调用）。

**结果**
- LDPC 编码：1,058,341 → **53,795 拍（-94.9%，19.7×）**；
- bucket0：1,366,380 → **362,140**（run 39.6%→14.8%）；
- run_to_end：3,452,637 → **2,448,652 拍（-29.1%）**；
- 整链 smoke 总拍：6,774,082 → **5,750,005 拍（-15.1%，≈10.4 ms @552.74 MHz）**；
- 注意：init（12MB state 清零）现在占整链 57.3%，是冷启动一次性成本；
  run_to_end 2.449M 拍是稳态单 slot（1 PRB）口径（4.43 ms）。
- 回归：tiled smoke **296/296 逐字一致**、stub_err/sat=0、5,750,005 拍；
  layers 42/42 + 1/2/1 迭代全 0 diff PASS；契约 27 内核调用序列 PASS。
  RTL 未改，LDPC 主指标仍 51,738 拍 / 93.60 µs。
- 下一步按新 profile：run 内最大项变为 TX IFFT+CP+卷积 0.408M、RX 噪声 0.375M
  （信道仿真非 DUT）、descramble/解速率匹配 0.285M、RX FFT 0.231M、
  eq+demap 0.162M、MAC/段外 0.404M；固定点 CGRA FFT/比特算子批处理是主战场。


## 2026-12-23 续 4：bit-exact 软件快路径（清零域/内联/Gold 跳转/CPU CRC/EESM 复用）

全部改动只在 `wlbench_cgra/core` 与 `wlbench_cgra/include/wl_bitops.h`；
**不碰 RTL / 不改任何数值结果**（296 字 golden 仍逐字一致），LDPC 主指标
维持 51,738 拍 / 552.74 MHz / 93.60 µs。

| 改动 | 根因（PC 采样/分段） | 效果 |
|---|---|---|
| `wl_state_init` 只清语义可达区 | 9.45MB state 全清占 init 3.17M；`ues[1..16)` 与随后的 `wl_phy_init` 又把 `phy_ctx` 清第二遍 | init 3,295,648→**1,031,429**（-68.7%）。`pack` 的 UE 槽改为 `k<n_ue` 才读 `ues[k]`，未用槽显式写 0；单 UB 场景语义等价 |
| `ph_mk/ph_add/ph_mul/ph_scale/ph_conj/ph_abs2` 加 always_inline | WCC 统一 `-fno-inline`，复数 helper 逐次真实调用（PC 采样 ~19 万拍） | run 2,448,652→2,132,287（-12.9%）；[2] 408k→222k、[9] 231k→132k |
| Gold 1600 拍预热改 GF(2) 线性跳转 | TX 加扰/LLR 解扰/DMRS 每包先跑 1600 拍 LFSR（3 处） | TX 加扰 92.8k→23.9k、[8] 95.4k→23.5k；总 -129k 拍 |
| tiled 路径 CRC24A/B 用位串行 CPU 等价式（`ph_crc_bits_cpu`） | 每 32-bit step 调一次 CGRA 桩：16 tile replicate 上传/下载/run ~4k 拍，739 位一包 25 step ≈ 10 万拍 | TX CB CRC24B 104.0k→17.7k、TX CRC24A 36.1k→7.8k、RX CRC24A 36.1k→7.8k、RX CB CRC 91k→0；总 -228k 拍。**结论：串行小状态控制留 CPU，阵列只跑数据并行核**（CRC 核仍在 manifest，契约 27 内核不变） |
| `wl_eff_sinr` 4 个 beta 共用一次 `wl_pow10` | EESM 对同一 `v/10` 每个 beta 重算 exp（软件浮点 18 项 Taylor） | 未入段（MAC 调度）403.8k→**290.9k**（-112.9k 拍）；逐位等价（同值复用、累加顺序不变） |

**最终口径（profile9 / smoke）**
- smoke 整链：**2,703,381 拍**（5,750,005 → 2,703,381，**-53.0%**），
  minstret 1,485,534，CPI 1.82；296/296 逐字一致、stub_err=0/sat=0、
  array_busy=29,717 / array_runs=221 / inst_issued=475,472。
- 三段：init=1,031,429（38.2%）run_to_end=1,661,457（61.5%）pack=8,874（0.3%）。
- 剩余 run 主要项（profile9）：噪声+grid 375.5k（信道仿真，非 DUT）、
  未入段 MAC 290.9k、TX IFFT+CP+卷积 222.7k、解扰/解速率匹配/LDPC 193.9k、
  TX 比特链 179.0k、均衡+解调 155.1k、RX FFT 132.2k、信道构建+h_fft 77.4k。
- 回归：layers 42/42 + 1/2/1 迭代全 0 diff PASS（8,915,705 拍）；tiled smoke
  296/296 PASS；契约 27 内核 PASS。


## 2026-12-23 续 5：1 PRB 整链 TX IFFT / RX FFT 迁到定点 CGRA（新契约 `--fx-phy`）

用户选“第 1 条”：把 PHY 数据面（起点 64 点 FFT/IFFT）从 double CPU 路径
迁到 tiled CGRA 定点切片核，并另立 golden/容差契约。本轮先完成 FFT/IFFT
（MMSE 均衡 / max-log 解调仍在 double 侧，作为后续阶段）。

**实现（`WL_CGRA_TILED` 下默认启用 `-DWL_PHY_FX_FFT=1`）**
- `wl_phy.c::ph_fft64_fx`：n_fft==64 的 FFT/IFFT 全走 `wl_tslice_fft8`
  两级分解（stage1 8 个 FFT8 块 → stage2 8 组）：
  - stage1 用 tile 0..7；中间级用 **Q15 int 旋转因子 + 每 k0 组 2^k BFP**
    平移到 tile 8..15（同缓冲双半区，无需清零/拷贝）；
  - 反变换复用同一前向内核：输入取共轭 → 正向 → 输出取共轭，因此核不变；
  - 输入/输出与 double 链路间只保留 64 点桥接（缩放/四舍五入/乘回 double），
    其余全部整数。
- **AGU burst 搬运**：主机缓冲转置为 `[local word][tile]`，16 lane 的源地址
  `base + l*16 + t` 连续（tstep=1，tdst=128），用一次 `gather_setup` +
  `0x0400` 64-bit 命令（CTRL[13] burst gather / dir=1 burst scatter）搬完
  16 tile × 16 字；替代 16 次逐 tile DMA（~17k 拍/调用）与逐元素 AGU，
  平移后单次内核调用开销降到广播 run + 两次 burst。
- 校验器新增 `--fx-phy`（`run-wlbench-cgra-tiled-smoke` 使用）：仅 5 个
  派生浮点统计字段允许有界偏差（raw/post BER ±20000/50000 ppm、EVM ±100
  mdB、NMSE ±200 mdB、SNR ±100 mdB），其余 291 字、header 24 字、协议/桩/
  阵列反向证据仍逐字/严格判定。

**数值（1 PRB smoke，对照旧 double golden）**
- 293/296 字逐字一致；仅 3 个派生统计偏离：
  `phy_evm_mdb` Δ=1 mdB、`phy_nmse_mdb` Δ=21 mdB、`phy_snr_est_mdb`
  Δ=22 mdB；`phy_raw_ber_ppm` / `phy_post_ber_ppm` 完全相同；
  tb_ok/tb_fail、ldpc_iters、bits、PRB/CC/CLASS/LAYER 全部精确一致；
  `stub_err=0`、`stub_sat=0`；`array_busy=39751`、`array_runs=279`、
  `inst_issued=636016`。

**性能（profile / smoke）**
- 整链 smoke：**2,833,794 拍**（上一版 2,703,381，**+130,413 / +4.8%**）；
  init 1,031,325 / run 1,790,154 / pack 8,828。
- 分段变化：TX IFFT+CP+卷积 [2] 222,661→284,879（+62,218）、RX FFT [9]
  132,181→205,723（+73,542）、信道构建+h_fft [1] 77,434→63,820（-13,614）。
- 归因：单次 FFT 固定点路径 ~13k 拍，其中 CGRA 执行+burst 搬运只占小头；
  主要成本是主机侧 double↔int 桥接与逐点缩放（29 次 FFT × 128 点入/出）。
  下一步：把 map/均衡/解调也定点化（去掉桥）、或一次打包 2 符号共用 16 tile
  把 58 次内核调用减半；否则 1 PRB 小向量下 CGRA 调度收益被桥接抵消。

**回归**：layers 42/42 + 1/2/1 迭代全 0 diff PASS；tiled-ops 算子门禁 PASS
（740,882 拍）；tiled-phy-ops PASS（rx_ok=1、FFT8→64pt rel_rms=1178 ppm ≤2000、
FIR8=56 ppm、stub_err=0/sat=0、12,047,183 拍；FFT 误差比 756 ppm 略升，因为
喂入/参考数据已是定点链输出再往返）；契约 27 内核 PASS。RTL 未改，LDPC 主
指标仍 51,738 拍 / 552.74 MHz / 93.60 µs。


## 2026-12-23 续 6：定点链回收周期 + MMSE/解调定点化评估

**1) ph_sqrt/ph_log 逐位一致的快速实现（wl_phy.c 内部）**
- PC 采样显示 `wl_sqrt` 268k、`wl_log` 134k（主要是 `ph_gauss`）。
- `ph_sqrt_fast`：位技巧给 2 的幂初值后 10 次 Newton（原 48 次从 1 起步）；
  `ph_log_fast`：IEEE754 指数位直接取 [1,2) 尾数与 k 替代 while 倍增。
  两者与 `wl_math.h` 原实现**逐位相同**（1e-15..1e15 随机 9.3 万点验证 +
  smoke 296/296 结果字不变）。仅替换 wl_phy.c 内 5 处热点调用，不动头文件
  （避免触发 emit）。
- 效果：[3] RX 噪声 376,123→190,094（-186k）；run 1,790,154→1,603,758；
  smoke 总拍 **2,641,853**。与上一版 double FFT 基线（2,703,381）比
  **-61,528（-2.3%）**：定点 CGRA FFT 的 +130k 代价已被抵消并转正。

**2) MMSE 均衡 / max-log 解调定点化评估（实现后回退）**
- 在 `wl_scalar_blk.c` 试过 Q16 定点路径（先调 `wl_q16_*` 叶函数，再把
  Q16 算术内联进同文件以去掉跨 TU 调用）：结果字与 double 路径完全一致
  （EVM/NMSE/SNR 偏差仍为 1/21/22 mdB，BER 不变），但周期：
  - Q16 调外部叶函数：smoke 3,067,051（+233k vs 2,833,794）；
  - 内联 Q16 算术后：3,001,698（仍 +168k）。
- 归因：在 double 数据面边界上，每 SC 4 次 `from_d` + 2 次 `to_d` + 2 次
  int64 除法 + 符号/饱和判断的总成本高于 CVA6 硬件 double 叶核；解调同样
  多出每符号 2 次 double→Q16 转换。
- 结论：**均衡/解调的定点化收益前提是端到端保持定点（map→CE→FFT→eq→
  demap 不再回 double），或真正下沉为 CGRA 块核**；仅替换中间两段落反而
  变慢。已回退该尝试，保留一条可复现实验结论。

**3) 两符号打包共用 16 tile 的 FFT 调用减半评估**
- 当前 29 次 FFT 的 CGRA 调度+AGU burst 开销合计仅 ~60–80k 拍（58 次内核
  调用），打包 2 符号/次只能省 ~30–40k；主要成本是 29×64 点主机侧
  double↔int 桥接/缩放（`ph_fft64_fx` 331k）。打包需重排 TX/RX 循环与
  随机序列顺序，收益/风险不划算，本轮不做；待端到端定点化后一起收。

**本轮 profile（2,643,937 拍）**：init 1,031,379 / run 1,603,758 / pack 8,800；
[2] 286,861、[9] 205,535、[3] 190,094、[6] 194,979、[0] 180,171、[5] 154,701。
回归：smoke `--fx-phy` PASS（293 逐字 + EVM/NMSE/SNR Δ=1/21/22 mdB）、
layers 42/42 PASS、契约 27 内核 PASS、stub_err/sat=0。RTL 未改，LDPC 主指标
仍 51,738 拍 / 552.74 MHz / 93.60 µs。


## 2026-12-23 续 7：端到端定点 RX 数据链（Q12）+ TX IFFT 窗口输入

**动机**：续 6 证明在 double 边界上把均衡/解调换成 Q16 反而更慢（每 SC 要
from_d/to_d 转换 + int64 除）。本轮把 RX 从 FFT 输出到 LLR 全链路改成
Q12 整数数据面，只在统计/外部字段边界回 double（仍只在 n_fft==64 启用）。

**实现（`WL_CGRA_TILED && WL_PHY_FX_FFT`）**
- `ph_fft64_fx_core(x, inverse, win_off, win_sc, qre, qim)`：
  - 输入 max 扫描改用 `__builtin_fabs`（fabs.d）；TX IFFT 只扫描/转换
    `[off, off+n_sc)` 窗口（52 个零 bin 直接置 0，数值 bit-exact）；
    RX FFT 仍全 64 点；
  - RX FFT 输出不再转 double：`gq = round(g*2^28)`（Q16 of Q12），每 bin
    `(v*gq + 32768)>>16` 得 Q12 整数；符号循环里对 12 个有效 SC 直接加
    量化噪声/干扰（`ph_fx_rd(nr*4096)`），写 `s_fxg_re/im` 与量化
    `p->grid`（`q/4096` 是精确 double，rx_only 入口无损还原 Q12）。
- 定点 RX（Q12；噪声方差 sigma2 用 Q20）：
  - DMRS LS：偶数 SC `grid*conj(±1/√2 → Q12=2896)` 累加（Q24>>12）→/2
    → 奇数 SC 线性插值 → 可选 [1/4,1/2,1/4] 平滑；`p->h_ls/h_est` 仍写
    double（外部消费者：phy_ops 的 FIR 参考）。
  - sigma2：h_ls 偶数 SC 二阶差分平方和（Q24），
    `sigma2_q20 = s2sq*2/(48*cnt)`；sigma2_eff（干扰合并）沿用 double
    公式后转 Q20。
  - 均衡：原 MMSE+去偏在 `mu>1e-6` 时恒等于 ZF `y·conj(h)/|h|²`；每 SC
    一次 32-bit 倒数 `invp=(1<<30)/p2q12`，`eq=num*invp>>30`、
    `term=s2eff*invp>>18`（全乘法）；eq clamp ±4.0。
  - max-log 解调：每 axis 先算 M 个平方距离（Q24），再按 Gray 树取 min
    差；m=1/2/3 展开（`fx_demap_axis1/2/3`，同 double 叶核
    `wl_demap_qam64_blk` 分组），m=4(256QAM) 保留通用循环；每符号一次
    32-bit 倒数 `invs=(1<<28)/s2d_q20`，`llr=(diff*invs)>>26` clamp ±4096。
  - EVM（Q12 最近星座点 slice，Q24 误差/参考功率累计）、raw 硬判决统计
    在整数内完成；nmse/snr/evm 统计与 `p->st.sigma2` 在边界转 double。
- 过程教训：通用循环+栈数组的定点 demap 比原 double 展开叶核反而慢
  （[5] 154.7k→202.6k）；按 m 展开后 [5] 降到 78.9k。无分支 clamp/raw
  （`(t>>63)` 掩码）实测 +3.8k，已回退。

**数值（`--fx-phy` 契约）**：非 perf 296/296 与 golden 逐字相同
（raw/post BER 完全一致，TB 仍按 1 iter 失败）；仅 EVM Δ7 mdB、
NMSE Δ28 mdB、SNR Δ8 mdB（容差 100/200/100）。

**性能（1 PRB smoke）**

| 项 | 改前 | 改后 | 变化 |
|---|---:|---:|---:|
| 总拍 | 2,641,853 | **2,535,572** | **-106,281（-4.0%）** |
| run_to_end（profile） | 1,603,758 | 1,492,429 | -111,329 |
| [2] TX IFFT+CP+卷积 | 286,861 | 245,481 | -41,380（窗口输入） |
| [5] 均衡+解调 | 154,701 | 78,955 | -75,746 |
| [9] RX FFT | 205,535 | 206,244 | +709（持平） |
| [3] RX 噪声+grid | 190,094 | 194,441 | +4,347（量化噪声/grid） |

**回归**：tiled smoke 296/296 @2,535,572、layers 42/42 + 1/2/1 迭代 0 diff、
契约 27 内核 PASS、stub_err/sat=0；tiled-ops PASS（740,882 拍）；
tiled-phy-ops PASS（rx_ok=1，FFT8→64pt rel_rms 1184 ppm，FIR8 68 ppm，
12,132,398 拍）。RTL 未改，LDPC 主指标仍 51,738 拍 / 552.74 MHz / 93.60 µs。


## 2026-12-23 续 8：基带 DUT 侧实现优化（解扰/CRC/速率匹配/映射/LDPC unpack/AGU 复用）

用户明确区分口径后，本轮只动真实基带/LDPC 运算（唯一的例外是删除 p->enc
调试快照，单独标注为仿真加速，不计入基带改进）。

| 改动 | 位置 | 说明 | 收益（拍） |
|---|---|---|---|
| RX 解扰改 CPU 无分支 | `wl_bitops.c::wl_scr_llr_mask_blk` | tiled 路径原走 16-tile 切片核（256 元素/调用，打包+gather/run/scatter+解包）；解扰只是 int16 按 mask 取反，改 CPU 无分支（`x ^ ((x^nx)&m)`，-32768→32767 保持） | ~-60k（wl_scr_llr_mask_blk 33.6k+wl_tslice_scrllr16 16.1k+搬运） |
| LLR 缓冲清零/合并 | `wl_phy.c::ph_cb_rx` | 4160 字清零改 8B 对齐 64-bit 展开写（write-through store 减半）；`PUNCT+(j%TX)` 改增量回绕（去 864 次整数除） | -19k（38.1k→18.9k） |
| TX 速率匹配去中间拷贝 | `wl_phy.c::ph_cb_tx` | 删除 `s_rm_d[4000]` 逐位拷贝，直接读 `p->cw_cb+PUNCT`（0/1 且 != WL_RM_NULL）；`wl_rm_select_blk` 去 `%` 增量索引 | t[5] 41.1k→11.5k（-29.6k） |
| CRC24A/B 字节表 | `wl_phy.c::ph_crc_bits_cpu` | 位串行改 8-bit 表：`s'=((s<<8)&0xFFFFFF)^T0[(s>>16)&0xFF]^Tin[byte]`（T0/Tin 为编译期常量表；32-bit 对齐补零+3 零字节语义不变，随机 300 组×15 长度逐位验证） | 42.3k→30.6k（-11.7k） |
| QAM 映射 LUT 内联 | `wl_phy.c::wl_phy_map` | tiled 链不再逐符号调 CGRA 叶核 + double 中转；直接内联同一 Q15 表、同式 `(double)q15*2^-15`（逐位一致） | [8] 27.4k→20.9k（-6.4k） |
| LDPC 编码 unpack 展开 | `wl_ldpc.c::ldpc_encode_z80` | 52×80 bit 输出按 8-bit 组展开写（每 8 bit 一次 shift + 8 次取位），替代逐 bit 循环 | 54.4k→约 40k（-14k） |
| FFT8 AGU 配置复用 | `wl_phy.c::ph_fx_fft8_run` | 29 次 FFT 的形状/lane 表完全相同且连续执行（无其它 AGU 使用者）；改为每条链路首次 `gather_setup`，之后仅发 0x0400 命令；进 ph_cb_rx（LDPC 会重配 AGU）时失效 | [2]+[9] 合计约 -20k |
| （非基带）删除 p->enc 调试快照 | `wl_phy.c` | 4160 B/码块逐位拷贝无任何运行时消费者、不在结果契约；仅保留给调试的旧字段不再填充 | -25.4k（**仿真/调试加速，不计入基带改进**） |

**结果（1 PRB smoke）**：2,535,572 → **2,340,057 拍（-195,515 / -7.7%）**；
profile total 2,338,140（init 1,031,347 / run 1,297,985 / pack 8,808）。
分段： [0] 183,360→109,423、[2] 245,481→235,543、[9] 206,244→196,096、
[6] 192,564→99,705、[8] 27,367→20,923、[7] 6,462→5,099；[1]/[3]/[4]/未入
基本不变（台架项未动）。**其中基带 DUT 约 -170k，仿真/调试加速 -25.4k。**
按上一轮口径估算，净基带 PHY 数据面约 0.81M → **约 0.64M 拍**；bench 总量
2.34M 仍包含 init 1.03M、信道仿真约 0.34M、MAC/链路自适应约 0.29M 等非
基带项。

**回归**：tiled smoke 296/296（EVM/NMSE/SNR Δ7/28/8 mdB，raw/post BER 一致）、
layers 42/42 + 1/2/1 迭代全 0 diff、契约 27 内核 PASS、stub_err/sat=0
（array_runs 275，解扰切片核不再调用）；tiled-ops PASS（740,882 拍）；
tiled-phy-ops PASS（rx_ok=1，FFT8→64pt 1184 ppm，FIR8 68 ppm，11,895,217 拍）。
RTL 未改，LDPC 主指标 51,738 拍 / 552.74 MHz / 93.60 µs 不变。


## 2026-12-23 续 9：定点 FFT 核微优化 + 仿真镜像初始化/数学库加速

本轮继续按“基带 DUT / 仿真台架”分账。RTL 未改，LDPC 主指标维持
51,738 拍 / 552.74 MHz / 93.60 µs。

**1) 基带：`ph_fft64_fx_core` 微优化（计入 DUT）**
- `ph_fx_rd` 改 `v + copysign(0.5, v)` 的无分支 round-half-away-from-zero；
- 全窗口（RX FFT / h_fft）时 128 字输入全部会被写入，删除前置清零；
- 中间级 k0=0 twiddle 恒 1 直接特化，并去掉 `n0*k0` 的 `&63`（最大 49，无需回绕）；
- RX 输出 `gq` 由 int64 收窄到 int32（实际范围远小于 2^31）。
- 效果：[9] RX FFT 196,096→**176,801**（-19,295）、[2] TX IFFT 段
  235,543→**231,599**（-3,944）、[1] h_fft 62,292→61,312（-980）；
  合计基带约 **-24,219 拍**。tiled-ops / tiled-phy-ops 全 PASS（FFT 1184 ppm）。

**2) 仿真台架：初始化与软件浮点加速（不计入基带）**
| 改动 | 位置 | 说明 | 效果 |
|---|---|---|---:|
| 仿真镜像跳过 state 清零 | `wl_mac.c::wl_state_init` | `WL_NO_BSS_CLEAR` 已让 start.S 跳过 .bss 清零（Verilator RAM 初值 0）；此时不再对同一段 12MB 做第二次 memzero。真机不定义该宏，语义保持 | init 1,031,347→**104,100**（含信道初始化）；约 **-900k** |
| `wl_scale2` 指数域缩放 | `wl_math.h` | 正常数直接改 IEEE754 指数域，与逐次 ×2/×0.5 逐位一致；亚正常/溢出边界回退原循环。`wl_exp` 的 k 可达 ±1010，原循环是 EESM 软件浮点最大单项 | 未入段（MAC/EESM）290,974→**238,345**（约 -52.6k） |
| 信道 sin/cos 成对复用 | `wl_channel.c` | 4 处 `wl_mkc(wl_cos(ph), wl_sin(ph))` 改为一次 `wl_sin_cos(ph,&s,&c)`；与两次单独调用逐位一致（原每个角度跑两遍 16 项 Taylor） | init 内 `wl_sin_cos` 减半，约 **-35k**（已含在上项 init 降幅内） |

**最终口径（2026-12-23 续 9，提交见下）**
- tiled 整链 smoke：2,340,057→**1,332,950 拍（-1,007,107 / -43.0%）**；
  296/296 逐字一致（EVM/NMSE/SNR Δ=7/28/8 mdB，raw/post BER 相同）；
  stub_err/sat=0；layers 42/42 + 1/2/1 迭代全 0 diff。
- 三段：init 1,031,347→**104,100**、run 1,297,985→**1,219,817**、
  pack 8,808→8,720。
- 其中**基带 DUT 约 -24k**；其余约 **-983k 为仿真/初始化/数学库加速**，
  不应算作基带芯片改进。
- 当前真实基带 PHY 数据面约 **0.64M 拍**（占 bench 总拍约 48%）；其余为
  init 104k、信道仿真约 0.34M、MAC/EESM/激励等。
- tiled-ops PASS（740,882 拍）；tiled-phy-ops PASS（rx_ok=1、FFT 1184 ppm、
  FIR 68 ppm、10,284,698 拍）。


## 2026-12-23 续 10：TX 比特链 CRC 整字节化 + LDPC 编码输入位压缩（基带 DUT）

本轮只改真实基带比特链，RTL 未改；LDPC 主指标仍 51,738 拍 / 552.74 MHz / 93.60 µs。

- **CRC24A/B（`ph_crc_bits_cpu`）**：完整 8 bit 字节改为一次装 8 个 0/1 字节
  （8 次 load + 移位或），不再每 bit 判 `i<n`；尾字节与 32-bit 对齐补零语义不变。
  新实现与旧表驱动实现随机 500 组×长度 1..1800 逐位一致。
  效果：t[3] CB CRC24B 12,925→**5,658**、t[0] info+CRC24A 6,552→**5,407**、
  [7] LDPC 译码+逐CB CRC 5,190→**3,842**。
- **LDPC 编码输入位压缩（`ldpc_encode_z80`）**：每个 8 个 0/1 字节用 64-bit
  乘法 `v * 0x0102040810204080 >> 56` 压成一个字节（8 个 bit 落入 bit0..7），
  替代 64+16 次逐 bit 移位；与旧循环随机 1 万组逐位一致。
  t[4] LDPC 编码 40,644→**35,053**；t[1] CB 循环总计 75,012→**61,393**。
- 结果：tiled smoke 1,332,950→**1,312,862 拍（-20,088 / -1.5%）**；
  profile run 1,219,817→1,195,978（[0] 111,223→96,460、[6] 100,143→93,774、
  [7] 5,190→3,842）。**本轮全部计入基带 DUT 改进。**
- 回归：296/296 逐字一致（EVM/NMSE/SNR Δ=7/28/8 mdB，raw/post BER 相同），
  layers 42/42 + 1/2/1 迭代 0 diff；tiled-ops 740,882 PASS；tiled-phy-ops
  rx_ok=1、FFT 1184 ppm、FIR 68 ppm、10,273,006 拍 PASS。


## 2026-12-23 续 11：FFT 两符号打包（16 tile 双符号批处理）

按用户目标“30–40k”实现 64 点 FFT 两符号打包。RTL 未改；LDPC 主指标
仍 51,738 拍 / 552.74 MHz / 93.60 µs。

**实现**
- `ph_fft64_fx_core2(x0,x1,...)`：一次 stage1/stage2 内核各处理两个 64 点 FFT。
  16 tile 布局：符号 A 用 tile0..7、符号 B 用 tile8..15（每 tile 一个 FFT8 块）。
- stage1 结果留在 `s_fx_fft_blk`；中间级按 k0 读 stage1 的 word k0，把
  stage2 输入写到独立的 `s_fx_fft_blk2`（A: tile k0、B: tile8+k0），避免
  stage1/stage2 覆盖；stage2 后分别输出。
- `ph_fx_fft8_run(int32_t *buf)` 支持两个 buffer 基址（AGU setup 按 base 缓存），
  无需 stage1→stage2 的 256 字拷贝。
- TX/RX 主循环改为按符号对处理：map/DMRS/CP/信道卷积、噪声 RNG 顺序保持原样；
  非 `n_fft==64` 路径保持原单符号循环。

**结果（1 PRB smoke）**
| 指标 | 改前 | 改后 | 变化 |
|---|---:|---:|---:|
| tiled smoke | 1,312,862 | **1,279,047** | **-33,815（-2.58%）** |
| profile run_to_end | 1,195,978 | **1,162,139** | -33,839 |
| [9] RX FFT | 176,527 | **150,154** | -26,373 |
| [2] TX IFFT+CP+卷积 | 230,747 | **225,246** | -5,501 |
| [8] QAM 映射 | 21,069 | **20,396** | -673 |

三段：init 104,120 / run **1,162,139** / pack 8,692；达到 30–40k 目标。

**回归**：tiled smoke 296/296 逐字一致（EVM/NMSE/SNR Δ=7/29/16 mdB，
raw/post BER 相同），stub_err/sat=0；layers 42/42 + 1/2/1 迭代 0 diff；
tiled-ops PASS（740,882 拍）；tiled-phy-ops PASS（rx_ok=1、FFT8→64pt
1202 ppm、FIR8 66 ppm、10,592,173 拍）；契约 27 内核 PASS。


## 2026-12-23 续 12：[5] 均衡/解调 min 树优化 + [6] 解扰/LLR 合并/O3

本轮针对用户指定 [5] 约 10–15k、[6] 约 10k 的目标；RTL 未改，LDPC 主指标
仍 51,738 拍 / 552.74 MHz / 93.60 µs。

**[5] 均衡 + 解调**
- 每 SC 的 `1/|h|^2`（invp）和 `sigma2_eff` 合入的 `s2d` 在 slot 内不变，
  原先每个符号重算 12 次 32-bit 除；提到符号循环外只算一次。
- `fx_min2` 从 `a<b?a:b` 改为差值符号位选边（`d=a-b; b+(d>>31)&d`），
  去掉 max-log 8 点 min 树的分支预测；[5] 78,100→**69,447（-8,653）**。
- [5] 剩余主要是 64QAM max-log 距离平方本身，已接近该实现的可压空间。

**[6] 解扰 / LLR 合并 / LDPC 搬运**
- `wl_scr_llr_mask_blk` 改 32-bit 双 int16 并行（保留 -32768→32767 特例），
  `ph_cb_rx` LLR 合并按无环回两段写、info 比特 8 字节整字写出。
- `wl_ldpc_decode_cgra_body` 局部 `optimize("O3")`，减少层调度循环开销。
- [6] 93,782→**91,653（-2,129）**；未达到 10k 目标，剩余瓶颈是
  `wl_ldpc_decode_cgra_body` 约 39k 的 LDPC 层调度/AGU 搬运，需要重排层序或
  异步流水，不能靠客户端拷贝优化继续压。

**整体**：tiled smoke 1,279,047→**1,266,191 拍（-12,856 / -1.0%）**；
profile run 1,153,541；[5] 69,447、[6] 91,653。
**回归**：296/296 逐字（EVM/NMSE/SNR Δ=7/29/16 mdB，raw/post BER 相同），
layers 42/42 + 1/2/1 迭代 0 diff；tiled-ops 740,882 PASS；tiled-phy-ops
rx_ok=1、FFT 1202 ppm、FIR 66 ppm、10,581,871 拍 PASS。


## 2026-12-23 续 13：通用性 P0 盘点 + QAM 映射块核（首个位域核）

按“通用通信处理器”路线先做 P0（可编程性/覆盖矩阵）并启动 P1 的第一个位域核。

**P0：**
- 新增 `wlbench_cgra/tools/probe_catalog.py`：对 `wl_bitops.c`/`wl_map_blk.c`/
  `wl_viterbi.c`/`wl_fft_blk.c`/`wl_scalar_blk.c` 跑 tiled `compile-c --auto`，
  输出 `build/cgra-gen/catalog_probe.{json,md}`。
- 结果：17 个候选函数中 13 个 host/blocker；`wl_harq_combine_blk`/`wl_llr_clip_blk`
  可发射 kernel 但 `input_words=1`、运行期 `n` 未特化；`wl_fft8_blk`/`wl_mmse_sc_blk`
  为 double 参考，不能直接作为 tiled 通用核。
- 新增 `GPCP_RTL/docs/generality-matrix.md`：制式×参数×证据等级矩阵。
- 修复 `cgracc/frontend/llvm.py` 的 `icmp eq/ne <ptr>, null`（数组参数非空折叠），
  新增 `cgracc/tests/test_pointer_null.py`。

**P1 第一个核：QAM 映射**
- 新增 `wl_tslice_map_qpsk` / `wl_tslice_map_qam16` / `wl_tslice_map_qam64`
  （每 tile 1 RE，Q15 表；28/64/174 拍）。
- `run-wlbench-tiled-ops` 新增 3 模式 × 16 RE × I/Q = 96 电平比对：**0 diff PASS**
  （gate 总拍 764,800，含新增用例）。
- 尝试按符号直调 `wl_phy_map`：整链 smoke 1,266,191→**1,292,949（+26.8k）**，
  原因是 map 与 FFT 交替导致 IMEM 反复重装/启动开销；已回退，块核保留。
  下一步：整 slot 批量映射（每 tile 多 RE）后再接链。

**回归**：tiled smoke 296/296 PASS（perf_cycles 1,266,274，与基线 1,266,191 差 +83，
代码布局噪声）；LDPC perf rdcycle 52,025 / perf_cycles 52,353、stub_err=0；
RTL 未改，LDPC 主指标仍按 51,738 拍 / 552.74 MHz / 93.60 µs 记录。


## 2026-12-23 续 14：TX 位域链整段压缩（紧凑码字 / Gold-8 / 稀疏 BG2 编码器）

本轮只改基带 TX 比特链，RTL 未改；LDPC 主指标仍 51,738 拍 / 552.74 MHz / 93.60 µs。
目标是把 TX 载荷/CRC/LDPC 编码/速率匹配/加扰这一段从 ~77k 压到 40k 量级。

**实现**
- **紧凑码字**：`ldpc_encode_z80(..., packed)` 新增 packed 输出（52 块 × 10 字节 =
  520 B，每字节 8 bit、bit0 在前），新增 `wl_ldpc_encode_packed` 专用入口；编码器
  不再先展开 4160 字节的 0/1 码字，速率匹配直接按位从紧凑码字取。
- **速率匹配**：新增 `wl_rm_select_packed`；rv=0、punct=160（20 字节对齐）、
  E≤N 时按 8-bit 整字节展开（一次取 8 bit → 8 个 0/1 字节），其余情况逐位回绕。
- **CB 装载 / CRC 尾位**：`ph_fill_cb_info` 在 8B 对齐时按 64-bit 整字写
  （`payload & 0x0101010101010101`）并整字补零；`ph_put_crc24_bits` 把 24 bit
  写成 3 个 64-bit 字，替代逐字节写穿缓存。
- **Gold-8 跳转表**：38.211 Gold 序列连续 8 步是 GF(2) 线性映射，
  `jump8(s) = (s >> 8) ^ T[s & 0x7FF]`；新增 `wl_bitops_gold8.h`（两张 2048 项
  uint32 增量表，各 8 KB）。`wl_scr_bits_blk` / `wl_scr_bits_mask_blk` 的 8 字节
  对齐段一次推进 8 拍并展开成 64-bit 异或/写，尾部仍逐位兜底。
- **LDPC 编码器稀疏行表**：`gen_ldpc_bg2.py` 生成 `wl_bg2_enc_off[43]` /
  `wl_bg2_enc_ent[150]`（每项 `(列号<<8) | (移位%80)`）。`ldpc_encode_z80` 行循环
  只遍历实际 150 个异或项（原实现扫 42×52 全表），`ldpc_rot80` 去掉 `% 80`
  （调用方保证 sh<80）。BG2 稀疏性质：r≥4 时非零块最大列号恰为 r+KB（对角未知量），
  整个编码只含 150 个实际异或项。

**效果（profile，1 PRB smoke）**
| 项 | 本轮前 | 最终 |
|---|---:|---:|
| [0] TX 整段 | 77,055 | **40,876** |
| t[1] CB 循环总计 | 61,392 | **23,944** |
| t[2] TX 加扰(Gold) | 22,604 | **4,914** |
| t[4] LDPC 编码 | 24,602 | **14,110** |
| profile total | 1,247,113 | **1,216,161** |
| run_to_end | 1,153,541 | **1,101,460** |

`ldpc_encode` 内部：calls=1、pack=4,005、core+rows=6,757、unpack=3,149。
分步 smoke：1,266,191 → 1,243,299（紧凑码字+速率匹配+CB/CRC 整字）
→ 1,226,957（Gold-8）→ **1,216,311（稀疏行编码器）**。

**总结果**：tiled smoke 1,266,191→**1,216,311 拍（-49,880 / -3.94%）**；
296/296 逐字一致（EVM/NMSE/SNR Δ=7/29/16 mdB，raw/post BER 相同），
stub_err/sat=0；layers 42/42 + 1/2/1 迭代 0 diff；tiled-ops 764,800 PASS
（含 QAM 96 电平 0 diff）；tiled-phy-ops rx_ok=1、FFT 1202 ppm、FIR 66 ppm、
10,599,159 拍 PASS；pytest 11 failed / 221 passed / 98 subtests（与基线一致，
无新增失败）。LDPC perf rdcycle 52,090 / perf_cycles 52,406、stub_err=0。
RTL 未改，LDPC 主指标仍 51,738 拍 / 552.74 MHz / 93.60 µs。

## 续 15（2026-12-23）—— 64 点定点 FFT/IFFT 主机胶水分账与压缩（-33.4k）

**分账**（新增观测项，`WL_PROFILE` 构建）
- `g_wl_prof_fx[0..7]`：64 点定点 FFT 子阶段（core2 一次处理 2 符号）。
- `g_wl_prof_mac[0..7]`：`wl_slot_step` 的 MAC/控制层分桶。
- 解析器 `parse_chain_prof.py` 同步输出（dump `--nwords` 220→240）。

**关键发现**：RX FFT / TX IFFT 早已走 tiled 阵列（`wl_tslice_fft8` 两级 8×8），
但整链里阵列两段只花 8.6k 拍、主机胶水 ~265k 拍：

| FFT 子阶段（TX+RX，14 次 core2） | 改前 | 改后 |
|---|---:|---:|
| maxabs + 输入转置 | 59,340 | 59,175 |
| stage1 run（gather+内核+scatter） | 17,717 | 17,582 |
| 中间旋转 + BFP | 127,830 | **107,134** |
| stage2 run | 18,198 | 18,152 |
| 输出缩放 | 52,437 | **42,376** |
| └ 阵列 kernel / gather / scatter+sync | 8,730 / 5,187 / 14,275 | 8,542 / 5,083 / 14,259 |

**改动**（纯主机标量代码，算术与位序不变）
- 中间级改为 8 元素全展开：16 个中间值留在寄存器，去掉 `br[8]/bi[8]` 栈数组
  与逐元素 `if (k0==0)` 分支（-20.7k）；`k0==0` 仍单列一条直通路径（避免
  Q15 乘溢出边界）。
- 输出缩放：`2^sh` 改 27 项精确表（省每组一次 `1.0/(1<<k)` 除法）、
  `qre!=0` / `inverse` 提到 `k0` 循环外、8 个 bin 展开（-10.8k）。
- **D$ 全失效实测仅 30 拍/次（30 次共 918 拍）**，此前按 4k/次估计偏大 2 个量级。

**结论（对后续设计的约束）**：CVA6 单发射 1 IPC，定点 FFT 的主机胶水约
20–26 条指令/元素（128 复数/次 ≈ 7.6k 拍）已接近该指令集下的下限，而阵列
两段合计仅 172 拍/段。1 PRB / 64 点这个规模上 **胶水 ≫ 计算**：整链阵列
时间利用率仅 **2.86%**（array_busy 33,847 / 1,182,882）。要让阵列真正起作用，
下一步只能走 ①整 slot（14 符号）批量 + 中间级也上阵列（需 AGU 转置 +
每 tile twiddle/BFP 常量），或 ②更大 n_fft。

**MAC/控制层分账**（同一轮加入）：`lte_tick` **173,975（14.6%）**、
`slot_channels` 13,321、`arrivals` 274、`wants`+`wifi_tick` 1,473、
`broadcast` 46、`schedule_ul` 434、`prach` 196；`schedule_dl` 892,886（含 PHY 全链）。
`lte_tick` 是仿真侧并行 LTE 链路（`wl_eff_sinr` 覆盖全部 `lte_prb` 的软件
pow10/exp），不计入基带改进。

**总结果**：tiled smoke **1,216,311 → 1,182,882 拍（-33,429 / -2.75%）**，
296/296 逐字一致（`--fx-phy` 契约未放宽），stub_err/sat=0，array_busy 33,847。
回归：layers 42/42 + 1/2/1 全 0 diff；tiled-ops 764,800 PASS（QAM 96 电平 0 diff）；
tiled-phy-ops rx_ok=1、FFT8 1202 ppm、FIR8 66 ppm、10,565,368 拍 PASS；
LDPC perf rdcycle 52,063 / perf_cycles 52,381、stub_err=0。
RTL 未改，LDPC 主指标仍 51,738 拍 / 552.74 MHz / 93.60 µs。

**试过但否掉的**（续 15，留档避免重复踩）
- 中间级改“两遍写回”（旋转后立即落 blk2，第二遍就地缩放，消除 8 复数
  中间值的寄存器压力）：f[2] 107,134 → **114,597（+7.5k，更慢）**。原因：
  该段本身是 **1 IPC 指令数受限**（~26 条/元素 × 256 元素 × 14 次 ≈ 93k），
  栈溢出并非主因，多出的 16 次 load/store 反而更贵。已回退。
- D$ 全失效按 4k/次估计也是错的（实测 30 拍/次），不要为此改写乒乓/批处理。

**剩余成本模型（据此排下一步）**
| 项 | 拍 | 性质 | 可否再压 |
|---|---:|---|---|
| `lte_tick` | 173,975 | 仿真侧 LTE 链路，`wl_exp` 18 项 Taylor 每项一次 double 除法（~350 拍/次，约 500 次/槽） | 否（保逐位一致） |
| RX 噪声 + grid | 190,327 | 仿真侧高斯/量化 | 否（RNG 序进 golden） |
| [2] TX IFFT+CP+信道 | 216,293 | IFFT 胶水 7.4k/符号（1 IPC 下限）+ double 信道卷积 | 仅能靠阵列吃掉胶水 |
| [9] RX FFT | 135,975 | 同上 | 同上 |
| [6] 解扰/解速率匹配 | 91,518 | 真实基带 | 小 |
| [5] 均衡+解调 | 69,472 | 真实基带 Q12 | 小 |
| [1] 信道构建+h_fft | 61,760 | 真实基带 | 小 |
| [0] TX 编码链 | 41,119 | 真实基带 | 小 |
| [8] QAM 映射 | 20,626 | 真实基带 | 需整 slot 批量 |

**下一步（按收益排序，均需新切片核 → 先解决 manifest 加核成本）**
1. 整 slot（14 符号）FFT 批处理 + 中间级上阵列：SPAD 8KB 刚好放 14×128 字；
   省 28 次 AGU 往返（~25k）+ 中间级 107k → 阵列（净 ~84k）。
   需要：AGU 转置表、每 tile twiddle/BFP 常量、branch-free bitlen。
2. LDPC 大层（4 层 deg8/10，8,150 拍 = 主指标 15.7%）统一到小层风格单核：
   预计 -3.5k 拍 + 去掉桩/patch/30 lane 表。

## 续 16（2026-12-23）—— LDPC 迭代扩展性实测：主指标此前只覆盖“最快工作点”

新增 `run-wlbench-ldpc-iter`（`bench/wlbench_ldpc_iter_bm.c` +
`tools/checks/check_ldpc_iter.py`）：同一份 Zc=80/BG2 LLR，预热一次后依次跑
`max_iter = 1/2/4/8`，每次恢复 LLR、清 perf 计数器，记录 rdcycle 与 array_busy。

| max_iter | rdcycle | array_busy | 边际拍/迭代 |
|---:|---:|---:|---:|
| 1 | 50,654 | 28,657 | — |
| 2 | 261,890 | 68,854 | 211,236（含切到 msg 搬运的一次性） |
| 4 | 547,358 | 149,248 | 142,734 |
| 8 | **1,118,605** | 310,036 | **142,811** |

**分解（稳态）**：每多一次迭代 = **阵列 40,197 拍 + AGU msg 搬运 102,615 拍**。
msg 共 15,760 字，gather+scatter 31,520 字 → 3.26 拍/字，与 AGU 既有
“gather 2 拍/元素、scatter 3 拍/元素”一致。

**结论（重要，修正此前口径）**
- 一直引用的 51,738 拍 / 93.60 µs 是 **1 次迭代、且跳过 msg scatter** 的最好
  工作点；真实 LDPC 译码通常 5–20 次迭代，8 次迭代实测 **1,118,605 拍
  ≈ 2.03 ms**，即比“单次”数字差 22×。
- 多迭代下 **72% 的边际时间不是计算，而是 msg 在 RAM↔SPAD 之间的搬运**，
  受 AGU 吞吐（2/3 拍每字）限制，阵列只占 28%。
- 因此后续主指标优化应优先做 **AGU 吞吐**（目标 1 字/拍：msg 31,520 字 →
  预计省 ~71k 拍/迭代，8 迭代总量从 1.12M 降到 ~0.61M，约 -46%），而不是再
  压切片核微码。AGU 是 RTL 改动，按项目规则需先评估频率影响并重跑综合+OpenSTA。
- 该 bench 只做测量，不改任何功能路径；与 perf/prof 两条基准共用同一 LLR 源。

## 续 17（2026-12-24）—— P0/P1：多迭代瓶颈定位 + 末次迭代跳过 msg 写回

**P0 双工作点分阶段 profile**（`wlbench_ldpc_prof.c` 改为预热后连跑
max_iter=1 与 2，`parse_ldpc_prof.py` 输出两段与增量）：

| 增量（第 2 次迭代路径，221,009 拍含 profile 开销） | 拍 | 占比 |
|---|---:|---:|
| scatter | 116,531 | 52.7% |
| gather | 62,535 | 28.3% |
| 层内 host | 22,555 | 10.2% |
| 硬判决+flush | 6,185 | 2.8% |
| kernel 等待 | 4,892 | 2.2% |
| AGU load / 层外 host | 5,047 | 2.3% |

结论：**边际成本 100% 是 AGU（gather+scatter），host 只有 10%**；阵列
（40.2k/迭代）完全被 AGU 时间盖住（wall = AGU wall）。所以 P1a（扩序列器
覆盖多迭代）收益上限 ~10%，P1b 才是主线。

**P1b 的两个实验**
1. **轮询让出**（假设：主机轮询占住 SoC 互联，按 `a_grant = S_IDLE` 压住
   CGRA 主机自己的 W/R）：在每个轮询点 `if (ready) return;` 后插 16 拍 nop
   → 稳态边际 142,811 → **148,622（+5.8k，更慢）**，1 迭代 50,654 → 51,579。
   假设不成立，已回退。
2. 读 RTL 定位真实限制：AGU 元素模式每个字一笔 AXI 事务，写侧
   AW→W→B（SoC 侧只支持单 outstanding，`cg_awready` 仅 `A_IDLE` 或 B 同拍），
   ≈3 拍/字；读侧 AR→R + 1 深预取 ≈2 拍/字 → 加权 ~2.3 拍/字，与实测一致。
   burst 模式（2 字/64-bit beat）实测 scatter 3.98 拍/字（FFT 路径），**并不比
   元素模式快**，所以把 LDPC 切到 burst 不是即插即用的收益；真要做得过
   burst scatter 流水本身（理论 0.6 拍/字）或让 SoC 从设备支持多 outstanding
   写——属 RTL 工程，本轮不做。

**软件收益：最后一次迭代跳过 msg 写回**
`skip_msg_out` 从 `max_iter == 1` 改为 `iter == max_iter - 1`——最后一轮
msg 不会再被读（硬判决只看 post），省掉一整轮 15,760 字 msg scatter（~50k）：

| max_iter | 改前 | 改后 | 差 |
|---:|---:|---:|---:|
| 1 | 50,654 | 50,791 | 持平（iter0 即最后一轮，与原快路径等价） |
| 2 | 261,890 | **209,383** | **-20.0%** |
| 4 | 547,358 | **495,651** | -9.4% |
| 8 | 1,118,605 | **1,068,308** | **-4.5%** |

验证：layers 42/42 单层 + 1/2/1 迭代 `post_diffs=0 cw_diffs=0` PASS；
smoke 296/296 PASS（1,183,636 拍）；LDPC perf rdcycle 51,979 / perf_cycles
52,333、stub_err=0。RTL 未改，主指标仍 51,738 拍 / 552.74 MHz / 93.60 µs。

## 续 18（2026-12-24）—— LDPC 多迭代 AGU：msg 布局转置 + burst 搬运（8 迭代 -34.3%）

**背景**：续 17 定位出多迭代边际成本 100% 是 AGU（msg gather+scatter，
3.26 拍/字），根因是元素模式每字一笔 AXI 事务（写 3 拍/字、读 2 拍/字）。
burst 模式实测可达 gather ~0.7 拍/字、scatter ~2 拍/字，但要求每条 lane 的
16 个源字在 RAM 中连续。

**改动（纯软件，RTL 未改）**
- **msg 布局转置**：tiled 切片核路径把边消息按 16 行 chunk 转置为
  `[chunk][边 k][行 i]`，下标 `lbase + (r/16)*16*deg + k*16 + (r%16)`。
  每条边 lane 的 16 个字连续，`wl_agu_run_tm(..., lane_base|0x80, ..., tstep=1, mod=0)`
  即可一次 burst 搬完 16 个字。层区间仍各占 `80*deg` 字、互不重叠。
  - `gen_ldpc_lanes.py`：小层 `g_small_msg` / 大层 `g_big_msg` 的源偏移
    `k` → `k*16`（msg 表仍为 6/10 条 lane，dst 不变）。
  - `wl_ldpc_cgra.c`：小层 4 处、大层 6 处 msg 搬运改 `0x80u` burst +
    `lanes=1, tstep=1, mod=0`；`g_msg_cgra` 加 8 字节对齐。
  - `wlbench_ldpc_layers.c`：单层差分台按 `tiled_msg_idx()` 填/比转置布局。
- 生成器重生成 `wl_ldpc_lanes.h`（42 行 msg 表 diff，其余不变）。

**效果（`run-wlbench-ldpc-iter`，预热后稳态）**

| max_iter | 改前 | 改后 | 差 |
|---:|---:|---:|---:|
| 1 | 50,791 | 50,484 | 持平 |
| 2 | 209,383 | **157,302** | **-24.9%** |
| 4 | 495,651 | **338,640** | **-31.7%** |
| 8 | 1,068,308 | **701,422** | **-34.3%** |

稳态边际 **143,164 → 90,695 拍/迭代（-36.6%）**；其中 msg 搬运
**103k → 50.5k 拍/迭代**（31,520 字，1.60 拍/字，原 3.26 拍/字），
阵列仍 40,197 拍/迭代。多迭代下阵列占比从 28% 升到 44%。

**验证**：layers 42/42 + 1/2/1 迭代 `post_diffs=0 cw_diffs=0` PASS；
smoke 296/296 PASS（1,183,373 拍）；LDPC perf rdcycle 51,739 /
perf_cycles 52,092、stub_err=0；tiled-ops 764,800 PASS（QAM 96 电平 0 diff）；
tiled-phy-ops rx_ok=1、FFT 1202 ppm、FIR 66 ppm、10,574,635 拍 PASS。
RTL 未改，主指标仍 51,738 拍 / 552.74 MHz / 93.60 µs。

## 续 19：AGU 命令成对下发（0x0520+0x0530 单轮询）+ 慢路径函数拆分

**动机**：续18 稳态 profile（2/3 迭代增量 98,755 拍）里 gather 34.4% +
scatter 33.8%，每对 AGU 命令（msg→post 同 bank）各写 0x0520 并各轮询一次；
0x0530 预挂队列（深度 1，run 完成当拍自动接续）已存在但只在快路径用。

**改动（纯软件，RTL 未改）**
- `wl_ldpc_cgra.c`：小层慢路径 3 处 + 大层慢路径 5 处，把相邻同 bank 的
  两条 AGU 命令改成 `wl_agu_post_tm`（0x0520）+ `wl_agu_post_next_tm`
  （0x0530）+ `wl_agu_wait_next()`，每对只轮询一次：
  - 小层 G(0)（msg gather + post gather）、c 循环 S(c-1)（post+msg
    scatter）、G(c+1)（msg+post gather）、S(4)（post+msg scatter）；
  - 大层 G(0)、桩后 G(1)、c 循环 S(c-1)/G(c+1)、S(4) 同样成对。
  - zero_msg 大层的 msg 表换回（scatter 读回 0）保持"先装表+fence、
    成对下发、完成后再换回"的顺序不变。
- **慢路径拆 noinline 函数** `wl_tiled_layer_slow(...)`：慢路径代码从
  `wl_tiled_layer` 内联体中拆出，避免代码膨胀改变单迭代快路径的代码
  布局（实测整段内联时单迭代 perf 51,739→52,125，+386 拍回退；拆分后
  恢复并反超）。`wl_tiled_layer_big` 同步改 noinline。
- 纯内联版多迭代更好（8 迭代 643k、边际 82.3k）但主指标回退，按
  "净改善"规则弃用；最终版以 7 参数慢路径函数为准。

**效果**

| 口径 | 续18 基线 | 本版 | 差 |
|---|---:|---:|---:|
| 1 迭代（perf rdcycle，主指标口径） | 51,739 | **51,621** | **-118** |
| 8 迭代 | 701,422 | **649,804** | **-51,618（-7.4%）** |
| 稳态边际/迭代（2→3 增量） | 90,695 | **82,968** | **-7,727（-8.5%）** |
| msg AGU 拍/迭代 | 50.5k（1.60 拍/字） | **42.8k（1.36 拍/字）** | -15.4% |
| 阵列拍/迭代 | 40,197 | 40,197 | 不变 |

**验证**：layers 42/42 + 1/2/1 迭代 0 diff PASS；smoke 296/296 逐字 +
`--fx-phy` 容差 + stub_err=0/sat=0 + 0x600D PASS（perf_cycles 1,181,566，
阵列利用率 2.865%）；LDPC perf rdcycle 51,621 / perf_cycles 51,936；
tiled-ops 764,800（QAM 96 电平 0 diff）、tiled-phy-ops 10,569,737 PASS；
cgracc pytest 11 failed / 221 passed / 98 subtests（基线持平）。
RTL 未改，主指标更新为 **51,621 拍 / 552.74 MHz / 93.39 µs**（fmax 沿用
续前综合结果，本次无 RTL 变更）。

## 续 20：WiFi LDPC（N648_R12, Z=27）上 tiled 引擎——第二制式打通

**动机**：通用性矩阵 P2 要求第二制式上 RTL 阵列。WiFi 802.11-2020 N648_R12
（12 层 × 24 列块、Z=27、rate 1/2、88 非零块 × 27 = 2,376 边）此前只有共享
阵列单步微码（wifi_vn/wifi_cn8_wb，`run-wifi-kernels` 0 diff），未进 tiled。
本轮不改 RTL、不新增切片核（复用 LTE 大层 DEG8 五核链），用全套 tiled 基础
设施（lane 表生成器 + AGU 官方 HAL）把它接到 `cgrapp_4x4_tiled` 上。

**改动（纯软件，RTL/微码零改动）**
- `wlbench_cgra/core/wl_wifi_ldpc.c` + `include/wl_wifi_ldpc.h`：金标准宏版。
  12 层 `WW_DEFINE_LAYER` 宏（逐层字面量展开，与 LTE 宏版同构），Z=27、
  msg[2376] 自然序（`LBASE + r*deg + k`）；归一化 min-sum `(a*3)/4` 整数
  截断（与 `wl_ldpc.c` 的 layered 参考一致）；post 钳 ±32000；`msg` 入口清零
  （否则跨调用残留会让首迭代发散——自检实测）。`wl_wifi_syndrome_ok` 按
  `wifi_ldpc_base` 移位表求异或。
- `wlbench_cgra/tools/gen_wifi_lanes.py` → `core/wl_wifi_lanes.h`：24 组
  lane 表（12 层 × 2 组：[0..15] 16 tile、[16..26] 11 tile）。**每 tile =
  1 个校验行、8 条 lane = 8 条边**（deg=7 的层第 8 条填 const 恒等元
  post=+32000/msg=0，A/B 块布局与 LTE 大层一致：post dst A0..3/B11..14、
  msg dst A4..7/B15..18）。
  post lane：`src_off=col*27`、`shift=(row0+s)%27`、`tstep=1、mod=27`
  （AGU 对 `ti*tstep+shift` 回绕——踩过坑：把行偏移放进 src_off 会让 27 行
  越过列边界写进下一列，前 12 列对、parity 列全错）；msg lane：
  `src_off=LBASE+row0*deg+k`、`tstep=deg、mod=0`（行不跨层）。
- `wlbench_cgra/core/wl_wifi_ldpc_cgra.c`：tiled 驱动。全走官方 HAL
  `cgracc_target_gather_setup_tab` + `cgracc_target_gather_run`（不再自定义
  0x0520 字）；`wl_wifi_preheat()` = 清常量位图 + `wl_tslice_ldpcbig_spad()`
  （同步跑 462 拍 DEG10 全链装 IMEM/常量）+ `wl_tslice_ldpcbig_patch(8)`
  （后续每次内核 353 拍）；`ww_group` = gather post/msg → 内核 → scatter
  msg/post。24 组/迭代，组间串行（正确性优先）。
- `GPCP_RTL/sw/soc/bench/wlbench_wifi_ldpc.c` + `tools/checks/check_wifi_ldpc.py`
  + `sim/soc/Makefile` 目标 `run-wlbench-wifi-ldpc`：A) 12 层整层差分
  （确定性 post/msg，|post|<=10000/|msg|<=4000，hw 跑 2 组连续 vs 金标准整层，
  逐字比 post[648] + 层 msg 区）；B) 整解码差分 max_iter=1/2/3（`wl_wifi_test_llr`
  确定性 LLR，比 post/msg/cw/迭代数）。
- `GPCP_RTL/sw/soc/Makefile`：`wlbench_wifi_ldpc` 目标（核心源
  wl_wifi_ldpc.c + wl_wifi_ldpc_cgra.c，`-I gen` 引 `wifi_ldpc_648_r12.h`）。

**结果**
- 门禁 PASS：`整层差分 12 层，失败 0 层，stub_err=0`；解码 case0/1/2
  （max_iter=1/2/3）`post_diffs=0 cw_diffs=0 it_hw=it_gold=1/2/3`，magic 0x600D。
- 仿真 2,974,226 拍（含预热桩 + 12 层差分 + 3 次完整解码）。

**踩坑记录（后续接制式复用）**
1. `g_lanes_q` 与 `g_tiles_q` 同在 TILES 寄存器 `{lanes<<32|tiles}`（`wl_agu_shape`
   只写 lanes 是因为 tiles 恒 16）；写错顺序会把 lanes/tiles 搞反。
2. lane 表项 64 位布局：`[15:0] src_off、[30:16] cval、[31] const、
   [47:32] shift、[63:48] dst_off`。LTE 的 `pack(a,b)` 把 `shift|dst<<16`
   放在高 32 位，不是直接放 dst。
3. AGU 回绕作用在 `ti*tstep+shift` 上（不作用于 src_off）——列内 27 行回绕
   必须把起始行放 shift。
4. 大层 DEG8 链 353 拍必须精确给 353；跑了 462 拍会在链尾继续执行 DEG10
   残留段，ap4 再跑一次导致 post 多减一次 m。
5. 任何走 ww_group 的路径都必须先 `wl_wifi_preheat()`（否则 IMEM 空跑 NOP）。
6. 金标准 msg 跨调用必须清零（LTE tiled 靠首迭代 const-0 掩盖，宏版自洽）。

**验证**：LTE layers 回归 PASS（42/42 + 1/2/1 0 diff）；RTL 未改，主指标
51,621 拍 / 552.74 MHz / 93.39 µs 沿用。

## 续 21：WiFi LDPC 迭代性能表 + tiled LDPC 描述表/通用行组调度器（框架 v1）

**A1 WiFi 迭代扩展性（`run-wlbench-wifi-ldpc-iter`，N648_R12 / Z=27）**

新增 `bench/wlbench_wifi_ldpc_iter_bm.c` + `tools/checks/check_wifi_ldpc_iter.py`：
`wl_wifi_test_llr(1234)`（实测 max_iter<=8 不早停），预热（preheat + 1 迭代）
后测 max_iter=1/2/4/8，口径与 LTE `run-wlbench-ldpc-iter` 相同。
`wl_wifi_decode_cgra_tiled` 的 preheat 从函数内移到调用方（基准测纯迭代）。

| max_iter | rdcycle | array_busy | 实际迭代 | 边际拍/迭代 |
|---:|---:|---:|---:|---:|
| 1 | 66,244 | 8,496 | 1 | — |
| 2 | 124,363 | 16,992 | 2 | 58,119 |
| 4 | 240,077 | 33,984 | 4 | 57,857 |
| 8 | 469,061 | 67,968 | 8 | **57,246** |

- 稳态边际 **57,246 拍/迭代**（8 迭代 469k ≈ 0.85 ms @552.74 MHz，648 码字
  8 迭代 ≈ 0.85 ms；同口径 LTE 1 PRB BG2 8 迭代 649,804 拍）。
- 阵列 8,496 拍/迭代 = 24 组 × 353（14.8%）；**其余 48,750 拍/迭代（85.2%）
  是 AGU 搬运 + 主机段** —— 与 LTE 续18 前的形态一致：元素模式 AGU（无 burst）、
  每组 4 次独立 setup+poll、msg 自然序未转置。下一步通用 runner 内做 msg
  转置 burst + 0x0520/0x0530 成对下发，预期 2x 量级迭代提速。

**A2 框架 v1：描述表 + 通用行组调度器（纯软件，RTL 未改）**

- `wlbench_cgra/tools/ldpc_tiled_desc.py`：tiled LDPC 共享描述模型。
  基图解析 → 层表（deg / lbase / cols / shifts）→ 行分组（≤16 行/组）→
  规范 64-bit AGU lane 打包（`[15:0] src_off、[30:16] cval、[31] const、
  [47:32] shift、[63:48] dst_off`）。两个生成器改用它：
  - `gen_ldpc_lanes.py`（LTE BG2 Zc=80）改用共享 `pack` 后输出**逐字节一致**；
  - `gen_wifi_lanes.py` 重写为“描述表→表”，lane 表逐字节一致，且头文件新增
    `wl_wifi_layer_deg/lbase`（驱动与差分台不再手抄层表）。
- `wlbench_cgra/include/wl_ldpc_tiled_rg.h` + `core/wl_ldpc_tiled_rg.c`：
  通用行组调度器。描述符 `wl_tiled_rg_desc_t{grp_layer,grp_row0,grp_tiles,
  layer_deg,post_tabs,msg_tabs,ngroups,zc,lanes,tdst,kernel_row,kernel_cycles}`；
  接口 `wl_tiled_rg_preheat/group/iter`，走官方 AGU HAL + LTE DEG8 五核链
  （353 拍）。标准差异全部在表里，调度器无任何标准专用代码。
- `wl_wifi_ldpc_cgra.c` 缩成描述符实例（desc 表 + preheat 包装 + 差分台入口 +
  解码主循环），删除 bespoke 的 ww_xfer/ww_group/层元数据副本。
- 验证：
  - `run-wlbench-wifi-ldpc` PASS：12/12 层 0 diff；解码 1/2/3 迭代
    post/cw/it 全 0 diff；stub_err=0。
  - `run-wlbench-wifi-ldpc-iter` PASS：上表（通用 runner 相对旧专写驱动
    +209 拍/迭代 ≈ 0.4%，可接受；array_busy 不变）。
  - `run-wlbench-ldpc-layers` PASS：LTE 42/42 层 + 1/2/1 迭代 0 diff；
    LTE lane 头未变（`3b89ed82…`）。
- 范围：v1 的**运行时**通用化覆盖“行组 + DEG8 链”族（WiFi = 实例 1）；
  LTE 保留两条调优快路径（保护主指标 51,621 拍），但生成器/lane 打包同源。
  下一步把 WiFi 的 AGU 优化做进通用 runner（同时惠及后续制式），再把
  LTE/新 Zc 作为描述表实例并入。

## 续 22：通用 runner 内 WiFi AGU 优化（msg 转置 burst + 表预装复用 + 轻量直写）

**改动（纯软件，RTL 未改）**
- **msg 转置布局 + AGU burst**：`[layer][chunk][k][i]`（chunk=16 行，
  Z=27 → chunk1 补 5 行 pad，每层 32*deg 字，共 2,816 字）。`gen_wifi_lanes.py`
  经 `ldpc_tiled_desc.transposed_msg_layout()` 生成 msg lane：
  `src_off = lbase_t + chunk*16*deg + k*16`、tstep=1、mod=0；搬运置
  `lane_base = 8|0x80`（0x80 → CTRL[13] burst）。pad 让 tiles=11 的组也安全
  （burst 固定 16 字落在层内 pad 区，不越界、不污染语义）。
  - post 仍是元素模式（mod=Zc 行回绕）：burst 不按 tiles 截断，group1 若用
    burst scatter 会把回绕后的 5 个无效 tile 写回有效 post 行。
- **通用 runner（`wl_ldpc_tiled_rg.c`）**：
  - 每组把 post 表装 lane 基址 0、msg 表装基址 8，**只装一次**（原 4 次搬运
    各装一次表 = 32 条 64-bit 写 → 16 条）；`rg_xfer` 通过 lane_base 选择表。
  - 直接写 AGU 寄存器（0x0404 SRC / 0x0408 TILES 按组缓存 / 0x0410 TSTEP+MOD /
    0x0418 TDST 预热一次），0x0400 CTRL 启动并同地址轮询（替代 HAL
    `setup_tab` 的逐次全量写）。描述符新增 `kernel_deg`（DEG patch 只做一次）
    与 `msg_burst`。
  - 发现：RTL 的 0x0520/0x0530 预挂队列把 mod 硬编码为 `bit15 ? 80 : 0`
    （为 LTE Z=80 设计），WiFi 的 post mod=27 无法走该队列 —— 这也是 LTE
    成对下发无法直接复用到 WiFi 的原因。本轮不做成对下发；若后续要共享，
    需小改 RTL（0x0520/0x0530 的 mod 改取 0x0410 寄存器值）并重跑综合/STA。
- 差分台同步：硬件 msg 转置 vs 金标准自然序用 `wifi_msg_tidx()` 映射；解码
  差分（post/cw/迭代数）不受布局影响。驱动 `msg[]` 改 2,816 字。

**效果（N648_R12 / Z=27，预热后稳态，与续21 同口径）**

| 口径 | 续21 基线 | 本版 | 变化 |
|---|---:|---:|---:|
| 1 迭代 rdcycle | 66,244 | **51,395** | -22.4% |
| 8 迭代 rdcycle | 469,061 | **337,856** | -28.0% |
| 稳态边际/迭代 | 57,246 | **40,631** | **-29.0%** |
| array_busy/迭代 | 8,496（14.8%） | 8,496（**20.9%**） | 占比 +6.1pt |
| AGU + 主机/迭代 | 48,750 | **32,135** | -34.1% |

**分解（隔离实验，max_iter 1→8 增量 @ 40,631）**
- 纯引擎（无 D$ flush / 硬判决 / 伴随式）：**34,043/迭代**（阵列 8,496 +
  AGU/循环 25,547 ≈ 1,064/组，24 组）；每组 = 内核 353 + AGU ~1,064。
- 主机：D$ 全失效 + 硬判决 ≈ **5,997/迭代**（648 字 post 冷读回填主导，全
  失效只能用 CSR 开关整片刷，无 cbo.inval）；伴随式 ≈ 591（失败早退）。
- 下一步若再压：25.5k 的 AGU/循环里主要是 4 次搬运 + 轮询；要靠 0x0520/0x0530
  成对下发需先改 RTL 的 mod 硬编码（动 RTL → 综合/STA）。主机 6k 已接近
  “每迭代读 2.6KB post”的冷缓存下限。

**验证**
- `run-wlbench-wifi-ldpc` PASS：12/12 层 0 diff（msg 转置映射逐字一致）；
  解码 1/2/3 迭代 post/cw/it 0 diff；stub_err=0。
- `run-wlbench-wifi-ldpc-iter` PASS：上表四点单调、stub_err=0。
- LTE 侧文件未动（RTL 未改），主指标沿用 51,621 拍 / 552.74 MHz / 93.39 µs。

## 续 23：WiFi N1296_R12（Z=54）第二张描述表实例——验证“加制式=加描述表”

**基图导入**
- `GPCP_RTL/tools/models/wifi_ldpc.py` 扩展为 `--code 648|1296`：
  N1296_R12 为 12×24、Z=54、**87 个非零块**（行 deg 7/8：
  `[7,8,7,7,7,7,7,8,7,7,7,8]`）、移位 0..53；与原 648 表同源
  （YairMZ/LDPC `N1296_R12.qc`），并与另一公开 MATLAB 表（P_54_12）前 4 行
  逐项一致。模型自检（GF(2) 编码 + 伴随式）PASS。
- `gen/wifi_ldpc_1296_r12.h` 由 `dump-h --code 1296` 生成（单一真相）；
  648 头输出逐字节不变。

**通用 golden**（`wlbench_cgra/core/wl_wifi_ldpc_gen.c` + `include/wl_wifi_ldpc_gen.h`）
- 基图表 + Z 驱动的分层 min-sum：与宏版同算子（PASS1 x 钳 ±32000、
  (a*3)/4 整数截断、post 钳 ±32000、msg 自然序 `[layer][row][k]`、末轮不判
  伴随式）。
- 主机对账：648 上 3 seed × max_iter 1..4 与宏版 `wl_wifi_decode_layers`
  post/cw/迭代数逐位一致、syndrome 一致；1296 seed 1234 在 max_iter≤8
  不早停（迭代基准同款确定性 LLR）。

**描述表生成**（`gen_wifi_lanes.py --code 648|1296`）
- Z=54 → 每层 4 行组（16+16+16+6；**48 组/迭代**，第 4 组 6 tile）；
  msg 转置 64 行/层（4 chunk，尾 chunk 补 10 行 pad），共 5,568 字。
- 生成 `core/wl_wifi_1296_lanes.h`（前缀 `wl_wifi1296_`），并在头文件里直接
  给出 `wl_tiled_rg_desc_t wl_wifi1296_desc`（ngroups=48、zc=54、
  msg_words=5568、burst=1、DEG8 链 353 拍）。
- 648 表生成输出逐字节不变（复用同一生成器代码）。

**通用 runner 的最小扩展（仍无标准专用代码）**
- `wl_tiled_rg_desc_t` 加 `msg_words`；`wl_ldpc_tiled_rg.c` 加通用解码主循环
  `wl_tiled_rg_decode(desc, llr, msg, max_iter, cw, n, syndrome_cb)`：
  每迭代跑一轮调度器 → `rt_dcache_flush` → 读 post 符号成 cw → 非末轮判伴随式。

**门禁与回归**
- 新增 `run-wlbench-wifi-ldpc-1296`（`bench/wlbench_wifi_ldpc_1296.c` +
  `tools/checks/check_wifi_ldpc_1296.py`）：bench **直接 include 生成的
  描述符头**调用 `wl_tiled_rg_decode`，零 N1296 专用驱动代码；金标准 =
  通用 golden。PASS：n=1296、stub_err=0；max_iter=1/2/3
  post_diffs=0 cw_diffs=0 it_hw=it_gold=1/2/3；magic 0x600D。
- 回归全 PASS：`run-wlbench-wifi-ldpc`（12 层 + 1/2/3 迭代 0 diff）、
  `run-wlbench-wifi-ldpc-iter`（稳态 40,624 拍/迭代，与 40,631 同）、
  `run-wlbench-ldpc-layers`（42/42 + 1/2/1）。
- RTL 未改，主指标沿用 51,621 拍 / 552.74 MHz / 93.39 µs。

**边界**：Z=54 的 48 组、4 chunk 转置 msg、tiles=6 尾组全部只靠数据表生效，
调度器/内核链零改动；BG1（deg 19/20）仍需新内核链，是矩阵里唯一硬骨头；
WiFi N1944（Z=81）有基图表即可复用同一路径。

## 续 24：WiFi N1944（Z=81）第三描述表 + WiFi 11be 整链接入（tiled 解码）+ 伴随式位打包

**I1 WiFi N1944_R12（Z=81）第三张描述表实例**
- `tools/models/wifi_ldpc.py` 加 `BASE_1944`（12×24、Z=81、**86 个非零块**、
  deg `[7,7,7,7,7,7,8,7,7,7,7,8]`；与 YairMZ/LDPC `N1944_R12.qc` 及
  IEEE 802.11n z=81 base matrix 一致）；selftest（GF(2) 编码+伴随式）PASS；
  `dump-h` 生成 `gen/wifi_ldpc_1944_r12.h`。**`dump-h` 同时为三种码长发出
  每层紧凑边表**（`*_deg/*_col/*_sh`，deg≤8），供伴随式快路径使用。
- `gen_wifi_lanes.py --code 1944` → `core/wl_wifi_1944_lanes.h`：**72 组**
  （每层 6 组：16×5+1 行，尾组 1 tile）、msg 转置 96 行/层（**8,256 字**）、
  头内直接给出 `wl_wifi1944_desc`。648/1296 表生成输出逐字节不变。
- 新门禁 `run-wlbench-wifi-ldpc-1944`（bench 零专用驱动代码：直接 include
  生成的描述符头；金标准 = 通用 golden）：PASS，`n=1944`、`stub_err=0`、
  max_iter 1/2/3 `post_diffs=0 cw_diffs=0 it=1/2/3`、magic 0x600D。
  WiFi R1/2 三码长（648/1296/1944）到此收满。

**I2 WiFi 11be 整链 + tiled LDPC 解码（第二制式端到端）**
- `bench/wlbench_wifi_11be.c`：复用 proto 场景的 `stages/wifi_stages.inc`
  （编译加 `PROTO_CPU_ONLY`：只走 CPU 阶段、不依赖共享架构描述符环）：
  7 符号 256 点 OFDM（STF+LTF×2+EHT-SIG+DATA×3）→ dmrs →
  ofdm_demodulate（radix-2 CPU FFT）→ estimate → equalise → demap →
  Viterbi（K=7 BCC）→ LDPC。
- 解码 A/B 同 LLR 对比：A) CPU 标量（`wifi_stages.inc` 的 flooding
  min-sum，10 迭代早停）；B) tiled（`wl_wifi_decode_cgra_tiled`，N648
  描述表实例 + 通用行组调度器 + LTE 大层 DEG8 五核链）。激励 =
  `proto/compile.py`+`emit.py` 生成的 `build/proto/wifi_11be/stimulus.bin`
  （`--load ...@0x80400000`）。
- 门禁 `run-wlbench-wifi-11be` PASS：SIG `sig_ok=1`；CPU `data_ok=1
  iters=1 syn=0`；tiled `syndrome_ok=1 iters=1 data_diffs=0 cw_diffs=0`；
  magic 0x600D、`stub_err=0`。
- 拍数（rdcycle，同一二进制）：

| 段 | 拍数 |
|---|---:|
| dmrs..demap（FFT/估计/均衡/解调，CPU） | 593,763 |
| SIG Viterbi（K=7 BCC，CPU） | 281,606 |
| CPU 标量 LDPC（10 迭代早停，实际 1 迭代） | 404,238 |
| **tiled LDPC（N648 描述表实例，1 迭代）** | **56,633** |
| tiled 一次性预热 preheat | 1,913 |
| 整链（CPU LDPC） | 1,279,607 |
| 整链（tiled LDPC，不含预热） | **932,002（1.37×）** |

  LDPC 解码段 404,238 → 56,633 = **7.14×**；整链 1.37×（剩余大头全是 CPU
  阶段：FFT+解调 594k、Viterbi 282k、CPU LDPC 404k）。

**伴随式检查位打包（链测中发现的隐藏成本）**
- 发现：**收敛时（伴随式全通过）旧逐行扫描实现要 53,030 拍**（12 层 ×
  27 行 × deg 的逐位异或 2,365 次，~22 拍/边），比一轮 tiled 译码（~51k）
  还贵——链测里 tiled LDPC 107,794 有一半是这个检查；非收敛时首行失败就
  返回（~0.6k），所以迭代基准看不出来。
- 改法（`wl_wifi_ldpc.c`，纯软件）：
  1. 快失败预检：层 0 前 2 行按紧凑边表（`wifi_ldpc_base_deg/col/sh`）
     逐行异或，未收敛硬判决 ~0.2k 即返回；
  2. 位打包全检：每列块 27 位打进 uint32（展开 27 次 lbu/slli/or），每层
     27 个校验位一次算完——各边移位块循环右移后异或（87 次 rot-xor 替代
     2,365 次逐字节异或）。
- 效果：全通过 53,030 → **~5k 拍**；链测 tiled LDPC 107,794 → 56,633
  （-47.5%）；WiFi 迭代基准稳态边际 40,631 → 40,356 拍/迭代（8 迭代
  337,856 → 339,667，+0.5% 在代码布局噪声内，单迭代 51,395→51,452）。
- 宿主对拍：合法码字 + 648 单/双位翻转 + 2 万组随机稀疏 cw，新旧实现
  逐例一致（`tmp/syn_check*.c`）。
- 备注（后续可做）：LTE 的 `wl_ldpc_syndrome_ok` 同构，收敛早停时也会
  有同样成本（LTE 主指标 max_iter=1 不触达）；下一轮可按同法优化。

**回归**
- `run-wlbench-wifi-ldpc`（12 层 + 1/2/3 迭代 0 diff）PASS
- `run-wlbench-wifi-ldpc-1296` PASS、`run-wlbench-wifi-ldpc-1944` PASS
- `run-wlbench-wifi-ldpc-iter` PASS（见上）
- `run-wlbench-ldpc-layers` PASS（42/42 + 1/2/1）
- RTL 未改，主指标沿用 **51,621 拍 / 552.74 MHz / 93.39 µs**。

## 续 25：整链热点归因 + 数学库除法消除（1,188,057 → 1,100,998，-7.3%）

**背景**：阶段 II（主整链算子下沉）先做整链热点归因。最新 profile（1 PRB /
14 符号 / QAM64 / LDPC 1 迭代）：[2] TX IFFT+CP+信道卷积 216,653、[3] RX 噪声
190,535、[9] RX FFT 136,257、[6] 解扰/解速率匹配 91,135、[5] 均衡+解调 69,450、
[1] 信道构建+h_fft 61,773、[0] TX 载荷/编码 41,111、[8] QAM 映射 20,345。
其中 [3] 的 190,535 拍几乎全是 `ph_gauss`（Box-Muller）里的 double 除法：
每样本 `ph_log_fast` 16 次 `term/(double)i` + `ph_sqrt_fast` 10 次 Newton
除法；CVA6 的 double 除法是软件实现，单次 ~40 拍。

**改动（`wlbench_cgra/core/wl_phy.c`，纯软件、RTL 未动）**
1. `ph_log_fast`：1/i（i=1,3..31）改编译期常量表，16 次 double 除法 → 16 次
   乘法。20 万点对比：57 个 bit 末位不同、最大相对误差 1.1e-15；整链结果
   296 字仍逐字一致。
2. `ph_sqrt_fast`：Newton 迭代 10 → 5。位技巧初值误差 ~3%，每步平方收敛，
   5 步已 <1e-20；1e-30..1e15 20 万点实测与 10 步**逐位 0 差异**。

**效果（run-wlbench-cgra-tiled-smoke，1 PRB/slot，seed=1）**
- `[3] RX 噪声 + 写 grid`：190,535 → **114,325（-40.0%）**
- 整链 **1,188,057 → 1,100,998（-7.3%）**；`wl_phy` 11 段总和 834,667 →
  755,520；run_to_end 1,072,888 → 993,845。
- 296/296 逐字一致、`stub_err=0/stub_sat=0`、exit 0x600D；layers 42/42 +
  1/2/1 迭代 0 diff。

**新增算子：`wl_tslice_cmul16`（Q15 复乘切片核）**
- `wl_tslice.c`：每 tile 1 复点，`data[0..3]=zr,zi,wr,wi` →
  `data[4..5]=(zr*wr-zi*wi+16384)>>15, (zr*wi+zi*wr+16384)>>15`；17 节点 /
  18 拍 / 1 段 / 288 字微码，IMEM 基址 174（与 fft8 0..172 不重叠，可共存）。
- `wl_tiled_ops_bm` 加 16 tile × 1 复点全量程（zr ±8192、w ±32767）对拍，
  `check_tiled_ops.py` 扩展判定：32 字 diff=0。
- 定位：作为 FFT64 中间级（8 个 k0 × 8 点的 Q15 旋转）的候选下沉算子；
  本次先验证核正确性，AGU 批量编排（16 tile 双符号 + BFP）尚未接入主链。

**试过并回退（均无净收益或破坏逐字契约）**
- cmul16 直接替换 `ph_fft64_fx_core2` 中间级（AGU 4 lane）：能跑但主机 BFP
  循环仍占大头，整体 +4.7k；且 AGU 双符号 tile 映射需额外转置。
- 整 slot QAM 批量映射（`wl_tslice_map_qam64` 常规桩，9 次/符号 slot）：
  每次桩上传/下载 + D$ 失效开销 ~8k，整链 +75k，回退；批量映射要等 AGU
  常驻路径。
- `ph_conv_channel` L=7 展开、FFT BFP 移位分支外提、`llr_clip` 标量直算、
  `rm_combine` 无 NULL 快路径：单测逐字一致但整链 +1.5k~+2.4k（代码布局/
  I-cache 噪声），全部回退。
- `ph_gauss` 剩余除法压缩空间：5 次 sqrt 除法 ≈ 30k、2 次 log 内除法 ≈ 12k，
  继续压会破坏派生统计容差，暂缓。

**回归**
- `run-wlbench-cgra-tiled-smoke` PASS（296/296、0x600D、stub 0）
- `run-wlbench-ldpc-layers` PASS（42/42 + 1/2/1）
- `run-wlbench-tiled-ops` PASS（FFT8/FIR8/Viterbi/QAM/复乘 全 0 diff）
- RTL 未改，LDPC 主指标沿用 **51,621 拍 / 552.74 MHz / 93.39 µs**。
