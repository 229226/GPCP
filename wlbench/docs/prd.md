# wlbench 重构 PRD（简单版）

> **版本指针**：本文是**基线 PRD**（8 PRB / 256 FFT / K=7 卷积码）。
> NR 规模化（满带宽 + LDPC + CB 分割 + 契约 v4）的增量需求与验收 A1–A8 见
> [`docs/prd-nr-scale.md`](prd-nr-scale.md)；本文 §5 的「不做」条目已按增量文档修订。

## 0. 项目信息

| 项 | 内容 |
|---|---|
| Language | 中文 |
| Programming Language | C11（核心 benchmark）+ Python 3（testbench / eval），Makefile 编排；非前端项目，不适用 Vite/React/MUI |
| Project Name | `wlbench` |
| 定位 | **独立通用无线协议 benchmark**（脱离 GPCP，不再以任何 CGRA/SoC 为中心） |
| 仓库状态 | git 已重启，仅 1 个提交 `ca64054`；只跟踪 `wlbench/` 与根文档，外部目录已由 `.gitignore` 排除 |

**原始需求复述**：wlbench 从 GPCP 的附属测试台转为独立通用 benchmark。连契约一起重做——API、结果字、CLI 参数全部重新设计；README 从 379 行/20KB 的重复文档精简为约 100–130 行单文件 + `docs/` 多专题；源码（尤其 60KB 的 `wlbench.c`）可读性/扩展性优先；保留自检与门禁能力并适配新契约。

**已明确决策（不可推翻）**：① 契约重做；② 脱离 GPCP、外部仓（GPCP_RTL/cgracc/vp）断掉可接受、不做兼容；③ README 精简 + docs 专题拆分；④ git 已重启。

---

## 1. 产品目标

1. **独立可用**：任何使用者无需 GPCP_RTL/CGRA/SoC 背景或外部仓即可 clone、构建、运行、评分一个完整 benchmark。
2. **契约清晰**：API、结果字、CLI 三套契约重新设计为单一权威定义，字段/单位/索引可查、可机器校验，杜绝多处镜像漂移。
3. **读得懂、扩得动**：源码按职责拆分（调度 / PHY / 结果 / 后端 I/O 分离），文档精简且分层，新增一个场景或一种 PHY 变体的成本显著降低。
4. **可信可验**：自检、对账、参考不变量与门禁在新契约下全部可用，正确性未知显式标记，避免"跑起来就算过"。
5. **确定性可复现**：同一 seed/config 逐值一致，支持重复运行校验与多种子聚合，结果可做 CI 门禁。

---

## 2. 用户故事

| # | 角色 | 故事 |
|---|---|---|
| US1 | 后端/硬件工程师 | 作为接入方，我想只用一份精简 README 和清晰契约就能把 wlbench 接到新后端，而不必翻 379 行文档或依赖 GPCP 代码。 |
| US2 | 协议/性能研究者 | 作为使用者，我想用一条命令跑出场景结果并用统一评分器得到按时率、cycles/bit、energy/bit，以便横向比较不同实现。 |
| US3 | 移植/定点开发者 | 作为移植者，我想用同源对账 + 分档容差 + 跨字段不变量验证结果字是否可信，以便区分"实现有 bug"和"定点误差在带宽内"。 |
| US4 | 贡献者/维护者 | 作为贡献者，我想让 MAC 调度、PHY 变体、结果打包、CLI 各在一处且文档分层，以便新增场景/PHY 时不破坏现有契约。 |
| US5 | CI/QA 工程师 | 作为门禁维护者，我想用 `make test` / `make gate` 一键跑自检、变异测试与多种子门禁，并得到明确 PASS/FAIL 与机器可读结果。 |

---

## 3. 需求池

> 优先级：**P0 = Must have**（本次重构必须完成）｜**P1 = Should have**｜**P2 = Nice to have**

### P0（必须）

