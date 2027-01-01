# 编译器契约（Compiler Contract）

> **Contract version: 0.3.0**
> 实现：`cgracc`（CLI `python -m cgracc`，target `gpcp_4x4_tiled`）
> 事实源：`cgracc/cgracc/frontend/irscan.py`、`cgracc/cgracc/clic.py`、`cgracc/cgracc/hostgen.py`、`cgracc/README.md`
> v0.2.0：arch 新增 FFT uop（32-bit，0x0720），编译器契约不变；FFT 内核（fft8/cmul8/bfp8/scale8）按现有 C 子集生成。

## 1. 输入到产物

```
C 源码 → clang IR → 定点 DFG → 路由/调度/切段 → 微码 + 主机桩
```

标准命令：

```bash
python -m cgracc compile-c --auto \
  --arch gpcp_4x4_tiled \
  --target-path GPCP_RTL/compiler/targets \
  -I wlbench_cgra/include -I wlbench_cgra/core \
  --src wlbench_cgra/core/wl_bitops.c \
  --spad-addressing replicate --route \
  --partition build/partition.json --emit-build build/kernels \
  --emit-host build/host
```

## 2. 支持的 C 子集

| 类别 | 支持 | 限制/说明 |
|---|---|---|
| 函数形态 | 单入口、可内联的直线/结构化函数 | 不能内联的 `call` 判 host |
| 控制流 | `if/else`、固定上界计数循环、`phi/select` | 非结构化 `br/phi`、提前返回判 host |
| 循环 | 编译期已知 trip count；`--hw-loop` 可卷回 | 未知上界/运行期形状判 host |
| 指针 | `double*`、`float*`、`i16*`、`i32*` 数组参数 | 不支持 `opaque ptr`；非 double 数组 GEP 需可分析 |
| 标量 | `double/float/i16/i32/i8/i64`、`i1` 布尔 | `i64` 拆 lo/hi；`i1` 按 0/1 |
| 结构体 | 纯 i32 结构体整块/逐字段搬运 | 含 i64/指针字段判 host |
| 算术 | 16-bit 有符号乘加、32-bit 整数算术、移位/位运算 | 32-bit 机器字；除法仅编译期常量倒数 |
| 内存 | SPAD 数组、局部固定数组、常量表 | 无动态内存/无 libc/libm |
| 精度 | Q15/Q16/Q31 自动定标、fp32 直传 | Q 由区间传播选择；饱和由桩计数 |

## 3. Blocker 分类（必须与 `probe_catalog.py` 对齐）

`cgracc/frontend/irscan.py` 的前端 blocker（顺序即扫描输出顺序）：

| blocker code | 含义 | 后续处理 |
|---|---|---|
| `control_flow` | `br/phi` 未结构化或循环未展开 | 先结构化/展开；否则改写成切片核 |
| `call` | 函数调用未内联 | 内联或拆分 |
| `alloca` | 局部数组/动态栈 | 固定大小可支持；变长判 host |
| `struct` | 结构体字段/指针 | 纯 i32 结构体可搬；混合字段判 host |
| `int_memory` | 整数 `load/store` | 支持 i16/i32 指针；逐 bit/byte 数组改写 |
| `int_arith` | 整数比较/转换/除法 | 32-bit 范围内支持；trunc/div 需掩码/常量 |
| `fcmp` | 不支持的浮点比较谓词 | 只支持 LLVM 常见 12 种谓词 |
| `ptr_arith` | 非 double 数组的 GEP | 改写为切片核/裸指针常量偏移 |
| `return_value` | 非 void 返回（主机桩只支持 void/double/float/i32） | 回写参数或改 ABI |

`probe_catalog.py` 的实证 blocker 还包括：

| blocker | 含义 | 实例 |
|---|---|---|
| `int_memory` + `ptr_arith` + `int_arith` | host 位域函数按逐 bit/byte 数组写，存储模型不匹配 | `wl_rm_select_blk`、`wl_scr_bits_blk` |
| `control_flow` + `return_value` | 分支未汇合、返回 i32 | `wl_rm_combine_blk` |
| 路由中转区不足 | 需要 17 字 > 容量 16 | `wl_demap_qam64_blk` |
| `input_words=1, n 未特化` | auto 判 kernel 但只对 n=1 正确 | `wl_harq_combine_blk`、`wl_llr_clip_blk` |

