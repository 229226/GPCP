# 编译器优先路线图（COMPILER-ROADMAP，2026-12-29）

> 依据：编译器优先规则（用户 2026-12-29 定；原 `AGENTS.md` §4.2，2026-12-31 规则精简后条文见 git 历史）+ 用户指示「把修改编译器的路径作为计划写进路线并开始执行」。
> 目标：把「搬运感知 IR → 代价模型 → 搜索/生成 → 微码/桩自动产出」做成 `cgracc` 的能力，
> 让算子搬运（gather/scatter lane 表、burst 形态、布局拆分、tiling）由编译器生成，而不是手写在
> `wlbench_cgra/core/*.c` 驱动里。手写仅作临时兜底并登记 `COMPILER-BACKLOG.md`。

## 0. 起点（P4.72 事实）

| 事实 | 数值 / 现状 |
|---|---|
| 搬运切分归属 | **手写**：lane 表、tiles/tstep/tdst、burst 模式（CTRL[13]/[19]/[20]）、布局（s_work/out、bank1 拆分）都在算子 host 驱动 |
| 编译器现状 | `cgracc` 只生成 kernel 微码 + host 桩（IMEM/常量、`run_row` 行号拍数）+ IMEM 静态分区；`proto/emit.py` 只出阶段落点（plan.h） |
| 待优化的搬运瓶颈（DDR-M 实测） | WiFi FFT256 706,324 拍（stage1 417,344 / stage2 286,306 / stage3 16,517）；LTE FFT4096 299,520 笔单拍（ofdm_mod/demod AGU 90.44%/96.77%）；WiFi Viterbi 550,194 拍 |
| 代价参数（实测标定） | 单拍 8B 事务 ≈ 42.5–43.7 拍；8-beat（64B）burst ≈ 43 拍（P4.70b stage3：16,517 / 384 bursts = 43.01）→ **一笔 8-beat burst 的成本 ≈ 一笔单拍事务，吞吐约 8×**（按算子布局实测校准） |
| 编译器能力基线 | held-out 35/48 = 72.9%；tiled emit 核 56；覆盖矩阵 26✅/31 |

## 1. 阶段计划

### C0 规则与账本（2026-12-29，已完成）

- 编译器优先规则（原 `AGENTS.md` §4.2）+ 循环流程步骤 3 改为编译器优先；
- 本路线图 + `docs/reports/COMPILER-BACKLOG.md`（手写兜底/能力缺口账本）；
- 面板 §3 起每轮记录编译器改动、自动生成 vs 手写搬运数、held-out / emit 核数。

### C1 搬运代价模型 + burst 规划器（2026-12-29 启动，本轮）

**交付**：`cgracc/cgracc/xfer.py` + `cgracc/tests/test_xfer_plan.py`

- 输入：一个批次的复合元素访问表 `PairAccess(ram_word, tile, word)`（8B 对齐的一对 re/im 字 → SPAD tile 的 bank0/bank1 同字）。
- 合法性检查 + 枚举候选模式（对应现有 RTL 能力，不新增硬件）：
  - `single`：旧路径（每元素 2 笔 8B 单拍，re/im 各一笔）；
  - `tburst`（CTRL[13]|CTRL[20]）：按 tile 分组，同 tile 的 word 连续且 `ram_word = base_t + 2*j` → 每 tile 一笔 `beats` 长 INCR burst；
  - `spair`（CTRL[13]|CTRL[19]）：按 word 分组，跨 tile 的 `ram_word = base_w + 2*t` 连续 → 每 word 一笔 `tiles` 长 INCR burst。
- 代价模型 `XferCost(single_cyc=43.7, burst_base_cyc=19.0, burst_beat_cyc=3.0)`：
  `single(n) = n * single_cyc`、`burst(nb, beats) = nb * (burst_base_cyc + burst_beat_cyc * beats)`（8-beat = 43.0，与 P4.70b 实测 43.01 吻合）。
- 输出：`XferPlan(mode, n_burst, beats, lanes, tiles, tstep, ctrl, lane_off, pred_cycles, pred_saved)`，可直接映射到
  `cgracc_target_gather_setup_tab` + `run_lb_mode` 参数（hostgen 接入在 C2）。
