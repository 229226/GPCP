# wlbench 主链路 NR 规模化 —— 增量 PRD

> **文档性质**：增量。基线为 `docs/prd.md` + `docs/architecture.md`（提交 `e67ce28`），本文只描述相对基线的 **delta**，不重写基线内容。
> **项目位置**：`<repo>/wlbench/`（子目录保持不变，不提升）。
> **已拍板决策（不可推翻、不重议）**：
> 1. 全面对齐 NR：主链路 8 PRB → NR 满带宽（FR1 100 MHz @15 kHz SCS ≈ **273 PRB**），FFT 256 → **4096+**；用 **LDPC 替换卷积码**作为主链路 FEC。BER/BLER 特性全变，用户明确接受。
> 2. **先原型测速再定默认 `--slots`**：放大后单链路算力涨数十倍，禁止拍脑袋；必须先小规模实测每 slot 耗时，数据落盘后再定默认值。
> 3. **合并去重**：主链路吸收原属重负载算子的 FFT/LDPC 后，重负载算子重新定位——重复部分移除或改为更大尺寸（如 8192），MIMO 去留由架构师判断。
> 4. **保持纯 C11 固定容量、无 malloc**：缓冲区涨到 MB 级仍用编译期固定上限（273 PRB 口径），禁止动态内存，保持裸机可移植。

---

## 1. 变更背景与必要性（相对基线的 delta）

基线 PRD §5 明确「不新增 LDPC/Turbo 进核心链路、不扩充协议范围」，本次正是**推翻这一条**：wlbench 名为 NR benchmark，主链路却跑 8 PRB / 256 点 FFT / K=7 卷积码，算力密度与真实 NR 基带相差两个数量级，产出的 cycles/bit、energy/bit 无法代表真实 NR 负载，benchmark 的核心价值受损。

| 维度 | 基线（当前） | 本次目标 | 为何必须变 |
|---|---|---|---|
| PHY 带宽 | `WL_PHY_MAX_PRB=8`、`WL_MAX_RB=100`、`WL_PHY_MAX_FFT=256` | 273 PRB、FFT ≥4096 | 8 PRB 仅 100 MHz 带宽的 3%，不构成 NR 工作点 |
| 信息/编码块 | `WL_PHY_MAX_INFO=4096`、`WL_PHY_MAX_CODED=8192` | 按 273 PRB 满 MCS 定容（含 CB 分割或等价上限声明） | 满带宽单 slot 比特数远超旧缓冲 |
| 主链路 FEC | K=7 卷积码 + Viterbi（`ph_viterbi`、`phy_viterbi_ops`） | 3GPP NR LDPC BG2（复用 heavy 的 Zc=80 实现） | 卷积码不是 NR 数据信道 FEC |
| 算子边界 | heavy 独占宽 FFT/LDPC，主链路另有一套轻量 FFT | 主链路为 FFT/LDPC 唯一实现，heavy 重新定位 | 同一算子两套代码、两套 golden，维护与计分口径双份 |
| 默认 slots | `slots=500`（旧算力口径，gate 用 50） | **由原型实测反推** | 算力涨数十倍后旧默认值会让单次运行不可用 |
| 契约/golden | 244 字 schema v3，`phy_viterbi_ops` 字段，golden 基于卷积码 | 字段/版本/golden 同步更新 | 语义变了仍复用旧数值 = 假通过 |

---

## 2. 产品目标

1. **真实 NR 规模**：主链路在 273 PRB / 4096 FFT / LDPC BG2 的满带宽工作点上可完整跑通，不再以简化模型冒充 NR。
2. **算力可测**：放大后每 slot 与每链路的 FFT/LDPC/均衡工作量计数正确、可打分；默认运行时长由实测数据决定，CI 可承受。
3. **确定性不丢**：缓冲区放大到 MB 级后，`--repeat` 逐值一致、跨 seed 有差异、无 malloc、裸机可移植的基线属性全部保留。
4. **结果可信**：结果字、golden、参考不变量、门禁随 FEC/带宽变更同步重建，任何旧口径数值都不会被误判为通过。

