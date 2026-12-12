# GPCP 工作区 —— 体系结构研究流程（所有 AI/开发者必读）

本工作区（`<repo>`）研究一颗**通用通信处理器芯片**（CVA6 + CGRA 的基站基带 SoC）。
本 README 规定**如何用 benchmark 探索其体系结构优劣**——所有 AI/开发者必须遵守本流程；
子仓 README 只是"怎么跑"的细节，**若与本文件冲突，以本文件为准**。

> 规范/细则：`wlbench/docs/spec/`（Spec-F 功能一致性 / Spec-P 性能测量）、
> `vp/docs/phy-cgra-status.md`（算子下沉现状）、`GPCP_RTL/docs/p3-cgra-feasibility.md`（容量评估）、
> `GPCP_RTL/docs/rework-session-log.md`（重构与发现复盘）。

## 0. 一句话总纲
**用 benchmark 探索体系结构优劣；SoC 用自己的测试集保证基本功能正确；`wlbench_cgra` 变体的编译产物正确性由 VP 对账保证；VP 与 SoC 跑同一个 `wlbench` 研究 VP 精度；体系结构结论只从 VP 出。**

### 0.1 读我顺序与关键概念（AI/新人先读这里）

读我顺序：**本节 + §2 职责铁律** → `GPCP_RTL/docs/soc-wlbench-cgra-channel.md`（块核 SoC 通道）与
`GPCP_RTL/docs/errata-cgra-run-boundary.md`（run 边界缺陷与哨兵）→ 各子仓 README
（`wlbench/`、`wlbench_cgra/`、`cgracc/`、`vp/`、`GPCP_RTL/sw/soc/README.md`）。

三个关键概念（先定义，后文命令才有意义）：

- **SoC 测试集**：`GPCP_RTL/sim/soc/suite/` 下的一组裸机用例——每个 case 经 cgracc 编译成
  "host C + CGRA 微码/桩"混合镜像，在 Verilator SoC 上运行，用独立手算期望值逐字对拍；
  外加 6 个系统基础门（overhead/ring/dma/irq/parallel/cgracc-dot）。
  **这是 SoC 基本功能正确性的唯一判据**（§2 三句①）。
- **编译产物**：cgracc 对内核 C 源生成的 CGRA 微码（`kernels.h` 的 `*_prog[]`）与 host 桩
  （`host_stubs.c`）。"能编译/能链接"不算对，必须由 VP 跑 `wlbench_cgra` 变体对账判定（三句②）。
- **VP 精度**：同一 `wlbench` preset/seed 下，VP（ISA 级模型，快）与 SoC（Verilator RTL，准）
  各跑一次，比较 ①309 字结果字逐字一致性、②cycles 偏差（三句③）。
  数值精度随时可对；周期精度依赖 VP 的 CPU 周期标定表新鲜（见 §3 第 5 步）。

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

> **开发路线三句（唯一口径）**：
> **① SoC 通过其测试集来保证其基本功能的正确性；② VP 通过运行 `wlbench_cgra` 来验证编译产物的正确性；③ VP 与 SoC 运行相同的 `wlbench` 来进行 VP 精度的研究。**

- **R1｜SoC 的正确性来源 = 自己的测试集，不是"跑关键算子/整链 309 字"。**（三句①）
  两层：①基本功能测试集 `GPCP_RTL/sim/soc/suite/`（cgracc 混合 case + 系统基础门，
  `make -C GPCP_RTL/sim/soc run-soc-suite`）；②tier 门 `bash GPCP_RTL/tools/verify.sh quick|full|slow|smart`。
  整链 `run-wlbench*`（smoke/lite/full）定位为**覆盖/回归**：证明"测试集之外的真实整链仍然通"，
  不是 SoC 正确性的唯一来源。
- **R2｜编译产物（CGRA 微码/桩）正确性由 VP 跑 `wlbench_cgra` 变体对账保证。**（三句②）
  `wlbench_cgra/tools/run_vp_cgra.sh` + `vp/tools/mixed_check.py`（int 逐字 / float 容差）+
  `probe_cgra.sh`；不要靠 RTL 全跑来验微码。
- **R3｜VP 精度研究 = VP 与 SoC 跑同一个 `wlbench`（同 preset/seed）双跑对账。**（三句③）
  VP 侧：`wlbench/am/vp/` 平台层（`make -C wlbench vp` → `build/vp/gpcp-vp`）；SoC 侧：
  `make -C GPCP_RTL/sim/soc run-wlbench-smoke`。比 309 字逐字一致性与 cycles 偏差（§4）。