- **验收（本轮）**：
  - FFT256 stage3 模式：规划器选 `tburst`（lanes=16, beats=8, ctrl=0x102000, off=16t）；预测新 16,512 拍 vs 实测 16,517（+0.03%）；预测旧单拍 268,493 vs 实测 268,518（−0.01%）；
  - FFT256 stage2 模式：规划器选 `spair`（lanes=8, beats=8, ctrl=0x82000, off=16j）；预测 286k → ~35k（含 kernel/W 常驻，理论 −251k）；
  - 单测覆盖两模式判定、代价对比、非法对齐回退 single。

### C2 编译器生成接入（下一轮）

- 把 `xfer.py` 接入 `cgracc` 生成链（hostgen / emit）：从算子的访问描述（IR 侧）产出生效的 C 代码/参数表，不再手写 `wl_tiled_fft256.c` 的 lane 表。
- **布局感知 kernel 变体**：编译器按布局图（如 im→bank1 word 0..7）改写 kernel 索引并重编译，自动生成 `wl_tslice_fft8_tw_b1`（替换手写 fft8_b1 模式）。
- **落地目标**：WiFi FFT256 stage2 的 spair 搬运 + fft8_tw_b1 由编译器生成，门禁 bit-exact + A/B 实测（目标整链 1.74M → ~1.49M，−14%）。
- 若需新 AGU 形态/微码语义变化 → 按 §4.1 走硬件决策，不在本轮动 RTL。

### C3 布局-微码协同优化（2026-12-30 完成，P4.75）

- 布局搜索与微码协同：`cgracc.layout` 新增多区间重映射（`--map`），自动生成 `wl_tslice_fft4x2_b1` / `wl_tslice_cmul16x8_b1`（re/im 分 bank、in/out/W 三区不重叠）。
- stage1 data/W 改 spair（word-major TD 副本 + tw2 word-major 表），**stage1 410,368→157,399 拍（−61.6%）**，FFT256 465,264→212,942；WiFi 整链 1,486,647→1,237,908（同树 A/B −16.73%）。
- 剩余 scatter 129,676 拍需 tburst/spair dstbase（H-06，待用户确认）。
- 度量：生成 kernel 变体 2 个（0 手写）、stage1 data/W 事务 16 lanes×16 tiles 单拍 → 8 lanes×16 beats spair。

### C4 泛化到三链其它算子

- **LTE FFT4096**（H-04，299,520 笔单拍，最大标的）：访问矩阵提取 → burst/布局规划 →（如需 strided 或新 AGU 模式按 §4.1 决策）→ 自动生成搬运。
- **WiFi Viterbi**（550,194 拍 step 级 gather/scatter 单拍）、**LDPC** 小 burst 规整化。
- **通用指标**：held-out 35/48 基线提升、tiled emit 核数、手写驱动净行数下降、每阶段 bit-exact 门禁 + RTL A/B + PPA 不变（纯软件/编译器改动不改 RTL 时无需重综合）。

## 2. 每阶段验收清单（编译器优先规则交付物）

1. 编译器改动层与 IR 说明（`frontend/lowering/sched/emit/hostgen`）；
2. 生成物 diff（`kernels.h` / `host_stubs.c` / `manifest.json` / 分区表 / held-out 覆盖）；
3. 功能：链 bit-exact 门禁 + 编译产物 VP 对账（改微码/桩必须重跑）；
4. 性能：RTL 同二进制 A/B（R4）；布局/精度相关过 §2① 精度门；
5. 复用证据：≥1 个其它用例生效（否则写明仅单点原因与迁移计划）；
6. 账本：更新面板 §3（编译器能力）、§4 本轮状态、`COMPILER-BACKLOG.md`、本项目/用户记忆。

## 3. 风险与边界

