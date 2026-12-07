# wlbench

> **体系结构研究流程（必读）**：见工作区根 [`README.md`](../README.md)——R1 体系结构探索只用 VP；R2 SoC 只跑关键算子保正确性；R3 编译产物正确性由 VP 对账；R4 主版难编改用 `wlbench_cgra` 变体；R5 结论=VP+probe+PPA。

独立、通用、硬件无关的无线协议 benchmark。它提供确定性 MAC 调度 + 物理层链路仿真、
可复现的结果字、同源对账与门禁评分；不绑定任何具体硬件后端，也不内置周期计数。

**主链路工作点对齐 5G NR**：FR1 满带宽 **273 PRB / 3276 子载波 / 4096 点 FFT**，
数据信道 FEC 为 **3GPP NR LDPC BG2（Zc=80，TS 38.212）**，TB 级 CRC24A + CB 级 CRC24B
两级校验，码块分割上限 80 块（TB ≤ 62056 bits）。重负载算子改跑不重叠工作点
（8192 点 FFT / LDPC Zc=208 / 4×4 MMSE），LDPC 内核全仓唯一一份。
实测性能与默认 slots 推导见 [docs/perf-baseline.md](docs/perf-baseline.md)。

## 30 秒开始

```bash
make                                   # 构建主机运行器 build/wlbench_host
./build/wlbench_host --preset default --slots 200 --seed 1 --result result.txt
./build/wlbench_host --preset overload --heavy on --heavy-result heavy.txt
make test                              # 契约检查 + 自检 + 对账 + 重负载校验
```

`result.txt` / `heavy.txt` 都是「索引 值」纯文本，首部含 magic、版本、长度与分区表，
可直接被 Python 工具链按字段名读取。

## 目录导航

| 目录 | 职责 |
|---|---|
| `include/` | 公开契约：配置/状态/API、PHY、重负载、结果字唯一权威定义；AM 与程序入口契约 |
| `core/` | benchmark 核心（纯 C11，无 libc/libm、无 main、无 I/O）→ `libwlbench.a` |
| `programs/` | 程序层：CLI、主流程、文本打印（只经 AM 4 原语，跨平台不变）+ 自检程序 |
| `am/` | 平台层（唯一允许 I/O）：`host/`、`vp/` 各实现 4 原语 + `main` |
| `testbench/` | 结果解析、参考模型、契约生成物、golden 与校验工具 |
| `eval/` | 评分、多种子聚合、参数扫描、重负载报告 |
| `tools/` | 契约生成器、LDPC BG2 标准表/golden 生成器、测速 harness |
| `docs/` | 需求、架构与 7 篇专题文档 |

## 常用命令

| 命令 | 作用 |
|---|---|
| `make` / `make clean` | 构建 / 清理主机运行器 |
| `make phy` | PHY 数值自检（FFT、星座功率、AWGN、LDPC 回环、11 点 BLER 单调、273 PRB 满带宽） |
| `make heavy` | 重负载算子自检（8192 点 FFT、LDPC Zc=80/208 双工作点、MIMO） |
| `make test` | 全量回归：契约门禁、自检、对账、golden |
| `make gate` | 轻量门禁：preset × seed 网格 + 重负载误码 |
| `make names` | 打印结果字「下标 → 字段名 → 单位 → 类别」 |
| `make contract-check` | 校验 C enum 与 Python 生成物一致 |
| `make check ARGS="..."` | 用参考结果校验一次自定义运行 |
| `make score CYCLES=... CORRECT=...` | 输出评分表（JSON 用 `eval/score.py --json`） |
| `make heavy-golden` | 算法变更后重建重负载 golden |
| `make ldpc-golden` | 重建 LDPC 内核 golden（Zc=80 / Zc=208） |
| `make perf` | 单链路三段计时 + 默认 slots 反推（见 `docs/perf-baseline.md`） |
| `make bg2` | 由内置标准表重新生成 LDPC BG2 头文件 |
| `make vp` | 委托 VP 仓库构建 vp 平台可执行（`VP_ROOT=<path>`，产物落 `build/vp/`） |
| `make am-check` | AM 4 原语冒烟（putch 顺序 / putstr 等价 / halt 退出码 / uptime 单调） |
| `make am-audit` | 分层静态审计：`nm` 核心库无 `main`、`core/` 零 I/O、全仓无动态内存 |
| `make am-ab` | 逐字 A/B：重构前二进制 vs 当前 host（33 用例，0 差异才算过） |
| `make am-cross` | 跨平台逐字对账：host vs VP（同一份程序 + 不同 `am/`）⇒ 同一份 309 字 |
| `make fmt-selftest` | 程序层自写的 `%.Nf`/`%.Ne`/`%g` 与 glibc 逐字节对拍（32 万余例） |
| `make gate-am` | AM 全量门禁：audit + check + fmt-selftest + ab + cross |

编译选项：`make WL_PHY_Q16=1` 选择 Q16 定点链路（产物落 `build/q16/`，与浮点 `build/`
互不覆盖，切换即重建）；两种 PHY 的结果字布局（309 字 / schema 5）
与单位一致。**本期 Q16 变体仍是 K=7 卷积码、暂不支持 NR 满带宽**（LDPC 口径为 0，
`ref_model.py` 明确记为 WARN，不进门禁），浮点是 NR/LDPC 的唯一默认与门禁口径。
主机与被测后端必须使用相同选项。

## 换一个平台（一生一芯 AM 风格）

分三层，依赖方向严格单向：

