# Benchmark 与结果字契约（Bench & Result Contract）

> **Contract version: 0.3.0**
> 适用：`wlbench_cgra` / `wlbench` / SoC benchmark 的结果区、golden、workload schema 与 E0–E4 标注。
> 唯一权威结果字定义：`wlbench_cgra/include/wlbench.h`（生成物 `wlbench_cgra/docs/result-contract.md` 自动生成，禁止手改）。
> v0.2.0：新增 `run-fft64`（E1）/ `run-wlbench-fft`（E2）两个 FFT 目标；结果字协议不变。

## 1. 评估级别（E0–E4）

| 级别 | 名称 | 规模/时长 | 允许的结论 | 禁止的结论 |
|---|---|---|---|---|
| **E0** | 单元定向向量 | 单核 8–256 字，秒级 | 逐位/容差、blocker | 任何性能结论 |
| **E1** | 块核微基准 | 单算子真实尺寸，秒–分钟 | cycles/word、array_util、run 开销 | 端到端加速比 |
| **E2** | 子系统工作负载 | 位域链/数据面 1 PRB/1 slot，分钟 | 子系统 cycles/bit、A/B、CGRA 占比 | 整链/整机结论 |
| **E3** | 整链 PHY | 完整 PHY 或 WiFi 1 frame，分钟–小时 | 端到端加速比、初步 pJ/bit | 多制式覆盖结论 |
| **E4** | 多制式矩阵/回归套件 | 抽样矩阵/套件，小时–隔夜 | 覆盖矩阵、性能包络、pJ/bit 全表 | 无（注明抽样率） |

每个 `run-*` / `soc-run-*` 目标的具体级别、预算与确定性方式见 `docs/BENCH-LADDER.md` / `docs/bench_ladder.yaml`；`python3 tools/check_bench_ladder.py` 必须 PASS。

## 2. SoC 结果区部署协议

整链 benchmark 的 RESULT_BASE = **`0x81E00000`**（32-bit 字）：

| 偏移 | 字数 | 内容 |
|---|---:|---|
| `[0 .. WL_RESULT_WORDS)` | **309** | wlbench v5 结果字（schema 5） |
| `WL_RESULT_WORDS + 0` | 1 | marker `0x574C4243`（"WLBC"） |
| `WL_RESULT_WORDS + 1` | 1 | slots |
| `WL_RESULT_WORDS + 2` | 1 | seed |
| `WL_RESULT_WORDS + 3` | 1 | 结尾字 `0x600D` |
| `WL_RESULT_WORDS + 4 .. +67` | 64 | CGRA 性能计数器（`perf.h` 索引） |
| `WL_RESULT_WORDS + 68/+69` | 2 | `minstret` 低/高 |
| `WL_RESULT_WORDS + 70` | 1 | `cgracc_stub_err`（搬运/装载/启动失败次数） |
| `WL_RESULT_WORDS + 71` | 1 | `cgracc_stub_sat`（量化饱和次数） |

合计 **309 + 72 = 381 个 32-bit 字**；Verilator tb 用 `--nwords 191`（64-bit）覆盖。

**判定铁律**：`cgracc_stub_err == 0`、`cgracc_stub_sat == 0`、结尾字 `0x600D`、header 24 字与 golden 一致；任何反证出现即 FAIL，不能用性能数字抵消。

## 3. wlbench v5 结果字

| 项 | 值 |
|---|---|
| magic | `0x574C4243`（"WLBC"） |
| schema version | **5** |
| 总字数 `WL_RESULT_WORDS` | **309** |
| 头部 `WL_R_HEAD_WORDS` | **24** |
| 数据字段数 | 285 |
| KPI 分区 | offset 24 / 52 字 |
| UE 分区 | offset 76 / 160 字（16 UE × 10 字） |
| PHY 分区 | offset 236 / 16 字 |
| 后续分区 | CLASS / CC / CELL / LAYER（见 `result-contract.md`） |

**按字段类别对账**（`check_wlbench_cgra_chain.py`）：
- `exact`：逐位相等，无容差；
- `perf_work`（如 `fft_ops`、`ldpc_ops`、`phy_ops`）：**不参与功能对账**，只作为工作量归一化输入，允许与 golden 不同；
- 有符号字段按 `int32_t` 解释；`ppm/mdb/milli/mslot` 按 `result-contract.md` 的还原公式处理；`_lo/_hi` 拼 64 位。

## 4. 其他结果契约

| 契约 | 结果字数 | 用途 | 说明 |
|---|---:|---|---|
| **WLKB@1** | 194 | cgracc 块核（CRC 等）经桩在 RTL 上算得对不对 | 5 个 CRC 块核 × 2 次调用；逐字 golden，无容差 |
| **WLLB@1** | 64 | LDPC 单层 compact 核 | 单层 81 拍阵列 + 2D 搬运；逐字 golden |
| **WL v5** | 309 | 整链 PHY / WiFi / NR 场景 | 本文件第 2–3 节 |

所有结果区都按 **little-endian 32-bit word** 解释；结果区写入长度记录在 header `LENGTH` 字段。

## 5. Golden 与确定性

- 整链 golden：`wlbench_cgra/testbench/golden/smoke_s1_seed1.txt`（首行 `#` 注释，`下标 十进制值` 格式）；
- 功能门：header 24 字 + 全部非 `perf_work` 数据字逐字相等；`perf_work` 差异只作诊断；
- 固定 seed（smoke 默认 seed=1）；同一二进制、同一参数重跑必须得到同一 309 字；
- CPU-only 参考路径必须同样写 309 字 + tail 协议，不能用 host 侧估算补位；
- 每个 E0/E1/E2/E3/E4 目标必须给出 `runtime_budget_s` 与 `determinism`，见 `bench_ladder.yaml`。

## 6. Workload schema

每个 workload 至少包含：

```yaml
id: nr_1prb_smoke
level: E3
protocol: NR
params:
  slots: 1
  nr_prb: 1
  ldpc_max_iter: 1
seed: 1
build:
  binary: wlbench_cgra_bm
  result_base: "0x81E00000"
  result_schema: WL_v5
golden: wlbench_cgra/testbench/golden/smoke_s1_seed1.txt
```

约束：
- `level` 必须来自 E0–E4；
- `params` 必须能复现同一 `CONFIG_HASH`（header word 4）；
- `result_schema` 必须是 WL_v5 / WLKB@1 / WLLB@1 之一（或新增并登记）；
- 修改 params/seed 必须重跑 golden 或显式声明 `golden_expectation: regenerate`。

## 7. E0–E4 标注流程

1. 新增或修改一个 `run-*` 目标 → 在 `docs/bench_ladder.yaml` 加组/目标（否则 `check_bench_ladder.py` FAIL）；
2. 写清 `level`、`runtime_budget_s`、`determinism`；
3. 在 `docs/BENCH-LADDER.md` 的对应分组出现（由生成器维护）；
4. 阶段门：P0/P1 只跑 E0/E1；E2 仅 P2 起；E3 必须 P3 覆盖门通过后；E4 仅 P4 矩阵。

## 8. 版本

- 本契约版本 **0.1.0**；`WL_RESULT_VERSION` = **5**；
- `wlbench.h` 的 enum/元数据变更必须同步 `tools/gen_contract.py` 生成物并 bump 本契约；
- 结果字布局变更必须同时更新：`docs/contracts/bench.md`、`docs/BENCH-LADDER.md`、`docs/TRUTH.md`（P0.4）。