| ID | 需求 | 验收要点 |
|---|---|---|
| P0-1 | **契约重做：API** | 重新设计 `wlbench.h` 对外 API（配置/初始化/推进/运行/取结果），职责单一、命名自解释；删除硬件相关字段与 GPCP 专用入口；头文件即权威定义。 |
| P0-2 | **契约重做：结果字** | 重新设计结果字布局与新 schema（magic/version/长度自描述）；统一单位约定（ppm/mdb/milli/mslot/64-bit lo-hi）；`result_spec.py` 与 C 定义逐一对应并提供一致性校验，杜绝手工漂移。 |
| P0-3 | **契约重做：CLI** | 精简并重组 `host_main.c` 参数（场景/规模/种子/预设/分项/输出分组），去除重复与 GPCP 专用开关；`--help` 输出与文档一致。 |
| P0-4 | **目录重组** | 按职责重划 `include/ src/ testbench/ eval/ tools/ docs/`；拆分 60KB `wlbench.c`（MAC 调度 / 结果字打包 / CRC 等分离）；归档或删除编译产物与死代码；两种 PHY 变体（浮点/Q16 定点）有清晰组织方式。 |
| P0-5 | **README + docs 拆分** | README 收敛到 100–130 行单文件（定位/快速开始/目录导航/核心命令入口）；细节拆到 `docs/` 专题，README 用链接指向；删除重复 3–4 遍的 make test、目录树、评分口径、heavy 索引表。 |
| P0-6 | **自检与门禁可用** | 迁移 `check.py`（同源对账 + 9 变异自检）、`ref_model.py`（跨字段不变量 + selftest）、`heavy_check.py + golden`、`score.py`/`multiseed.py` 到新契约；`make test` 与 `make gate` 全部通过，退出码与 `--json` 结果有效。 |
| P0-7 | **确定性验证** | `--repeat` 同配置逐值一致；新 schema 下 golden 重建并验证跨 seed/场景稳定；文档声明确定性口径。 |

### P1（应该）

| ID | 需求 | 验收要点 |
|---|---|---|
| P1-1 | 结果字段命名表机器可读 | 由单一来源生成"下标→字段名→单位→容差类别"清单，`make names` 与 docs 表格一致。 |
| P1-2 | 契约一致性门禁 | `make test` 增加一步：C enum 与 `result_spec.py` 自动比对，不一致即失败。 |
| P1-3 | 场景预设说明文档 | 每个 preset 压什么、参数如何被覆盖，归入 docs 专题并与 `--help` 一致。 |
| P1-4 | 评分口径集中化 | 评分公式、预算、 verdict 语义只在一处定义，README 与 docs 不再重复散落。 |

### P2（可选）

| ID | 需求 | 验收要点 |
|---|---|---|
| P2-1 | 迁移/对照附录 | 保留一份旧→新字段对照（仅供已有数据参考），明确不承诺兼容。 |
| P2-2 | 契约版本号策略 | 定义 schema 变更时的 version/magic 演进规则与弃用流程。 |

---

## 4. 文档结构需求

### 4.1 README（单文件，100–130 行）只放

- **一句话定位**：独立通用无线协议 benchmark，做什么/不做什么。
- **30 秒快速开始**：构建 + 运行 + 看结果 + 跑自检的最小命令集。
- **目录导航**：一张精简目录表 + 指向 `docs/` 各专题的链接。
- **契约入口**：API/结果字/CLI 的"去看哪份文档"，不展开细节。
- **回归入口**：`make test` / `make gate` 的含义与退出码约定。
- 不放：完整结果字下标表、评分公式推导、heavy 索引表、多份目录树、重复命令块。

### 4.2 docs/ 专题拆分

```mermaid
graph LR
    R[README.md\n定位+快速开始+导航] --> A[api.md]
    R --> B[result-contract.md]
    R --> C[cli.md]
    R --> D[scenarios-and-scoring.md]
    R --> E[correctness.md]
    R --> F[phy-variants.md]
    R --> G[heavy-kernels.md]
    R --> H[architecture.md]
```

