# 编译器能力缺口与手写兜底账本（COMPILER-BACKLOG）

> 依据编译器优先规则（用户 2026-12-29 定；`AGENTS.md` §1）：编译器无法表达而手写的优化必须登记于此（缺什么能力、为何本轮不做、迁移触发条件）。
> 状态：`open`（缺口）/ `draft`（规划器已建、未接入生成）/ `done`（已进编译器，移除）。

| ID | 缺口 / 手写兜底 | 缺的编译器能力（层） | 本轮状态 | 迁移触发条件 |
|---|---|---|---|---|
| CB-01 | FFT256 stage3 tburst lane 表/参数手写在 `wl_tiled_fft256.c` | 搬运规划（xfer plan → host 代码生成，hostgen） | **done（S1.2）**：`cgracc.xfer_gen` 由 `xfer.plan_pairs` 生成 `wl_fft256_xfer_gen.inc`（lane 表 + 参数宏），驱动 stage3 切生成表；WiFi 11be 门禁 PASS（`S1.2-XFER-GEN.md`） | 已迁移（S1.2） |
| CB-02 | FFT256 stage2 spair + `fft8_tw_b1` 布局变体 | 布局感知 kernel 变体自动生成 + 搬运 plan 生成（IR/lowering + hostgen） | **done（S1.2）**：布局变体由 `cgracc.layout` 自动生成（P4.74）；stage2 数据 spair 表/参数由 `cgracc.xfer_gen` 生成（S1.2），驱动已切换 | 已迁移（S1.2） |
| CB-03 | 算子在 RAM 中的布局（s_work/out 的 re/im 排布、tile 块）由 host 驱动手写 | 搬运感知 IR / 布局描述符（buffer layout 声明 + 访问矩阵推导） | `draft`：S0 已有最小布局描述符 `BufferLayout`（linear/interleaved/planar + `access_matrix`）与 workload 图 IR（`cgracc/ir/workload.py`），见 `S0-WORKLOAD-GRAPH-IR.md`；待 S1 接入搬运规划 | S1：布局描述符驱动 host 驱动生成 |
| CB-04 | 编译器无 DDR-M 代价模型（单拍/burst 折算、4KB 边界、可用 burst 模式） | 代价模型模块接入 xfer 规划（已建 `XferCost` 原型，未接入 emit 决策） | **done（S1.4）**：`XferCost`（事务/burst）→ `plan_pairs/plan_bulk` 选型并进入生成物（S1.2）；`AguRunCost`（AGU run 级，≤4.5%，S1.3）；`KernelLaunchCost`（call 117 / install 1,225 / 常量 42/字 / 框架 92）补齐整段，**FFT256 整链预测 −0.07%**、逐 stage <3.1%（`S1.4-MEMPLAN-GEN-KERNEL-MODEL.md`） | 已迁移（S1.4）；跨 workload 重标留 S2 |
| CB-09 | `MemPlan`（分块/双缓冲/预取）无代码生成出口，DMA 分块与双缓冲驱动仍手写在 `wlbench_cgra/core/*.c` | 全程序内存规划 → hostgen/驱动代码生成（`hostgen.py` + 驱动分块循环） | `部分 done（S1.4）`：`cgracc.memplan_gen` 生成 C 头（DDR 分配表 + 块表 + 重叠表 + 分块/双缓冲同步/异步搬运 helper，`workload --emit-c`），gcc+mock HAL 可执行验证；`memplan` 隐式 I/O 缓冲入 DDR 分配。**未接真实链驱动**（LTE/WiFi 阶段走 AGU 直读 DDR，已由 `xfer_gen` 覆盖）；S3 修正生成头双缓冲页步长（`spad_per_tile//2`，原值页 1 越出每 tile 容量） | 与 `hostgen.py` 分块桩生成入口合流（页步长对齐硬件 bit10 页） |
| CB-10 | 驱动手写异步重叠/双缓冲（`wl_turbo_cgra.c`、`wl_ldpc_cgra_compact42_host.c`、`wl_fft_blk.c`、FFT256/LDPC/FFT256-stage2 同步循环）；`CGRACC_EMIT_STREAM` 流式桩仍为可选 | 任务图调度 → 生成/驱动（S3 `socsched`/`socsched_gen` 已建） | `部分 done（S3.1）`：**Viterbi 单拍已接 `s3_run`**（`s3_viterbi_step.h` + `wl_tiled_viterbi.c` 钩子，`WL_VIT_ASYNC=0` 回退）；WiFi 11be 门禁 PASS bit-exact，Viterbi −1,355 拍（−0.22%）、整链 −182（其余阶段布局漂移抵消）。**FFT256 stage2/LDPC 双缓冲不可行**：IMEM 512 行装不下 2 套 334/353 行内核；SPAD 单缓冲布局读写重叠；AGU/阵列并发端口语义未证实 | RTL/内核侧：IMEM 容量或分页支持双内核常驻 / 确认 SPAD 端口仲裁后可做双缓冲布局变体；编译器侧：循环级调度（每拍展开、去派发开销、标定 prep 时长） |
| CB-11 | 多码长/多 Zc 需按 shape 分别编译与手写分支（`wl_wifi_lanes.h` vs `wl_wifi_1296/1944_lanes.h` 各一镜像；驱动/bench 按码长特化） | 描述符运行时 + 动态 shape（描述符注册表生成 + 运行期查表/任务图调度） | **done（S4）**：`cgracc.rtdesc` 由基图元数据推导/校验 shape 并生成 `wlbench_cgra/core/rtdesc_wifi_ldpc.h`（注册表 + `rd_find_n/z` + `rd_decode` + `rd_sched_*` 任务图调度器）；单镜像多 shape 门禁 PASS bit-exact（3 码长 × 3 max_iter；查表 15.2 拍/次）；同步/一致性契约 `abi.md` §8。**仍外部/手写**：三份 lane 表仍由 `wlbench_cgra/tools/gen_wifi_lanes.py` 生成、`wl_tiled_rg_decode` 驱动本体手写 | 后续：NR LDPC 多 Zc / LTE 多 PRB 同机制扩展；表生成与描述符并入 `cgracc`（与 `xfer_gen` 合流） |
| CB-12 | 配置选择靠手调/单点验证（搬运模式、tiling 块、burst 上限、DMA 模式、调度能力无自动搜索；`compute.registers` 等编译级 knob 靠 `tools/resource_sweep.py` 单点扫描） | 设计空间探索 / auto-tuning（Knob/DesignSpace/search/Pareto + 评估器 + ConfigLibrary + prediction_error） | **done（S5，SoC 级模型层）**：`cgracc/dse.py` + `configs/{library,anchors}.json`；FFT256 子链 981,391→210,933（−78.5%）、LTE 整链 384 配置穷举基线最优、预测误差 MAPE 1.59%；**未接编译级 II/并行度搜索**（微码级代价、编译耗时）与实测在环。**S6 已接**：校准回灌 `cgracc.calibrate` + `configs/calibration.json`（rtdesc/socsched 生成物；离群清零）；剩余编译级在环 → CB-13 | 后续：编译级 knob（registers/route caps/II）进同一框架做实测在环（CB-13） |
| CB-13 | 编译级微码 knob（`compute.registers`/route caps/II/并行度）与实测在环搜索未接入 DSE；代价模型的跨链外推未自动开环 | DSE 编译级评估器 + 实测在环（编译/仿真结果自动回写 anchors/calibration） | `open`（S6 已建回灌闭环 `calibrate fit/apply/report` 与 TECH-DEBT 追踪 TD-12；编译级在环未做） | 有编译级代价模型（`cost.estimate` + 编译耗时）后接进 `dse.search` 评估器 |
| CB-05 | FFT256 stage1 布局/搬运（fft4x2_b1 / cmul16x8_b1 / 2-beat） | 布局-微码联合搜索（C3） | **done（P4.75）**：`cgracc.layout` 多区间重映射自动生成 fft4x2_b1 / cmul16x8_b1；stage1 data/W 改 spair（410,368→157,399 拍） | 已迁移；scatter 见 CB-08 |
| CB-06 | LTE FFT4096 单拍 299,520 笔（H-04）与 Viterbi step 级 gather/scatter | 通用算子访问矩阵提取 + burst 规划泛化 | `部分 done（C4）`：**FFT4096 分支 done**——`cgracc/fft4096_xfer.py` 从 `LevelSpec` 推导访问表复用 `xfer.plan_pairs` 生成 spair/tburst 表（`wl_fft4096_xfer_gen.inc`），`cgracc.layout` 生成 `wl_tslice_fft8_tw_b3` 变体；LTE 整链 15,813,135→3,536,504（−77.63%，4.47×）、AGU 80.7%→9.0%、H-04 无需 RTL；详见 `docs/reports/C4-FFT4096-BURST.md`。**Viterbi 非 pair 映射**（gather 16 lane + scatter 8 lane + const 通道 + 每步 shift）仍 open，需扩展访问模式模型 | 访问模式模型扩展后做 Viterbi |
| CB-08 | FFT256 stage1 scatter 仍 16 lanes×16 tiles 单拍 4B（129,676 拍，stage1 82%） | tburst/spair scatter 的 SPAD word 起始偏移（dstbase）→ 属 AGU RTL 小改 H-06 | `open`（待用户硬件决策） | H-06 批准后实施 |
| CB-07 | **编译器 bug**：级联切段时 spill 区复用覆盖未读旧值（`fft8_tw_b1` 输出奇数位全错；`segments.py` 旧逻辑按 imm 落在 fresh 区间跳过旧 ld，且把 head 已消费的旧区继续传给后续段） | 段间 spill 区分配（`frontend/segments.py`）：按旧 ld id 区分新旧 + 只把 tail 仍读的旧区带入 queued；已修复并加单测 `test_spill_cascade.py` | **done（P4.74）** | 已修；全量 emit + 门禁验证见 P4.74 |

## 记录规则

- 每新增一处手写特例：代码加 `/* COMPILER-FIRST-TODO: ... */` 并在本表登记一行；
- 连续 2 轮未迁移：在 `docs/reports/PROGRESS-PANEL.md` §3 列出；
- 迁入编译器后改状态为 `done` 并补生成物/门禁证据链接。
