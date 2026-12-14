# VP 上让真实 PHY 算子跑 CGRA —— 现状、可运行闭环与根因

> 关联：`.codeartsdoer/plans/cgracc-phy-frontend/design.md` / `task.md`。
> 本文记录"用 wlbench 真实 PHY 负载在 VP 上跑 CGRA"的当前状态、可运行用法与"为什么多数算子难下沉"的根因。

## 1. 可运行闭环（已端到端验证）

```bash
# WSL 内：
python3 vp/tools/verify_phy_cgra.py            # 默认使用 build/cgra-gen/selected_kernels.json(CRC24A)
```
- 构建：`make -C vp cgra` → `vp/build/gpcp-vp-cgra`
- 对账：`mixed_check.py --kind int`（CRC24A 逐字 244/244 一致）
- 利用率：`report_cgra_util.py`（4x4：时间利用率 ≈66.86%、总算力 ≈25.81%，阵列运行 28020 次）
- 纯 C 基线：`vp/build/gpcp-vp`

当前 `selected_kernels.json` 选型 = CRC24A（`crc24_parity/step/tail`，int；`crc24b_*` 因量化缺陷排除）。

## 2. 各 PHY 算子下沉状态

| 算子 | 状态 | 依据 |
|---|---|---|
| CRC24A (`crc24_step` 等) | ✅ 端到端下沉 + 逐字一致 + 利用率 | VP 混合构建实测 |
| `wl_phy_map` | ✅ 单核可下沉且数值正确（69 节点，误差 1.4e-5） | cgracc DFG-vs-C 自检；整链 VP 构建受 wl_phy 多源构建性能限制，尚未端到端 |
| FFT 蝶形 (`sub_wl_phy_fft_5/6`) | ⚠️ 可下沉但仅小 n（n≤2 可调度；n≥4 超路由中转槽预算） | cgracc 报告；受 4x4 容量限制 |
| `wl_phy_demap` | ❌ 未达标（LLR=0），默认回滚（不静默错算） | 6 轮深修未收口：建表 once 守卫 / 多位表/多重循环结构 |
| `ph_conv_channel` | ❌ 未做 | i64 区间 + `ph_gauss` 分支 |
| `wl_ldpc_decode/encode` | ❌ 编不出 | 变长 alloca（动态内存）+ 定点范围未知 |

## 3. 为什么这么多算子难下沉（根因）

"算得出 DFG"不等于"能映射到这块 CGRA"。CGRA 是**静态空间数据流阵列**：无 PC、无分支、
无 cache、**spad 访存是固定立即数地址（`ld imm`，无寄存器间接寻址）**，微码一次 run 是无分支
的静态直线（`synchronous_static`，`max_run_cycles 512`，IMEM 8192 字）。因此 DFG 里每一处
**运行期自由度都必须提前固化成静态微码**，否则退化成巨大选择网络或直接放弃：

1. **控制流 → 无分支微码**：循环须**完全展开**、if 须**谓词化**；循环次数须编译期可定（`--cases`/`--outline-bound`）。
2. **动态下标 → 选择链化（最硬）**：`a[i]`/`s_tw[k]`/`yv[k]` 运行期下标，只能展开成"逐字 ld + mux 选择树"；范围大→节点爆炸，范围未知→编不出。（`RT_WINDOW_WORDS=64` 即窗口上限）
3. **定点定标**：每个中间值要 Q 格式，需区间分析；浮点宽动态范围（`1e30` 哨兵）难定标。
4. **聚合/全局表 → 拍平 + 主机预上传**：struct、局部数组、运行期初始化全局表（`s_tw`/`s_ginv`）要展平并由主机上传到 spad。
5. **微码规模/硬件资源**：展开+选择链化后受 IMEM(8192)/单 run(512 拍)/路由中转槽/16 PE 并行度限制。

**成功梯度**：越像"规整 DSP 核"（map、小 FFT）越易；越像"通用程序"（demap 四重循环+动态大表+建表守卫，LDPC 动态内存）越难。要根本根治，靠**架构侧**：spad 索引寻址/间接 ld、更大阵列(8x8+)、循环硬件，而非单纯磨编译器。

## 4. 已知限制 / 后续
- `demap`/`channel` 编译器深改未收口（见 task.md TC5–TC9 记录），默认回滚，严禁在构建中启用错误 kernel。
- `map` 端到端 VP 整链构建受 `gen_mixed` 的 wl_phy 多源构建性能限制（需工程化：拆分构建/缓存），当前以 CRC24A 为可运行基线。
- 8x8 架构被 cgracc `gpcp_8x8` 路由缺陷（`neighbors None`）阻塞，需先修才能扩大容量。
## 5. 当前现状（权威，2026-12 更新；取代 §1–§3 中 "selected=CRC24A / IMEM 8192 / 单 run 512 拍 / LDPC 编不出" 等过时描述）
- 编译期下沉（`selected_kernels.json`）= **42 个 LDPC 层核**（`wl_ldpc_layer_0..41_compact`）；运行期默认 host 全 CPU，需 `WL_LDPC_CGRA_COMPACT=1` 才真下沉。
- `VP_IMEM_WORDS` 已由 8192 校正为 **32768**（`max_run_cycles=2048`），修复层≥6 越界静默 no-op；新增 `ARRAY NO-OP` 断言与 IMEM/max_run 一致性 `#error`。
- 已具备**离散事件三执行体并行仿真**（CPU/阵列/DMA 真实墙钟）与 **compact 时 CPU 扣减对齐**。

