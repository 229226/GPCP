# wlbench 规范体系（重构基准 v0.2 · 定位对齐版）

> 本目录是 wlbench 及其变体重构的**规范基准**。原则：**规范先于代码**——任何代码改动都必须能追溯到本目录的某条规范。
>
> 本文件是总纲。具体判定规则见：
> - **Spec-F**：[`functional-conformance.md`](functional-conformance.md) —— 功能一致性（对不对）
> - **Spec-P**：[`performance-measurement.md`](performance-measurement.md) —— 性能测量（快不快 / 省不省）
>
> ⚠ **2026-12-14 目标修订**：当前交付物是**体系结构论文**（基站 DU 的信道编码/位域子系统），
> "商用级通用通信处理器"保留为长期目标；本轮验收以根 `README.md` §2 / §2.1 / §7.0 为准。

---

## 0. 目标与诊断

**项目目标（已确认）**：设计一颗**商用级「通用通信处理器」芯片**——一套硬件靠软件重配支持 LTE/NR/WiFi，未来可扩展（如卫星通信）；形态为**基站基带 SoC**。wlbench 的任务是**证明该芯片性能好**，客户（运营商/设备商）关心的核心数字是 **加速比** 与 **能效**。性能数据来自 **仿真 + 综合 PPA（面积/频率/功耗）**。

**参照系（现阶段）**：**自参照**（本芯片 CGRA 加速 vs 本芯片 RISC-V 通用核）+ **行业能效口径**（pJ/bit、Gbps/W）。开源协议栈、竞品 PPA 等**外部参照为后续扩展位**。

**现有工程的问题（保留）**：
> **一把尺子同时量了两件不同的事**：结果字既装协议正确性 KPI，又装算子工作量，真正的性能（cycles）在结果字之外由运行方各自自测——口径不统一。且变体以 fork 方式并存，契约头多处复制，有漂移实锤（README 244 字 vs `check_wlbench.py` 232 字）。

---

## 1. 三项设计原则（铁律）

1. **同源激励、报告分家。** 一份「工作负载 + 激励」（`wl_config` + seed）同时服务功能与性能两报告；但两份产物的 schema、门禁、结论彻底分开。结果字不再混判"对错"与"快慢"。
2. **core 不碰计时器。** `core/` 纯计算（无 I/O、无时钟、无 `main`）。计时由统一 harness 完成，并经「仿真→PPA」换算成商用量（Spec-P P2）。
3. **变体只写 adapter / backend。** 一份 `core/` + 一份 `include/wlbench.h`；变体只允许实现 adapter（平台原语 + 计时器）或 backend（加速内核），**禁止 fork 整仓、禁止复制契约头**。

---

## 2. 两套规范的分工

| | **Spec-F 功能一致性** | **Spec-P 性能测量** |
|---|---|---|
| 回答问题 | 结果与参考实现**是否一致**？ | 比本芯片通用核**快多少 / 省多少**？ |
| 参照/分母 | 软件参考实现（功能 oracle） | **本芯片 RISC-V 通用核（CVA6-only）** 为加速比基线 |
| 判定物 | 字段级 diff、容差、变异检出 | 仿真周期 + 综合 PPA 换算出的加速比/能效 |
| 产物 | `wlbench-conformance/1` JSON | `wlbench-perf/1` JSON |
| 默认满分 | 否（`correct=null → UNVERIFIED`） | 否（缺口径/工艺声明即 `UNVERIFIED`） |

> **关键边界**：功能 oracle 可以在 x86 `host` 或 CVA6 软件版上跑（只要逐字等价）；但**加速比的分母只能是本芯片 CVA6**，绝不能用 x86 当分母。

---

## 3. 目标架构

```
                    ┌────────────────────────────────────────────┐
                    │  core/  纯 C11 · 无 I/O · 无时钟 · 无 main      │
                    │  协议逻辑 · PHY · RNG · 结果定义 · 参考不变量    │
                    └──────────────────┬─────────────────────────┘
       同源「工作负载 + 激励」（一份 wl_config + seed，两套报告共用）
          ┌────────────────────────────┴────────────────────────────┐
          ▼                                                          ▼
 ┌──────────────────────┐                              ┌──────────────────────┐
 │ Spec-F 功能一致性       │                              │ Spec-P 性能测量         │
 │ oracle/容差/变异/golden │                              │ 仿真周期 + 综合PPA 换算   │
 │ → conformance/1 JSON   │                              │ → perf/1 JSON          │
 └──────────────────────┘                              └──────────────────────┘
          ▲                                                          ▲
          └──────────────┬───────────────────────────────────────────┘
                         │  一层 adapter / backend（变体只写这里）
       ┌─────────────────┼──────────────────┬────────────────────┐
       ▼                 ▼                  ▼                    ▼
   host（功能 oracle）    vp（虚拟原型）      cgra（CGRA backend）    soc（裸机/仿真入口）
```