**资源类 blocker**（不是前端能力不足，按“更细切分/多段”处理）：

| blocker class | 触发条件 | 处理 |
|---|---|---|
| `max_run_cycles` | 单段拍数 > 目标上限 | 切段/多段 run |
| `register_pressure` | 每 PE 活跃值 > 16 寄存器 | 切段/重排 |
| `spad_capacity` | 输入+常量+输出+中转 > tile 容量 | 分块/换布局 |
| `routing_transit` | 中转区 > 16 字 | 换路由/切分 |
| `imem_budget` | 微码槽数 > 单段/IMEM 预算 | `--max-prog-words` 裁剪/切段 |
| `search_budget` | `CGRA_SCHED_BUDGET*` / `CGRA_CUT_BUDGET_S` 超限 | 细化或判 host，日志记录预算值 |

## 4. 产物格式

`--emit-host DIR` 生成：

| 文件 | 内容 |
|---|---|
| `kernels.h` | 每核 `K_prog[]` 64-bit 微码槽、`K_SEGMENTS`/`K_SEG_ROWS`/`K_SEG_CYCLES`/`K_SEG_OFFSET`、输入/输出/标量基址与 Q 表 |
| `host_stubs.c` | 与源码同名同签名的主机桩：量化 → 上传动态前缀 → 常量常驻 → 逐段 run → 下载输出 → 反量化；失败累加 `cgracc_stub_err` |
| `cgracc_target.h` | 硬件项目实现的 HAL 声明（见 `abi.md`） |
| `manifest.json` | 每核 `name/sig/segments/inputs/input_words/outputs/output_words/scalars` |
| `partition.json` | 每函数 `kind(kernel/host)/reason/blockers/features/calls/stub` |
| `partition.mk` | 整文件混合编译构建片段（`objcopy --weaken-symbol` + 生成桩接管） |
| `wl_*_xfer_gen.inc` | `cgracc.xfer_gen` 生成的搬运 lane 表 + 参数宏（驱动 `#include`；首例 `wl_fft256_xfer_gen.inc`：stage2 数据 spair / stage3 tburst） |

## 5. Target 插件契约

一个 target 目录（如 `GPCP_RTL/compiler/targets/gpcp_4x4_tiled/`）必须提供：
- `model.yaml`：五段（`time_model` / `compute` / `store` / `move` / `interconnect`）；
- 可选 `emitter.py`：自定义发射器；
- 可选 `runtime/`：HAL 实现。

`model.yaml` 必须声明 `api_version: 1`、`branch`、`max_run_cycles`、SPAD 几何、IMEM 几何、操作延迟。**编译器不内置任何芯片参数**。

## 6. 版本与门禁

- 本契约版本 **0.1.0**；`model.yaml.api_version` = **1**；
- 新增 blocker 类别必须同时更新本文件、`probe_catalog.py` 和 `generality-matrix.md`；
- 任何 C 子集/产物字段变更必须通过：`python -m unittest discover -s cgracc/tests -v` + `python3 tools/check_contracts.py`；
- 每次编译器升级必须重跑 `python3 wlbench_cgra/tools/probe_catalog.py`，把 `catalog_probe.json/md` 作为 P0 证据。

## 7. Workload 全局图 IR（S0，`cgracc/ir/workload.py`）

在 `DFG` / `Schedule`（单核微码）之上的**全程序算子图**：`Workload`（`ops` + `tensors`），
schema 1，只做描述/查询/校验，**不改变任何生成物**。详见
`docs/reports/S0-WORKLOAD-GRAPH-IR.md`。

- **Tensor**：`id / kind(ddr|spad|const) / elem_bits / layout / producer / note`；
  `producer=""` 表示外部输入，数据边由 `producer → op.inputs` 自动推出。
- **BufferLayout（CB-03 最小布局描述符）**：`kind(linear|interleaved|planar) / words /
  stride / plane_words / align_words`；`offset(e, comp)` 与 `access_matrix(elems, comps)`。