- **R4｜体系结构研究/性能探索 = 只用 VP 跑 wlbench / wlbench_cgra。**
  禁止用 Verilator(RTL SoC) 做全量基准性能研究（太慢）。周期/利用率/加速比等体系结构结论只从 VP 得出。
- **R5｜wlbench 主版测"架构优劣"；若主版难编译到 CGRA，改用 `wlbench_cgra` 变体编译运行。**
- **R6｜"架构好不好"的结论 = VP 的周期/利用率/加速比 + probe 覆盖率 + syn 的 PPA。** 不来自 RTL 全量仿真。

## 3. 标准工作流（每次架构迭代按此闭环，对应 §2 三句路线）

1. **改架构/编译器/参数**（`cgra/arch/*` yaml、RTL 参数、cgracc lowering、存储器/阵列规模等）。
2. **SoC 测试集回归（三句①：基本功能）**：`make -C GPCP_RTL/sim/soc run-soc-suite`
   （十几分钟；只调 case 时 `SUITE_SKIP_GATES=1`）。日常快速回归用 tier 门
   `bash GPCP_RTL/tools/verify.sh smart`（输入指纹缓存，通常秒级）。
3. **probe 可下沉性**：`bash wlbench_cgra/tools/probe_cgra.sh` → 看每个目标
   `compilable / emit_incomplete / blockers`（秒级）。
4. **VP 跑变体验编译产物（三句②）**：`bash wlbench_cgra/tools/run_vp_cgra.sh [slots seed]`
   （用当前 `selected_kernels.json` 选型）→ `mixed_check` 对账（int 逐字/float 容差）
   + 周期、CGRA 利用率、加速比。凡改了编译产物（微码/桩/分区 `selected_kernels.json`），
   **必须重跑本步再下结论**。
   4.1 **算子周期画像（下沉前后占比）**：`python3 vp/tools/op_cycle_profile.py ...`
   （口径/用法见 `vp/docs/op-cycles-profile.md`）。凡标定口径/下沉开关/可沉算子/资源模型变化，
   必须重跑并把两表写入本轮 `RESULTS.md`。
5. **VP 与 SoC 同跑 wlbench 校 VP 精度（三句③）**：
   - SoC 侧：`make -C GPCP_RTL/sim/soc run-wlbench-smoke`（≈3.3 min，309 字 + cycles）；
   - VP 侧（先重建程序层库，否则链到旧 `libwlbench_prog.a`）：
     `cd wlbench && make prog-lib && make vp`，然后
     `cd vp && env -u LD_LIBRARY_PATH ../wlbench/build/vp/gpcp-vp --smoke --slots 1 --seed 1 --result /tmp/vp_result_smoke.txt --cycles /tmp/vp_cycles_smoke.txt`
     （不带 `--result/--cycles` 时结果字**丢弃**，务必显式给落点）；
   - 对账：`python3 vp/tools/check_rv_vs_soc.py /tmp/vp_result_smoke.txt GPCP_RTL/sim/soc/build/wlbench_smoke_dump.txt --allow-short`
     → 309 字逐字一致 + cycles 偏差（SoC dump 首行 `cycles` vs VP 账本 `cycles`）。
     周期精度依赖 CPU 标定表新鲜：wlbench 变更后先在 `vp/` 下 `make calibrate`（分钟级，
     见 `vp/docs/cpu-cycle.md`），否则 `calib_status=missing`、VP 的 cpu_cycles 不可比。
6. **PPA**：`GPCP_RTL/syn/*_syn.tcl` / `*_sta.tcl` → fmax/面积/功耗 → 能效(pJ/bit)/加速比。
7. **回流**：据 2–6 的实测（suite 全绿、对账一致、覆盖率↑、加速比↑、能效、编不出清单）
   **改架构或改编译器**，收敛迭代。

## 4. 判定口径（结论从哪里来）

