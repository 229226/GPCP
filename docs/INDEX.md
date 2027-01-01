# GPCP 文档索引（2026-12-31 重排）

> 要查某类信息，先看这一页。当前态文档在 `docs/` 根与 `docs/reports/` 根；
> 历史资产（P0–P4 报告/日志/数据、旧调研/快照）已归档 `docs/history/{reports,logs,data}/`（原文件名不改）。
> 文件规则见 `AGENTS.md` §6，审计器 `tools/check_layout.py --refs --strict`。

## 0. 入口（最常看）

| 想了解 | 文件 |
|---|---|
| **进度面板（四段 + 双口径 + 5 项利用率）** | `docs/PROGRESS-PANEL.md` |
| 项目状态一页纸 / 主指标唯一真相源 | `docs/STATUS.md` / `docs/TRUTH.md` |
| 对外门面 | `README.md`（English）/ `README.zh-CN.md`（中文）/ `CHANGELOG.md` |
| 开源门面改造记录（2026-12-31） | `docs/reports/OSS-2026-12-31.md` |
| AI 规则（唯一权威源） | `AGENTS.md` |

## 1. 计划、账本与路线

| 想了解 | 文件 |
|---|---|
| 开发路线（v3.1 骨架 + 执行状态） | `docs/DEVELOPMENT-PLAN-2027.md` |
| 算子下沉固定迭代流程（SOP） | `docs/DEV-ITERATION-FLOW.md` |
| 性能瓶颈判定方法（硬件天花板 vs 编译器到顶） | `docs/PERF-BOTTLENECK-METHODOLOGY.md` |
| 编译器优先路线图（C0–C4 搬运 IR/代价模型/规划器） | `docs/reports/COMPILER-ROADMAP.md` |
| SoC 级编译器路线图（S0–S6 全程序数据流与资源编排） | `docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md` |
| 编译器能力缺口 / 手写兜底账本（CB-01…） | `docs/reports/COMPILER-BACKLOG.md` |
| CGRA 编译器功能调研（G1–G8 缺口） | `docs/reports/COMPILER-SURVEY-2026-12-31.md` |
| 技术债账本（结构化 + 自动生成 md） | `docs/reports/TECH-DEBT.json` / `docs/reports/TECH-DEBT.md` |
| 硬件决策队列（H-xx，待批 RTL） | `docs/reports/PENDING-HW-DECISIONS.md` |
| 整链基准（双口径 + 利用率） | `docs/reports/CHAIN-LEVEL-BASELINE.md` |
| 历史轮次状态 | `docs/reports/NIGHT-RUN-STATE.md` |
| 大文件产物登记 | `docs/reports/ARTIFACT-LEDGER.md` |

## 2. 当前系列报告（`docs/reports/` 根）

| 系列 | 报告 |
|---|---|
| SoC 级编译器 S0–S6 | `S0-WORKLOAD-GRAPH-IR.md` `S1-MEMPLAN.md` `S1.2-XFER-GEN.md` `S1.3-XFER-GEN-STAGE1-COST.md` `S1.4-MEMPLAN-GEN-KERNEL-MODEL.md` `S2-COST-PARTITION.md` `S3-SOC-SCHED.md` `S3.1-VITERBI-ASYNC-SCHED.md` `S4-RUNTIME-DESC.md` `S5-DSE.md` `S6-VERIFY-LOOP.md` |
| S6 校准与门禁 | `S6-CALIBRATION-REPORT.md` `S6-GATES.md`（`data/S6-calibration-report.json` `data/S6-gates.json`） |
| 编译器/工具 C4–C17 | `C4-FFT4096-BURST.md` `C5-VITERBI-LANES.md` `C6-LDPC-POST-BURST.md` `C7-RG-DISPATCH.md` `C8-H06-DSTBASE.md` `C9-NR-TXF-GLUE.md` `C9b-NR-TXOUT-SLOWDOWN.md` `C9c-NR-STORE-COALESCE.md` `C9d-B-MMIO-SPAD.md` `C10-SCRATCH-DMA.md` `C11-NR-FFT64-DECOMPOSE.md` `C12-H07-TILES-BURST.md` `C12b-FOLLOWUP-EVAL.md` `C12b-CALIBRATION-REPORT.md` `C12c-LTE-TURBO-DECOMPOSE.md` `C12d-LTE-TURBO-LLR-FEAS.md` `C13a-TURBO-LLR-SINK.md` `C13b-TURBO-FASTDRV.md` `C14-FNPROF-TB.md` `C15-AUTO-PANEL.md` `C16-PROF-AUTO.md` `C17-WIFI-WIN-AUTO.md` |
| 各轮门禁摘要 | `C4-GATES.md` `C5-GATES.md` `C6-GATES.md` `C7-GATES.md`（`data/C*-gates.json`、`logs/C*-*.log`） |
| E0 验收摘要 | `E0-SUMMARY.md`（`data/E0-summary.json`、`logs/E0-*.log`） |