- **OpNode**：`engine(cgra|cpu|dma) / kernel / domain(serial 或并行域) / inputs / outputs /
  cycles / runs / launch_cycles / io_included(cycles 是否已含自身 I/O) / ddr_in_words /
  ddr_out_words / spad_words / segments / features / blockers / reason / after(显式顺序依赖) / note`；
  `total_cycles = runs × (cycles + launch_cycles)`。
- **反填**：`from_manifest`（`manifest.json`：每内核一算子，`cycles=sum(segments)`）、
  `from_partition`（`partition.json`：kernel→cgra、host→cpu，`host.calls` → 控制边）。
- **CLI**：`python -m cgracc workload [--spec JSON | --partition P --manifest M] [--arch A ...] [--json OUT]`，
  报告含串行总拍数、关键路径、DDR 流量、常量字数、峰值 SPAD、并发域/并行宽度与校验结果；
  有 `issues` 时退出码 1。
- `model.yaml` 的 SPAD 容量校验：`private` 空间按 `words_per_tile` 计，否则按 `banks × words_per_bank`。
- **S1 memplan**（`cgracc/memplan.py`）：`workload ... --arch ... --plan [--plan-json OUT]` 追加全程序
  规划 —— DDR 生命周期 first-fit 复用分配、SPAD 分块 staging（`chunk=min(spad_words×tiles,
  DMA_MAX_WORDS)`，块内 `xfer.plan_bulk` 按 `XferCost` 选 burst/single）、双缓冲页与预取重叠预测；
  几何全部取自 target（`store.spad`、`move.engines.dma`），`io_included` 算子不叠加搬运。
  详见 `docs/reports/S1-MEMPLAN.md`。
- **S1.2/S1.3 搬运表生成**（`cgracc/xfer_gen.py`）：`XferPlan` → `lane_entries`（`(dst_off<<48)|src_off`）
  / `hal_args`（`tiles/lanes/tstep/ctrl`）→ 生成物 `wl_*_xfer_gen.inc`
  （每组 `{prefix}_{LANE_BASE,CTRL,TILES,LANES,TSTEP,N}` 宏 + `{TABLE}_TAB_N` + `static const uint64_t` 表；
  `TableSpec`/`LaneGroup` 支持一张表拼多组 lane，`encode_lanes` 支持布局派生表）。FFT256 默认路径
  全部搬运表（stage1 三搬合并表、stage2 W 常驻、stage2 数据 spair、stage3 tburst）由编译器生成，
  驱动 `wl_tiled_fft256.c` 已切生成表（手写表清零）；详见 `docs/reports/S1.2-XFER-GEN.md`、`S1.3-XFER-GEN-STAGE1-COST.md`。
- **S1.3 AGU run 级代价模型**（`cgracc/xfer.py`）：`AguRunCost(single_cyc=43.0, burst_issue_cyc=9.6,
  burst_beat_cyc=1.4, run_overhead_cyc=140.0)` + `run_wall_cycles(plan)` /
  `fft256_stage{1,2,3}_transfer(nsym)`；`XferCost` 仍负责 single/burst/spair 模式选型，`AguRunCost`
  负责 run 墙钟（AGU 忙 + 每 run 开销），经 3 组 stageprof dump 标定，搬运/AGU 聚合量误差 ≤4.5%。
- **S1.4 整段级代价模型**（`cgracc/xfer.py`）：`KernelLaunchCost(call_overhead_cyc=117,
  install_cyc=1225, const_word_cyc=42, loop_overhead_cyc=92)` + `kernel_stage_cycles(...)` /
  `fft256_stage{1,2,3}_model` / `fft256_chain_model(nsym)`；补齐内核调用/首装/常量上传/驱动框架，
  FFT256 整链预测 210,933 vs 实测 211,080（−0.07%），逐 stage ±3.1%；
  `wlbench_cgra` prof 构建新增 `WL_FFT256_HALSTAT`（HAL stats 落到 `res[51..63]`，仅 prof）。