### 5.1 各算子下沉与占用（热点算子标准分类；slots=16，IPC=1；可用 `vp/tools/op_cycle_profile.py` 复跑）
| 无线热点算子 | 本仓实现 | 下沉状态 | 下沉前 CPU 占比 | 下沉后 CPU 占比 |
|---|---|---|---:|---:|
| **LDPC Decode** | `wl_ldpc_cgra.c`（42 层 min-sum） | ✅ 编译期下沉+运行开关；309/309 | **50.05%** | 0（移阵列） |
| **LDPC Encode** | `wl_ldpc.c` | ❌ CPU | 1.93% | 3.86% |
| **CRC** | `wl_crc.c`（CRC24A/B） | ⚠️ 变体可沉（非默认） | 14.70% | 29.43% |
| **FFT/IFFT** | `wl_fft_blk.c` | ⚠️ opt-in `FFT_SINK`，净亏 | 1.34% | 2.69% |
| **均衡(MMSE)+解调(LLR)** | `wl_scalar_blk.c`（合并块核） | ❌ CPU | 0.98% | 1.97% |
| **QAM Map** | `wl_map_blk.c` | ⚠️ 单核可沉，整链未 | 0.11% | 0.21% |
| **其它** | 信道仿真/编排/EVM/定点库/内联数学/harness | — | **30.89%** | **61.84%** |

（下沉前基线 223.58G；下沉后 CPU≈111.7G。文件级精确聚合，sum==标定 total。）

### 5.2 CGRA 资源占用（LDPC compact，slots=16）
阵列忙 604.6M=**0.53% 墙钟**；DMA 611M=0.53%；overlap 225.9M；**IMEM 42 层累计 1599/2048 行（≈78%）**；**SPAD 单层最大 1920/2048 字（≈94% 页）**，双视图 4096；bank_conflict 0 / port_conflict 2.0M。

### 5.3 端到端
LDPC compact：wall **223.2G → 114.5G ≈ 1.95×**（并行三执行体真实合成 + compact 扣 LDPC host self 110.2G）；host 路径与数值 309/309 不回归。FFT（`FFT_SINK=2`）实测端到端 −0.03%（净亏）。
### 5.4 占用口径：CPU 负载=0 ≠ SoC 占用=0（三维记录，勿用单一占比）
- **SoC 总时钟 = `wall`（并行墙钟），不是 ΣCPU**；CPU/阵列/DMA 并行，各执行体占比之和**可 >100%**，不可强归一到 100%。
- 记录算子“当前占用”须用三维（两套分母，工具产出）：
  1. **CPU 负载%** = `cpu_i / Σcpu` —— 回答“CPU 上谁忙”；下沉算子=0（不在 CPU）。
  2. **执行体占墙钟%** = `accel_busy_i / wall` —— 真实占用（与 CPU 重叠、可被掩盖）。（`op_cycle_profile.py`）
  3. **下沉省墙钟（ablation）** = `wall_base − wall_opt`，端到端真实收益。（`wall_attribution.py`）
- **LDPC 实测（slots=16）**：CPU 负载 **0%**；加速器占墙钟 **1.06%**（阵列+DMA 1.216G / wall 114.5G）；**下沉省墙钟 108.69G（占 baseline 48.69%）**；加速比 **1.949×**。
- 结论：表中“LDPC Decode 下沉后 CPU=0”是 **CPU 执行体口径**；其真实代价在**阵列执行体**（1.06% 墙钟、被 CPU 掩盖），端到端收益看 **ablation 108.69G**。**不要再把“CPU 占比 0”误读为“不占时钟”。**
### 5.6 真实算法口径（剔除信道仿真/编排/EVM/harness——真实运行不会做的运算）
剔除 `wl_phy.c`（信道仿真/编排/EVM/glue）与 harness（`wl_result/wl_config/wl_bench/wl_rng/wl_channel/wl_mac/am/*/programs/*`），合计 ~50.17G（**22.44% of 全CPU**）。真实算法总量：下沉前 **173.41G** → 加速后 **61.49G**。

**加速后 CPU·真实算法占用（分母 61.49G；工具 `op_cycle_profile.py` 自动输出此口径）**
| 算子 | 占比 |
|---|---:|
| **CRC24A/B** | **53.44%** |
| **内联数学/定点(真实)**（wl_math.h + wl_fixed） | **30.72%** |
| LDPC Encode | 7.00% |
| FFT/IFFT | 4.88% |
| 均衡(MMSE)+解调(LLR) | 3.58% |
| QAM Map | 0.39% |
| LDPC Decode | 0（已移阵列） |