- **模型外推**：代价模型在 DDR-M TB 上标定；`burst_base/beat` 随突发长度、读写方向、DDR 行命中会变，搬到新算子/新链要用 RTL A/B 校准，不能只信预测。
- **布局改动影响数值**：bank1 拆分/交织会改变 kernel 微码索引，必须 bit-exact 对拍（VP 逐字 + 门禁）。
- **RTL 能力边界**：现有 spair/tburst 只覆盖「8B 对（re,im）写同 tile bank0/bank1 同字」的布局族；其它布局（如 4B 粒度、跨行、非连续 word）需要先扩展规划器建模，再决定是否按 §4.1 提案改 RTL。
- **编译时间**：`wlbench_cgra/include` 头文件改动会触发全量 re-emit（~7.5 min）；本路线优先新增独立模块（如 `xfer.py`），避免频繁触碰共享头。

## 4. 当前执行状态（2026-12-29 23:50）

- C0 完成；C1 完成（`xfer.py`，10 单测）；**C2 已交付功能收益（P4.74）**：
  - `cgracc.layout` 自动生成 `wl_tslice_fft8_tw_b1`（生成物 `wl_tslice_gen.inc` + Makefile 规则 + emit 依赖）；既有内核行号/微码不变；
  - stage2 spair 由 C1 规划（8 lanes×8 beats）接入（host 参数仍写在 `wl_tiled_fft256.c`，CB-01 hostgen 代码生成待接）；
  - RTL 修 spair scatter 读地址 tile 步进 `+0x100→+0x080`；
  - 修 CB-07（`segments.py` 级联 spill 覆盖，仅 n_regions==2 启用新判定 + 旧行为 fallback）；
  - WiFi 1,729,763→1,483,992（同树 A/B −14.21%）；FFT256 stage 706,324→465,264（stage2 286,306→37,064）；三链门禁 PASS；PPA 通过（242,048 cells / 364,492.09 µm² / 529.66 MHz）。