- **S1.4 MemPlan → C 代码生成**（`cgracc/memplan_gen.py`，CB-09 首出口）：
  `emit_header(plan)` / `generate_file(out, plan)` / CLI `python -m cgracc.memplan_gen` /
  `cgracc workload ... --emit-c OUT` → 自包含 C 头：`mp_bufs[]`（DDR 分配表，space 0=ddr 复用区/
  1=const）、`mp_chunks_<i>[]` + `mp_moves[]`（块表/页/io_included/预测拍数）、`mp_overlaps[]`
  （双缓冲预取对）与搬运 helper（`mp_load_chunk/mp_load_move/mp_store_chunk/mp_store_move/
  mp_prefetch_move/mp_fetch_move/mp_dma_wait`，只依赖 HAL 5 原语；SPAD 侧按页窗口流式、DDR 侧
  按块累加）。`memplan` 为 manifest 反填的无张量算子建 `<op>:in/out` 隐式动态区缓冲入 DDR 分配。
  详见 `docs/reports/S1.4-MEMPLAN-GEN-KERNEL-MODEL.md`。
- **S1/S2 布局与代价字段**：`OpNode` 另带 `cpu_cycles` / `cgra_cycles`（S2：两侧单次调用代价，
  0=未知；划分器缺 CPU 实测时用 coverage ledger 先验估计并标 `cpu_src=prior`）。
- **S2 代价模型**（`cgracc/cost.py`）：`SocCostModel`（容量 `spad_words/tiles`、带宽
  `beat_bits/max_burst_beats`+`XferCost`+`ddr_bytes_per_cycle=8`、启动 `install/call/loop/run`
  开销；方法 `bulk_cycles/cgra_op_cost/cpu_op_cost/roofline`，`from_target(model)`）、`Roofline`、
  `Calibration.load(root)`（回灌 `docs/coverage_ledger.json`、`docs/history/data/P2.G4.json`、
  `docs/bench_ladder.yaml`：`speedup_prior`、`offload_coverage/amdahl_max`、`heldout`、`evidence`）。
- **S2 代价驱动划分**（`cgracc/partition.py`）：`plan_partition(wl, model, ...)` →
  `PartitionPlan`（逐算子 `OpDecision`：引擎 in/out、cpu/cgra 代价分解、savings、`breakeven_runs`、
  roofline、reason；全局 CPU 基线/规划串行/makespan/Amdahl 覆盖与上限、`search_steps`）；
  CLI `cgracc workload ... --arch ... --offload [--offload-json OUT] [--no-prior]`；
  冻结 held-out 48 代价集 `cgracc/workloads/heldout_48.json`（`tools/s2_heldout_costs.py` 生成，
  原始数据 `docs/reports/data/S2-heldout-48-costs.json`）。详见 `docs/reports/S2-COST-PARTITION.md`。
- **S3 target 能力字段（可选，缺省=同步串行）**：`time_model.async_launch`（阵列非阻塞启动
  `run_row_async`+`array_wait`）、`move.engines.dma.{upload_async,download_async,issue_cycles}`
  （异步 DMA 原语与 CPU 侧发起开销）；`gpcp_4x4_tiled`：`async_launch=true`、`upload_async=false`、
  `download_async=true`、`issue_cycles=24`。`dma.overlap_compute=false` → 能力全关。
- **S3 任务图调度**（`cgracc/socsched.py`）：`Caps`（`from_model`）/`SchedTask`/`SchedPlan`/
  `plan_schedule(wl, model, memplan=..., engines=..., caps=...)`——任务 `load/store/cgra/cpu/dma`
  落 `array/cpu/dma` 三资源，事件 `op_done/compute/page_free/load/store`，事件驱动 list
  scheduling；指标 `makespan/serial_cycles/overlap_saved/critical_path/resource_busy/utilization`
  与 `MemPlan.serial/pipelined` 对照；`validate_schedule(plan)` 校验资源互斥与事件先后。
- **S3.1 真链接入**：`OpNode.launch_async`（默认 false；`io_included` 的 CGRA 内核显式声明可按异步
  阵列启动建模 → `socsched` 用 `cpu_hold=cgra_launch_cyc`）；`socsched_gen` 对不含 load/store 的
  调度生成**自包含**头（不引用 `mp_*`、按需裁剪 WAIT_DMA）；新生成物
  `wlbench_cgra/core/s3_viterbi_step.h`（`workloads/viterbi_step.json` → steps=[cgra ASYNC, cpu]，
  tail WAIT_ARRAY）被 `wl_tiled_viterbi.c` 的 `s3_run` 钩子调用（`WL_VIT_ASYNC=0` → `WL_VIT_NO_ASYNC`
  回退原循环）。详见 `docs/reports/S3.1-VITERBI-ASYNC-SCHED.md`。
