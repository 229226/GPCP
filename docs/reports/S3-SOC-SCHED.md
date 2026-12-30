# S3：全 SoC 任务图调度（多引擎重叠 + 事件/屏障）+ 调度 → C 步骤表/运行器

> 日期：2026-12-30　范围：S3（`SOC-LEVEL-COMPILER-ROADMAP.md` §3 S3 / §8 第 10 条）
> 目标：把「`run_row` 同步串行」升级为**任务图调度**——kernel 级软件流水、DMA/阵列/CPU
> 多引擎重叠、显式事件/屏障；把调度结果生成为 C 步骤表 + 运行器（`s3_run()`）；异步能力
> 由 target 声明，调度按能力给出「预测 / 代码」两级一致的结果。
> 本轮完成：调度器 `socsched.py` + 代码生成 `socsched_gen.py` + target 能力字段 + CLI +
> gcc/mock-HAL **可执行 A/B**（同步 2,512 拍 → 重叠 2,280 拍，逐字数据一致）。
> **未做**：真实链驱动切到 `s3_run()`（RTL 整链 A/B）——见 §6（CB-10 / S3.1），如实标注。

---

## 1. 能力开关：由 target `model.yaml` 声明（不内置芯片参数）

`cgracc/ir/model.py` 新增 4 个可选字段（缺省 false/0 = 同步串行，向后兼容）：

| 字段 | 含义 | `gpcp_4x4_tiled` 取值 |
|---|---|---|
| `time_model.async_launch` | 阵列可非阻塞启动（`run_row_async` + `array_wait`）→ CPU 只占 launch 开销 | **true** |
| `move.engines.dma.upload_async` | 有 `upload_async`（DDR→SPAD 非阻塞发起） | **false**（HAL 无） |
| `move.engines.dma.download_async` | 有 `download_async`（SPAD→DDR 非阻塞发起 + `dma_wait_fast`） | **true** |
| `move.engines.dma.issue_cycles` | 异步 DMA 的 CPU 侧发起开销（拍） | **24** |

`dma.overlap_compute=false` 视为目标不支持搬运∥计算并发 → 能力全关（`Caps.from_model`）。
`Caps`（`socsched.py`）另外两个标定常数：`cgra_launch_cyc=117`（S1.4
`KernelLaunchCost.call_overhead_cyc`）、`dma_issue_cyc`（默认 24，target 可覆盖）。

**资源模型**（三者都是「整占用」资源，异步任务只占 CPU 一个 head）：
- `array`（CGRA 阵列 1 个）：CGRA 任务占 `start..end`；`array_async` 时 CPU 只占
  `cgra_launch_cyc`（发起即返回），否则 CPU 占满整个 `dur`；
- `dma`（DMA 引擎 `dma_channels=1`）：搬运任务占 `start..end`；该方向 async 能力存在时
  CPU 只占 `dma_issue_cyc`，否则（同步 upload/download）CPU 占满整个 `dur`；
- `cpu`（主机核 1 个）：CPU 任务占满 `dur`；任何任务的 `cpu_hold` 区间互斥。

## 2. 任务图与调度（`cgracc/socsched.py`）

### 2.1 任务展开

按 `Workload.topo_order()` 逐算子展开（`memplan` 给分块/页/槽位；`engines` 可覆盖引擎，
优先用 `cpu_cycles/cgra_cycles` 反事实拍数）：

| 算子 | 任务 |
|---|---|
| `cgra` 且非 `io_included`、有搬运 | 每个输入张量每块 `load`（`plan_bulk(chunk,"gather")` 拍）；1 个 `cgra`（`total_cycles()`）；每个输出张量每块 `store`（`plan_bulk(chunk,"scatter")` 拍） |
| `cgra` 且 `io_included` / 无搬运 | 1 个 `cgra` 任务（阵列资源，同步口径：`cpu_hold=dur`，不假设异步） |
| `cpu` / `dma` | 1 个 `cpu` / `dma` 任务（各占对应资源 + CPU） |

**事件/屏障**（`waits`/`signals`，每任务可多个）：
- `load:<op>:<tensor>:<i>`：块 i 装载完成（i>0 等 i-1；i=0 等张量生产者 `op_done` / 首个输入
  装载等 `after` / 等 `page_free:<page>:<prev_op>`）；