---

## 3. 用户故事

| # | 角色 | 故事 |
|---|---|---|
| US1 | 协议/性能研究者 | 作为研究者，我想用满带宽 NR 工作点跑 benchmark，使 cycles/bit 能代表真实 NR 基带负载，而不是 8 PRB 玩具模型。 |
| US2 | 后端/硬件工程师 | 作为接入方，我想让被测后端在 LDPC + 4096 FFT 的真实负载下被评分，避免"卷积码跑分很高、真实 NR 跑不动"的误判。 |
| US3 | CI/QA 工程师 | 作为门禁维护者，我想让默认 slots 建立在实测耗时上，使 `make gate` 在放大几十倍算力后仍能在可接受时间内完成。 |
| US4 | 维护者 | 作为维护者，我想让 FFT/LDPC 在主链路只有一份实现，避免两套算子、两份 golden、两处 bug。 |
| US5 | 移植/定点开发者 | 作为移植者，我想在 MB 级固定缓冲区下仍无动态内存、同 seed 逐比特可复现，保证裸机可移植性不退化。 |

---

## 4. 需求池

> 优先级：**P0 = Must have**（本次必须完成）｜**P1 = Should have**｜**P2 = Nice to have**

### P0（必须）

| ID | 需求 | 验收要点 |
|---|---|---|
| P0-1 | **PHY 容量上限提升到 NR 满带宽** | `WL_PHY_MAX_PRB` 提到 273（`WL_MAX_RB`/`WL_MAX_RBG` 同步，`WL_PHY_MAX_FFT ≥ 4096`，`WL_PHY_MAX_SC=273*12=3276`）；`WL_PHY_MAX_INFO`/`WL_PHY_MAX_CODED`/`WL_PHY_MAX_ENC` 按满 MCS 重定；`wl_config_validate` 放通新上限；`wl_phy_ctx`/`wl_stim` 等大对象放静态存储区避免栈溢出；全程无 malloc。 |
| P0-2 | **LDPC 接入主链路** | 主链路 TX/RX 用 3GPP NR LDPC BG2（复用 `wl_ldpc_bg2.h` 基矩阵，Zc=80），移除 K=7 卷积编码与 `ph_viterbi` 主路径；CRC24A/B 与 CB 分割/速率匹配按默认假设落地；SNR→BLER 瀑布可跑，ACK/NACK 由 CRC 判定；`phy_fft_ops` 等计数口径更新。 |
| P0-3 | **原型测速与默认 slots 决策** | 先用小规模原型（单链路 @273 PRB/4096 FFT/LDPC）实测每 slot 耗时（主机编译器、机器、优化档、样本数写清）；数据落盘到 `docs/perf-baseline.md`；据此给出 `--slots` 默认值与 `make gate` 的 slots 并写明依据；禁止沿用旧 `slots=500` 而不论证。 |
| P0-4 | **重负载算子去重重定位** | 主链路吸收 FFT/LDPC 后，heavy 不再保留与之重复的默认工作点：重复项移除或改为更大尺寸（如 FFT 8192 / 不同 Zc 或 BG），MIMO 去留由架构师定；结果字 27 字段中对应段同步裁剪/改义；`heavy_golden.txt` 与 `heavy_check.py`、`heavy_report.py` 跟随更新。 |
| P0-5 | **契约 / golden / 文档同步** | `wlbench.h` enum（含 `phy_viterbi_ops` 语义变更）、`wl_heavy.h` 经 `gen_contract.py` 重新生成 `contract.gen.py` 与 `result-contract.md`；重建 `check.py` 9 变异 golden、`ref_model.py` 跨字段不变量、`heavy_golden.txt`；更新 `prd.md` 边界声明、`architecture.md`、`phy-variants.md`、`heavy-kernels.md`、`cli.md`、`correctness.md`、`scenarios-and-scoring.md`、README 导航；`contract-check` 必须能捕获任何漂移。 |
| P0-6 | **全量门禁** | `make`、`make phy`、`make heavy`、`make test`、`make gate`、`make contract-check`、`make names` 全绿；浮点与 `WL_PHY_Q16=1`（若该变体在本次范围内）两种构建都通过；`--repeat` 逐值一致；退出码与 JSON 结论语义不变。 |
| P0-7 | **数值正确性与 BLER 单调性回归** | 新增 LDPC 后 `phy` 自检改为 LDPC 编解码回环 + 至少 9 个 SNR 点的 BLER 单调下降断言（允许平台区，容差明写）；旧卷积码 golden 数值不得直接复用，必须重建。 |

