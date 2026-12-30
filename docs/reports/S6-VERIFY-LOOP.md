# S6 — 验证闭环强化：校准回灌 + 预测 vs 实测自动报告 + 门禁模板化 + TECH-DEBT

> 路线图：`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md` §3 S6 / §8 第 14 条。
> 交付：`cgracc/cgracc/calibrate.py`、`cgracc/configs/calibration.json`、
> `cgracc/cgracc/techdebt.py`、`docs/reports/TECH-DEBT.json`（+ 生成 `TECH-DEBT.md`）、
> `tools/gate_template.py` + `docs/contracts/gate-plan.json`、
> 重生成 `wlbench_cgra/core/rtdesc_wifi_ldpc.h` 与 `wlbench_cgra/core/s3_viterbi_step.h`、
> 报告数据 `docs/reports/data/S6-calibration-report.json`、`docs/reports/S6-CALIBRATION-REPORT.md`、
> `docs/reports/data/S6-gates.json`、`docs/reports/S6-GATES.md`。

## 0. 一句话

把 S5 暴露的两个离群预测（S4 `est` 低估 ~34×、Viterbi `prep` 粗估 75×）**回灌进生成物**，
建立「实测 → 校准表 → 拟合/回灌生成物 → 预测 vs 实测报告」闭环（合并锚点 **n=21→23、
MAPE 1.59%→1.47%、max 4.46%、离群 2→0**）；并把 bit-exact / 同二进制 A/B / PPA 三类
门禁收进一份可执行计划（`gate-plan.json` → JSON+Markdown 报告），把「技术债/红区」
做成可校验、可生成、带证据与 CB 链接的账本（12 条，本轮关闭 TD-01/TD-02 两个红区）。

## 1. 验收对照（路线图 S6）

| S6 目标/交付 | 本轮落地 | 证据 |
|---|---|---|
| profile 自动回灌代价模型 | `configs/calibration.json`（rtdesc 9 点 OLS；socsched prep=2）+ `calibrate fit/apply` 重生成 `rtdesc_wifi_ldpc.h`、`s3_viterbi_step.h`（Makefile 规则带 `--calibration`） | §2、`test_s6_calibrate.py` 12 passed |
| 预测 vs 实测自动报告 | `calibrate report`（JSON + Markdown）：校准前后合并 MAPE/max/离群数 + rtdesc 9 点逐项 + 原离群回灌后误差 | §3、`docs/reports/S6-CALIBRATION-REPORT.md` |
| 每阶段 bit-exact + 同二进制 A/B + PPA 门禁模板化 | `tools/gate_template.py` + `docs/contracts/gate-plan.json`：`rtl`（dump exit_code=0x600d + timeout=0 + 可选 checker）/ `ab`（逐字 words + cycles 比）/ `ppa`（面积增长 + fmax + WNS 阈值）；7 门清单；`--only/--dry-run/--replay-existing/--json/--md` | §4、`test_s6_gate_template.py` 9 passed |
| 红区（TECH-DEBT）可追踪 | `docs/reports/TECH-DEBT.json` + `cgracc.techdebt`（字段/枚举/id/closed_by/CB 链接/evidence 校验 → 生成 md）；12 条 = open 10 / closed 2（TD-01、TD-02 本轮关闭） | §5、`test_s6_techdebt.py` 8 passed |
| **验收：预测误差随轮次收敛** | 合并锚点 MAPE 1.59%→1.47%、离群 2→0；rtdesc 9 点 MAPE 97.2%→**0.97%**（max 1.51%）；9-job makespan 预测 304,992→**10,800,429**（实测 10,756,441，**+0.41%**）；Viterbi 150→**2**（实测 2.0，**0%**） | §3 表 |

## 2. 校准回灌（`cgracc/calibrate.py` + `configs/calibration.json`）

### 2.1 校准表（schema 1）

- `rtdesc.wifi_ldpc`：`est(shape, iter) = groups * (a + b*max_iter)`；`points` = S4 门禁
  9 组实测（3 码长 × max_iter 1/2/3）；`fit`（OLS on `meas/groups = a + b*iter`：
  **a=2509.438, b=11245.795** → `a_x10=25094, b_x10=112458`，**MAPE 0.967% / max 1.508%**）；
  `kernel_cycles=353` 仅用于报告里的「未校准对照」。