| 关心什么 | 用什么判 | 不作数 |
|---|---|---|
| SoC 基本功能正确性 | **SoC 测试集**：`run-soc-suite`（cgracc 混合 case + 系统基础门）+ `tools/verify.sh` tier 门 | 把"整链 309 字全对"单独当正确性证明 |
| 编译产物数值正确性 | **VP 对账**：VP 跑 `wlbench_cgra` 变体（run_vp_cgra.sh + mixed_check，逐字/容差） | 只看"能编译" |
| **VP 精度** | **VP 与 SoC 跑同一 `wlbench`（同 preset/seed）**：309 字逐字一致（`vp/tools/check_rv_vs_soc.py`）+ cycles 偏差 | 只跑一边；或两边不同 preset/seed 就比 |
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
- ❌ 把 VP 的体系结构周期当成 RTL 精确周期对外承诺（VP 用于探索；VP 的周期精度本身按三句③
  用 VP↔SoC 双跑对账研究）。
- ❌ 拿 `run-wlbench-cgra`（块核门）PASS 或其它探针"CRC24B 全对"当"RTL 已修好"的证据——
  块核都 ≤98 拍，吃不到 523 拍尾部窗口；**只有 `run-wl-crc-errata`（FIXED 守卫语义）全对
  才是修复成立的证据**（见 `GPCP_RTL/docs/errata-cgra-run-boundary.md`，2026-12-12 已 FIXED）。
- ✅ 改动了编译产物（微码/桩/分区 `selected_kernels.json`）后，**必须重跑 VP 对账**再下结论。

## 6. 工具快查

- probe：`wlbench_cgra/tools/probe_cgra.sh` → `wlbench_cgra/build/cgra-gen/probe.json`
- 选型：`vp/build/cgra-gen/selected_kernels.json`（C-SELECT@1；`wlbench_cgra/build/cgra-gen/`
  不存在时 `run_vp_cgra.sh` 回退到该路径）
- VP 混合运行+对账+利用率：`wlbench_cgra/tools/run_vp_cgra.sh [slots seed]`（或 `python3 vp/tools/verify_phy_cgra.py`）
- 混合构建：`wlbench_cgra/tools/cgra_build.sh`（含 `WB_DEFS=-DWL_CGRA_LEAF=1`）
- 对账：`vp/tools/mixed_check.py`；利用率：`vp/tools/report_cgra_util.py`
- SoC RTL：`GPCP_RTL/sim/soc`（`tb_soc`，Verilator）；契约：`wlbench/tools/gen_contract.py`
- **SoC 测试集**：`make -C GPCP_RTL/sim/soc run-soc-suite`（十几分钟；
  `SUITE_CASES="dot8 vadd8" SUITE_SKIP_GATES=1` 聚焦调试）
- **SoC tier 门**：`bash GPCP_RTL/tools/verify.sh smart`（87 门 + 输入指纹缓存，通常秒级；
  quick/full/slow 口径见脚本头注释）
- **块核 CGRA 通道**：`make -C GPCP_RTL/sim/soc run-wlbench-cgra`（≈3 s，194 字契约 WLKB@1，
  5 核 × 2 次；通道设计见 `GPCP_RTL/docs/soc-wlbench-cgra-channel.md`；最快档
  `run-wlbench-cgra-smoke` 只跑 CRC24A 三核）
- **CRC 诊断/哨兵**：`make -C GPCP_RTL/sim/soc run-wl-crc-probe`（实测 ≈31 s，内核位精确性回归）/
  `run-wl-crc-errata`（实测 ≈33 s，run 边界哨兵，见 errata 文档）
- **VP 精度对账**：`python3 vp/tools/check_rv_vs_soc.py <vp_result> <soc_dump> --allow-short`

## 7. 当前能力基线（随架构演进更新，非永久结论）

- **SoC 基本功能测试集**（三句①的落地）：`GPCP_RTL/sim/soc/suite/` 现有 **14 个 cgracc 混合 case +
  6 个系统基础门**（overhead/ring/dma/irq/parallel/cgracc-dot），
  `make -C GPCP_RTL/sim/soc run-soc-suite` 全绿（`RESULT: PASS (6 gates + 14 cases)`，2026-12-12
  实测 116.7 s）是基本功能达标的判据。**同核连续多次调用（`crc24b_rep`：519 行长核 + 3 次链式
  调用 + 哨兵写，专覆盖"IMEM 写污染"类）、每 case `array_runs` 断言、`tools/verify.sh` tier
  接线**均已落地——已由反向实验证明：revert IMEM 写译码修复时该 case 精确复现"第 1 次对、
  第 2/3 次错"并 FAIL。case 数以 `suite/runner.sh` 为准。