依赖方向严格单向：`adapters → core`。`core` 不得反向依赖任何 adapter。

---

## 4. 变体治理与收编清单

| 变体 | 现有位置 | 重构后角色 | 只保留 |
|---|---|---|---|
| host | `wlbench/` | **功能 oracle**（软件参考实现） | `am/host/` adapter |
| vp | `vp/`、`wlbench/am/vp/` | 快速体系结构预演（可选） | `am/vp/` adapter |
| cgra | `wlbench_cgra/` | **性能 DUT 的加速器侧** | 专用内核（mmse/fft/ldpc/demap/scalar）收编为 **backend** |
| soc 整机（**性能基线 + DUT**）| `GPCP_RTL/sw/soc/bench/wlbench_bm.c` + `sim/soc` | **自参照的主战场**：CVA6-only（基线）与 CVA6+CGRA（DUT）两版镜像 | 裸机入口 + 链接脚本，复用 core |
| vp 微基准 | `vp/kernels/bench_*.c` | 微基准子集 | 独立 micro 规范 |
| 综合/PPA | `GPCP_RTL/syn/`（`cpu_top_syn` / `cgra_top_syn` / `*_sta` / `area_report`） | **能效换算的 PPA 来源** | 统一 PPA 报告格式 |

**共享契约强制力**：所有 adapter/backend 共用同一份 `include/wlbench.h` + `tools/gen_contract.py`，并过同一套对账 golden；谁漂移谁 FAIL。

---

## 5. 落地路线

| 阶段 | 内容 | 产物 |
|---|---|---|
| **P0 骨架冻结** | 定 `core / spec-F / spec-P / adapters` 与接口（不改逻辑） | 目录 + 接口清单 |
| **P1 Spec-F 成文 + 结果字治理** | conformance 报告；`@cat` 分域（功能 vs perf_work） | Spec-F 定稿 + 迁移表 |
| **P2 Spec-P 成文 + 仿真→PPA 换算链** | 统一计时/PPA 接口、指标归一化、统计 | Spec-P 定稿 + `wl_perf_*` 接口 |
| **P3 变体收编** | cgra→backend；soc 双镜像（CPU-only / +CGRA）；统一门禁 | 单一 core + 自参照双镜像 |
| **P4 Meta-验证** | 灵敏度、稳定性、防过拟合（多制式/held-out） | benchmark 自身体检报告 |

> 当前进度：**Spec-F、Spec-P 规范文本**已按定位成文（本目录），代码改造后续执行。

---

## 6. 版本与治理

- **单一来源**：结果字字段 enum + `@unit/@cat/@sign` 只在 `include/wlbench.h`；生成物由 `tools/gen_contract.py` 产出，禁止手改。
- **schema 版本**：功能 `wlbench-conformance/1`；性能 `wlbench-perf/1`；结果字沿用 `WL_RESULT_VERSION`。三者独立演进。
- **PPA 口径**：工艺库、电压、频率、活动因子来源、功耗工具与版本**必须随性能报告声明**；不同工艺/电压**不可直接比较**（详见 Spec-P P7）。
- **与现有文档关系**：Spec-F 吸收 `docs/correctness.md`；Spec-P 吸收并扩展 `docs/scenarios-and-scoring.md`；字段表仍以 `docs/result-contract.md`（生成物）为准。

---

## 7. 多协议可扩展性治理（"通用"的核心）

"通用"的卖点是**一套硬件软件重配支持多制式**，因此工作负载必须**可插拔**：

| 制式 | 现状 | 负载来源 |
|---|---|---|
| NR | ✅ | `nr-full` 等 preset + `sw/soc/bench/pdsch*/prach*/...` |
| LTE | ✅ | `lte_pdsch`、`lte_cell_search` 等 |
| WiFi | ✅ | `wifi_11be` 等 |
| **卫星等（未来）** | 预留 | **新增制式 = 新增一组 preset + golden + 一个 backend 用例，不改核心契约** |

**规范要求**：新增制式不得改动 `core/` 既有协议路径与结果字布局；只能通过新增 preset 组、golden 与 Spec-F F2 的"制式插件"扩展。每个制式有自己的 conformance golden 与 perf 工作点。