- `socsched.wifi_viterbi_step`：`op_overrides.prep = 2`（有效 CPU 占用 = 实测净节省
  **2.0 拍/步**，含 `s3_run` 每拍派发开销抵消；`anchor` 指回 `anchors.json` 的
  「viterbi 单拍异步节省/步」行）；`calibrated_op=prep`。
- `revisions`：rev1 基准（anchors n=21 / MAPE 1.59% / max 4.46% / 离群 2）→ rev2 回灌后
  （n=23 / MAPE 1.47% / max 4.46% / 离群 0）；`test_calibration_revisions_record_convergence`
  锁定 `revisions` 与 `build_report` 数值一致，防漂移。

### 2.2 回灌到生成物

**`wlbench_cgra/core/rtdesc_wifi_ldpc.h`**（`python -m cgracc.rtdesc --calibration`）：

- `rd_shape_t` 新增 `est_base_x10 / est_per_iter_x10`（每行 25094 / 112458），
  `est_cycles_per_iter` 保留为「算力下界参考 = groups*kernel_cycles」；
- `rd_job_est` 缺省分支改走校准式：`groups*(est_base_x10 + est_per_iter_x10*iter)/10`
  （整数运算，无浮点；保留旧 fallback 当字段为 0）；
- 未传 `--calibration` 时输出与 S4 旧头逐字一致（向后兼容）。

**`wlbench_cgra/core/s3_viterbi_step.h`**（`python -m cgracc.socsched_gen --calibration`）：

| 项 | 回灌前（S3.1） | 回灌后（S6） |
|---|---:|---:|
| `S3_PRED_MAKESPAN` | 334 | 334 |
| `S3_PRED_SERIAL` | 484 | **336** |
| `S3_PRED_SAVED` | 150 | **2** |
| `s3_steps[]` CPU prep 步 | `[117, 267]` | **`[117, 119]`** |
| 头注释 | — | `校准回灌（S6 configs/calibration.json）：prep: 150 -> 2` |

步骤表执行语义不变（仍 `cgra ACS ASYNC` → `cpu prep` → tail `wait_array`），仅预测
区间/预测值按实测校准；`socsched_gen.apply_op_overrides` 对未知 op 报错。
Makefile 两条生成规则已加 `--calibration configs/calibration.json` 与 `calibration.json`
依赖（改校准表自动重生成）。

CLI：`python -m cgracc.calibrate fit [--write]` / `apply [--check]` / `report [--json --md]`；
`apply --check` 校验提交的生成物与校准表最新一致（单测锁定）。

## 3. 预测 vs 实测自动报告（`calibrate report`）

产物：`docs/reports/data/S6-calibration-report.json`、`docs/reports/S6-CALIBRATION-REPORT.md`
（由 `python3 -m cgracc.calibrate report --json … --md …` 生成）。

### 3.1 收敛（合并锚点）

| 阶段 | 有效锚点 n | MAPE | max abs | 离群(排除) |
|---|---:|---:|---:|---:|
| S1–S5 模型（未回灌） | 21 | 1.59% | 4.46% | 2 |
| **S6 回灌后** | **23** | **1.47%** | 4.46% | **0** |

### 3.2 rtdesc est 回灌（未校准 `groups*353*iter` → 校准式）

未校准 MAPE **97.23%**（9 点全部 −97% 级）→ 校准后 **0.97% / max 1.51%**：

| n | groups | iter | 实测 | 校准预测 | 误差 | 未校准预测 | 未校准误差 |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 648 | 24 | 1 | 335,178 | 330,124 | −1.51% | 8,472 | −97.5% |
| 648 | 24 | 2 | 606,263 | 600,024 | −1.03% | 16,944 | −97.2% |
| 648 | 24 | 3 | 881,894 | 869,923 | −1.36% | 25,416 | −97.1% |
| 1296 | 48 | 1 | 653,608 | 660,249 | +1.02% | 16,944 | −97.4% |
| 1296 | 48 | 2 | 1,203,990 | 1,200,048 | −0.33% | 33,888 | −97.2% |
| 1296 | 48 | 3 | 1,737,513 | 1,739,846 | +0.13% | 50,832 | −97.1% |
| 1944 | 72 | 1 | 979,571 | 990,374 | +1.10% | 25,416 | −97.4% |
| 1944 | 72 | 2 | 1,786,675 | 1,800,072 | +0.75% | 50,832 | −97.2% |
| 1944 | 72 | 3 | 2,571,749 | 2,609,769 | +1.48% | 76,248 | −97.0% |