### P1（应该）

| ID | 需求 | 验收要点 |
|---|---|---|
| P1-1 | NR 满带宽 preset | 增加 `preset=nr-full`（或等价开关），一键跑 273 PRB/4096 FFT/LDPC 工作点；`--help` 与 `docs/cli.md` 同步；旧 preset 保留但语义标注为简化/对照。 |
| P1-2 | 分项工作量细化 | PHY 统计增加/改义 `phy_ldpc_ops`/迭代数等，便于按算子拆分 cycles/bit；单位与容差类别入契约。 |
| P1-3 | Q16 定点 LDPC 同步 | 若 `WL_PHY_Q16` 在本次范围，定点链路同步切 LDPC 并保结果字布局一致；若成本过高，显式声明该变体暂不支持 NR 满带宽并从门禁中标注，不静默通过。 |
| P1-4 | 性能数据公开 | `docs/perf-baseline.md` 纳入 README 导航，记录实测方法、环境、每 slot 耗时与默认 slots 推导。 |

### P2（可选）

| ID | 需求 | 验收要点 |
|---|---|---|
| P2-1 | 旧 FEC 对照开关 | 保留 K=7 卷积码为可选 `--phy-fec conv` 对照模式（默认 LDPC），便于量化 LDPC 增益差异；不进入默认门禁。 |
| P2-2 | BG1 / 30 kHz SCS 工作点 | 在 BG2/Zc=80 稳定后扩展到 BG1 或其他 SCS，不改变本次口径。 |
| P2-3 | FR2 / 载波聚合探索 | 仅记录路线图，不实现（见 §5）。 |

---

## 5. 范围与边界

```mermaid
flowchart LR
    subgraph BEFORE["基线"]
        M1[主链路<br/>8PRB/256FFT<br/>卷积码+Viterbi] 
        H1[heavy<br/>宽FFT 4096<br/>LDPC BG2<br/>MMSE MIMO]
    end
    subgraph AFTER["本次目标"]
        M2[主链路<br/>273PRB/4096FFT<br/>LDPC BG2 唯一实现]
        H2[heavy 重新定位<br/>更大尺寸FFT / 非重复工作点<br/>MIMO 去留待定]
    end
    M1 -->|放大+换FEC| M2
    H1 -->|FFT/LDPC 职责并入主链路| M2
    H1 -->|去重重定位| H2
```

**本次做**：
- 主链路 PHY 容量、FFT、FEC 全面对齐 NR 满带宽（FR1 / 15 kHz / 273 PRB）。
- 原型测速并以实测数据定默认 slots 与门禁规模。
- FFT/LDPC 去重，heavy 重新定位；契约、golden、文档、门禁同步重建。

**本次明确不做**（审慎边界，避免范围失控）：
- ❌ **不做完整 5G NR 协议栈**：不做 RRC/PDCP/RLC 完整分层、不做真实随机接入全过程；沿用现有 MAC 调度模型的简化口径，只把 PHY 工作点放大到 NR 规模。
- ❌ **不支持 FR2 / 毫米波**：仅 FR1（≤100 MHz、15 kHz SCS）。
- ❌ **不做载波聚合 / 多小区 / 双连接**：单载波单小区。
- ❌ **不做完整 NR 弹性参数全集**：BG2/Zc=80 为默认；BG1、其他 Zc、30/60 kHz SCS、256QAM 列 P2/路线图。
- ❌ **不引入动态内存与第三方依赖**：无 malloc、无 libm/CMake 以外的新构建系统；保持纯 C11 固定容量。
- ❌ **不保留旧卷积码 golden 为有效判据**：旧数值仅可按 P2-1 作对照，不进门禁。