- `compute:<op>`：CGRA 计算完成（所有 store 等它）；
- `store:<op>:<tensor>:<i>`：块 i 写回完成（块间串行）；
- `op_done:<op>`：算子全部工作完成（由末任务置位：有 store 则末次 store，否则 compute）；
- `page_free:<page>:<op>`：双缓冲页释放（同页下一个算子的首次装载等它——ping-pong 页互斥、
  单页算子共享 0 号窗）。

### 2.2 算法（事件驱动 list scheduling）

```
就绪堆（键 = 当前可行开工时间, 任务号）：
  start = max(ready_end = 前置任务最大 end,
              free[cpu]（若 cpu_hold>0）, free[resource]（array / dma 通道最小值））
  资源保留到 start+dur；cpu 保留到 start+cpu_hold
  每次 pop 时按当前资源状态复核（lazy 重入堆），同刻按任务创建序（= 拓扑序）打破平局
```
- 同刻平局按拓扑序 → 先发「当前算子的 compute」再排「下一个算子的 load」，自然得到
  `load A → launch A(async) → load B(与 A 重叠) → wait A → …` 的 2 页流水；
- 产出 `SchedPlan`：任务表（`start/end/dur/resource/page/waits/signals/launch_async`）、
  `makespan`、`serial_cycles=Σdur`、`overlap_saved`、`critical_path(_cycles)`、
  `resource_busy`/`utilization`（array/cpu/dma）、与 `MemPlan.serial/pipelined` 对照
  （覆盖引擎后不可比 → `None`）、`issues`；`summary()/to_dict()/save()`；
- `validate_schedule(plan)`：区间合法性、array/dma/cpu 资源互斥、等待事件必须晚于所有
  置位任务（依赖先于使用）、事件必须有生产者。

### 2.3 与 `MemPlan.pipelined_cycles` 的差别（两算子独立链，spad 64×2、op=24 字、2 块）

| 口径 | 拍数 | 说明 |
|---|---:|---|
| 串行（= `MemPlan.serial_cycles`） | 2,512 | load 256 + cgra 2,000 + store 256 |
| `MemPlan.pipelined_cycles`（保守 2 级） | 2,384 | 只建模「下一算子输入预取 ∥ 当前计算」，写回不重叠 |
| **S3 调度（tiled 能力）** | **2,280** | 多级流水 + 写回 ∥ 下一算子计算（`download_async`）+ 异步启动只占 CPU 117 |
| S3 同步能力（`Caps()`） | 2,512 | 完全退化为串行，与 memplan 串行一致 |

时间线（`--sched` 摘要）：`load a[0,128] → cgra a[128,1128]（CPU 只占 128..245）→
load b[245,373]（∥ cgra a）→ store a0[1128,1192] 异步发起（CPU 24）→
cgra b[1152,2152]（∥ store a0/a1）→ store a1[1269,1333] → store b[2152,2280]`。

## 3. 代码生成（`cgracc/socsched_gen.py`）

`SchedPlan` → 自包含 C 头（**先 include `memplan_gen` 的头**：用其 `mp_moves` /
`mp_chunk_off` / `mp_move_spad` / `mp_move_src` 与 HAL 声明）：

- **步骤表** `s3_steps[]`（按开工时间排序）：`{kind, flags, move, chunk, page, op, start, end}`；
  `flags` 由 Gantt 机械推出：
  - `S3_F_ASYNC`：该任务在调度中与后续任务重叠且 target 有对应异步能力（cgra←`array_async`、
    load←`dma_upload_async`、store←`dma_download_async`）→ 非阻塞发起；
  - `S3_F_WAIT_ARRAY`：开工前先 `ops->wait_array()`——cgra 任务需阵列空闲；store 只等
    **本算子**的异步阵列结果（别的算子在自己页上异步运行不阻塞它）；
  - `S3_F_WAIT_DMA`：load/store 前若有未收敛的异步 DMA → `cgracc_target_dma_wait()`。
  - 末尾 `S3_TAIL_WAIT_ARRAY/DMA` 收敛最后仍在飞的异步任务。
- **事件/依赖表**：`s3_events[]`（事件名，+ `S3_EV_<IDENT>` 宏）、`s3_op_names[]`、
  `s3_deps[{step, dep, ev}]`（步骤→前置步骤的事件边），供追踪与校验（运行行为由 flags 驱动）。