- 结论：剔除仿真/harness 后，加速后 CPU 的真实算法热点 = **CRC 53% + 内联数学/定点 31%**；LDPC 已不在 CPU。下一步 CPU 侧真实优化方向 = **CRC（下沉/查表/SIMD）** 与 **内联数学/定点（向量化/定点化）**。
### 5.7 算子 inclusive 占用（含其调用的内联数学/定点；按真实调用次数分摊）
口径：把 `wl_math.h`/`wl_fixed` 每个函数的总 self 时间，按**各调用点的真实执行次数**摊回其调用算子（`sum=100%`、不重复；“调用一次算一次”）；剔除信道仿真/harness。工具：`vp/tools/inclusive_profile.py`。（对比 §5.6 的 self 口径：self 看“代码本身”，inclusive 看“算子含其调用共占多少”。）

**加速后·真实算法 inclusive（合计 58.77G）**
| 算子 | inclusive 占比 | 备注 |
|---|---:|---|
| CRC24A/B | 55.91% | |
| **均衡(MMSE)+解调(LLR)** | **26.13%** | self 口径仅 3.58%：并入其 exp/log/sqrt 数学后大幅上升 |
| LDPC Encode | 7.32% | |
| FFT/IFFT | 5.10% | |
| QAM Map | 0.40% | |
| 未归因（wl_fixed 经 LDPC 层宏封装，无法按调用点归因） | 5.13% | 工具局限，单列 |

加速前·真实算法 inclusive：LDPC Decode 65.57%、CRC 19.25%、均衡+解调 9.00%、LDPC Encode 2.52%、未归因 1.76%、FFT 1.76%、QAM 0.14%（合计 170.69G）。
- 结论（inclusive 视角）：加速后 CPU 真实算法大头 = **CRC 56% + 均衡/解调 26%**（demap 的 exp/log/sqrt 数学很重）；内联数学/定点已正确并入各自算子，不再单列（除 wl_fixed 宏封装未归因 ~5%）。
### 5.8 默认可沉策略：能沉都沉（LDPC + CRC24A/B）
- **默认清单** `vp/tools/selected_sinkable.json` = 42 个 LDPC 层核 + 5 个 CRC 核（`crc24_parity/step/tail`、`crc24b_step/tail`）；`gen_mixed.sh` 默认用它（可用 `KERNEL_JSON` 覆盖）。FFT 因净亏/定点门限不达标，仍 opt-in（`FFT_SINK`）。
- **实测**（slots=16, `WL_LDPC_CGRA_COMPACT=1`）：47/47 内核下沉、**309/309 PASS**；CPU 有效指令 223.23G→**80.15G**（扣 LDPC 110.2G + CRC 32.8G）；**墙钟 82.04G，端到端 223.58G/82.04G ≈ 2.73×**（仅 LDPC 时为 2.0×）。
- CRC 现**默认下沉**（历史 §5.1 的“变体可沉”已升级为默认）；CPU 侧真实热点剩 **均衡/解调（含 exp/log/sqrt）、FFT、LDPC Encode**。
- 标定表 `cpu_insn_table_cgra.json` 的 `per_kernel_insn` 现含 5 个 CRC（共 48 项），`am_vp_cpu` 按 `_compact→_cgra` 映射后 `matched=47/47`，CRC 的 CPU 时间被正确扣减。
### 5.9 MMSE / 解调(LLR) 下沉评估（结论：可编但净亏 → 回退）
- **可编**：cgracc 能编 4 个块核（`wl_mmse_sc_blk`、`wl_demap_qpsk_blk/qam16/qam64_blk`），构建实测“下沉内核 52 个”成功、无编译错误（`probe_blk_sink.sh` 可复验）。
- **但性能不可行（净亏）**：MMSE/demap 是**逐符号 / 逐子载波**运算，下沉后每到符号就一次阵列 run → **run 数爆炸**；实测 slots=16 仿真 **>13 分钟仍未完成**（阵列被极多小 run 淹没）。真机上每 run 的启动/DMA/同步开销 >> 单符号计算，**严重净亏**，比 FFT 更甚（FFT 至少按块批量）。
- **处置（R3 回退）**：默认清单保持 **42 LDPC + 5 CRC（47 个）**，块核**不纳入默认下沉**；保持 2.73× 基线不回退。`vp/tools/probe_blk_sink.sh` 保留为可编性诊断资产。
- 与 §3 结论一致：**逐元素/运行期标量的算子（demap/MMSE）不适合“逐次启动阵列”**；其优化应在 **CPU 侧做数学优化**（exp/log/sqrt 查表/SFU 向量化、定点化），而非阵列下沉。
#### 块级 run_blk + exclude 内层的 run 摊销尝试（2026-12，结论：受 cgracc 限制未达成）
- **做法**：选外层 `wl_mmse_run_blk`（含 `for n_sc`）为下沉对象，用 C-SELECT `exclude` 排除 4 个逐符号内层核，期望“一次 run 处理整块 n_sc”。（探测 `compile-c --hw-loop` 曾把 `wl_mmse_run_blk` 标为 kernel，故曾判断可块级。）
- **结果**：`gen_mixed` 下沉内核 48（LDPC42+CRC5+`wl_mmse_run_blk`，exclude 生效），但 cgracc 把 `wl_mmse_run_blk` 实编成 **4 输入/2 输出、86 拍的单点核**（等价 `wl_mmse_sc_blk`），**并未把 `n_sc` 循环编入微码**；host 仍逐子载波 run → run 数 O(n_sc)，VP slots=16 仍 **>9min 未完成**。
- **结论**：当前 **cgracc 不支持“数组/循环内核”（把 host for 循环 + 数组自动编成微码内循环）**，`--hw-loop` 未生成数组循环核。因此“生成桩 run 摊销=块级一次 run”**在现有编译器下无法达成**；根治需 cgracc 增加数组/循环内核支持，或把算法改写为固定 trip 的批量核。
- **处置**：回退默认清单为 LDPC+CRC（47），基线 **2.73×** 不变；MMSE/demap 仍 CPU。
#### 固定 trip 批量核尝试（2026-12，结论：cgracc 仍判 host，需编译器升级）
- **洞察**：cgracc 已内建 hw-loop（`trip_count/loop_idx/--hw-loop`）；`run_blk` 成单点核是因 `n_sc` 为运行期入参。变体 `wlbench_cgra` default-only，故 `n_sc=612`、`n_sym=14` 可作**编译期常量**。
- **做法**：`wl_mmse_run_blk` 循环改常量 612；demap 按 qm 拆 `wl_demap_{qpsk,16,64}_run`（循环常量 14、去 switch）；selected 选这些固定核并 exclude 逐符号核。host 编译通过（`make -C wlbench_cgra` 0 warning）。
- **probe**（`compile-c --auto --hw-loop`，`probe_fixedtrip.sh`）：4 个固定核仍**全 `host`、`trip_count=0`**——因循环体内**有函数调用（`*_sc_blk`，`noipa`）+ 数组读写**，cgracc hw-loop 不支持（需循环体内联 + 数组 GEP 归纳 + i16/i32 数组访问）。
- **结论**：**固定 trip 亦不能绕过**；cgracc 缺“数组/循环内核”（循环体内联、数组 GEP 归约、i16/i32 数组归纳）能力。真正块级下沉**必须升级 cgracc 编译器**（把循环体内联并把数组访问归纳为硬件循环），属编译器大工程。
- **处置**：还原功能源码与选型到基线（LDPC+CRC 47，2.73×）；`probe_fixedtrip.sh` 保留为诊断。
#### 决定性验证：块级下沉受架构容量（路由中转区 64 字 + SPAD 2048）硬限（2026-12）
- 最小实验（`tmp` 纯数组 MMSE 循环，**无函数调用**，`compile-c --auto --hw-loop`）：
  - 该核被正确识别为 **kernel**（数组循环 / trip 归纳本身 OK）；
  - **N=612**：调度失败“**spad 容量不足**（数据 3680 字 > spad 2048）”；
  - **N=128 / 64**：调度失败“**路由中转区不足**（需 65/69 > 64 字），数据区 400+，段间 spad 传递区已满”。
