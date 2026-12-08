# GPCP 工作区 —— 体系结构研究流程（所有 AI/开发者必读）

本工作区（`<repo>`）研究一颗**通用通信处理器芯片**（CVA6 + CGRA 的基站基带 SoC）。
本 README 规定**如何用 benchmark 探索其体系结构优劣**——所有 AI/开发者必须遵守本流程；
子仓 README 只是"怎么跑"的细节，**若与本文件冲突，以本文件为准**。

> 规范/细则：`wlbench/docs/spec/`（Spec-F 功能一致性 / Spec-P 性能测量）、
> `vp/docs/phy-cgra-status.md`（算子下沉现状）、`GPCP_RTL/docs/p3-cgra-feasibility.md`（容量评估）、
> `GPCP_RTL/docs/rework-session-log.md`（重构与发现复盘）。

## 0. 一句话总纲
**用 benchmark 探索体系结构优劣；体系结构研究只用 VP 跑 benchmark；SoC 只用关键算子保正确性；benchmark 及其变体编译产物的正确性由 VP 对账保证。**

## 1. 仓库/资产与平台（各自角色）

| 资产 | 路径 | 角色 |
|---|---|---|
| **wlbench**（主基准） | `wlbench/` | 通用 benchmark（浮点参考实现），**反映当前架构优劣**的主尺子 |
| **wlbench_cgra**（变体） | `wlbench_cgra/` | wlbench 的 CGRA 友好变体（C-BLK 块核），**便于编译到 CGRA 并在 CGRA SoC 上运行** |
| **cgracc**（编译器） | `cgracc/` | C → 微码/桩；含 `probe`（`tools/probe_cgra.sh`）秒级判定可下沉性 |
| **VP**（体系结构模型） | `vp/` | SoC 的体系结构级模型（`src/gpcp_vp.cpp`），**快**；体系结构探索 + 编译产物对账 |
| **SoC**（RTL 仿真） | `GPCP_RTL/sim/soc`（Verilator）、`GPCP_RTL/sw/soc`（裸机） | CVA6+CGRA 真实 RTL，**准但极慢**；用于系统正确性 |
| **PPA** | `GPCP_RTL/syn` | 综合/STA/功耗 → 面积/频率/能耗，用于能效与可行性 |

## 2. 平台职责铁律（HARD RULES，必须遵守）

- **R1｜体系结构研究/性能探索 = 只用 VP 跑 wlbench / wlbench_cgra。**
  禁止用 Verilator(RTL SoC) 做全量基准性能研究（太慢）。周期/利用率/加速比等体系结构结论只从 VP 得出。
- **R2｜SoC(RTL/Verilator) 只跑"关键算子/关键路径"，用于保证 SoC 系统正确性。**
  不要把全量 wlbench 放 RTL 上跑做性能；RTL 仅做抽样式系统正确性确认。
- **R3｜wlbench 及其变体的"编译产物（CGRA 微码/桩）正确性"由 VP 模型运行对账保证。**
  块核/微码数值对不对，用 VP 上对 golden 逐字/容差对账（`mixed_check`）来判，而非靠 RTL 全跑。
- **R4｜wlbench 主版测"架构优劣"；若主版难编译到 CGRA，改用 `wlbench_cgra` 变体编译运行。**
- **R5｜"架构好不好"的结论 = VP 的周期/利用率/加速比 + probe 覆盖率 + syn 的 PPA。** 不来自 RTL 全量仿真。

## 3. 标准工作流（每次架构迭代按此闭环）

1. **改架构/参数**（`cgra/arch/*` yaml、RTL 参数、存储器/阵列规模等）。
2. **probe 可下沉性**：`bash wlbench_cgra/tools/probe_cgra.sh` → 看每个目标 `compilable / emit_incomplete / blockers`（秒级）。
3. **VP 跑基准（性能/体系结构）**：`bash wlbench_cgra/tools/run_vp_cgra.sh [slots seed]`（用当前 `selected_kernels.json` 选型）→ 周期、CGRA 利用率、加速比。
3.1 **算子周期画像（下沉前后占比）**：`python3 vp/tools/op_cycle_profile.py ...`（口径/用法见 `vp/docs/op-cycles-profile.md`）→ 各算子 CPU 周期占比、下沉后残余热点、阵列 `array_busy/cycles`。**凡标定口径/下沉开关/可沉算子/资源模型变化，必须重跑并把两表写入本轮 `RESULTS.md`。**
4. **VP 对账（编译产物正确性）**：`mixed_check`（int 逐字 / float 容差）判定编译产物数值是否正确；不一致即 FAIL，必须先修内核/量化。
5. **SoC RTL 关键算子抽样**：在 `GPCP_RTL/sim/soc` 上只跑关键算子/关键路径，确认 SoC 系统级正确性（不全量）。
6. **PPA**：`GPCP_RTL/syn/*_syn.tcl` / `*_sta.tcl` → fmax/面积/功耗 → 能效(pJ/bit)/加速比。
7. **回流**：据 2–6 的实测（覆盖率↑、加速比↑、能效、编不出清单）**改架构或改编译器**，收敛迭代。

