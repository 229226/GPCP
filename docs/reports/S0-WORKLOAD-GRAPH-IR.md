# S0 — Workload 全局图 IR（全程序数据流 + 内存足迹 + 并发域）

> 日期：2026-12-30；承接 `docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md` §3「S0 全 workload 全局 IR」。
> 结论：S0 首增量已落地——`cgracc/ir/workload.py`（Workload/Tensor/OpNode/BufferLayout）+
> `cgracc workload` 子命令 + LTE PDSCH 整链描述符 `cgracc/workloads/lte_pdsch_chain.json`；
> **无行为变化**（不改 `kernels.h` / `host_stubs.c` / `manifest.json` / `partition.json`），
> 新单测 14 项通过，现有测试无回归（11 项失败为 `master` 既有，已 stash 复核实测一致）。

## 1. 目标与边界

S0 要解决的是「编译器的视野只到单核」：现有 IR 只有 `DFG → Schedule` 两级，没有一张
能同时看到**整条链的算子、每个张量的内存足迹、阶段之间的依赖与并发域**的图。
本增量只做 **描述 / 查询 / 校验**，不生成任何新产物：

- 新增 `cgracc/ir/workload.py`（schema 1）：`Workload` / `OpNode` / `Tensor` / `BufferLayout`；
- 新增 `cgracc workload` CLI（`python -m cgracc workload ...`）与 `--json` 规范化落盘；
- `manifest.json` / `partition.json` 双向对齐：可**反填**成 workload 图；
- 最小布局描述符（CB-03）：buffer 布局声明 + 访问矩阵推导；
- 真实整链样例：LTE PDSCH 接收链（11 阶段 / 14 张量，P4.10 prof 快照口径）。

## 2. IR schema（最小但可查询）

```
Workload(name, target, ops[OpNode], tensors[Tensor], schema=1, meta)
  └─ 数据边：tensor.producer → 引用该张量为输入的算子（自动推出）
  └─ 控制边：op.after（host 调用 kernel 等顺序约束）
```

| 结构 | 字段 | 说明 |
|---|---|---|
| `Tensor` | `id / kind / elem_bits / layout / producer / note` | `kind`：`ddr`（RAM）/ `spad` / `const`（常驻）；`producer=""` 表示外部输入 |
| `BufferLayout` | `kind / words / stride / plane_words / align_words` | `linear` / `interleaved`（复数 re/im 交错）/ `planar`；`offset(e,c)` + `access_matrix(elems, comps)`（CB-03 访问矩阵） |
| `OpNode` | `id / name / engine / kernel / domain` | `engine`：`cgra` / `cpu` / `dma`；`domain`：`serial` 或并行域（如 `par:config`） |
| | `inputs / outputs` | 张量 id；与 `producer` 必须一致（校验会查） |
| | `cycles / runs / launch_cycles / segments` | 单次调用拍数；`total = runs × (cycles + launch_cycles)`；`segments` 来自 manifest |
| | `ddr_in_words / ddr_out_words / spad_words` | DDR 读/写足迹、SPAD 工作区（私有 tile 按每 tile 计） |
| | `features / blockers / reason / after / note` | 与 `partition.json` 的 blocker 账本对齐；`after` 为显式顺序依赖 |

查询 API（`Workload`）：`topo_order`、`predecessors/successors`、`data_edges`、
`critical_path`、`serial_cycles`、`overlappable_cycles`（串行−关键路径）、
`ddr_traffic_words`、`io_words`、`const_words`、`peak_spad_words`（拓扑序生命周期 +
算子工作区）、`domains`、`parallel_width`、`validate(model=None)`、`summary`。

**反填规则**（对齐现有产物，不改格式）：

| 来源 | 规则 |
|---|---|
| `manifest.json` | 每内核一个 `cgra` 算子：`cycles=sum(segments)`；`ddr_in=sum(input_words)`、`ddr_out=sum(output_words)`、`spad=input+output+len(scalars)` |
| `partition.json` | `kind=kernel→cgra`、`kind=host→cpu`（带 `blockers/reason/features`）；`host.calls` → 被调 kernel `after += (host,)`；与 manifest 同名合并拍数/足迹 |

## 3. 真实整链：LTE PDSCH（`cgracc/workloads/lte_pdsch_chain.json`）

来源：`GPCP_RTL/sw/soc/stages/lte_stages.inc`（协议常量与张量大小）、
`GPCP_RTL/proto/scenarios/lte_pdsch.py`（阶段拓扑）、`docs/history/reports/P4.10-LTE-10X.md`（拍数快照）。
下沉阶段：`ofdm_modulate` / `ofdm_demodulate`（`wl_tiled_fft4096`）、`decode`（tiled Turbo 8 iter）。