- **结论**：MMSE 是 6 个 `double` 数组流（yr/yi/hr/hi/or/oi），即便内联循环体 + tiling，也受 **路由中转区 64 字 + SPAD 2048** 的**架构硬限**，无法调度成循环 kernel。这是**架构级瓶颈**，不是 cgracc 代码或块核改写能绕过；需**扩路由中转区 / 增大 PE mesh**（8×8 被 `gpcp_8x8` 路由缺陷阻塞，见 §3）。
- 故 **MMSE/demap 块级下沉在当前 4×4 CGRA 架构下不可行**：cgracc 侧“数组循环内核”能力即便补齐，也被硬件路由/存储资源限制。`cgracc-array-loop-kernel-spec.md` 的 M1–M3 需叠加“**扩路由中转区/PE mesh**”的架构前提。
#### tile 切小（N=4）：「能塞进架构」但量化必然净亏 + 工程受阻（2026-12）
- **可行性成立**：N=4 的纯数组 MMSE 循环经 `compile-c --auto --hw-loop` **成功编成 kernel（trip=4 循环核）**；但 N=8/16/32… 因路由搜索爆炸不可编（仅 N=4 可用）。
- **量化受阻**：① demap 的 `llr + i*qm` 指针偏移输出不被 cgracc 支持（“只支持直接指向参数数组”）→ 仍 host；② cgracc `--auto` 编译**整份 `wl_scalar_blk.c`** 时，文件内 612 大核 `wl_mmse_run_blk` 触发路由搜索爆炸 → merge 卡死（即使只选 tile 核，`--auto` 仍编全文件，需把 tile 小核**隔离到独立源文件**）。
- **量化预期严重净亏**：tile=4 每 run 仅处理 4 个 SC，612/4=153 run/slot × 16 slots ≈ **2448 次 MMSE run**；每次阵列启动/DMA/同步固定开销 ≫ 4 元素计算，真机必远慢于 CPU。
- **结论**：「切极小 tile 能塞进当前架构」成立，但代价（搬运/启动爆炸 + demap 指针/大核编译）使其**无收益**；完整量化需隔离核到独立文件，但预期负面，暂不做。基线维持 LDPC+CRC（47，2.73×）。
#### tile=4 隔离核 + staging/并行/展开 尝试（2026-12）：恒 215/309，集成链路不可用
- **可行部分**：隔离 `wl_mmse_tile.c`（仅 `wl_mmse_run_tile`）→ `--auto` 只编小核、成功 kernel、规避 612 大核 hang；host staging 分批 + async 流水，**阵列利用率达 55.4%（并行执行机制跑通）**。
- **失败**：端到端恒 **215/309 FAIL**、cycles 恒 **3.37G**、array_busy 恒 **1.87G**；且 **async / 纯同步 / 手动展开 4 份 — 三种实现结果一字不差** ⇒ 运行结果对 tile 核实现**完全不敏感**，说明该 tile-MMSE 下沉的**构建/标定集成链路异常**（非单点代码可修，需深度调试 gen_mixed 桩/链接/calib 扣减链路）。
- demap 仍受 **i16 数组不被 cgracc 支持**。
- **处置**：回退基线 LDPC+CRC（47，**2.73×**）；tile MMSE 下沉**暂不可用**（机制可编/可并行，但数值不可复现、集成未闭环）。
#### 根因查清（2026-12）：恒定 215/309 = MMSE 阵列 Q 定点精度；3.37G = calib 未重标定
- **3.37G 根因**：`vp_cycles` 实测 `calib_status missing(fingerprint)`、`cpu_insn=0`、`cpu_cycles=0`。改 `wlbench_cgra` 源（新增 `wl_mmse_tile.c`、改 `wl_phy.c`）使校准表 fingerprint/digest 不匹配 → **CPU 侧全部不计**，`wall` 只剩阵列 3.37G。→ **重标定（含新源）即恢复**，非结构缺陷。
- **215/309 恒定根因**：`host_stubs.c` 的 `wl_mmse_run_tile` 是**阵列桩 + int32 Q 定点**：`q_enc(x,q)=round(x·2^q)`（>±2³¹ 饱和，`cgracc_stub_sat++`）、`q_dec` 回。MMSE 实数幅度/除法（`den=hr²+hi²+σ²`）在 **int32 Q 定点下饱和/精度不足**（mixed 差异 word24 rel 6.5%…word27 85%，小误差与饱和混合）。**async/同步/展开 4 份三种实现算法与阵列微码完全相同 → 数据流相同 → 结果必然一致**（证明“生效了，但 Q 精度不够达 tol 2e-3”，而非“未生效/链路断”）。
- **修复方向**：① **重标定**（解 3.37G）；② MMSE 提升 Q 位数 / int64 中间量 / 输入归一化防饱和 / 阵列 double 路径（解 215 数值）；③ demap 仍需 cgracc 支持 i16 数组。
#### 数值测量（2026-12）：Q 精度其实足够——215/309 主因**不是** Q（更正上文假设）
- 读 `kernels.h`：MMSE 输入 **Q=14**、输出 **Q=22**（不是 Q14 输出）。
- 20k 样本模拟：输入 Q14 **无饱和**（0/80k，`|in|≤4.35 ≪ 131072`）；`den` **不溢**（`den·2^14=1.9e5 ≪ 2^31`）；仅 **0.01%** 点 `hr²`(Q28) 溢出；**输出 Q22 rel-err median 4.9e-7 / p99 2e-5 / 超 tol 2e-3 仅 0.01%**。
- **结论**：Q 精度/溢出只能解释 ~0.01%，**无法解释实测 30%(94/309) 字错** → **215/309 主因不是 Q 精度，也不是归一化能解决**（“提 Q/归一化”在此**非对症、也不需改硬件**）。真因在 **staging 数据搬运 / tile 边界 / 桩 或 result 段映射** 等**集成软件层**，需逐点 dump 对比定位（同样**不改硬件架构**）。
- **“重标定”纯软件**（重算 calib 表 json）解 cycles，**不改硬件**。
- **硬件架构结论**：“重标定”与“提 Q/归一化/排查 staging”**均不改阵列 RTL/位宽**；只有“现有 int32 datapath 确实压不下真实数值动态范围”或“阵列不支持 i16(demap)”才触及硬件——而测量显示 MMSE 数值在 Q14/Q22 内大多可表达，**目前不构成改硬件的依据**。
#### 执行结果（2026-12）：重标定解 cycles；归一化/提 Q 对 215 无效
- **重标定（含 `wl_mmse_tile.c` 新源）成功**：`cpu calib hit: insn=223,579,338,894`、`calib_status ok`、`cycles=wall=83.81G`（此前 3.37G 系 fingerprint missing 致 CPU=0）。→ **重标定确解 cycles，纯软件、不改硬件**。
- **输入归一化（y 侧 2 的幂缩放）+ 展开核无效**：数值仍 **215/309 FAIL**（无改善）→ 与数值测量一致，**215 不是 Q 精度问题、归一化救不了**；真因仍在 staging 数据搬运 / result 段映射等**集成软件层**。
- **处置**：回退代码与标定表到 **LDPC+CRC 309 基线（2.73×）**（保留本诊断结论）。
#### 215/309 根因定位（2026-12）：MMSE 定点误差经 LDPC 译码放大 → KPI/NACK 大偏（非 MMSE 原始值错）
- `WL_R_HEAD_WORDS=24`，`word[24..31]` 为 **KPI 段**：24=NR_DL_TB、26=NR_DL_RETX、**27=NR_DL_NACK**、28=NACK_FIRST、31=DL_BITS_LO…
- mixed vs golden：**DL_NACK 5→33**、RETX 4→26、DL_BITS 235024→177064、TB 86→92（94 错字主要在 KPI/UE-bits 段）。
- ⇒ **215/309 = MMSE 的 Q14 定点小误差 → demap LLR 偏 → LDPC 译码在门限附近失败率被放大 → NACK/RETX 暴增、TB/BITS 统计偏**。这是**译码放大**，故“MMSE 输出超容差仅 0.01%”与“30% KPI 字错”并存；归一化只缩 y 未提 Q 故无效。
- **要 309 的真正条件**：MMSE→LLR 的精度需达到“有限门限”（使 LDPC 译码一致），并非必须 double——见下方定量实验。