- **块核 CGRA 通道**（三句②的 SoC 侧覆盖）：`make -C GPCP_RTL/sim/soc run-wlbench-cgra`
  —— 194 字契约 WLKB@1，5 个 CRC 块核各连续调 2 次（首装 + 免重装复用 + 换核重装），
  逐字对 golden，**≈3 s**（2026-12-12 实测 PASS：K_N=10，`array_runs=10`；拍数随在途
  datatype 实验的 `start.S` 清零改动在 15~16k 间浮动，判据 ≤1M 不变）。
  设计与判定见 `GPCP_RTL/docs/soc-wlbench-cgra-channel.md`。
  注意：通道内核都 ≤98 拍，**覆盖不到 523 拍尾部 spill 窗口**——它 PASS ≠ 整链对
  （该类由 suite 的 `crc24b_rep` 覆盖）。
- **VP 精度首测**（三句③）：smoke 工作点（1 PRB × 1 slot，seed 1）下 VP 与 SoC 结果字
  **309/309 逐字一致**（`vp/tools/check_rv_vs_soc.py --allow-short`，2026-12-12 实测）。
  周期对账暂缺：wlbench 变更后 CPU 周期标定指纹漂移（`calib_status=missing(fingerprint)`，
  VP 账本 cpu_cycles=0），在 `vp/` 下 `make calibrate` 重标定后才能比 cycles。
- **CRC24A / CRC24B**：端到端下沉 + 逐字一致（2026-12-12 起 CB 级 CRC24B 已恢复下沉）。
  > 2026-12-12 曾发现并修复一个 RTL 缺陷：`cgra_top.sv` 的 **IMEM 主机写译码把 spad 主机
  > 窗口（0xA000..0xBFFF）一起罩住**——CPU 写 spad 输入字会同时把对应 IMEM 行覆盖成
  > 输入数据的两份拷贝（`{2{wdata[31:0]}}`）；同核第 2 次起不重装 IMEM，污染固化，
  > `crc24b_step`（523 行，唯一取指到污染行的核）算错。修复 = 两处写译码收窄
  > （行为级 + 综合宏路径）。修后 `run-wlbench-smoke` **309/309**（cycles 10,028,046）、
  > `run-soc-suite` **6 gates + 14 cases** 全 PASS（新增 `crc24b_rep` 长核重复调用 case
  > 专守此类，含 `array_runs` 断言与哨兵写）、`run-wl-crc-errata` 哨兵已反转为 FIXED
  > 回归守卫（期望 8×`0x00840121`，再现 `0x460100` 即报复发）。机制、最小复现与
  > 证据链见 `GPCP_RTL/docs/errata-cgra-run-boundary.md`（FIXED）。
  > ⚠️ 已知红门：`run-new-kernels` 因 **stale gen 产物 vs 新 ISA**（committed 的
  > `gen/*_prog.h` 还是旧 32 位编码）FAIL，待 datatype 在途实验重新生成 54 个 gen
  > 文件后自愈，与本缺陷无关。
- **精度格式基线**：MMSE/demap/FFT/LDPC 的纯算子量化结论见 §8.8（q14 不足；q20/int64 为算子最低；LDPC 42 层端到端待补）。当前 B0 仍保持 CPU double，未下沉。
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

### 8.7 SoC 测试集、块核通道与 VP 精度基线（2026-12-12，对齐开发路线三句）

- **SoC 正确性判据上收**：新增 `GPCP_RTL/sim/soc/suite/`（**14 个** cgracc 混合 case + 6 个系统基础门，
  `make -C GPCP_RTL/sim/soc run-soc-suite`，实测 `PASS (6 gates + 14 cases)`，116.7 s）；整链
  `run-wlbench*` 改定位为覆盖/回归（§2 三句①）。新增 `crc24b_rep` case 专覆盖"IMEM 写污染"类
  （长核 + 同核 3 次链式调用 + 哨兵写），每 case 带 `array_runs` 断言，已接线 `verify.sh`。
- **新增块核 CGRA 通道** `run-wlbench-cgra`（WLKB@1，194 字，5 核 × 2 次，≈3 s，实测 PASS）
  与 **IMEM 写污染 errata + 哨兵**（`run-wl-crc-probe` / `run-wl-crc-errata`；缺陷为
  `cgra_top.sv` IMEM 主机写译码罩住 spad 主机窗口，`crc24b_step` 第 2 次调用起恒错，
  **已修复**：两处写译码收窄，crc24b 已重新下沉，smoke 309/309）——见
  `GPCP_RTL/docs/errata-cgra-run-boundary.md`（FIXED）。