（整数式截断使 330,124 与 S5 anchors 里的 330,125 差 1 拍，不影响误差结论。）

### 3.3 原两个离群锚点回灌后

| 锚点 | 回灌前预测 | 实测 | 回灌后预测 | 回灌后误差 |
|---|---:|---:|---:|---:|
| viterbi 单拍异步节省/步 | 150 | 2.0 | **2.0** | **0.00%** |
| wifi_ldpc 9-job 批量 makespan_est | 304,992 | 10,756,441 | **10,800,429** | **+0.41%** |

（9-job makespan = 3 码长 × iter 1/2/3 的 `rd_job_est` 之和，单 worker 顺序调度。）

## 4. 门禁模板化（`tools/gate_template.py` + `docs/contracts/gate-plan.json`）

### 4.1 计划与判据

`gate-plan.json`（schema 1）声明 7 门，`gate_template.py` 一条命令出 JSON + Markdown：

| 类 | 判据 |
|---|---|
| `rtl` | 执行 `cmd`（`bash -lc`，`{wsl_root}` 占位）→ 解析 `dump`：`exit_code==0x600d`、`timeout==0`、记录 `cycles`；可选 `checker`（host python + dump）rc==0 |
| `ab` | 两份 dump：前 `words`（默认 309）个 32-bit 结果字逐字相同 + 两边 exit_code=0x600d；输出 `word_diffs/first_diff/cycles_a/b/speedup_b_over_a/指纹`；`mode=same_binary(同 ELF 运行期开关)/same_source(同源宏切换)` |
| `ppa` | 解析 synth 统计（cells + `Chip area for module`）+ STA（`WORST_SLACK`/`Freq(MHz)`）：面积增长 ≤ `max_area_growth_pct`（vs 基线面积）、fmax ≥ `min_fmax_mhz`、WNS ≥ 0 |

门清单：`wifi_11be`、`nr_tiled_smoke`、`lte_pdsch`、`wifi_ldpc`、`wifi_ldpc_rtdesc`（5 个
bit-exact RTL 门）+ `ab_samebin_tiled`（同二进制 A/B）+ `ppa_cgra_top_tiled`（综合 PPA）。
`--only id,...` 子集、`--dry-run`（rtl 只展开命令；ab/ppa 静态照评）、`--tag`、日志落
`docs/reports/logs/S6-gate-<tag>-<id>.log`；任一门 FAIL/ERROR → 退出码 1。

### 4.2 静态门（本轮实测，可立刻复现）

- `ab_samebin_tiled` **PASS**：`same_binary`，309/309 字 0 diff（fp `f4a54ed7764ddf88`），
  cycles **1,345,111（CGRA）vs 7,667,147（CPU）= 5.700×**（= P4.68 NR 门禁 samebin 值）。
- `ppa_cgra_top_tiled` **PASS**：**242,048 cells / 364,492.086 µm² / 529.66 MHz /
  WNS +0.1120 ns**；面积 vs 硬基线 P4.28（361,599.07 µm²）**+0.800% ≤ +5%**，
  vs 上一轮 P4.72（362,723.984 µm²）**+0.487%**；fmax ≥ 500 MHz、WNS ≥ 0。

### 4.3 本轮真实门禁复跑（生成物变更后必须）

两个生成物改动直接相关的门禁经 `gate_template --only <id>` 复跑（日志在
`docs/reports/logs/`）：

| gate | 结果 | 证据（checker 输出 / dump） |
|---|---|---|
| `wifi_ldpc_rtdesc` | **PASS**（`exit_code=0x600d`、`timeout=0`） | `S6-gate-wifi_ldpc_rtdesc.log`：`n_shapes=3 stub_err=0 rt_err=0 sched_jobs=9`、**`makespan_est=10,800,429`**（校准后，与 Python 预测逐位一致）、9/9 用例 `post_diffs=0 cw_diffs=0 it_hw=it_gold`（iter 1/2/3）、magic=0x600d；查表 768 次 / 12,089 拍 = **15.7 拍/次** |
| `wifi_11be` | **PASS**（`exit_code=0x600d`、`timeout=0`） | `S6-gate-wifi_11be.log`：`SIG Viterbi sig_ok=1`、`tiled 解码 syndrome_ok=1 iters=1 data_diffs=0 cw_diffs=0`、`magic=0x600d stub_err=0`、`Viterbi 逐位对拍 sig_cpu_diff=0/42`；整链（tiled LDPC，不含预热）**1,218,248 拍**（= S3.1，s3 步表预测值变更未改运行时行为） |