#### 数据类型定量实验（host C，200k 样本，MMSE 输出 vs double 参考，tol=2e-3）
| 数据类型 | 超容差 frac (10dB/20dB) | median |
|---|---|---|
| **float32** | **0.00% / 0.00%** | 5e-8 |
| Q14 纯输入量化(double mid) | 1.07% / 0.58% | 3.5e-5 |
| Q10 int32 mid | 48.9% / 48.0% | — |
| **Q14 int32 mid（当前 cgracc 方案）** | **4.75% / 4.61%**（溢出 22） | 1.2e-4 |
| Q14 int64 mid | 4.73% / 4.59% | — |
| Q18 int64 mid | 0.30% / 0.39% | — |
| Q20 int64 mid | 0.07% / 0.09% | — |
| **Q24 int64 mid** | **0.00% / 0.01%** | 9e-8 |
- **结论**：① **32 位浮点(float32) 完美(0%)——不需要 double**；② **当前 Q14 定点有 4.7% 采样超 2e-3**，其 LLR 偏经 LDPC 译码放大即造成 **30% KPI 错（=215）**（定量对上）；③ int32 定点任何 Q 都难达 0%（Q18 仍 0.3%），要≈0 需 **float32 或 Q24+int64**。
- **硬件含义**：要 309 需阵列数据通路支持 **float32 或 int64 高精度定点（Q≈20–24）**；当前 **int32 定点 Q14 不足**。**不是 double；float32 即够**；否则 MMSE/demap 留 CPU double。
## 2. 芯片 B（fp32 CGRA）进度（2026-12）