- **S3 调度代码生成**（`cgracc/socsched_gen.py`，依赖先 include `memplan_gen` 生成头）：
  `build_steps` / `emit_header` / `generate_file` / CLI → C 头：`s3_steps[]`（按开工时间排序，
  `flags` = `S3_F_ASYNC`（非阻塞发起）/`S3_F_WAIT_ARRAY`/`S3_F_WAIT_DMA`）、`s3_events[]`、
  `s3_deps[]`、`s3_op_names[]`、`s3_ops_t` 钩子（`run_cgra/run_cpu/run_dma/wait_array`）与
  `s3_run(base, arena, ops)`；宏 `S3_PRED_MAKESPAN/SERIAL/SAVED`、`S3_CGRA_LAUNCH_CYC`、
  `S3_DMA_ISSUE_CYC`、`S3_TAIL_WAIT_*`。CLI `cgracc workload ... --arch ... --sched
  [--sched-json OUT] [--emit-sched OUT] [--no-async]`（与 `--offload` 联用按划分引擎调度）；
  `python3 -m cgracc.socsched_gen --spec ... --out ...`。详见 `docs/reports/S3-SOC-SCHED.md`。
- **S4 描述符运行时 + 动态 shape**（`cgracc/rtdesc.py`，CB-11）：`workloads/wifi_ldpc_shapes.json`
  只给最小元数据（`z` / `layer_deg` / 表头与基图符号），编译器推导
  `chunk_rows=ceil(z/align)*align`、`groups=mb*ceil(z/align)`、`msg_words=Σdeg*chunk_rows`、
  `e=Σdeg*z`、`est_cycles_per_iter=groups*kernel_cycles` 并用 `expect` 与表头宏交叉校验；
  `emit_header` 生成自包含 C 头：`rd_shape_t`/`rd_shapes[]` 注册表（描述符指针+基图指针）、
  `rd_find_n(n)`/`rd_find_z(z)` 运行期查表（未知返回 0）、`rd_decode(sh, ...)` 单一下发口，
  以及**运行期任务图调度器**（`rd_job_t`/`rd_worker_t`/`rd_sched_t` + `rd_sched_init/plan/exec`：
  `shape_n` 运行期解析、`deps` 事件位图、worker 估时代价做最早完成/最少负载分配、`now` 钩子记
  实测拍数）；生成物 `wlbench_cgra/core/rtdesc_wifi_ldpc.h`（N648/N1296/N1944 单注册表）；
  多 shape bench `GPCP_RTL/sw/soc/bench/wlbench_wifi_ldpc_rtdesc.c`（单镜像、无按码长分支、
  9 个 decode job 走运行期调度器）；同步/一致性契约见 `docs/contracts/abi.md` §8。
  详见 `docs/reports/S4-RUNTIME-DESC.md`。
- **S5 DSE / auto-tuning**（`cgracc/dse.py`）：`Knob` / `DesignSpace`（约束过滤）/
  `EvalResult` / `search`（`grid` 穷举、`coordinate` 坐标下降、`random` 种子采样；同配置缓存、
  异常=不可行、目标并列基线优先、`pareto_keys` 非支配前沿）/ `ConfigLibrary`（JSON 配置库
  `configs/library.json`）/ `prediction_error`（`configs/anchors.json` → 每行误差/MAPE/max）。
  评估器：`fft256_chain_evaluator(nsym)`（S1.4 链模型 + `xfer.plan_pairs(modes=…)` 强制模式 /
  stage2 `w_resident`）、`memplan_evaluator(wl, model)`（`pipeline`/`dma_max_words`/
  `max_burst_beats`/`dma_mode`）、`schedule_evaluator(wl, model)`（再加 `async_array`/
  `async_dma`/`dma_channels` → `SchedPlan.makespan`）。CLI：`python -m cgracc.dse
  fft256|chain|pred`。验证：FFT256 子链 981,391→210,933（−78.5%，实测 211,080 −0.07%）、
  LTE 整链 384 配置穷举基线最优、锚点 MAPE 1.59%/max 4.46%。详见 `docs/reports/S5-DSE.md`。