- **rtdesc 门禁复跑含义**：生成物仅改 `est` 字段与 `rd_job_est`（调度排序/估算），9 个 job
  的 `rd_decode` 结果逐位不变；`makespan_est` 由 S4 的 304,992 变为校准式合计 10,800,429。
  因二进制布局微变，各用例实测 cycles 较 S4 dump 有 ±1~2% 漂移（如 648 iter1
  335,178→331,847、1944 iter1 979,571→970,536，9 例合计 10,756,441→10,750,525，−0.06%）；
  以**新 dump** 对校准式复核：9 点误差 −1.36%~+2.04%（max 2.04% < 5% 门），9-job 合计预测
  10,800,429 vs 实测 10,750,525 = **+0.46%**。校准表 `points` 保留 S4 原始 9 点（来源单一、
  可追溯），不因布局漂移重拟（避免循环追漂移）；TD-03 记录的布局漂移敏感性仍在账本。
- **未本轮重跑的门**：`nr_tiled_smoke` / `lte_pdsch` / `wifi_ldpc`（本轮无相关生成物或 RTL
  改动；命令已在 plan 中，`python3 tools/gate_template.py --only nr_tiled_smoke,lte_pdsch,wifi_ldpc`
  可按需执行；历史 PASS 见 P4.74/P4.75 日志）。
- 汇总报告：`docs/reports/data/S6-gates.json`、`docs/reports/S6-GATES.md`（4 门实跑/复判/静态评估
  `PASS 4 / FAIL 0`；其余 3 门 `--dry-run` 命令已展开校验）。注：门禁 JSON 中 `cycles` 字段
  是 dump 首行**仿真总周期**（含台架加载/CPU 预热；rtdesc 29,519,303、WiFi 2,309,224），
  有效整链/用例拍数以上表 checker 输出为准。

## 5. TECH-DEBT 追踪（`docs/reports/TECH-DEBT.json` + `cgracc/techdebt.py`）

- 校验：schema、`entries` 非空、id `TD-<数字>` 唯一、必填字段、severity/status/area 枚举、
  `closed` 必须有 `closed_by`、`linked_backlog` 的 `CB-xx` 必须存在于
  `docs/reports/COMPILER-BACKLOG.md`、`evidence` 路径必须存在（`--strict` 缺失即 error）；
- 生成：`python3 -m cgracc.techdebt --write` → `docs/reports/TECH-DEBT.md`（统计 + 按严重度
  排序全表 + 闭环记录）；`--check --strict` 校验并确认 md 最新（CI 可挂）；
- 当前：**12 条 — open 10 / closed 2；red 2 / orange 3 / yellow 7**；
  - 本轮关闭红区：**TD-01**（Viterbi prep 150→2）、**TD-02**（rtdesc est 34×→≤1.51%）；
  - open：TD-03（预测最坏 4.46% 贴门）、TD-04（IMEM/SPAD 双缓冲受限，CB-10）、
    TD-05（FFT4096 burst/CB-06）、TD-06（stage1 scatter/CB-08 待 H-06）、
    TD-07（MemPlan 驱动/CB-09）、TD-08（LTE 阶段 I/O 拆分）、TD-09（runtime 单线程）、
    TD-10（lane 表生成外置/CB-11）、TD-11（既有 11 pytest 失败）、TD-12（跨链外推标定）。
- 关联账本 `COMPILER-BACKLOG.md`：CB-12 备注「校准回灌 S6 已接」，新增 **CB-13**
  （编译级 II/在环搜索未接 DSE）。

## 6. 测试与验证

- 新增单测（`cgracc/tests/`）：`test_s6_calibrate.py` **12 passed**、
  `test_s6_gate_template.py` **9 passed**、`test_s6_techdebt.py` **8 passed**；
  既有 `test_s4_rtdesc.py` / `test_s3_socsched.py` 已按 S6 生成物更新（校准头逐字一致 /
  serial 336 / saved 2 / prep [117,119]；未校准模型 150 语义仍保留断言）。
- 全量：`pytest tests -q` **384 passed / 11 failed / 98 subtests**（11 项为 master 既有基线
  失败；S5 355 + S6 新增 29 = 384 全部通过；日志 `docs/reports/logs/S6-pytest.log`）；
  `tools/check_contracts.py` **PASS**（日志 `S6-contracts.log`）。