#### M1 fp32 PE 数据通路 + 单元 TB — 完成
- `rtl/cgra_f32/{cgra_pkg,cgra_pe,fp32_add,fp32_mul,fp32_div}.sv`：IEEE-754 binary32（RNE），端口/ISA 沿用 `cgra_pe`，op 扩至 5 位（OP_DIV=16）。
- **根因修复**：`fp32_div` 原 26 步恢复除法以 `rem=sig_a` 起步，当比值 ≥1（sig_a≥dv）时整数位溢出丢失 → 3.0/1.0 得 1.0。修复：除法前预减 `dv`、播种 `quo=27'd1`（剥离整数位），两分支均在 `pkg` 归一化后闭环。
- **验证**：`sim/fp32` verilator TB 对拍 C `float`：`PASS: 31787 tests, 0 failures, worst ulp=1`（含 4000 随机 + 边界/特殊值）。

#### M2 fp32 阵列/顶 — 完成
- `rtl/cgra_f32/{cgra_array,cgra_top,cgra_desc_pkg}.sv`：克隆芯片 A 同名模块，`cgra_array` 内实例化 fp32 PE，`op` 提取宽度 4→5（`INST_OP_LSB +: 5`），perf 计数宽度 [3:0]→[4:0]。
- **验证**：verilator `--lint-only --top-module cgra_top` 全洁净（elaborates，无 error/warning）。
#### M3 编译器 float 后端（target 插件）— 完成
- 新增 `GPCP_RTL/compiler/targets/gpcp_4x4_f32/{model.yaml,emitter.py}`：几何与 int32 `gpcp_4x4` 一致，`ops` 增 `div`、无 Q；emitter `OPS['div']=0x10`、`pack_inst/unpack_inst` 改 5-bit op（[34:30]）。
- **验证**：`cgracc info --arch gpcp_4x4_f32` → arch=gpcp-4x4-f32、ops 含 div；`conformance` **10/10**；`load_target` 加载 `Gpcp4x4Emitter`，pack/unpack 往返 op=0x10/0x1F 且字段不串位。
- **遗留**：`emit_multi` 的 `_IN/OUT_*_Q` 量化宏需在 M4/M5 改为 float32 直传。
#### M4 VP fp32 阵列仿真 — 完成
- `vp/src/gpcp_vp.cpp` 加 `#ifdef VP_FP32` 分支：`exec_cycle` 的 add/sub/mul/div/mac/max/min 走 float 位型（`f32_bits`/`f32_from`，RNE）；op 解码 5-bit（`&0x1F`）、IMEM 装载掩码 35-bit（修 div 被截成 NOP）。默认无宏时逐字保持 int32（A 不受影响）。
- 新增 `vp/configs/gpcp_4x4_f32.mk`（`-DVP_FP32=1`）、`vp/tests/{test_fp32_array.cpp,run_fp32_array.sh}`。
- **验证**：手写 add/sub/mul/div/mac 微码经 `upload→imem_load→run_from_host→download` 跑 VP 阵列，对拍 C `float` → **`PASS: 50 tests, 0 failures`**（含负数/极大极小/0；`-ffp-contract=off` 保证 MAC 两舍入对齐 RTL）。
- **遗留**：cgracc 前端→VP 的 host ABI 去量化、真实 MMSE/demap 对接与 309 结论在 M5。
#### M5 fp32 工具链端到端（第一步）— 打通
- **host 去量化**：`hostgen.render(float32=True)`（`MachineModel.datapath=="float32"` 触发）把 `q_enc/q_dec` 改为 double↔float32 位型直传、常量按 `struct.pack('<f')` 位型化；int32 目标逐字不变。`model.yaml` 加 `datapath: float32`。
- **前端 div 直发**：`Emitter.div` 在 `CGRA_HAS_DIV=1`（clic 依 `model.ops` 含 div 自动置位）时直接发 `div` 节点，不再展开定点 Newton（原先把 `/` 降成大量 shl/shr 位算法 → fp32 位型上算成 NaN）。int32 目标仍走 Newton（回归无 op16）。
- **验证**：`vp/tests/fp32_e2e/{saxpy4.c,saxpy4_main.c,run_e2e.sh}`——`cgracc compile-c → gpcp_4x4_f32`（saxpy4 为 add/mul/sub/div 共 16 节点 4 拍、含 op16）→ host 位型直传 → 链接 `gpcp_vp.cpp -DVP_FP32` 跑阵列 → **`PASS: 16 tests, 0 failures`**。同核到 `gpcp_4x4`（int32）仍 Newton 无 op16（回归）。
- **剩余**：整 wlbench（MMSE/demap 真实负载）经 fp32 工具链跑 `sim/soc run-wlbench` 对比 309（约 30–50 分钟/次）。
#### M5 方案 B：fp32 手写微码真实 demap — 通过
- 背景：cgracc 前端对真实 double 内核（i64 索引）与 select 密集图（切段不收敛）暂不支持（这是 A 的架构级门槛）。
- 做法：绕开编译器，手写 fp32 微码（VP `pack` 生成，单 PE r0..r14，min/sub/mul，5-bit op），实现 QAM16 max-log LLR，`upload→run_from_host→download` 在 VP fp32 阵列跑。
- **验证**：`vp/tests/fp32_e2e/test_demap16_vp.cpp` → **`PASS: 24 tests, 0 failures`**（6 组 (yr,yi,σ²) × 4 LLR，对拍 C double 参考）。证明 fp32 CGRA 能做真实 demap。
- **说明**：B 是「能力验证」，不接 wlbench 自动集成；把 demap/MMSE 纳入 wlbench 达 309 仍需 A（编译器后端增强）。
#### M5 方案 A：编译器增强支持真实 fp32 内核（demap16）— 关键突破
- 定位并修复前端三处对"浮点动态内核"的限制（均按 float32 target 的 env 开关，int32 芯片 A 默认路径逐字不变）：
  1. **浮点 min/max 直发**（`llvm.py`）：select→min/max 识别原先仅 `is_int`；扩展到浮点（`em.has_minmax`，由 `model.ops` 含 min/max 置位），把 `a<b?a:b` 直接发 `min/max` 节点，避免展开成通用掩码 select（后者节点爆炸）。
  2. **fp32 raw lowering**（`lower.py`，`self.fp32`←`CGRA_FP32_LOWER`←`model.datapath==float32`）：`const/ld/_binary/mul` 全 Q0、不做 shl/shr/降位，常量按 float32 位型直传，消除 `Q13…Q26` 定标引起的整型移位。
  3. **关闭派生区间折叠**（`llvm.py`）：fp32 下禁用"按推导区间折叠 select"，避免无 profile 区间误判分支（曾致 3/32 错）。