- **VP 精度首测**：VP↔SoC smoke 结果字 309/309 逐字一致（`check_rv_vs_soc.py`）；周期对账
  待标定表重生成（§7"VP 精度首测"条）。
- **纯算子精度矩阵**：见 §8.8（`type_exp`，host C，91 行）；`215/309` 属 VP tile=4 MMSE 集成实验，不等于纯算子量化。
- **已知红门**：`run-new-kernels` FAIL（574/732 汇值全 0）＝ committed `gen/*_prog.h` 旧 32 位
  编码 vs 新 ISA 的 stale 产物，待 datatype 在途实验重生成 54 个 gen 文件后自愈。
### 8.8 可下沉算子的数据类型精度矩阵（复用既有实验，2026-12-10，host C）

> 本节回答“smoke 里剩余算子（MMSE / demap / LDPC / FFT）在什么数值格式下能过精度门限”，
> 用于下沉选型的一阶筛选；**不是 VP/RTL 端到端结果**。完整 91 行矩阵在
> `wlbench_cgra/testbench/type_exp/results/type_matrix.md` / `.json`。

**实验口径**（引用时必须一并写明，否则数字会被误读）：

- **平台/方法**：host C，`type_exp/` 的运行时类型 `nt_kind`；每一步 `add/sub/mul/div` 后
  **逐级 cast + 饱和**，不是“仅输入量化”。样本量 200k/20k/50k，信道 10/20 dB。
- **判据**：元素类 `over2e3_frac <= 0.1%`；FFT 改用 `snr_db >= 60 dB`；判决类
  `bit_agree >= 99.9%`；整数类 `exact_frac == 1.0`。
- **3 个不同含义的“2e-3”**：本节是“逐样本超差比例”；`mixed_check.py` 是“逐结果字
  `rel_float`”；`check_layered.py` 是字段级容差——不能混用。

| 算子 | smoke 实际形态 | 最低可用类型 | 关键实测 | 结论 |
|---|---|---|---|---|
| **MMSE** | `wl_mmse_sc_blk` 1×1 单 SC，约 144 次/链 | **q20** | f32 5.80e-5；q14 **4.7430%**、q18 0.3077%、q20 0.0767%、q24 5.3e-5 | q14 不足；q20 是算子最低，但 q20/q24 为 **int64 容器**；系统门限待 LDPC 级联验证 |
| **demap** | smoke 实测 `qm=6`（64QAM）；type_exp 只做 QAM16 | **q20** | f32 2.5e-5；q14 4.4048%、q18 0.317%、q20 0.0612%；bf16/bfp16 失败 | 同上；QPSK/64QAM 的专项数值仍缺 |
| **FFT** | smoke `n_fft=64`，块核路径（`n==4096`）**0 次触发** | **q10**（N=64 全 FFT） | f32 140.8 dB；q8 56.4 dB 失败、q10 68.9 dB、q14 87.9 dB；bf16 47.5 dB 失败 | 当前 FFT 不是 smoke 瓶颈；4096 块核数值未测，不能直接外推 |
| **LDPC** | smoke 用 42 层 compact，`ldpc_iter=1` | **q8**（玩具码 Zc=8/128bit） | q8 及以上 `bit_agree≈1.0`；bf16 0.999982 通过、bfp16 0.995287 失败 | **决定性缺口**：缺“42 层 compact + 量化 LLR”端到端数据；玩具码结论不可外推 |
| **CRC** | 5 个 CRC 核已下沉，B0 64 次 run | **精确** | 全 dtype `exact_frac=1.0`；B0 非 perf **296/296** | 无精度缺口，已闭环 |

**跨实验口径校正**（根 README 其他处引用时以此为准）：

- `215/309` 是 **VP tile=4 MMSE 集成实验**（Q14 输入/Q22 输出，全链 309 字），不是纯算子量化；
  `94/309` 只是它的补集，不是独立实验。`3.37G` 是 calib fingerprint 丢失的无效值，
  `83.81G` 是重标定后的历史 wall；二者都不是 RTL 周期。
- **B0 变体整链的验收是“296/296 非 `perf_work` 字逐字一致”**（13 个 perf_work 计数器不参与），
  不要写成“B0 raw 309/309”。`309/309` 属于 VP 47 核（LDPC+CRC slots=16）或主
  `run-wlbench-smoke`，是另一条判定。