---

## 6. 验收标准

| # | 判定项 | 达标条件 | 证据 |
|---|---|---|---|
| A1 | 真实 NR 规模 | `WL_PHY_MAX_PRB=273`、`WL_MAX_RB ≥ 273`、`WL_PHY_MAX_FFT ≥ 4096`；273 PRB @15 kHz 的单链路可跑通并产出 ACK/NACK | 头文件常量 + 一条满带宽命令的结果字 |
| A2 | FFT 正确 | 4096（及域内其余点数）对拍通过，蝶形计数正确 | `make phy` 输出 |
| A3 | LDPC 正确 | BG2/Zc=80 编解码回环通过；主链路 TX/RX 均走 LDPC，无 `ph_viterbi` 主路径调用 | `make phy` + 源码检查 |
| A4 | BLER 单调性 | ≥9 个 SNR 点 BLER 随 SNR 非增（平台区容差明写，不因 LDPC 特性判定失败） | `make phy` 输出 + `docs/correctness.md` 口径 |
| A5 | 确定性 | `--repeat N` 逐值一致；不同 seed 结果有差异；大缓冲下无越界 | `make gate`/`--repeat`、QA 复核 |
| A6 | 门禁全绿 | `make`、`make phy`、`make heavy`、`make test`、`make gate`、`make contract-check`、`make names` 退出码均 0；契约漂移负例仍能检出 | QA 独立复跑记录 |
| A7 | 实测性能 | `docs/perf-baseline.md` 含环境/编译档/每 slot 耗时样本；默认 `--slots` 与 gate slots 有数值依据，默认单次运行耗时在 CI 可接受范围 | 原型测速记录 + 默认值 diff |
| A8 | 无动态内存 | 全仓无 `malloc/calloc/realloc/free`；大 ctx 为静态存储 | 静态扫描 + 裸机编译可行性说明 |

---

## 7. 待确认问题（均给默认假设，不阻塞架构师开工）

| # | 问题 | 默认假设（不阻塞） |
|---|---|---|
| Q1 | 满带宽单 TB 超过 LDPC 单 CB 上限时如何分块？ | 按 TS 38.212 做 CB 分割 + CRC24B，固定最大 CB 数（编译期常量，如 ≤32）；若实现成本过高，则显式限制满带宽工作点的 MCS/TB 并在文档声明上限，不静默截断。 |
| Q2 | 结果字 schema 版本与 `phy_viterbi_ops` 字段如何演进？ | schema 版本 **3 → 4**；`phy_viterbi_ops` 改义为 `phy_ldpc_ops`（迭代/边数口径），必要时启用 `phy_reserved`；按生成器流程重生成，禁止手改。 |
| Q3 | heavy 的 FFT/LDPC 去留具体边界？ | FFT 提到 8192 或 LDPC 换非重复工作点（BG/尺寸）；若两者成本过高则删除 FFT/LDPC、只保留 MIMO。架构师定，PRD 只约束"不得与主链路默认工作点重复"。 |
| Q4 | 默认 slots 的目标单次运行耗时？ | 默认运行 ≤ 约 60 秒/次（CI 单 job 口径）；gate 更短。以 P0-3 实测为准，若实测不达标则下调默认值而非牺牲工作点。 |
| Q5 | `WL_PHY_Q16` 定点变体是否本期同步？ | 默认**同步切 LDPC**（P1-3）；若无法同期完成，显式标注"该变体暂不支持 NR 满带宽"并从 NR 门禁中排除，浮点为唯一默认。 |
| Q6 | LDPC 译码算法与迭代上限？ | 复用 heavy 现有 flooding/layered 置信传播，默认迭代数取 heavy 现默认值；满带宽性能以 P0-3 实测校准。 |

> 以上假设供架构师直接开工；若 team-lead 有不同拍板，只需调整对应常量/开关，不影响分层与依赖结构。
