# P0 执行计划与验收标准（2026-12-24）

> **P0 一句话**：不改 RTL、不跑整链性能，先建立"**三本账 + 四级阶梯 + 四份契约 + 一个 E0 复现入口**"，让后续每加一个算子、每跑一次评估，都能被量化追踪。
>
> **P0 完成的唯一标准**：你在仓库根目录运行 `bash tools/p0_accept.sh`，看到 `P0 RESULT: PASS (7/7)`；并且 `docs/history/P0-ACCEPTANCE.md` 能为每一条 PASS 给出证据路径。

---

## 0. P0 不做什么（防止跑偏）

- ❌ 不改 RTL / 微码 / 内核代码
- ❌ 不新增算子加速
- ❌ 不跑 E2/E3/E4 性能评估
- ❌ 不出任何加速比、pJ/bit、端到端性能数字
- ❌ 不改现有 benchmark 的行为（只加标签、索引和工具）

> P0 的产出全部是**文档、YAML、脚本、索引**。`git diff --stat` 中不应出现 `GPCP_RTL/rtl/`、`GPCP_RTL/sw/soc/gen/` 等 RTL/微码路径。

---

## 1. 工作包与交付物

### P0.1｜算子覆盖账本（Coverage Ledger）

**任务**
1. 解析现有 profile/日志，建立 NR 1 PRB、WiFi 11be、LTE Turbo 三个 workload 的 stage/operator 清单。
2. 每个算子填：`cpu_cycles`、`share`、`accel_status`、`precision`、`plan_phase`、`target_cycles`、`evidence`。
3. 写 `coverage_ledger.json`（机器可读）+ `COVERAGE-LEDGER.md`（人读）。
4. 校验每个 workload 的 `share` 之和 = 1.00 ± 0.05（net baseband 口径）。

**交付物**
- `docs/coverage_ledger.json`
- `docs/history/COVERAGE-LEDGER.md`

**验收命令**
```bash
python3 tools/check_coverage_ledger.py
```
输出：三个 workload 的 stage 数、覆盖率初值、share 和校验、缺失字段清单。

**完成判据**
- 3 个 workload 全部有账本；
- 每个 workload 的 stage 覆盖率 100%；
- `share` 之和在 1.00 ± 0.05；
- 每条记录字段完整（7 个字段非空）。

---

### P0.2｜评估阶梯标签（Bench Ladder）

**任务**
1. 扫描所有 `run-*` 目标（`GPCP_RTL/sim/soc/Makefile`、`GPCP_RTL/Makefile`、脚本等）。
2. 给每个目标打 **E0/E1/E2/E3/E4** 标签，写 runtime 预算和确定性检查方式。
3. 输出 `BENCH-LADDER.md` + `bench_ladder.yaml`。

**交付物**
- `docs/bench_ladder.yaml`
- `docs/BENCH-LADDER.md`

**验收命令**
```bash
python3 tools/check_bench_ladder.py
```
输出：目标总数、已分类数、未分类清单、各级数量。

**完成判据**
- `run-*` 目标 100% 有级别标签；
- 每个目标有 runtime 预算；
- E0 目标总 runtime <10 min；
- 无 "unknown" 或空标签。

---

### P0.3｜四份契约（Contracts）

**任务**
1. `docs/contracts/arch.yaml`：tiles、每 tile SPAD 字数、IMEM、指令格式、描述符、时钟域。
2. `docs/contracts/abi.md`：内核输入/输出/常量/标量参数/对齐/字节序。
3. `docs/contracts/bench.md`：结果字定义、golden 来源、workload schema、E0–E4 标注规则。
4. `docs/contracts/compiler.md`：cgracc 支持的 C 子集、blocker 分类、产物格式。
5. 写 `tools/check_contracts.py`：校验四份契约存在、版本号、关键字段与 RTL/代码一致。

**交付物**
- `docs/contracts/arch.yaml`
- `docs/contracts/abi.md`
- `docs/contracts/bench.md`
- `docs/contracts/compiler.md`
- `tools/check_contracts.py`

**验收命令**
```bash
python3 tools/check_contracts.py
```
输出：四份契约的版本、字段完整性、与 `cgra_pkg.sv` / `hostgen.py` 的一致性检查。

