# GPCP —— AI 开发规则（唯一权威源）

> 生效：2026-12-29；精简并重新编号：2026-12-31（按用户决定删除过时规则，保留「编译器优先」）；优先级重排：2027-01-01。
> 本文件是本项目**所有 AI 规则的唯一权威源**；冲突时以本文件为准；**修改本文件须经用户明确同意**。
> `README.md` 只保留项目简介/资产角色/工具快查/基线事实；其它文档只放事实与状态。
>
> **优先顺序（2027-01-01 定）**：节号越小越优先——
> §1 编译器优先 > §2 仿真专用 RTL 结构 > §3 自动化优先 > §4 协作澄清 > §5 面板与文档 > §6 文件与目录组织规范 > §7 规则权威与修订。
> 同节内条款按列序；跨节冲突时高优先节优先；不可逆/高代价动作仍须先按 §4 征求用户确认；修订本文件按 §7。
>
> **节号对照（2027-01-01 重排）**：原 §2→§5、原 §3→§7、原 §4→§4（不变）、原 §5→§6、原 §6→§2、原 §7→§3；§1 不变。
> 已删除（2026-12-31）：原 §1 平台职责（R1–R6）、§2 算子下沉规则、§3 量化指标白名单与口径、
> §4 循环优化流程（§4.1 硬件决策等）、§6 产物生命周期与仓库卫生（D1–D8）；条文见 git 历史（提交 `a676cd6` 及之前）。

---

## 1. 编译器优先（Compiler-First，用户 2026-12-29 定）

**总则**：每轮选定优化点后，先问「这个优化能否做成编译器能力」；**能则必须优先改造编译器**（`cgracc` 及其生成链：frontend / lowering / sched / emit / hostgen，含 `proto/emit.py` 的 plan 生成），**不得在 `wlbench_cgra/core` 手写一次性特例来绕过**。编译器生成的搬运/布局方案自动复用、可复现、可对账；手写只作编译器当前无法表达时的临时兜底，且必须留下迁移路径。

**判定（按序问；任一为「是」即走编译器路线）**：

1. 优化对象是**可复用的搬运 / 布局 / 分块 / 调度模式**（如 gather/scatter lane 表与 burst 形态、双 bank 拆分、tile 划分、批次与重叠、host 桩参数），而不是一次性首装/调试开销？
2. 目标行为能在 `cgracc` 现有 IR/lowering 中表达，或可通过新增 IR/分析/pass 表达（数据布局、访问描述符、tiling、burst 选择），并由 hostgen 自动生成对应 host 桩/驱动片段？
3. 方案能泛化到同类算子（held-out 或覆盖矩阵至少 2 个用例），而不只是当前单点？

- **是** → 改编译器：新增/扩展 pass 或 IR，重 emit 全量生成物，驱动层不再手写该参数；报告记录「编译器能力项」。
- **否** → 允许手写兜底，但必须在代码注释与报告里写明：编译器缺的具体能力（缺哪层：IR / 分析 / pass / hostgen）、为何本轮不做、迁移触发条件；并登记到 `docs/reports/COMPILER-BACKLOG.md`。

**编译器改动交付物（缺一不可）**：

- 改动层与 IR 说明（frontend / lowering / sched / emit / hostgen；新参数、新指令或新布局语义）
- 生成物 diff（`kernels.h` / `host_stubs.c` / `manifest.json` / 分区表；held-out 与覆盖矩阵变化）
- 功能证据：该链 bit-exact 门禁 + 编译产物 VP 功能对账（改微码/桩/生成物必须重跑）
- 性能证据：RTL 同二进制 A/B，报拍数/利用率变化
- 复用证据：同一改动至少在 1 个其它用例生效（或明确说明只对单点生效的原因）
- 涉及 RTL/硬件架构变更（面积/fmax/时序、SPAD/AGU/DMA/阵列规模、bit-exact 契约等）时，先经用户确认