- **运行器** `s3_run(base, arena, ops)`：逐步骤 ①处理 wait flags → ②按 kind 调 HAL
  （`upload/download` 或 `_async`）或钩子 `ops->run_cgra(base, op, page, async)` /
  `run_cpu` / `run_dma`；`s3_ops_t` 由整合方实现（async=1 即 `run_row_async` 类）；
  只依赖 HAL 5 原语（`upload/download/upload_async/download_async/dma_wait`）+ 钩子，无 SoC 寄存器。
- 常量宏：`S3_PRED_MAKESPAN/SERIAL/SAVED`、`S3_CGRA_LAUNCH_CYC`、`S3_DMA_ISSUE_CYC`、
  `S3_N_STEPS/EVENTS/DEPS/OPS`。

## 4. 验证

### 4.1 单测（`cgracc/tests/test_s3_socsched.py`，16 passed）

- 能力：`Caps.from_model(tiled)` = array_async/!upload/download/issue 24；`overlap_compute=false`
  强制全同步；无 model → 全同步；
- 调度语义：同步能力 == memplan 串行（2,512）；tiled 能力 2,280 < pipelined 2,384；
  依赖链串行（`load b` 等 `op_done:a`）；同页复用（3 独立算子页 0/1/0：`load c` 等
  `page_free:0:a`）；CPU 算子与阵列并发（异步能力下 `cpu:s` 在 `cgra:a` 结束前开始，
  同步能力下被挡住）；引擎覆盖用 `cpu_cycles`；LTE 链 11 任务 == serial 2,115,016；
  `validate_schedule` 全空；
- 生成：步骤表 10 步、flags 逐项（cgra a ASYNC、store a0 = WAIT_ARRAY|ASYNC、cgra b ASYNC、
  store a1 = WAIT_DMA 且不等 b 的阵列、store b0 = WAIT_ARRAY、store b1 无标志、tail=0）；
  事件/依赖边指向更早步骤；空 workload 可生成；CLI（几何直传 / 无几何报错 / `--no-async`）；
- **可执行验证（gcc + mock HAL）**：把 `memplan_gen` + `socsched_gen` 两生成头与 mock 编译
  运行；mock 以步骤表 `end-start` 为任务时长做**虚拟时钟**、强制 array/dma 互斥断言、模拟
  toy 算子（page0 +0x100 / page1 +0x200）并校验 DDR 输出：
  → **实测 makespan 2,280 == 预测 2,280 < 串行 2,512**，观测到「DMA 上传 ∥ 阵列计算」重叠，
  输出数据逐字一致（bulk 流式窗口 + DDR 生命周期复用同址：`x0≡x1`、`y0≡y1`）；
- LTE 链生成头 `S3_N_STEPS 11u / S3_PRED_MAKESPAN 2115016 / S3_PRED_SAVED 0`，与 `plan.h`
  一起 `gcc -fsyntax-only` 通过。

### 4.2 真实 target 上的运行（`cgracc workload ... --arch gpcp_4x4_tiled --sched`）

- **LTE PDSCH 链**：11 任务（8 cpu + 3 cgra），`makespan 2,115,016 == serial`，`overlap 0`
  ——全部阶段 `io_included`（拍数已含自身 I/O，无搬运任务可调度），与 `MemPlan.pipelined`
  一致；关键路径 2,106,425（`dmrs` 8,591 不在关键路径）；任务表给出事件级依赖
  （`cgra:ofdm_modulate` 等 `op_done:map_to_grid` 等）。
- **held-out 48（`--offload --sched` 联合）**：按 S2 划分引擎（`h_crc24_step` → CGRA，其余
  留 CPU）调度：串行 1,545（cgra 375 + cpu 1,148 + store 22）→ makespan 1,289（省 256 /
  16.6%）；`cpu` 任务与 `cgra:h_crc24_step` 重叠、`store` 落在计算尾部。**注意**：S2 未给
  这些算子实测 `cpu_cycles`，宽度沿用原引擎时长（不猜），此数字仅作调度器端到端冒烟。

### 4.3 全量回归

- `pytest tests`：**334 passed / 11 failed**（11 项为 master 既有失败，与前几轮一致）；
  `tools/check_contracts.py`：**PASS**；本轮未改任何既有生成物（`kernels.h`/
  `host_stubs.c`/`xfer_gen.inc` 均未动），无 RTL 门禁重跑需求。

## 5. 顺手修正：`memplan_gen` 双缓冲页步长（S1.4 bug）