- 下一步：C3 已完成（P4.75）。按循环规则重算三链实际运行 CGRA 利用率后选链；最大 ✓ 点可能转向 WiFi stage1 scatter（H-06 待批）与 LTE FFT4096（H-04）→ C4 泛化；hostgen xfer 代码生成（C2b/CB-01）仍待接。
- **C2b 收口（S1.2，2026-12-30）**：`cgracc.xfer_gen` 生成 FFT256 stage2 数据 spair / stage3 tburst 的 lane 表与参数宏（`wlbench_cgra/core/wl_fft256_xfer_gen.inc`），驱动 `wl_tiled_fft256.c` 已切生成表（手写表清零）；WiFi 11be 门禁 PASS（`docs/reports/S1.2-XFER-GEN.md`）；CB-01/CB-02 → done。stage1/W 表、`MemPlan`→hostgen 分块生成与代价模型缺项留 S1.3。
- **C2b 深化（S1.3，2026-12-30）**：stage1 三搬合并表与 stage2 W 常驻表也由 `xfer_gen` 生成（FFT256 默认路径零手写表）；`xfer.AguRunCost` 补 W 常驻单拍 / 每 run 140 拍开销，搬运/AGU 预测误差 ≤4.5%；WiFi 门禁 PASS 1,218,430 拍（`docs/reports/S1.3-XFER-GEN-STAGE1-COST.md`）。
- **S1.4（2026-12-30）**：`xfer.KernelLaunchCost` 补内核调用/首装/常量/框架（FFT256 整链预测 210,933 vs 211,080，−0.07%）；`cgracc.memplan_gen` 把 `MemPlan` 生成 C 头（DDR 分配表 + 块表 + 重叠表 + 分块/双缓冲搬运 helper，`workload --emit-c`），gcc+mock HAL 可执行验证；CB-04 → done、CB-09 → 部分 done（`docs/reports/S1.4-MEMPLAN-GEN-KERNEL-MODEL.md`）。下一步 S2（代价模型升级 + 代价驱动 offload 划分）。
- **S2（2026-12-30）**：`cost.SocCostModel`/`Roofline`/`Calibration`（coverage ledger prior 5.04× + held-out + E0–E4 回灌）；`partition.plan_partition` 代价驱动划分（blocker 门 → 净收益门+临界 runs → 单/成对翻转搜索）；冻结 held-out 48：blocker 13/13 + 候选 35/35 与审计一致，1 个净收益下沉/34 个单次净亏（8 个临界 runs 4–48）；LTE 链 3 CGRA 保留 + 8 CPU 保留原引擎；`workload --offload`（`docs/reports/S2-COST-PARTITION.md`）。下一步 S3。
- **S3（2026-12-30）**：target 声明异步能力（`async_launch/download_async/issue_cycles`）；`socsched.plan_schedule` 任务图调度（array/cpu/dma 三资源 + 事件 `op_done/compute/page_free`；独立两算子链 串行 2,512 → memplan 2,384 → 调度 2,280）；`socsched_gen` 生成 C 步骤表（ASYNC/WAIT_ARRAY/WAIT_DMA）+ `s3_run()`；gcc+mock 可执行 A/B 复现 2,280 且数据一致；顺带修 `memplan_gen` 页步长（spad_per_tile/2）；真实链 RTL A/B 留 S3.1/CB-10（`docs/reports/S3-SOC-SCHED.md`）。
- **S3.1（2026-12-30）**：真链接入——FFT256/LDPC 双缓冲经核实不可行（IMEM 512 行 < 2×334/353；SPAD 单缓冲布局）；改接 **Viterbi 单拍 `acs`∥`prep`**（`s3_viterbi_step.h` + `wl_tiled_viterbi.c` `s3_run` 钩子，`WL_VIT_ASYNC=0` 回退）。WiFi 11be 门禁双跑 PASS bit-exact：Viterbi 608,055→606,700（−1,355/−0.22%）、整链 1,218,430→1,218,248（−182；余为阶段布局漂移）；未达 ≥−0.5% 整链（`docs/reports/S3.1-VITERBI-ASYNC-SCHED.md`）。
- **S4（2026-12-30）**：描述符运行时 + 动态 shape——`cgracc.rtdesc` 由基图元数据推导三码长（N648/N1296/N1944）shape 并生成注册表（`rd_shapes[]`/`rd_find_n,z`/`rd_decode`）+ 运行期任务图调度器（`deps` 事件、估时代价负载均衡、`plan/exec`）；单镜像多 shape bench `wlbench_wifi_ldpc_rtdesc` 门禁 **PASS bit-exact**（9/9 用例，查表切换 15.2 拍/次）；`abi.md` §8 固化同步/一致性契约；CB-11 → done（`docs/reports/S4-RUNTIME-DESC.md`）。下一步 S5（DSE/auto-tuning）。
- **S5（2026-12-30）**：DSE / auto-tuning 框架 `cgracc.dse`（DesignSpace/search/Pareto/ConfigLibrary/prediction_error + FFT256/memplan/sched 评估器）；FFT256 子链搬运配置 981,391→210,933（−78.5%，配置=spair/spair/tburst+W 常驻；实测 211,080，−0.07%）；LTE 整链 384 配置穷举基线最优（CGRA 阶段 94.3%、CPU 归零下界差 5.7%）；预测误差 21 锚点 MAPE 1.59%，LDPC 校准式 ≤1.51%（`docs/reports/S5-DSE.md`）。下一步 S6（校准回灌/验证闭环）。
- **S6（2026-12-30）**：验证闭环强化——`cgracc.calibrate` + `configs/calibration.json` 把 rtdesc 9 点实测拟合 `groups*(2509.4+11245.8*iter)` 与 Viterbi `prep=2` 回灌进生成物（`rtdesc_wifi_ldpc.h`、`s3_viterbi_step.h`，含 Makefile 规则传 `--calibration`）；`calibrate report` 合并锚点 MAPE 1.59%→1.47%、离群 2→0；`tools/gate_template.py`+`docs/contracts/gate-plan.json` 统一门禁（rtl/ab/ppa）；`cgracc.techdebt`+`docs/reports/TECH-DEBT.json` 账本（12 条，关闭 TD-01/02）；报告 `docs/reports/S6-VERIFY-LOOP.md`。S0–S6 路线图全部完成。