- 生成物改动仅两处（rtdesc 头 est 校准字段/函数；s3 步表校准预测），RTL 无改动 →
  PPA 沿用 P4.74 数据（模板静态门已校验）。

## 7. 局限与下一步

1. **校准式形态**：rtdesc `est` 用「每组线性」两项式（未含首迭代 ~60k 冷启动项，max 误差
   1.51%）；Viterbi 校准的是「有效 CPU 占用（净节省等价）2 拍/步」，不是物理 CPU 时长
   （C 展开 + `s3_run` 派发开销混在一起），去派发需循环级调度（TD-04/CB-10）。
2. **在环搜索未做**：`calibrate apply` 需人工/脚本触发重生成与门禁复跑，未做成 CI 自动
   「仿真→拟合→回灌」流水线；编译级 knob（II/registers）未进 DSE（CB-13）。
3. **门禁计划需按需执行**：全量 5 个 RTL 门耗时较长（emit + Verilator 仿真），本轮只重跑
   生成物直接相关的两门（见 §4.3）；其余门命令已登记、`--only` 可单独跑。
4. **红区剩余**：TD-03/04/05 三个 orange 仍在（AGU 模型误差贴门、双缓冲受硬件约束、
   FFT4096 burst 规划）；TD-04/06 依赖硬件决策（H-04/H-06/IMEM 分页），已在
   `PENDING-HW-DECISIONS.md` / TECH-DEBT 记录。
5. **S0–S6 路线图收口**：6 大能力均有落地与单测/门禁/报告；后续按 `COMPILER-BACKLOG`
   (CB-13) 与 TECH-DEBT 推进，而非新增阶段。

## 8. 文件清单

| 文件 | 变更 |
|---|---|
| `cgracc/cgracc/calibrate.py` | 新增：校准表 load/save、OLS 拟合、生成物回灌（rtdesc/s3）、预测 vs 实测报告、CLI `fit/apply/report` |
| `cgracc/configs/calibration.json` | 新增：校准表（rtdesc 9 点 + socsched prep=2 + revisions 收敛历史） |
| `cgracc/cgracc/rtdesc.py` | `--calibration` / `load_spec(…, calibration)` / `est_calibration` 字段；生成 `est_base_x10/est_per_iter_x10` 与校准式 `rd_job_est` |
| `cgracc/cgracc/socsched_gen.py` | `--calibration` + `apply_op_overrides` / `match_socsched_calibration` / `emit_header(cal_note=)` |
| `cgracc/cgracc/techdebt.py` | 新增：TECH-DEBT 校验 + Markdown 生成 + CLI `--write/--check` |
| `wlbench_cgra/core/rtdesc_wifi_ldpc.h` | 重生成（校准 est 字段/函数） |
| `wlbench_cgra/core/s3_viterbi_step.h` | 重生成（serial 336 / saved 2 / prep [117,119] / 校准注释） |
| `GPCP_RTL/sw/soc/Makefile` | rtdesc / s3_viterbi_step 生成规则加 `--calibration` + 依赖 |
| `tools/gate_template.py` | 新增：rtl/ab/ppa 统一门禁 runner + JSON/Markdown 报告 |
| `docs/contracts/gate-plan.json` | 新增：7 门门禁计划 |
| `docs/reports/TECH-DEBT.json`、`docs/reports/TECH-DEBT.md` | 新增：账本与生成物（12 条） |
| `cgracc/tests/test_s6_calibrate.py`、`test_s6_gate_template.py`、`test_s6_techdebt.py` | 新增单测（12 + 9 + 8） |
| `cgracc/tests/test_s4_rtdesc.py`、`test_s3_socsched.py` | 按 S6 校准生成物更新断言 |
| `docs/reports/data/S6-calibration-report.json`、`docs/reports/S6-CALIBRATION-REPORT.md`、`docs/reports/data/S6-gates.json`、`docs/reports/S6-GATES.md` | 自动报告数据与报告 |
| `docs/contracts/compiler.md`、`docs/INDEX.md`、`cgracc/README.md`、`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`、`docs/reports/COMPILER-ROADMAP.md`、`docs/reports/COMPILER-BACKLOG.md`（CB-12/CB-13）、`docs/reports/PROGRESS-PANEL.md` | 文档与账本 |
