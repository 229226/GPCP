# 编译器能力缺口与手写兜底账本（COMPILER-BACKLOG）

> 依据 `AGENTS.md` §4.2：编译器无法表达而手写的优化必须登记于此（缺什么能力、为何本轮不做、迁移触发条件）。
> 状态：`open`（缺口）/ `draft`（规划器已建、未接入生成）/ `done`（已进编译器，移除）。

| ID | 缺口 / 手写兜底 | 缺的编译器能力（层） | 本轮状态 | 迁移触发条件 |
|---|---|---|---|---|
| CB-01 | FFT256 stage3 tburst lane 表/参数手写在 `wl_tiled_fft256.c` | 搬运规划（xfer plan → host 代码生成，hostgen） | `draft`：C1 规划器可复现该 plan（`cgracc/xfer.py`）；S1.1 起 `xfer.plan_bulk`/`memplan` 可出全程序分块+burst 预算（`S1-MEMPLAN.md`），host 代码生成待 S1.2 | S1.2：生成 lane 表/参数并切驱动 + RTL 门禁 |
| CB-02 | FFT256 stage2 spair + `fft8_tw_b1` 布局变体 | 布局感知 kernel 变体自动生成 + 搬运 plan 生成（IR/lowering + hostgen） | `部分 done`：布局变体由 `cgracc.layout` 自动生成（P4.74）；spair 参数仍手写于驱动（与 xfer 规划一致），hostgen 代码生成待接（CB-01） | C2b：xfer plan→hostgen 代码生成 |
| CB-03 | 算子在 RAM 中的布局（s_work/out 的 re/im 排布、tile 块）由 host 驱动手写 | 搬运感知 IR / 布局描述符（buffer layout 声明 + 访问矩阵推导） | `draft`：S0 已有最小布局描述符 `BufferLayout`（linear/interleaved/planar + `access_matrix`）与 workload 图 IR（`cgracc/ir/workload.py`），见 `S0-WORKLOAD-GRAPH-IR.md`；待 S1 接入搬运规划 | S1：布局描述符驱动 host 驱动生成 |
| CB-04 | 编译器无 DDR-M 代价模型（单拍/burst 折算、4KB 边界、可用 burst 模式） | 代价模型模块接入 xfer 规划（已建 `XferCost` 原型，未接入 emit 决策） | `draft`：`XferCost` 已被 `plan_pairs`/`plan_bulk` 用作选型与预算（S1.1 `memplan`），仍未接管 emit 决策 | S1.2 接入生成并通过 RTL A/B 校准 |
| CB-05 | FFT256 stage1 布局/搬运（fft4x2_b1 / cmul16x8_b1 / 2-beat） | 布局-微码联合搜索（C3） | **done（P4.75）**：`cgracc.layout` 多区间重映射自动生成 fft4x2_b1 / cmul16x8_b1；stage1 data/W 改 spair（410,368→157,399 拍） | 已迁移；scatter 见 CB-08 |
| CB-06 | LTE FFT4096 单拍 299,520 笔（H-04）与 Viterbi step 级 gather/scatter | 通用算子访问矩阵提取 + burst 规划泛化 | `open`（P4.76 手写 lane 表方案已放弃，存档 `p4.76-wip`；改为 S1 通用 burst 规划） | S1 |
| CB-08 | FFT256 stage1 scatter 仍 16 lanes×16 tiles 单拍 4B（129,676 拍，stage1 82%） | tburst/spair scatter 的 SPAD word 起始偏移（dstbase）→ 属 AGU RTL 小改 H-06 | `open`（待用户硬件决策） | H-06 批准后实施 |
| CB-07 | **编译器 bug**：级联切段时 spill 区复用覆盖未读旧值（`fft8_tw_b1` 输出奇数位全错；`segments.py` 旧逻辑按 imm 落在 fresh 区间跳过旧 ld，且把 head 已消费的旧区继续传给后续段） | 段间 spill 区分配（`frontend/segments.py`）：按旧 ld id 区分新旧 + 只把 tail 仍读的旧区带入 queued；已修复并加单测 `test_spill_cascade.py` | **done（P4.74）** | 已修；全量 emit + 门禁验证见 P4.74 |

## 记录规则

- 每新增一处手写特例：代码加 `/* COMPILER-FIRST-TODO: ... */` 并在本表登记一行；
- 连续 2 轮未迁移：在 `docs/reports/PROGRESS-PANEL.md` §3 列出；
- 迁入编译器后改状态为 `done` 并补生成物/门禁证据链接。