- `wl_fp32_big` 的 raw `307/309` 不是精度失败：差异仅在 2 个 `perf_work` 字，非 perf 为 296/296。
- 旧表“f32 0%”是四舍五入，精确 worst group 是 5.80e-05（0.0058%）。
- `cgra-variant.md` 中 `wl_demap_qam64_blk` 的 `EmitError` **已过时**：当前 QAM64 可编
  （636 节点 / 157 拍 / 2512 微码字），缺的是数值精度与性能数据。

**结论与下一步（按优先级）**：

1. **当前最稳的格式策略**：MMSE/demap 用 **f32**（误差远低于 2e-3），或保持 CPU double；
   int32 Q14 已由纯算子 4.74% 与 VP 215/309 双重否定。
2. **q20 只是“算子门限”，不是“系统门限”**：0.0767% 距 0.1% 门限仅约 1.3× 余量，且经 LDPC
   放大后能否 296/296 未知；若要求逐点 2e-3 而非“允许 0.1% 样本超差”，q20 也不够。
3. **P0 待补实验**：① MMSE 1×1 用 smoke 实向量扫 Q12–Q24/f32；② demap QPSK/QAM16/QAM64
   的硬判与 LLR；③ **42 层 compact LDPC + 量化 LLR 的端到端表**（决定性）；④ FFT 4096 块核数值。
4. **精度门之外还有性能门**：VP 已证明逐符号 MMSE/demap 下沉 run 爆炸（>13 min），
   即使精度过关也不应直接下沉；需先做块级/固定 trip 内核（受 cgracc 数组循环、64 字
   路由中转区、2048 SPAD 限制）。

**证据索引**：

- 完整矩阵/原始 metric：`wlbench_cgra/testbench/type_exp/results/type_matrix.md`、`type_matrix.json`、`type_exp_raw.json`
- 逐级量化实现：`wlbench_cgra/testbench/type_exp/qtypes.h`；样本量与类型：`run_type_exp.sh`；报告生成：`report_type_exp.py`
- 215/309 与根因：`vp/docs/phy-cgra-status.md`
- B0 整链判定：`GPCP_RTL/sim/soc/build/wlbench_cgra_chain_check.json`（296/296，cycles 9,350,682，
  array_runs 64，stub 0/0）
- 容差来源：`wlbench_cgra/docs/cgra-variant.md`、`wlbench_cgra/testbench/result_spec.py`、
  `wlbench_cgra/tools/check_layered.py`

> ⚠️ `wlbench_cgra/testbench/type_exp/` 目前仍是 **untracked**。本节引用的矩阵与原始数据
> 只有在把该目录一并提交后才对新 checkout 可见；清理工作区前请先入库。

## 9. 仓库结构变更（2026-12-07：单仓化 + 子目录改名 GPCP→GPCP_RTL）

- 原结构：`root + 4 个 gitlink 子仓（GPCP / cgracc / vp / wlbench；无 .gitmodules 的“伪子模块”）`。
- 已合并为**单一 git 仓库**：删除各嵌套 `.git` 与 `.gitmodules`（**子仓历史不再保留**；操作前已整根备份，见下）。
- **子目录 `GPCP`（旧名）改名 `GPCP_RTL/`**（含 rtl/compiler/sim/sw/syn 等）。
- **全仓路径引用 `GPCP/`→`GPCP_RTL/`**：只改“指向子目录的引用”（`.../GPCP/GPCP`、`$ROOT/GPCP`、`<ROOT>/GPCP`、`../GPCP`，以及裸相对 `GPCP/xxx`），共 **59** 个文件（首轮 19 + 本轮裸路径 40）；**root 路径 `<repo>/...`、项目名“GPCP”、以及 `cgracc/vp/wlbench` 等其它目录均未改**；幂等复跑 = 0 残留。
- **提交**：`510a653`（init 单仓，1230 文件）、`b4431cc`（路径修正 19 文件）。
- **验收**：`git ls-files` = 1231；`git status` 干净（untracked=0）；`.gitignore` 忽略 139 项 build 产物。顶层：`GPCP_RTL/`、`cgracc/`、`vp/`、`wlbench/`、`wlbench_cgra/`、`docs/`、`tools/`、`tmp/`。
- 备份：整根备份目录 `<repo>_backup_20261207`（可回滚）。
- 提示：C 编译器 target 路径已同步改为 `.../GPCP_RTL/compiler/targets`（如 `cgracc compile-c --target-path`）；Windows 下 `core.autocrlf=true`，`git add` 会有 `LF will be replaced by CRLF` 提示（无害）。