## 4. 判定口径（结论从哪里来）

| 关心什么 | 用什么判 | 不作数 |
|---|---|---|
| 编译产物数值正确性 | **VP 对账**（golden/mixed_check，逐字/容差） | 只看"能编译" |
| SoC 系统正确性 | **RTL 关键算子抽样** | 全量 RTL |
| 体系结构性能 | **VP 周期/利用率/加速比** | RTL 全量周期 |
| 能效/面积/频率 | **syn PPA** | 估算 |
| 算子能否下沉 | **probe**（compilable/emit/blockers） | 主观判断 |
| **瓶颈在硬件还是软件 / 是否优化到顶** | **`docs/perf-bottleneck-methodology.md`**（Roofline 判硬件天花板 + `T−L*` 判编译器到顶） | 凭"这轮没收益"下结论 |

### 4.1 瓶颈与"到顶"判定（长期流程）

任何"加速比/周期到底了"的结论，必须按 `docs/perf-bottleneck-methodology.md` 给出量化证据，而非经验判断：

- **Roofline** 只判"离硬件天花板多远"（理想下界 `L_ideal`）；**不能**据此断言"软件还有优化空间"。
- **编译器是否到顶** = 实测 `T` 与带全部离散约束的最优解 `L*` 的差距 `T − L*`（→0 即到顶）。
- "到顶"须同时满足：`T − L* < 5~10%` + 多自由度穷举/oracle 无更优 + 利用率触顶；只满足后两条只能叫"启发式饱和"。

## 5. 明确禁止 / 注意

- ❌ 用 Verilator 跑**全量** wlbench 做性能探索。
- ❌ 把"能编译/能链接"当"功能正确"——必须过 VP 对账。
- ❌ 把 VP 的体系结构周期当成 RTL 精确周期对外承诺（VP 用于探索，精确性由 RTL 抽样确认）。
- ✅ 改动了编译产物（微码/桩/分区 `selected_kernels.json`）后，**必须重跑 VP 对账**再下结论。

## 6. 工具快查

- probe：`wlbench_cgra/tools/probe_cgra.sh` → `wlbench_cgra/build/cgra-gen/probe.json`
- 选型：`wlbench_cgra/build/cgra-gen/selected_kernels.json`（C-SELECT@1）
- VP 混合运行+对账+利用率：`wlbench_cgra/tools/run_vp_cgra.sh [slots seed]`（或 `python3 vp/tools/verify_phy_cgra.py`）
- 混合构建：`wlbench_cgra/tools/cgra_build.sh`（含 `WB_DEFS=-DWL_CGRA_LEAF=1`）
- 对账：`vp/tools/mixed_check.py`；利用率：`vp/tools/report_cgra_util.py`
- SoC RTL：`GPCP_RTL/sim/soc`（`tb_soc`，Verilator）；契约：`wlbench/tools/gen_contract.py`

## 7. 当前能力基线（随架构演进更新，非永久结论）

- **CRC24A**：端到端下沉 + 逐字一致 + 利用率（可运行基线）。
- **`wl_phy_map`**：单核数值正确；整链 VP 构建受多源性能限制，未端到端。
- **FFT 蝶形**：仅小 n 可调度；n≥4 超路由/中转槽预算。
- **`wl_phy_demap` / `ph_conv_channel` / `wl_ldpc`**：未达标/未做/编不出（动态下标、建表守卫、变长 alloca、i64+分支）。
- 已知修复：块核桩在 `WL_CGRA_LEAF=1` 下被 GCC IPA 破坏传参 → 叶核加 `__attribute__((noipa))`。
- 根因：CGRA 为静态空间阵列（无分支、spad 仅立即数地址、单 run≤512 拍、IMEM 8192、路由中转槽有限）——治本靠**架构**（spad 索引/间接寻址、8×8+、循环硬件），非单纯磨编译器。详见 `vp/docs/phy-cgra-status.md`。
## 8. 最新进展（CGRA 并行化成果，T1–T24）

> §7 的能力基线部分已被本节更新：**LDPC 已端到端下沉并并行**、**FFT 已全段下沉并并行**；demap/chan_conv 等仍不可沉。

### 8.1 通用 async 并行框架（算子无关，opt-in，默认零影响）
三类并行已落地：
- **DMA↔阵列**：`hostgen` 通用 async 发射器（对所有下沉内核默认生成 `*_async_upload/_run/_wait/_fetch`；`upload/download_async` + 非阻塞 `run_row_page_bank_async` + `array_wait/dma_wait`）。
- **跨单元双缓冲**：spad 校回真实 **4096（双视图组）** 后，跨 group/单元双 page ping-pong（此前误配 2048 致 `view×2048` 越界）。
- **CPU↔CGRA**：`Vp::advance_cpu_overlap`——阵列在飞时，组间 CPU/axilite 拍只推超出阵列窗口的余量、窗口内计入 `overlap_saved`；阵列空闲时逐值退化为原 `advance`。是 T13 `apply_cross_slot_overlap` 的算子无关推广。