| 算子 | engine | domain | cycles (P4.10) | DDR in/out (words) | spad |
|---|---|---|---:|---:|---:|
| `transport_block` | cpu | serial | 4,543 | 20 / 26 | 0 |
| `encode` | cpu | serial | 22,979 | 26 / 200 | 0 |
| `modulate` | cpu | serial | 17,460 | 225 / 800 | 0 |
| `dmrs` | cpu | **par:config** | 8,591 | 0 / 80 | 0 |
| `map_to_grid` | cpu | serial | 23,252 | 880 / 960 | 0 |
| `ofdm_modulate` | cgra | serial | 695,317 | 960 / 17,536 | 48 |
| `ofdm_demodulate` | cgra | serial | 501,635 | 17,536 / 960 | 48 |
| `estimate` | cpu | serial | 3,113 | 1,040 / 4 | 0 |
| `equalise` | cpu | serial | 10,409 | 964 / 800 | 0 |
| `demap` | cpu | serial | 30,255 | 825 / 324 | 0 |
| `decode` | cgra | serial | 797,462 | 324 / 26 | 100 |

查询结果（`python -m cgracc workload --spec ...`）：

```
串行总拍数 2,115,016；关键路径 2,106,425 拍（10 算子，可并发掩盖 8,591 拍）
关键路径: transport_block → encode → modulate → map_to_grid → ofdm_modulate →
          ofdm_demodulate → estimate → equalise → demap → decode
DDR 流量 44,516 words；外部输入 20 / 输出 26 words；常量 18,713 words；峰值 SPAD 100 words
并发域: serial=10, par:config=1；并行宽度 1
workload: OK
```

要点：
- `dmrs` 无数据依赖、归 `par:config` 并行域，因此在关键路径之外（8,591 拍可被掩盖）；
- 11 个已细分阶段合计 2,115,016 拍（P4.10 prof 总计 2,116,096，余 1,080 为未细分项）；
- 最大 DDR 往返是 `td_wave` 17,536 字（TX→RX 回环，`ofdm_modulate` 写、`ofdm_demodulate` 读），
  这正是 S1 要拿掉/流水化的搬运；
- 峰值 SPAD 100 字 ≤ 每 tile 128 字（`gpcp_4x4_tiled` 私有 SPAD，校验通过）。

## 4. 用法

```bash
# 1) 整链描述符 → 报告（+ 可选规范化落盘）
python -m cgracc workload --spec cgracc/workloads/lte_pdsch_chain.json --json build/wl.json

# 2) 现有编译产物反填（manifest / partition）
python -m cgracc workload --partition build/partition.json --manifest build/host/manifest.json

# 3) 目标容量校验（私有 tile 按每 tile 字数额度）
python -m cgracc workload --spec cgracc/workloads/lte_pdsch_chain.json \
    --arch gpcp_4x4_tiled --target-path GPCP_RTL/compiler/targets
```

## 5. 验证

- 单测（WSL py3.10）：`python3 -m pytest tests/test_workload_graph.py -q` → **14 passed**
  （链结构/查询/布局描述符/反填/环与坏引用/目标容量/runs 与启动开销/SPAD 生命周期/序列化/CLI）；
- 反填实测：`compile-c --auto --partition --emit-host` 后 `workload --partition --manifest`
  给出 3 算子图（`host_loop` cpu、`scalar_ret`/`vec_add8` cgra，`workload: OK`）；
- 回归：`python3 -m pytest tests -q` → 256 passed / 11 failed；11 项失败在干净 `master`
  （stash 我的改动后复跑）逐项一致，与本次改动无关；
- 无行为变化：`git status` 新增只有 `ir/workload.py`、`workloads/lte_pdsch_chain.json`、
  `tests/test_workload_graph.py`，修改只有 `cli.py`（加一个子命令）与 `ir/__init__.py`（docstring）。

## 6. 局限与下一步（S1 的接口）

1. **足迹是手工整理的整链快照**：`cycles` 取 P4.10 prof 口径（`dmrs` 为运行时 Gold 生成的旧值；
   P4.19 后已改常量表），`words` 由 `lte_stages.inc` 常量手推——S1 要能从 C 源码常量/AST 自动推断。
2. **布局描述符只到 DDR 级**：每核的 SPAD staging 布局（tile 私有 128 字、bank 分布）留给 S1 的
   `XferPlan`/`cgracc.layout` 联合表达；`access_matrix` 目前只是访问表雏形。
3. **没有 per-op 的带宽/启动开销量化**：路线图 S2 的 Roofline 需要把 `xfer.py` 的
   `XferCost`（single/burst 实测标定）接进 `ddr_in/out` 与 `launch_cycles`。
4. **无自动缓冲生命周期分配**：`peak_spad_words` 只是按拓扑序模拟；真正的 buffer allocation /
   lifetime（DDR+SPAD 统一）是 S1 的核心交付。
5. 下一步：在 `Workload` 图上实现 **S1 全局放置与搬运编排**（跨 kernel 预取、双缓冲 ping-pong、
   缓冲复用，输出到 hostgen/DMA 描述符），并让 `xfer.py` 的代价模型接管生成（CB-01/CB-02）。