原 `MP_PAGE_STRIDE = spad_per_tile`（128）：双缓冲要求 `2·spad_words ≤ spad_per_tile`（w≤64），
页 1 却落到 `w + 128 > 128`（每 tile 容量之外）；S1.4 测试用例里恰好掩盖（spad 64→页 1 在 64，
已越界）。S3 改为 **`spad_per_tile // 2`**（页 0 `[0,stride)`、页 1 `[stride,2·stride)`），
`test_memplan_gen` 断言同步更新（64→32）；S3 生成物 `mp_move_spad` 依赖此值。

## 6. 与真实 SoC 的差距（如实，CB-10 / S3.1）

1. **真实链驱动尚未切到 `s3_run()`**：本轮 `s3_run` 只在 gcc + mock HAL 上可执行验证
   （虚拟时钟复现预测）；尚无 RTL 整链 A/B。原因与计划：
   - WiFi FFT256（WiFi 11be 1,218,430 拍）：主瓶颈是 **stage1 scatter 单拍 AGU（129,676 拍，
     stage1 的 82%，CB-08 属 AGU RTL 改动）**，不是重叠能解；重叠可解的是 stage2 每组
     `gather(161) → kernel(334) → scatter(161)`：需 page1 布局变体（`cgracc.layout` 偏移
     +64 的 `fft8_tw_b1` 变体）+ 驱动改用 `run_row_async/array_wait` 双缓冲，粗估
     `48×(334−161) ≈ 8.3k` 拍（WiFi 整链 −0.7%）；作为 S3.1 首个真链验收样例。
   - Turbo/LDPC/FFT16 的手写异步重叠（`wl_turbo_cgra.c`、`wl_ldpc_cgra_compact42_host.c`、
     `wl_fft_blk.c`）正是本调度器抽象的 `upload(g+1)→wait(g)→run(g+1)→fetch(g)` 模式，
     可由 `sched_gen` 生成替换——列入 CB-10。
2. **异步 HAL 主线化未做**：`CGRACC_EMIT_STREAM`（hostgen 的跨批 ping-pong 流式桩）仍为可选
   开关（真实 tiled runtime 缺 `upload_async`/`run_row_page_bank_async` 等原语，默认生成会
   链接失败）；S3 的 `Caps` 已把「目标有什么原语」显式化（tiled：run_row_async/array_wait/
   download_async 有，upload_async 无），`s3_run` 按能力回退同步调用——这即异步 HAL
   「按能力可选」的编译器侧基础，运行期原语补齐后可整体切换。
3. **调度模型简化**：`io_included` 阶段不做异步假设（按实测口径同步占满）；CPU 任务与
   DMA 同步调用都按单核整占用；`dma_channels>1` 只在调度器支持（代码生成按单通道串行）；
   未建模 `dma.overlap_compute` 的细粒度（只做全开/全关）。

## 7. 文件清单

| 文件 | 变更 |
|---|---|
| `cgracc/cgracc/socsched.py` | 新增：`Caps` / `SchedTask` / `SchedPlan` / `plan_schedule` / `validate_schedule` |
| `cgracc/cgracc/socsched_gen.py` | 新增：`build_steps` / `emit_header` / `generate_file` / CLI |
| `cgracc/cgracc/ir/model.py` | `TimeModel.async_launch`、`Engine.upload_async/download_async/issue_cycles`（可选字段） |
| `GPCP_RTL/compiler/targets/gpcp_4x4_tiled/model.yaml` | 声明 S3 能力（async_launch / download_async / issue_cycles） |
| `cgracc/cgracc/memplan_gen.py` | 修正双缓冲页步长 `spad_per_tile//2`（S1.4 bug） |
| `cgracc/cgracc/cli.py` | `workload --sched [--sched-json OUT] [--emit-sched OUT] [--no-async]`；与 `--offload` 联用时按划分引擎调度 |
| `cgracc/tests/test_s3_socsched.py` | 新增 16 项（含 gcc+mock 可执行 A/B、CLI） |
| `cgracc/tests/test_memplan_gen.py` | 页步长断言 64→32 |

## 8. 下一步

- **S3.1 / CB-10**：把 `sched_gen` 接到真实链驱动（首选 FFT256 stage2 双缓冲页 1 布局变体 +
  驱动 `s3_run` 化），跑 WiFi 11be 门禁做同二进制 A/B（目标 ≥−0.5% 整链、bit-exact）；
- **S4 描述符运行时 + 动态 shape**：descriptor-driven、多 Zc/PRB 不重编译、运行期 task graph。