开关（全默认不改变基线）：`CGRACC_EMIT_ASYNC`、`FFT_SINK`(0/1/2)、`WL_LDPC_CGRA_COMPACT`、`WL_LDPC_PIPE`、`WL_PHY_CGRA_PIPE`。

### 8.2 FFT 全段下沉并行演进（S4，`FFT_SINK=2`）
| 阶段 | cycles | overlap | 时间利用率 | 数值 |
|---|---:|---:|---:|---|
| T21 同步全段 16 点核 | 189.9M | 0 | 28.8% | 309/309, SNR 68.6dB |
| T22 DMA 同页异步 | 147.3M | 25.3M | 37.1% | 309/309 |
| T23 通用async+spad4096双视图+跨组双缓冲 | 84.3M | 36.0M | 64.9% | 309/309 |
| **T24 +CPU↔CGRA** | **69.9M** | **84.0M** | **78.3%** | 309/309, SNR 68.6dB |
已到模型地板（array 54.72M + run_fixed ≈14.97M ≈69.69M）。

### 8.3 LDPC 并行化（T1–T13）
- 修 `VP_REGS=8` 越界 → compact 恢复 array≈135.3M、**309/309 IDENTICAL**；
- CGRA 段 −17.6%（403.25M→332.52M）；DMA↔阵列 overlap 37.27M；CPU↔CGRA（记账）S4 783M→544M（旧口径）。

### 8.4 关键结论/口径（随数据一起读）
- **定点 FFT 可行**：16 位 BFP+分级缩放 4096 点 SNR 64–68.6dB；原“对 double 逐值 2e-3”门禁会误判，**应改 SNR**。
- **cgracc 只能编 ≤16 点核**（32/64 点不收敛/中转超限）→ 768 run/FFT 固定开销是 FFT 净亏根因，**非算法问题、是编译器/架构**。
- **端到端“相对纯 CPU”绝对加速比尚不能宣称**：VP 单时间轴 + calib；FFT calib miss（cpu=0，只记组间 axilite≈33.68M 重叠，不串行加回 674M host C）。`overlap>cycles` 是“累计隐藏设备工作时间>墙钟”的会计口径（三引擎并行）。
- RTL 落地需：异步 DMA 引擎 + 阵列可非阻塞启动 + 双视图 spad + 多核 CPU。

### 8.5 运行（在 `vp/` 下、WSL）
```
CONFIG_MK=/mnt/d/Data/GPCP/tmp/imem32768.mk FFT_SINK=2 bash wlbench_cgra/tools/run_vp_cgra.sh 4 1
```

### 8.6 详细文档与提交
- 文档：`.codeartsdoer/plans/ldpc-parallel/`（`FINAL-REPORT.md` 总报告、`RESULTS.md`、`FEASIBILITY-modulo.md`、`T18-fft-4step.md`、`FFT-parallel-analysis.md`、`task.md` T1–T24）。
- 提交：主仓 `…→23c2f21`、vp 子模块 `…→99008c4`（全部 opt-in、默认零影响）。
## 9. 仓库结构变更（2026-12-07：单仓化 + 子目录改名 GPCP→GPCP_RTL）

- 原结构：`root + 4 个 gitlink 子仓（GPCP / cgracc / vp / wlbench；无 .gitmodules 的“伪子模块”）`。
- 已合并为**单一 git 仓库**：删除各嵌套 `.git` 与 `.gitmodules`（**子仓历史不再保留**；操作前已整根备份，见下）。
- **子目录 `GPCP`（旧名）改名 `GPCP_RTL/`**（含 rtl/compiler/sim/sw/syn 等）。
- **全仓路径引用 `GPCP/`→`GPCP_RTL/`**：只改“指向子目录的引用”（`.../GPCP/GPCP`、`$ROOT/GPCP`、`<ROOT>/GPCP`、`../GPCP`，以及裸相对 `GPCP/xxx`），共 **59** 个文件（首轮 19 + 本轮裸路径 40）；**root 路径 `<repo>/...`、项目名“GPCP”、以及 `cgracc/vp/wlbench` 等其它目录均未改**；幂等复跑 = 0 残留。
- **提交**：`510a653`（init 单仓，1230 文件）、`b4431cc`（路径修正 19 文件）。
- **验收**：`git ls-files` = 1231；`git status` 干净（untracked=0）；`.gitignore` 忽略 139 项 build 产物。顶层：`GPCP_RTL/`、`cgracc/`、`vp/`、`wlbench/`、`wlbench_cgra/`、`docs/`、`tools/`、`tmp/`。
- 备份：整根备份目录 `<repo>_backup_20261207`（可回滚）。
- 提示：C 编译器 target 路径已同步改为 `.../GPCP_RTL/compiler/targets`（如 `cgracc compile-c --target-path`）；Windows 下 `core.autocrlf=true`，`git add` 会有 `LF will be replaced by CRLF` 提示（无害）。