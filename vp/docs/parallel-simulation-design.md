# 并行仿真口径与判据（C-VPSIM@1）

本文说明 GPCP 虚拟原型（VP）从“单轴累加 + overlap 记账”改造为“三执行体并行墙钟”后的
周期口径、`vp_cycles.txt` 字段含义、可并行上限以及回归判据。配套工具：
`vp/tools/verify_parallel_sim.py`。

## 1. 两种记账口径

### 1.1 旧 VP 记账（改造前）

- 全系统只有一条时间轴 `cycle_`，CPU、阵列、DMA 的耗时都往同一条轴上**累加**。
- 阵列/DMA 与 CPU 的重叠不是真实并行合成，而是事后把“被隐藏的周期”记进
  `overlap_saved`（`Σ hidden`），再用它反推加速比。
- 缺点：`overlap_saved` 是记账量而非可观测的墙钟结果；无法表达“阵列在飞时 CPU
  继续前进”“DMA 与阵列争用 spad 页 / axilite 端口时的串行化”等真实时序。

### 1.2 本改造：三执行体并行墙钟

- 模型为 **CPU 单执行体 + 阵列(CGRA) + DMA** 三个执行体，各自维护“完成时刻”
  （busy-until）。**不建多核 CPU，不建 RTL**，仍是指令数/IPC 模型。
- `wall = max(各执行体完成时刻)`，再叠加任何未重叠的残差，即系统真实墙钟。
- `advance(cpu)` 只推进 CPU 执行体；`array_begin(...)` 非阻塞地为阵列登记完成时刻
  后立即返回；`array_wait()/dma_wait()` 把 CPU 阻塞到对应执行体完成时刻
  （`cpu = max(cpu, done)`）。
- 事件队列采用确定性最小堆，**同刻事件处理序固定为 CPU → ARRAY → DMA**，保证同
  输入逐位可复现。
- 存储/端口冲突：DMA 写 spad 页 P 与阵列读/写同页重叠时串行化（`bank_conflict`）；
  CPU 与 DMA 争用 axilite 时按端口占用串行化（`port_conflict`）。
- `overlap_saved` 由“累加记账量”改为**派生量** `Σ(各执行体忙时长) − wall`
  （clamp ≥ 0），即真实并行隐藏的周期数。

## 2. `vp_cycles.txt` 字段

| 字段 | 含义 | 口径 |
|---|---|---|
| `wall` | 最终墙钟（拍） | 各执行体完成时刻最大值 + 未重叠残差 |
| `cycles` | 墙钟别名 | **恒等于 `wall`**（旧工具读取兼容） |
| `array_busy` | 阵列侧总忙时长（拍） | `P_ARRAY_BUSY`，逐拍累加 |
| `dma_busy` | DMA 执行体总忙时长（拍） | 新增字段，DMA 固定开销 + 每字耗时累加 |
| `overlap_saved` | 并行隐藏的周期数 | `Σ(busy) − wall`，clamp ≥ 0 |
| `bank_conflict` | spad 同页读/写串行化计数 | 新增字段 |
| `port_conflict` | axilite 端口争用串行化计数 | 新增字段 |

> 兼容说明：旧账本没有顶层 `wall/dma_busy/bank_conflict/port_conflict` 时，度量工具
> 回退读取 `perf`/`perf_ext` 段（`array_busy=perf 1`、`dma_busy=perf 14`、
> `bank_conflict=perf 12`）。

### 2.1 不变式

- **无下沉 host 路径**（全部在 CPU 执行）：`array_busy == dma_busy == 0`，
  `overlap_saved == 0`，且 `wall == 旧 cycles`。
- 所有完成时刻单调不减；同输入重复执行得到逐位相同的 `wall` 与统计。
- 不改变 calib 表与 CPU 指令模型。

## 3. 并行度与完全并行上限

工具在字段之上计算三个派生指标：

- **并行度** = `array_busy / wall`
  —— 阵列忙时长占墙钟比例，衡量阵列“有效在工作”的时间份额。

- **overlap 占比** = `overlap_saved / wall`
  —— 被并行隐藏的周期占墙钟比例，衡量并行收益。

- **完全并行上限** = `Σbusy / wall = (array_busy + dma_busy) / wall`
  —— Σ 非 CPU 执行体忙时长相对墙钟的倍数。
  - 若三执行体**完全串行**（`wall == array_busy + dma_busy + 串行开销`），该值 ≈ 1。
  - 若**完全并行**（`wall → max(busy)`），该值逼近上限 `Σbusy / max(busy) ≥ 1`，
    即非 CPU 工作相对墙钟可被压缩的最大倍数。
  - 因此该值是“若并行度已达极限、墙钟还能压低多少”的上界指示量：越接近 1，说明
    墙钟几乎等于非 CPU 忙总和（并行空间已被榨干或本就没有可重叠工作）。

> 注：CPU 作为主时钟，其忙时长已隐含在 `wall` 内，故这里的 `Σbusy` 只统计阵列与
> DMA 两个非 CPU 执行体的忙时长。无下沉 host 路径 `Σbusy == 0`，并行度与上限记为
> `N/A`。

## 4. 回归工具与 PASS 判据

用法：

```bash
python3 vp/tools/verify_parallel_sim.py [vp_cycles.txt] \
        [--min-array-util 0.3] [--min-overlap-ratio 0.1] [--json]
```

- 不传文件时自动探测 `vp/build/cgra-vp/vp_cycles.txt`、`build/cgra-vp/vp_cycles.txt`。
- 退出码：`0=PASS`、`1=FAIL`、`2=读取/解析错误`（便于 CI/脚本 gate）。
- `--json` 输出结构化摘要，字段来源、派生指标与逐条判据一并给出。

### 4.1 硬性判据（任一 FAIL 即整体 FAIL）

1. `cycles == wall`（容差 0.5 拍，校验别名一致性）。
2. 所有计数非负（`wall/array_busy/dma_busy/overlap_saved/bank_conflict/port_conflict`）。
3. `overlap_saved >= 0`。
4. `overlap_saved <= array_busy + dma_busy`（重叠量不能超过可隐藏的非 CPU 忙时长）。

### 4.2 host 路径判据

当 `array_busy == dma_busy == 0`（无下沉）时：

- 只校验 `cycles == wall` 与 `overlap_saved == 0`（容差 0.5 拍）；
- 并行度与完全并行上限显式标注 `N/A`，不参与阈值判定。

### 4.3 阈值判据（下沉路径，可选）

- `array_busy / wall >= --min-array-util`（默认 0，即只报告不改判）。
- `overlap_saved / wall >= --min-overlap-ratio`（默认 0）。

回归 gate 可按当前基线设定期望下限：例如要求“阵列并行度不低于某基线、并行
隐藏比不低于某阈值”，任一不达标即判 FAIL。

### 4.4 判据小结

- **PASS**：以上所有启用判据全部通过。
- **FAIL**：任一硬性判据失败，或任一启用阈值不达标。
- **ERROR（退出码 2）**：账本文件缺失或不可解析。