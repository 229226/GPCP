# 编译器能力缺口与手写兜底账本（COMPILER-BACKLOG）

> 依据 `AGENTS.md` §4.2：编译器无法表达而手写的优化必须登记于此（缺什么能力、为何本轮不做、迁移触发条件）。
> 状态：`open`（缺口）/ `draft`（规划器已建、未接入生成）/ `done`（已进编译器，移除）。

| ID | 缺口 / 手写兜底 | 缺的编译器能力（层） | 本轮状态 | 迁移触发条件 |
|---|---|---|---|---|
| CB-01 | FFT256 stage3 tburst lane 表/参数手写在 `wl_tiled_fft256.c` | 搬运规划（xfer plan → host 代码生成，hostgen） | `draft`：C1 规划器可复现该 plan（`cgracc/cgracc/xfer.py`），待接 hostgen | C2 接入生成链后替换手写参数 |
| CB-02 | FFT256 stage2（下一步 spair）+ `fft8_tw_b1` 布局变体 | 布局感知 kernel 变体自动生成 + 搬运 plan 生成（IR/lowering + hostgen） | `open`（规划器已验证 spair 方案，见 P4.73） | 立即（C2 首目标） |
| CB-03 | 算子在 RAM 中的布局（s_work/out 的 re/im 排布、tile 块）由 host 驱动手写 | 搬运感知 IR / 布局描述符（buffer layout 声明 + 访问矩阵推导） | `open` | C2 同步定义最小布局 IR |
| CB-04 | 编译器无 DDR-M 代价模型（单拍/burst 折算、4KB 边界、可用 burst 模式） | 代价模型模块接入 xfer 规划（已建 `XferCost` 原型，未接入 emit 决策） | `draft` | C2 接入生成决策 |
| CB-05 | FFT256 stage1 布局/搬运（fft4x2_b1 / cmul16x8_b1 / 2-beat） | 布局-微码联合搜索（C3） | `open` | C2 完成后 |
| CB-06 | LTE FFT4096 单拍 299,520 笔（H-04）与 Viterbi step 级 gather/scatter | 通用算子访问矩阵提取 + burst 规划泛化 | `open` | C3 之后（若需新 AGU 模式按 §4.1） |

## 记录规则

- 每新增一处手写特例：代码加 `/* COMPILER-FIRST-TODO: ... */` 并在本表登记一行；
- 连续 2 轮未迁移：在 `docs/reports/PROGRESS-PANEL.md` §3 列出；
- 迁入编译器后改状态为 `done` 并补生成物/门禁证据链接。