| 专题文件 | 一句话职责 |
|---|---|
| `docs/api.md` | 对外 C API 的权威语义：配置、初始化、推进/运行、取结果、确定性与生命周期约束。 |
| `docs/result-contract.md` | 结果字布局权威表：下标、字段名、单位、位宽、schema/version 规则与 `result_spec.py` 对应关系。 |
| `docs/cli.md` | CLI 参数分组、preset 预设、静态激励分项与机器可读输出开关的完整说明。 |
| `docs/scenarios-and-scoring.md` | 场景覆盖（NR/LTE/WiFi）、评分公式、预算/按时率、cycles/bit/energy-bit 与多种子聚合口径。 |
| `docs/correctness.md` | 同源对账、容差分档、9 变异自检、参考不变量与 golden 回归的正确性判定方法。 |
| `docs/phy-variants.md` | 两种 PHY 变体（浮点/Q16 定点）的编译选择、数值口径与自检判据。 |
| `docs/heavy-kernels.md` | 重负载算子（宽 FFT / LDPC BG2 / MMSE MIMO）的输入、工作点、分项计时与校验和约定。 |
| `docs/architecture.md` | 源码分层与数据流：调度面 / PHY / 结果打包 / 后端 I/O 的职责边界与扩展指引。 |

> 原则：一个主题只在一处讲透；README 只导航，docs 才展开；专题间不互相复制大段内容。

---

## 5. 范围与边界

**本次做**：
- 契约（API / 结果字 / CLI）整体重新设计与文档化。
- 源码按职责重组，README 精简 + docs 专题化。
- 自检、对账、参考模型、评分与门禁迁移到新契约并全部可用。

**本次明确不做**：
- ❌ **不兼容 GPCP**：不保留 GPCP_RTL/CGRA/SoC 专用入口、内存地址约定（如 `0x80320000`）、交叉编译/`fmadd` 扫描、`WL_HEAVY`/`soc-check` 等集成逻辑；GPCP_RTL/cgracc/vp 外部仓断掉可接受。
- ❌ **不做硬件后端适配**：不实现任何具体 CGRA/SoC/RTL 后端；benchmark 核心保持硬件无关、无中间正确性检查。
- ❌ **不追求旧结果字兼容**：schema 重做，旧 golden/索引表不作契约依据。
  **（v2 修订）** schema 已由 3 升到 **4**（`phy_viterbi_ops` → `phy_ldpc_ops`，保留位改为 `phy_ldpc_iters`），
  总字数仍为 244；卷积码时代的 golden 一律作废。
- ❌ **不扩充协议范围**：仍以 NR 为主 + 简化 LTE/WiFi 共存；不新增 5G NR 完整栈、真实射频损伤或载波聚合。
  **（v2 修订）** 核心链路已按 `docs/prd-nr-scale.md` 切到 **3GPP NR LDPC BG2**（原 K=7 卷积码退场），
  工作点放大到 **273 PRB / 4096 点 FFT**；仍不做 BG1/其他 Zc、30/60 kHz SCS、FR2。
- ❌ **不做性能/算力静态账**：真实周期由运行方测量后交给评分器，benchmark 内不内置静态算力预算。

---

## 6. 待确认问题

| # | 问题 | 影响 |
|---|---|---|
| Q1 | 新 schema 的 magic/version 取值，以及旧 232 字是否作为历史参考保留？ | 决定 P0-2 结果字设计与 P2-1 附录形态。 |
| Q2 | PHY 变体裁剪为浮点 + Q16 定点两套，FFT-CGRA 随 GPCP 解耦移除（已决策）。 | 决定 P0-4 目录重组与 docs/phy-variants.md 内容。 |
| Q3 | 重负载算子（FFT/LDPC/MIMO）是否仍属独立通用 benchmark 范畴并保留？还是移入外部专门项目？ | 决定 P0-6/heavy 门禁迁移范围与 docs/heavy-kernels.md 是否需要。 |
| Q4 | 结果字总长度是否维持固定容量数组（如 232 字量级），还是随新契约重新定长？UE stride 是否保留？ | 决定结果字契约与 `result_spec.py` 重写工作量。 |

> 上述问题不阻塞启动：架构师可先按"保留浮点+定点、重负载独立保留、固定数组自描述"的默认假设设计，待团队确认后再收敛。