- **S6 验证闭环强化**（`cgracc/calibrate.py` + `cgracc/techdebt.py`；`tools/gate_template.py`）：
  * 校准表 `configs/calibration.json`（schema 1）：`rtdesc.wifi_ldpc`（points 9 组实测 →
    `fit` OLS `a_x10=25094/b_x10=112458`，误差 MAPE 0.97%/max 1.51%）、`socsched.wifi_viterbi_step`
    （`op_overrides.prep=2`，实测净节省 2.0 拍/步）、`revisions` 收敛历史；
  * `calibrate fit/apply/report`：`rtdesc --calibration` 把校准式写进生成物
    `wlbench_cgra/core/rtdesc_wifi_ldpc.h`（`rd_shape_t.est_base_x10/est_per_iter_x10` +
    `rd_job_est` 缺省 `groups*(a_x10+b_x10*iter)/10`）；`socsched_gen --calibration`
    覆盖 `prep` cycles 写进 `s3_viterbi_step.h`（`S3_PRED_SERIAL 336`/`S3_PRED_SAVED 2`）；
    `calibrate report` 合并锚点 n=21→23、MAPE 1.59%→1.47%、max 4.46%、离群 2→0；
  * 统一门禁模板 `tools/gate_template.py` + `docs/contracts/gate-plan.json`（schema 1）：
    `rtl`（cmd + dump exit_code=0x600d/timeout=0 + 可选 checker）、`ab`（逐字 words +
    cycles 比）、`ppa`（synth 面积/cells + STA WNS/fmax 阈值）→ JSON/Markdown 报告；
    7 门：wifi_11be / nr_tiled_smoke / lte_pdsch / wifi_ldpc / wifi_ldpc_rtdesc /
    ab_samebin_tiled / ppa_cgra_top_tiled；
  * TECH-DEBT：`docs/reports/TECH-DEBT.json`（schema 1）+ `cgracc.techdebt`
    （校验必填/枚举/id 唯一/closed_by/CB 链接存在/evidence 存在）→ 生成
    `docs/reports/TECH-DEBT.md`；当前 12 条（open 10 / closed 2：TD-01 Viterbi prep、
    TD-02 rtdesc est 两条红区由 S6 回灌关闭）。
  详见 `docs/reports/S6-VERIFY-LOOP.md`。

  * C4 FFT4096 规划 burst（`cgracc/fft4096_xfer.py`）：`LevelSpec`/`level_pairs` 从
    访问描述复用 `xfer.plan_pairs` 生成 L0–L2 `spair` + L3 `tburst`
    （`wl_fft4096_xfer_gen.inc`）；`cgracc.layout` 增 `wl_tslice_fft8_tw_b3`；
    `cgracc.clic._with_route_cap_tries` 支持 `CGRA_LINK_ROUTE_CAP_<KERNEL>` 单核覆盖。
    LTE 整链 15,813,135→3,536,504（−77.63%，4.47×）、AGU 80.7%→9.0%，
    H-04 无需 RTL；详见 `docs/reports/C4-FFT4096-BURST.md`。
  * C5 Viterbi 非 pair 泛化（`cgracc/viterbi_xfer.py`）：块布局 spec → pm gather
    tburst（16 lanes × 4 beats，`plan_pairs` 断言）+ llr/npm/dec 单拍组（npm 独立
    槽零 WAR）；`cgracc.layout` 扩展逐点映射（`idx=target`）与仿射 `A*k+B` 重映射
    → `wl_tslice_viterbi_acs_b1`（62 核）。WiFi 整链 1,220,451→901,220（−26.16%），
    Viterbi AGU −60.31%；详见 `docs/reports/C5-VITERBI-LANES.md`。

  * C6 tiled LDPC post burst 化（`cgracc/ldpc_rg.py`）：基图 → 行组 → 三码长
    lane 表 + 每组 post 搬运模式（`plan_post` 用 `AguRunCost` 比较 element 单拍
    vs `CTRL[13]` lane-major burst，硬件前提 tiles==16 && zc>=16）；描述符增
    `grp_post_burst[ngroups]`；`wl_ldpc_tiled_rg.c` 按表选模式（`WL_RG_POST_BURST=0`
    回退）；N648 12/24 组 burst。WiFi 整链 901,220→789,273（−12.42%）、LDPC
    345,209→233,208（AGU −55.65%）；详见 `docs/reports/C6-LDPC-POST-BURST.md`。

  * C7 行组派发计划生成化（`cgracc/ldpc_rg.py` `dispatch_steps`）：每组生成 4 个
    32-bit 派发控制字 `rg_step[ngroups][4]`（pg/mg/ps/ms，lane 表双 bank 0/16，
    配合 kernel 异步发射预装下一组表）+ 首迭代零源 `msg_zero[msg_words]`；描述符
    增 `grp_plan`/`msg_zero`。驱动 `rg_iter_plan`（0x0400/0x0520 打包启动、每组
    两次 0x0410 设 tstep/mod、`run_row_async` + `array_wait`）、`wl_tiled_rg_iter_ex`
    （iter0 msg gather 读零源）、`wl_tiled_rg_decision`（硬判决 8→1 64-bit store）；
    `WL_RG_PLAN=0` 回退。WiFi 同树 A/B 整链 779,286→685,285（−12.06%）、LDPC
    226,320→128,418（−43.26%）；详见 `docs/reports/C7-RG-DISPATCH.md`。

  * C8 H-06 tburst dstbase（RTL 小改 + 编译器配合）：`cgra_top_tiled.sv` tburst gather 写
    SPAD word = `beat + dstbase[5:0]`、scatter 读 word 起点 = `dstbase + beat`（B_AR 预读
    `dstbase+1`；spair 原有 dstbase 语义不变；dstbase=0 逐字不变）。`cgracc.layout` 非仿射
    逐点映射自动展开 `for` 小循环（`_unroll_simple_loops`，块作用域）→ 布局变体
    `wl_tslice_fft4x2_b2` / `wl_tslice_cmul16x8_b2`（a_q 对 @ bank0/1 word 8+2q、b_q 对 @
    8+2q+1；bank1 72+2q/73+2q；拍数不变 113/129）；`xfer_gen` 生成 stage1 scatter tburst 表
    `wl_fft256_s1sct_tab[16]`（16 lanes×2 beats，dstbase 宏 8/步长 2）；`viterbi_xfer` 生成
    llr spair 表 `vitx_llr_sp_tab[1]`（1 lane × 16 beats，RAM 128..159 连续）。驱动开关
    `WL_FFT256_S1SCT` / `WL_VIT_LLR_SP`（默认开，=0 回退旧 b1/单拍）。同树 A/B：WiFi
    681,734→514,054（−24.60%）；PPA 240,927 cells / 362,175.492 µm² / 545.48 MHz；详见
    `docs/reports/C8-H06-DSTBASE.md`。

  * C10 B-route scratch DMA（SoC RTL + HAL 能力）：`gpcp_soc.sv` 新增 4 KiB CPU 快速写
    scratch（`0x5100_0000`，512×64-bit，仅 `R_RAM` 加 DDR-M 延迟；可映射 `fakeram45_512x64`）
    与 4 个 DMA 编程寄存器（`0x5100_1000/1008/1010/1018` = src/dst/len/ctrl）、内部突发
    写回状态机（不碰 AXI 仲裁/CVA6/CGRA lane 表）。`hostgen.py` HAL 模板新增
    `cgracc_target_scr_dma_write()`（生成 `cgracc_target.h`），`cgracc_target.c` 实现；
    `wl_phy.c` TX 输出段写 scratch → 1 次 320-word DMA 写回 `s_fx_td_pair` → 1 次
    `cgracc_target_dcache_sync`（`WL_TX_SCR_DMA=0` 回退）。busy 累计忙拍只读寄存器
    `0x5100_1020`（第 6 指标「内部 DMA 占用率」分子；NR bench 输出 `RESULT_BASE[620]`）。同树 A/B：NR 1,338,711→
    1,294,787（−3.28%，296/296 bit-exact）；PPA 240,927 cells / 362,175.492 µm² /
    545.48 MHz 不变；详见 `docs/reports/C10-SCRATCH-DMA.md`。

  * C12 H-07 burst 分段按 TILES（RTL 小改 + 编译器放宽）：`cgra_top_tiled.sv`
    lane-major burst（CTRL[13]）分段参数由常数 15/16 改为按 TILES（段末 tile =
    min(mod 回绕边界, tiles-1)；tiles=16 逐字兼容）。`cgracc.ldpc_rg` 规划前提
    `tiles==16 && z>=16` → `2<=tiles<=16 && z>=16`（1-tile 组 burst 实测反亏，
    保持 element）；三码长 `grp_post_burst`/`rg_step` bit13 重生成（24/24、48/48、
    60/72）。同树 A/B：WiFi 509,869→431,852（−15.3%）、tiled LDPC −61.1%；PPA
    242,145 cells / 363,769.098 µm² / 545.01 MHz；详见 `docs/reports/C12-H07-TILES-BURST.md`。

  * C12b 校准重标（per-shape 比例模型）：`cgracc.calibrate.fit_rtdesc_est_per_shape`
    按码长拟合 `est = groups * b_s * iter`（H-07 后各码长每组拍数分叉；组内线性截距
    为负且 est_base_x10 为 uint32 → a=0）；b_s = 17,587 / 16,247 / 17,171（×10），
    9 点 MAPE 0.745%；`rtdesc.apply_rtdesc_calibration` 支持 `per_shape`（n 键 →
    a_x10/b_x10，按 shape.n 注入 `est_calibration_by_n`）；`anchors.json` 9-job
    makespan 锚点 meas 更新为 C12 实测 1,460,936（回灌后 +0.14%）；合并 n=23
    MAPE 1.46%。详见 `docs/reports/C12b-FOLLOWUP-EVAL.md`、`C12b-CALIBRATION-REPORT.md`。

  * C13a Turbo LLR 批处理核下沉（编译器新能力，无 RTL）：`cgracc/cgracc/turbo_llr_xfer.py`
    （新模块：`plan_batches()` 把 k∈[3,106] 切 4 批 16/16/16/4 tile + `cpu_ks=[0,1,2]`；
    `batch_plans()` 强制 tburst 规划 + 断言 beat≤16/DSTB≤63；`emit_inc_text()` →
    `wlbench_cgra/core/wl_turbo_llr_xfer_gen.inc`：lane 表 + `wl_llr_batch_t` 批结构表
    + cpu_ks）；核 `wl_tslice_turbo_llr`（gen_turbo_tslice.py 生成 → cgracc emit 第 65 核，
    116 节点 146 拍 3 段，输入 87 字/tile，K=2/tile）。布局语义：**tburst 8B beat 是
    bank 配对写入**（低字→bank0 word w 逻辑 w、高字→bank1 同 word 逻辑 64+w），kernel
    按 pair 索引；beta 用镜像行序（RAM r=N-1-k 升序）。驱动 `wl_turbo_cgra.c` bwd 段删
    CPU llr_range → `llr_batch_all` 按表循环（alpha/beta/scalar×3 gather → kernel →
    post scatter → 线性 `s_llr_post[k-3]` 收集），CPU 只算 k<3（DEAD 路径）。同树 A/B：
    LTE 3,555,110→3,289,973（−7.46%，crc_ok=1 tb_ok=1 stub_err=0，BER=0）；NR/WiFi 门禁
    无回归；新增技术债 TD-13（cgracc 位技巧 max 被识别成 min）。详见
    `docs/reports/C13a-TURBO-LLR-SINK.md`。
  * C13b Turbo 驱动压缩（FASTDRV，无 RTL）：runtime `cgracc_target.c` 新增
    `cgracc_target_download_launch`（校验+3 写+fence，0 次 STAT 读；原
    `download_async` 有 idle 读+确认圈）与 `cgracc_target_dma_wait2`（2-phase，
    done&&!busy 快路径即返，配 launch 的"不确认 start"契约）；hostgen 模板补声明。
    驱动 `wl_turbo_cgra.c` fwd 段 sync `run_row` → `array_wait` + `run_row_async`
    （块序 array_wait→launch→fill→wait2→upload→run_async；upload 须在 wait2 后——
    DMA drain 与 MMIO 写共 SPAD 写口，RTL mux DMA 优先会丢写）；bwd 段 launch/wait2。
    `WL_TURBO_FASTDRV` 默认 1、=0 回退；两版逐拍一致 → [3] 段 DMA 下界绑定。
    同树 A/B：3,289,973→3,276,939（−0.40%）。