```
am/<platform>/   4 个原语 + main（唯一允许 I/O 的地方）
programs/        CLI + 主流程 + 文本打印（只经 4 原语，跨平台一字不改）
core/            纯计算（无 main / 无 I/O / 无动态内存）
```

**换平台只换 `am/<platform>/` 目录**（+ Makefile 一个变量 `PLATFORM`）：

| 现有平台 | 目录 | 说明 |
|---|---|---|
| host（默认） | `am/host/` | `POSIX` 宿主：`fwrite` 到 stdout/落点文件、`clock_gettime` |
| vp | `am/vp/` | GPCP 架构级虚拟原型：只依赖 VP 导出的 C 符号，不 include C++ 头 |

```bash
make                              # host：build/wlbench_host
VP_ROOT=../vp make vp             # vp：  build/vp/gpcp-vp（委托 vp 仓库构建）
make am-cross                     # 两个平台同参跑，逐字节 diff 结果文件
```

新平台要实现的只有 4 个函数（`wl_am_putch/putstr/halt/uptime_us`）+ `init/cleanup` + `main`，
详见 [docs/am.md](docs/am.md) 的 checklist。核心库 `build/libwlbench.a` 与程序库
`build/libwlbench_prog.a` **都不含 `main`**，外部 testbench 可直接链接。

## 契约入口

三套契约各有唯一权威定义处，文档只做解释，不复制字段表：

- **API**：`include/wlbench.h` → [docs/api.md](docs/api.md)
- **AM**：`include/wl_am.h` + `include/wl_program.h` → [docs/am.md](docs/am.md)
- **结果字**：`include/wlbench.h` 中的 enum + 元数据注释 → [docs/result-contract.md](docs/result-contract.md)
- **CLI**：`programs/wl_cli.c` 的分组解析 → [docs/cli.md](docs/cli.md)

结果字布局、长度与字段单位由 `tools/gen_contract.py` 单一来源生成
`testbench/contract.gen.py` 和 `docs/result-contract.md`；两份生成物禁止手改。
新增字段流程：修改头文件 enum → `python3 tools/gen_contract.py` → 提交生成物 → `make test`。

## 快速看结果

```bash
./build/wlbench_host --scenario mixed --slots 200 --seed 1 --json summary.json
python3 eval/score.py --cycles 12345678 --slots 200 --correct summary.json
```

核心结果由主机写出自描述结果字；`correct` 未提供时评分器输出 `n/a` 与
`UNVERIFIED`，不会默认满分。具体公式与预算口径见
[docs/scenarios-and-scoring.md](docs/scenarios-and-scoring.md)。

## 正确性判定

`make test` 串联以下检查，任何一步失败即返回非零退出码：

1. `contract-check`：头文件 enum 与 Python 契约逐字段一致。
2. `check.py`：头部自描述断言、分档容差比对、9 种变异自检。
3. `phy` / `heavy` 自检：纯 C 数值回归。
4. `heavy_check.py`：重负载算子校验和与 golden 逐值比对。
5. `ref_model.py`：计数、比率、聚合、Jain 与 PHY 跨字段不变量。

容差分档、变异清单与参考不变量见 [docs/correctness.md](docs/correctness.md)。

## 文档导航

| 文档 | 主题 |
|---|---|
| [docs/prd.md](docs/prd.md) | 需求基线与范围边界 |
| [docs/architecture.md](docs/architecture.md) | 分层、依赖、数据流、迁移映射 |
| [docs/am.md](docs/am.md) | **AM 层：4 原语语义、落点归属、新增平台 checklist** |
| [docs/api.md](docs/api.md) | C API 生命周期与确定性约束 |
| [docs/result-contract.md](docs/result-contract.md) | 字段下标/单位/容差表（生成） |
| [docs/cli.md](docs/cli.md) | 参数分组、预设覆盖、机器输出 |
| [docs/scenarios-and-scoring.md](docs/scenarios-and-scoring.md) | 场景与评分公式 |
| [docs/correctness.md](docs/correctness.md) | 对账、容差、变异自检 |
| [docs/phy-variants.md](docs/phy-variants.md) | 浮点 / Q16 两种 PHY 变体 |
| [docs/heavy-kernels.md](docs/heavy-kernels.md) | 重负载算子工作点、与主链路的分工、校验和 |
| [docs/perf-baseline.md](docs/perf-baseline.md) | NR 满带宽实测性能与默认 slots 推导 |
| [docs/prd-nr-scale.md](docs/prd-nr-scale.md) | NR 规模化增量 PRD（P0 清单与验收 A1–A8） |
| [docs/architecture-nr-scale.md](docs/architecture-nr-scale.md) | NR 规模化增量架构（LDPC/CB/内存/契约演进） |
| [docs/prd-am.md](docs/prd-am.md) | AM 分层增量 PRD（P0 清单与验收 A1–A9） |
| [docs/architecture-am.md](docs/architecture-am.md) | AM 分层增量架构（目录树、AM 契约、VP 移植、任务分解） |

## 回归与退出码

- `make test`：开发者全量回归；`make gate`：CI 轻量门禁。
- 所有 Python 判定器输出 JSON，并遵守 `0 = PASS`、`1 = FAIL`。
- 结论 JSON 含 `correct`、`verdict` 与 `schema` 字段，便于机器消费。
- 确定性：同一配置与 seed 逐值一致；`--repeat N` 在主机侧逐值校验。

新增场景或 PHY 变体时，先读架构文档的依赖图，再按契约入口更新头文件与生成物。