## 3. 指标、覆盖与评估

| 想了解 | 文件 |
|---|---|
| 主指标唯一真相源 | `docs/TRUTH.md` |
| 算子覆盖账本 | `docs/history/COVERAGE-LEDGER.md` / `docs/coverage_ledger.json` |
| 评估阶梯（E0–E4 标签） | `docs/BENCH-LADDER.md` / `docs/bench_ladder.yaml` |
| 三轨成熟度 | `docs/THREE-TRACK.md` / `docs/three_track.json` |
| 覆盖矩阵 | `docs/coverage_matrix.yaml` / `docs/history/COVERAGE-MATRIX-P4.md` / `GPCP_RTL/docs/generality-matrix.md` |
| 校准（回灌生成物） | `cgracc/configs/calibration.json` / `cgracc/cgracc/calibrate.py` |

## 4. 架构与契约（`docs/contracts/`）

| 想了解 | 文件 |
|---|---|
| 契约总览 | `docs/contracts/README.md` |
| tiled 架构契约（几何/ISA/微任务/描述符） | `docs/contracts/arch.yaml` |
| 主机 ↔ 内核 ABI | `docs/contracts/abi.md` |
| benchmark / 结果字契约 | `docs/contracts/bench.md` |
| 编译器（cgracc）契约 | `docs/contracts/compiler.md` |
| 统一门禁计划（bit-exact + A/B + PPA） | `docs/contracts/gate-plan.json` |

## 5. 历史归档（`docs/history/`）

| 目录 | 内容 |
|---|---|
| `docs/history/` 根 | 历史阶段计划/状态/快照（`P0-*` `P1-*` `P2-*` `P3-*` `P4-STATUS.md` `COVERAGE-MATRIX-P1.md` `README-LEGACY-2026-12-31.md` 等）与旧调研（`CGRA-FFT-SURVEY.md` `THREE-TRACK-P1.md` `COVERAGE-MATRIX-P4.md`） |
| `docs/history/reports/` | P0–P4 历史报告（如 `P4.6-WIFI-TILED.md`、`P4.47-OPERATOR-GRANULARITY.md`、`P4.69-DDR-M-FULL-PROFILE.md`、`P4.72-AGU-BUS-BUSY-METRIC.md`、`P4.73-COMPILER-XFER-PLANNER.md`；106 份） |
| `docs/history/logs/` | 历史门禁/实验日志（与 reports/data 同 `<系列>-<主题>` 命名） |
| `docs/history/data/` | 历史数据 / dump / 统计 |

- 查历史：按系列号找 `docs/history/reports/<系列>-*.md`；对应日志/数据在 `docs/history/{logs,data}/` 同名文件。
- 历史报告内部互引保持归档当年原样（原路径不再有效）；当前态文档已全部改指归档路径。
- 迁移记录（2026-12-31）：`docs/history/reports/` 106 份、`docs/history/logs/` 216 份、`docs/history/data/` 88 份；另 `CGRA-FFT-SURVEY.md` `COVERAGE-MATRIX-P4.md` `THREE-TRACK-P1.md` 移入 `docs/history/` 根。

## 6. 证据数据（当前系列）

- `docs/reports/logs/`：当前系列门禁/测试日志（`C4-*.log` `C5-*.log` `C6-*.log` `C7-*.log` `S6-*.log` `E0-*.log`）。
- `docs/reports/data/`：当前系列结果与 dump（`C4-gates.json`、`C7-wifi-win*-dump.txt`、`S6-gates.json` 等）。
- `docs/reports/traces/`：DDR4-3200 事务 trace / replay dump（M 档口径）。

## 7. 常用命令

```bash
python3 tools/check_layout.py --refs --strict   # 文件组织 + 引用审计（须 0/0/0）
python3 tools/check_contracts.py                # 契约检查
python3 -m cgracc.techdebt --check --strict     # 技术债账本
python3 -m cgracc.calibrate apply --check       # 校准回灌一致性
python3 -m pytest tests -q                      # cgracc 全量单测（cgracc/ 目录内）
```