**手写兜底的临时性**：

- 手写特例必须带注释 `/* COMPILER-FIRST-TODO: <缺的编译器能力> */`；
- 下一轮同类优化点之前先迁进编译器；连续 2 轮未迁移须在面板 §3 列出未迁移项与原因；
- 禁止在 `wlbench_cgra` 里复制粘贴多份同构 lane 表/参数（应做编译器模板或至少参数化生成器）。

**度量与记录（每轮面板 §3 必填）**：

- 本轮编译器改动（pass / 能力 / 生成物）；
- 编译器自动生成 vs 手写的搬运方案数（或手写驱动净行数变化）；
- held-out 成功率（基线 35/48 = 72.9%）与 tiled emit 核数（基线 62，C5 新增 `wl_tslice_viterbi_acs_b1`）；
- 手写兜底项与未迁移原因。

---

## 2. 仿真专用 RTL 结构（用户 2027-01-01 定）

- **范围**：仅用于仿真/调试观测、实际芯片不需要的 RTL 结构——性能计数器、trace/DPI 钩子、调试/观测端口、debug 窗口、仿真探针等。
- **必须宏屏蔽**：这类结构必须以宏包裹，使综合时被忽略、不进入综合网表：
  - 通用：`` `ifndef SYNTHESIS `` … `` `endif ``（综合脚本统一传 `-DSYNTHESIS`，见 `GPCP_RTL/syn/*_syn.tcl`）；
  - 已在综合顶层内的性能计数器沿用现有 `` `ifndef PERF_DISABLE ``（tiled 综合 tcl 传 `-DPERF_DISABLE`）；新增同类结构须同样可被综合宏关闭。
- **放置**：仅仿真的观测端口/逻辑放在综合顶层之外（如 `gpcp_soc.sv`）并同样受宏保护；不得让仅仿真的结构以无宏保护形态进入综合顶层（如 `cgra_top_tiled`）。
- **验证与记录**：改动只在上述宏保护范围内时（综合顶层未动）视为仿真/工具改动，PPA 不变，但仍须给仿真证据（与改前 dump 逐字节一致，或说明差异）；若改动触及综合顶层或未被宏屏蔽，按 RTL 改动重跑综合 + OpenSTA 门禁（面积 ≤+5%、fmax ≥500MHz）。

---

## 3. 自动化优先（用户 2027-01-01 定）

- **原则**：能用程序自动化的地方尽量用程序自动化，避免人工手抄/手填；典型反例——面板结果的提取长期靠人从 dump/日志手抄进 `PROGRESS-PANEL.md`（C14 前的状态）。
- **范围**：可重复、规则确定的数据提取、解析、对账、汇总、表格生成、校验（面板/报告/账本数值、门禁产物整理、生成物同步、性能计数归因等），一律用脚本/工具实现并入库（位置按 §6，运行输出走 `docs/reports/{data,logs}/` 或 `tmp/`）。
- **交付要求**：新增或变更某类流程时，同步交付对应自动化脚本 + 用法说明（docstring/报告），并在报告中用该脚本产出数值；数值型表格至少可由脚本重新生成或自动校验，避免口径漂移。
- **临时手工兜底**：一次性手工/临时命令仅允许作为短期兜底，须注明来源命令与迁移触发条件，下一轮同类任务前迁成脚本；不得把一次性手工固化为常态流程。

---

## 4. 协作澄清（用户 2026-12-30 定）

- **有什么不懂的先问用户**：需求有歧义、术语/口径不明、多个合理方案、缺少关键输入（数据/配置/外部条件）、或执行中发现前提不成立/与规则冲突时，**先问清楚再动手，不得自行猜测或硬做**。
- **提问方式**：写清现状与证据 → 给出候选项及各自影响（有推荐则标「推荐」）→ 一次问清；用户答复前不做不可逆或高代价动作（改 RTL/契约、重跑长门禁、删文件、批量改动）。
- **先自查再问**：能从仓库/文档/实测确认的事实先自查（读文档与代码、跑校验、查证据）；确认后仍不确定再问。**禁止凭猜测补全用户意图**；自查清楚了就按规则闭环执行，不把可自查的事推回给用户。
- **紧急阻塞**（门禁/契约被破坏等）：可先做只读排查与止损（如回退未提交改动），再向用户报告并请确认下一步。

---

## 5. 面板与文档

- 面板以文档维护：`docs/PROGRESS-PANEL.md`，四段结构（循环优化状态 / 整链 / 最大可优化点 / 本轮状态），数值一律表格；未采集写「未采集」，禁止估算。
- 对话回复**只留一行面板指针**，不重复粘贴大表；答疑类回复可给结论表，末尾仍附指针。
- 状态与基准文件：整链基准 `docs/reports/CHAIN-LEVEL-BASELINE.md`；硬件决策队列 `docs/reports/PENDING-HW-DECISIONS.md`；技术债 `docs/reports/TECH-DEBT.md`；历史轮次状态 `docs/reports/NIGHT-RUN-STATE.md`。
- 文档放置与命名遵循 §6：`docs/` 根为当前态（含 `docs/PROGRESS-PANEL.md`）/契约/索引；`docs/reports/` 根只放活跃账本 + 当前系列报告（S*/C*/COMPILER-*/OSS-*/E0-*）；`docs/reports/{logs,data,traces}/` 只放当前系列日志/数据/trace；历史阶段资产（P0–P4 报告/日志/数据、旧调研与快照）归档 `docs/history/{reports,logs,data}/`（保留原文件名不改）。
- **提交节奏（用户 2026-12-31 定）**：git 提交以「明显进步」为单位——一轮优化/修复/能力收尾（门禁与校验通过）后提交一次；探针、只读分析、文档小修等中间态**不单独提交**（暂存或并入当轮收尾提交）；历史轮次沉淀（`NIGHT-RUN-STATE.md` 轮次表、工作日志）随当轮收尾提交一并入库；推送可在多次提交后批量补推，不以推送为提交触发条件。

---

## 6. 文件与目录组织规范（所有类型文件，用户 2026-12-30 定）

> 适用于仓库内**所有文件**：文档、报告、数据、日志、脚本、代码、生成物、临时文件。
> 判定器：`python3 tools/check_layout.py --refs --strict`（结构规则 + 当前态文档 `docs/...` 引用断链；0 error 0 warning 才通过）。
> 历史资产已归档 `docs/history/{reports,logs,data}/`（2026-12-31 彻底归档：P0–P4 历史报告/日志/数据与旧调研移入，原文件名不改）；**新增一律按本节**。

### 6.1 顶层职责（根目录不得散落文件）

| 目录 | 放什么 | 不放什么 |
|---|---|---|
| `GPCP_RTL/` | RTL / 固件 / 仿真 / 综合 / target 插件及其 `docs/` | 仓库级脚本（→`tools/`）、阶段报告（→`docs/reports/`） |
| `cgracc/` | 编译器包（`cgracc/` 内 snake_case 模块）、单测（`tests/`）、配置 `configs/`、工作负载 `workloads/` | 生成缓存（`build/` 忽略） |
| `wlbench_cgra/`、`wlbench/`、`vp/` | 负载内核 / 载具 / 参考模型及其 `docs/` | — |
| `tools/` | 仓库级脚本（校验 `check_*.py`、A/B、生成器、门禁 `gate_template.py`、布局审计 `check_layout.py`）；可按主题建子目录（先例 `tools/ddr/`） | 一次性实验（→`tmp/`） |
| `.github/` | GitHub 门户文件：`workflows/`（CI）、`ISSUE_TEMPLATE/`、PR 模板 | 项目源码/文档 |
| `docs/` | 文档树（见 §6.2） | 构建/缓存 |
| `tmp/` | 一次性实验、临时构建/采集（`.gitignore`）；命名 `<轮次>_<主题>.*`；>24h 未访问清理 | 证据（门禁日志/报告不放此处） |
| `archive/` | 只读历史归档（`.gitignore`） | 活跃文件 |

- 根目录只允许 `README.md`、`README.zh-CN.md`、`AGENTS.md`、`.gitignore`、`.gitattributes`、`LICENSE`、`CONTRIBUTING.md`、`CODE_OF_CONDUCT.md`、`SECURITY.md`、`CHANGELOG.md`（开源门户文件；放新根文件须先修订本节与 `tools/check_layout.py` 的 `ROOT_FILES`）。
- 行尾与生成物标注由 `.gitattributes` 统一：`* text=auto eol=lf`；生成物（`wl_tslice_gen.inc`、`s3_viterbi_step.h`、`rtdesc_wifi_ldpc.h`、`GPCP_RTL/sw/soc/gen/*` 等）标 `linguist-generated=true`。
- 生成物/缓存不入库（`build*/`、`__pycache__/`、`*.egg-info/`、`.pytest_cache/` 均在 `.gitignore`）；生成物只落在既定生成目录（`build/`、`wlbench_cgra/core/`、`GPCP_RTL/sw/soc/gen/` 等）。

### 6.2 docs 布局与命名

- `docs/` 根 = **当前态**文档：`.md` 文件名**全大写主题**（`INDEX.md` `STATUS.md` `TRUTH.md` `PROGRESS-PANEL.md` `BENCH-LADDER.md` `DEVELOPMENT-PLAN-2027.md` `PERF-BOTTLENECK-METHODOLOGY.md` `DEV-ITERATION-FLOW.md` 等）；配置/数据 `.yaml/.json` 用小写 `snake_case`（`bench_ladder.yaml` `coverage_ledger.json` `coverage_matrix.yaml` `three_track.json`）；子目录只允许 `contracts/`（契约：`abi.md` `bench.md` `compiler.md` `arch.yaml` `gate-plan.json` 等组件名）、`history/`（历史归档：根放历史计划/状态/快照，子目录 `reports/` `logs/` `data/` 平铺归档 P0–P4 报告/日志/数据，允许历史混合大小写，文件名不改）、`reports/`。
- `docs/reports/` 根 = 活跃账本 + 当前系列报告：
  - 报告 `.md`：**全大写主题**，`<系列>-<主题>.md`；只允许当前系列前缀 `S<数字>`（S0–S6）/ `C<数字>`（C4–）/ `COMPILER-*` / `OSS-*` / `E0-*`（版本后缀单小写字母允许：`P4.70b`、`P2.G1a` 仅历史）；禁止下划线/空格/中文、禁止 ≥3 连续小写字母、禁止 `final/final2/new/old/draft` 等模糊词。**历史 P0–P4 报告一律归档 `docs/history/reports/`**（不在 reports 根）。
  - 活跃账本：`NIGHT-RUN-STATE.md`、`COMPILER-BACKLOG.md`、`COMPILER-ROADMAP.md`、`SOC-LEVEL-COMPILER-ROADMAP.md`、`PENDING-HW-DECISIONS.md`、`TECH-DEBT.md`（源数据 `TECH-DEBT.json` 成对同目录）、`CHAIN-LEVEL-BASELINE.md`、`ARTIFACT-LEDGER.md`（大写主题）；进度面板在 `docs/PROGRESS-PANEL.md`。
  - 子目录仅 `data/` `logs/` `traces/`，**其下平铺不再建子目录**；只放当前系列（C*/S*/E0-*）的数据/日志与 DDR trace：
    - `data/`：机器可读结果与证据数据（`*.json` `*.csv` `*.txt` dump/统计、`*synth_stat.txt` `*sta_opensta.log` 类工具输出）；命名 `<系列>-<主题>.<ext>`（系列大写前缀、主题小写连字符，如 `S6-calibration-report.json`、`C7-wifi-win0-dump.txt`）；自动生成的报告型 md 放 `docs/reports/` 根大写命名（如 `S6-CALIBRATION-REPORT.md`），不放 `data/`。
    - `logs/`：运行/门禁/测试日志（`*.log`）；命名 `<系列>-<主题>.log`（`E0-run-isa-v2.log`、`S6-pytest.log`、`C7-wifi-plan.log`）。
    - `traces/`：DDR 原始事务 trace / replay dump（`.trace` 忽略、replay txt 保留），`DDR4_3200_PROFILES.txt` / `DDR4_3200_replay.txt` 风格。
  - 历史日志/数据归档 `docs/history/logs/`、`docs/history/data/`（原文件名不改，不再新增）。
  - E0 专用旧日志子目录（E0-logs）**已删除、不再新建**：E0 日志统一 `docs/reports/logs/E0-<target>.log`，摘要 `docs/reports/data/E0-summary.json` + `docs/reports/E0-SUMMARY.md`（`tools/reproduce_level.py` 按此写，`tools/check_e0_summary.py` 校验）。

### 6.3 文件名通用规则（所有类型）

- 仅 ASCII `[A-Za-z0-9._-]`，无空格/中文；扩展名小写。
- 多词分隔：文档/报告/数据/日志用 `-`（kebab）；代码/脚本/C 符号用 `_`（snake_case）；同一目录内一致。
- 禁止备份/临时/拷贝后缀：`*.bak`、`*~`、`*_old`、`*_tmp`、`*copy*`、`File (1)`；版本靠 `<系列>-...` 或 git 历史，不靠文件名堆 `final2/new`。
- 同名冲突靠规范命名/归档解决，不靠错位存放：旧版根下 TECH-DEBT 已归档 `docs/history/TECH-DEBT-LEGACY-2026-12-25.md`，现行账本 `docs/reports/TECH-DEBT.md`。

### 6.4 代码 / 脚本 / 配置

- 编译器模块 `cgracc/cgracc/*.py` snake_case，入口 `python -m cgracc.<module>`；配置 `cgracc/configs/*.json`（`library.json` `anchors.json` `calibration.json`）；工作负载 `cgracc/workloads/*.json`（小写 snake_case）。
- 仓库脚本 `tools/<topic>_<action>.py|sh`（snake_case；校验器 `check_<topic>.py`、门禁 `gate_template.py`、布局审计 `check_layout.py`）。
- 不在代码目录散落输出（dump/log/json 走 `docs/reports/{data,logs}/` 或 `tmp/`）。

### 6.5 历史归档与执行流程

- 历史资产（P0–P4 报告/日志/数据、旧调研/快照）归档 `docs/history/`（根文件与 `reports/` `logs/` `data/` 子目录），**原文件名不改**、不再新增此类到 `docs/reports/` 根；当前态文档的引用须指向归档后路径（`docs/history/...`）。
- **落盘前**：先判类型（文档/报告/数据/日志/脚本/生成物/临时）→ 按 §6.1–§6.4 选目录与命名。
- **移动/改名**：必须全仓更新引用（`grep` 旧名：文档/脚本/Makefile/测试/索引/生成器文案），重生成受影响生成物，并同步校验器规则。
- **阶段收尾/提交前**：`python3 tools/check_layout.py --refs --strict` 必须 0 error 0 warning（`--refs` 检查当前态文档中 `docs/...` 引用存在；`{json,md}`/`*` 等占位跳过）。

---

## 7. 规则权威与修订

- 本文件是唯一权威规则源；`README.md` 只保留项目简介、资产角色、工具快查、基线事实与进展。
- 用户新增/修改规则时，先更新本文件再执行；自动循环不得自行修改本文件。