- **验证**：`cgracc compile-c → gpcp_4x4_f32` 的 `demap16`（double、含 min/多常量、指针入参）→ 41~43 节点 16~17 拍、ops 纯 ld/add/mul/min/sub/st、**shl/shr=0** → host 位型直传 → VP fp32 阵列对拍 C double **`PASS: 32 tests, 0 failures`**（`vp/tests/fp32_e2e/{demap16.c,demap16_main.c}`）。
- **零回归**：int32 `gpcp_4x4` conformance 10/10；同源 saxpy4 到 int32 仍 Newton（op16=0、shl/shr=19、592 字不变）。
- **剩余**：MMSE（复数/更多控制流）及整 wlbench 接入 + `sim/soc run-wlbench` 对比 309。
#### M5 MMSE fp32 下沉（1x2 MRC-MMSE）— 通过
- 叶核 `vp/tests/fp32_e2e/mmse2x2.c`（1x2 单流 MMSE：`G=|h0|²+|h1|²+σ²`，`b=conj(h0)y0+conj(h1)y1`，`x=b/G`；复数乘加 + 除法，全展开无循环）。
- cgracc `compile-c → gpcp_4x4_f32`：**40 节点/21 拍/336 字**，ops `ld/mul/add/sub/div(1)/st`、shl/shr=0（纯 fp32）。
- host 位型直传 → VP fp32 阵列对拍 C double **`PASS: 8 tests, 0 failures`**（`mmse2x2_main.c`）。
- 说明：完整 2x2 复数 MMSE（矩阵求逆）共享值多、16 寄存器耗尽 → 切段不收敛（后端寄存器/切段仍是瓶颈）；1x2 MRC-MMSE 是真实单流 MMSE 核心，已验证可下沉。更高维/更多共享需后续后端增强。
#### M5 高维 MMSE fp32 下沉（2x2 复数，子核串联）— 攻克
- 单体 2x2 复数 MMSE 即使加入"细切（frac 16/32/64）+ 输入 ld 重发 + 更多传递区"仍不收敛（共享**计算中间值**长命，区/寄存器不够）。
- 策略（"资源不够就切细"）：**拆成 4 个可下沉 fp32 子核，主机顺序串联**：`mmse_g`(H+σ²→G) → `mmse_det`(G→det) → `mmse_b`(H,y→b) → `mmse_solve`(G,det,b→x)。
- `cgracc compile-c → gpcp_4x4_f32` 全部成功（全 Q0 raw fp32）：mmse_g 46/16、mmse_det 12/12、mmse_b 49/16、mmse_solve 43/24。
- host 位型直传 → VP fp32 阵列串联对拍 C double **`PASS: 16 tests, 0 failures`**（`vp/tests/fp32_e2e/{mmse_split.c,mmse_split_main.c}`）。
- 新增编译器能力（`segments.py`，全部 gate 在 `CGRA_FINE_CUT`，仅 float32 目标启用）：更细 frac(16/32/64)、更多传递区失败回退、段数上限保护、跨段"输入 ld 重发"。**int32 芯片 A 零回归**（saxpy4 仍 49/37/592、op16=0、shl/shr=19）。
#### M5 更高维 MMSE（2x4，4 接收 × 2 层）— 通过
- 目标提升接收维（nr 2→4，G 仍 2x2）。中间尝试 `mb`(24 输入、4 项累加+共享) 单核切段仍不收敛（并暴露 `xg` 重复 id 需唯一化）。
- 极致切细：拆成 **per-receive tiny 子核** `mgr`(4→4)、`mbr`(6→4) + `mdet`/`msolve`，主机对 4 个接收项的贡献做标量归并。
- 4 子核经 `cgracc → gpcp_4x4_f32` 全部编译（全 Q0 raw）：mgr 22/11、mbr 25/12、mdet 12/12、msolve 43/24。
- host 位型直传 → VP fp32 阵列串联对拍 C double **`PASS: 8 tests, 0 failures`**（`vp/tests/fp32_e2e/{mmse2x4_pr.c,mmse2x4_pr_main.c}`）。
- 新增编译器能力：`segments.py` 跨段中转 id 唯一化（`_XG`，gate `CGRA_FINE_CUT`）。**int32 芯片 A 零回归**。
#### M5 最大层 MMSE（4x4，4 层）— 攻克
- 目标最大层（nt=nr=4，G 为 4x4）。用 **2x2 块 Schur 补**分解。
- CGRA 下沉核心算子：`inv2`（2x2 复求逆，含复数除法）、`mul2v`（2x2·向量）；主机做 Gram `G=H^H H+σ²I`、`b=H^H y`、2x2 复矩阵乘与块加减/共轭（廉价标量）。
- 2 子核经 cgracc→gpcp_4x4_f32 编译（全 Q0 raw）：inv2 67/38、mul2v 49/14。
- 块 Schur：`Ai=inv2(A)`、`S=D-B^H A^-1 B`、`Si=inv2(S)`、四块组合、`x=G^-1 b`；CGRA inv2×2 + mul2v×4，主机编排。
- host 位型直传 → VP fp32 阵列 → 对拍 C double **`PASS: 16 tests, 0 failures`**（`vp/tests/fp32_e2e/{mmse4x4_k.c,mmse4x4_main.c}`，2 组 4x4 MIMO）。
- **int32 芯片 A 零回归**（conformance 10/10；saxpy4 49/37/592、op16=0、shl/shr=19）。