**完成判据**
- 四份契约 v0.1.0 齐全；
- `arch.yaml` 的 tile 数、SPAD 字数、IMEM 深度与 RTL 参数一致；
- `abi.md` 覆盖所有内核参数类型；
- `bench.md` 与现有结果契约字段一致；
- `compiler.md` 列出 `probe_catalog.py` 的全部 blocker 分类。

---

### P0.4｜真相表（TRUTH）

**任务**
1. 把现有主指标统一到 `docs/TRUTH.md`：架构 / 性能 / 覆盖 / PPA 四段。
2. 每条数字带：工作点、值、单位、**评估级别**、commit、命令、日志路径。
3. 标注 stale 数字（README §7.0 旧口径、master-roadmap 旧结论）。
4. 写 `tools/check_truth.py`：检查每条记录字段完整、无重复冲突主指标。

**交付物**
- `docs/TRUTH.md`
- `tools/check_truth.py`

**验收命令**
```bash
python3 tools/check_truth.py
```
输出：记录数、缺失字段数、冲突数、stale 条目数。

**完成判据**
- 每条记录 9 个字段齐全（含评估级别）；
- 主指标无冲突（同一工作点只有一个值）；
- 所有旧数字有 `stale` 标记或已删除。

---

### P0.5｜E0 复现入口

**任务**
1. 写 `tools/reproduce_level.py --level E0`：串行/并行跑所有 E0 目标，汇总 PASS/FAIL。
2. E0 目标包括：`run-wlbench-tiled-ops`、`run-wlbench-ldpc-layers`、`run-wifi-kernels` 等（按 P0.2 标签）。
3. 输出 JSON + Markdown 摘要；失败时非零退出。
4. 目标：E0 总 runtime <10 min（可用并行/缓存）。

**交付物**
- `tools/reproduce_level.py`
- `docs/reports/E0-SUMMARY.md`（运行后生成）

**验收命令**
```bash
python3 tools/reproduce_level.py --level E0
```
输出：每个 E0 目标的 PASS/FAIL、耗时、日志路径、总结果。

**完成判据**
- 所有 E0 目标 PASS；
- 总 runtime <10 min；
- 失败时退出码非零；
- 结果写进 `E0-summary.md`。

---

### P0.6｜三轨看板（Three Track）

**任务**
1. 记录 H/C/B 现状：H2 / C0 / B1–B2。
2. 列出差距（H2−C0=2 级，违反"最多领先一级"）。
3. 给出 P1 的三轨目标与下一步动作。
4. 一页图或一页表，放进 `docs/THREE-TRACK.md`。

**交付物**
- `docs/THREE-TRACK.md`

**验收命令**
```bash
python3 tools/check_three_track.py
```
输出：三轨级别、差距、是否违反规则、P1 目标。

**完成判据**
- 三轨级别有证据链接；
- 差距计算正确；
- P1 目标明确（C0→C1，B1→B2）。

---

### P0.7｜验收包与基线 tag

**任务**
1. 写 `tools/p0_accept.sh`：串行调用 P0.1–P0.6 的检查脚本，输出统一 PASS/FAIL 表。
2. 写 `docs/history/P0-ACCEPTANCE.md`：每条 PASS 的证据路径（日志/文件/命令）。
3. 打 tag `baseline-2026-12-24`；确认 `git status` 干净。
4. 确认 `git diff --stat` 无 RTL/微码改动。

**交付物**
- `tools/p0_accept.sh`
- `docs/history/P0-ACCEPTANCE.md`
- git tag `baseline-2026-12-24`

**验收命令**
```bash
bash tools/p0_accept.sh
```

**完成判据**
- 输出 `P0 RESULT: PASS (7/7)`；
- 每条 PASS 有证据路径；
- tag 存在；
- 无 RTL 改动。

---

## 2. 你怎么知道我做得怎么样（三级视图）

### 视图 1：进度表（每天/每个工作包更新）

`docs/history/P0-STATUS.md`：

| 工作包 | 状态 | 开始 | 完成 | 证据 | 备注 |
|---|---|---|---|---|---|
| P0.1 覆盖账本 | ⏳ / ✅ / ❌ | | | | |
| P0.2 评估阶梯 | | | | | |
| P0.3 四份契约 | | | | | |
| P0.4 真相表 | | | | | |
| P0.5 E0 入口 | | | | | |
| P0.6 三轨看板 | | | | | |
| P0.7 验收包 | | | | | |

> 你可以只看这一张表判断进度；状态只有三种：⏳ 进行中、✅ 完成、❌ 阻塞（必须写原因）。

### 视图 2：一条命令（不用信我的自述）

```bash
bash tools/p0_accept.sh
```

预期输出：

```text
[PASS] P0.1 coverage ledger: 3 workloads, 100% stages, shares sum 1.00±0.05
[PASS] P0.2 bench ladder: 100% run-* tagged, no unknown
[PASS] P0.3 contracts: 4 files, check_contracts PASS
[PASS] P0.4 TRUTH: N records, 100% with command+log+level, 0 conflicts
[PASS] P0.5 E0: X tests, all pass, runtime < 10 min
[PASS] P0.6 three-track: H2/C0/B1-B2, gap 2, P1 target set
[PASS] P0.7 baseline: tag exists, clean tree, no RTL diff

P0 RESULT: PASS (7/7)
```

只要有任意一项 FAIL，P0 就不算完成——**没有"部分完成"**。

### 视图 3：证据索引（我想证明什么，你能查到）

`docs/history/P0-ACCEPTANCE.md`：

| 检查项 | 结果 | 证据路径 | 复现命令 |
|---|---|---|---|
| P0.1 | PASS | `docs/coverage_ledger.yaml`, `logs/p0/coverage_check.log` | `python3 tools/check_coverage_ledger.py` |
| … | … | … | … |

每条 PASS 都能点开对应文件/日志；你可以抽查任意一条。

---

## 3. 每个工作包的汇报格式（我会这样向你汇报）

每完成一个工作包，我会发一条：

```text
P0.x <名称> — DONE
- 改动：<文件列表>
- 验证：<命令> → <结果>
- 证据：<日志路径>
- 遗留：<无 / 列表>
- 下一步：P0.y
```

如果卡住：

```text
P0.x <名称> — BLOCKED
- 原因：<具体>
- 已尝试：<1/2/3>
- 需要你决定：<问题>
```

---

## 4. 质量评分（如果你想给我打分）

| 维度 | 权重 | 满分标准 | 怎么查 |
|---|---:|---|---|
| 完整性 | 30% | 三本账 100% stage 覆盖；bench ladder 100% 目标分类 | `p0_accept.sh` |
| 可追溯性 | 30% | 100% 数字有 commit+命令+日志+级别 | `check_truth.py` |
| 可复现性 | 20% | E0 一条命令 <10 min 全绿 | `reproduce_level.py --level E0` |
| 零副作用 | 10% | 无 RTL/微码改动 | `git diff --stat` |
| 文档可读性 | 10% | 新人 30 分钟看懂账本/阶梯/契约 | 你抽查 |

**P0 通过线：完整性、可追溯性、可复现性三项必须 100%，否则即使总分高也算 FAIL。**

---

## 5. 顺序与预计

| 顺序 | 工作包 | 预计 | 依赖 |
|---|---|---:|---|
| 1 | P0.1 覆盖账本 | 3–4 天 | 现有 profile/日志 |
| 2 | P0.2 评估阶梯 | 2–3 天 | Makefile/脚本清单 |
| 3 | P0.3 四份契约 | 3–4 天 | RTL 参数/hostgen |
| 4 | P0.4 真相表 | 2 天 | P0.1/P0.2 |
| 5 | P0.5 E0 入口 | 3–4 天 | P0.2 |
| 6 | P0.6 三轨看板 | 1–2 天 | P0.1–P0.5 |
| 7 | P0.7 验收包 | 1 天 | 全部 |

合计约 **2–3 周**（按 AI 可并行估计，以出口条件为准）。

---

> **最后一句**：P0 不是"写一堆文档"，而是把后续所有性能结论的地基打牢。P0 结束后，你随时可以问"现在 coverage 多少、下一个该做哪个算子、为什么"，答案都在账本里。
