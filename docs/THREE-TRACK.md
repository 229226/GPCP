# 三轨成熟度看板（Three Track）

> 机器可读源：`docs/three_track.json`（P0.6 快照）。校验：`python3 tools/check_three_track.py`
> **当前 P1 状态见 `docs/history/THREE-TRACK-P1.md`：H2 / C1 / B2（差距 1 级，规则满足）。**
> 生成日期：2026-12-24（P0.6）。定义来源：`docs/DEVELOPMENT-PLAN-2027.md` §4.3/§4.4。

## 一句话结论

**H2 / C0 / B1–B2，最大差距 = H2 − C0 = 2 级，违反“三轨最多领先一级”。**
P0–P1 的第一优先级是补 C 轨（C0→C1）与 B 轨（B1→B2），**不是继续加 RTL 功能**。

## 1. 三轨总览

| 轨道 | 当前级别 | 定义 | 现状摘要 | 下一级 |
|---|---|---|---|---|
| **H（RTL）** | **H2** 子系统 | H0 单元内核 → H1 块核/通道 → H2 子系统 → H3 整 SoC → H4 多制式 | tile 阵列 + AGU + 微任务 + LDPC 通路可跑；E0 7/7 全绿；整链 smoke 1,100,998 拍（仅 LDPC 下沉） | H3（P3 后才进） |
| **C（编译器）** | **C0** 手写切片核 | C0 手写切片核 → C1 模板生成器 → C2 静态 shape C 编译 → C3 动态 shape/描述符 | 22 个 `wl_tslice_*` 手写核；生成器未上线；held-out 位域 0/9 | **C1（P1）** |
| **B（Benchmark）** | **B1–B2**（B2 部分） | B0 定向向量 → B1 块核微基准 → B2 子系统 → B3 整链 → B4 多制式矩阵 | E1 37 个微基准完整；E2 只有 SoC 数据面/调度门；缺位域链 A/B、缺严格 same-binary A/B、缺标准向量 | **B2（P1）** |

## 2. 差距与规则

| 项 | 值 |
|---|---:|
| H 级 | H2 = 2 |
| C 级 | C0 = 0 |
| B 级（区间） | B1–B2 = 1–2 |
| 最大差 | `max(2, 2) − min(2, 0, 1) = 2` |
| 规则上限 | 1 |
| 是否违反 | **是（VIOLATED）** |

> 结论：RTL 已经跑到“子系统”，但编译器和 benchmark 还停在“手写核 + 块核微基准”。
> 此时继续加算子会让三轨失衡扩大，正确做法是先补 C1 与 B2。

## 3. 各级证据

### H2（RTL 子系统）

- `docs/reports/E0-SUMMARY.md`：E0 gate **7/7 PASS**（tiled-ops / tiled-phy-ops / wifi-kernels / smoke-ops / ldpc-layers / wifi-ldpc / pbch-pack），总 314.3 s < 600 s。
- `docs/TRUTH.md`：`run-wlbench-cgra-tiled-smoke` = **1,100,998 拍**（整链 smoke，E3 级）。
- `docs/TRUTH.md`：LDPC 1 iter **51,621 拍** / 8 iter **649,804 拍**（E1 级）。
- 缺口：标准 AXI-Stream 前传端口、完整 SoC 外设接口、多算子整链协同、多制式。

### C0（手写切片核）

- `wlbench_cgra/core/wl_tslice.c`：**22 个**手写 `wl_tslice_*` 内核。
- `GPCP_RTL/docs/generality-matrix.md`：held-out 17 函数中 13 host/blocker；位域 9 函数 **0/9**。
- `wlbench_cgra/tools/probe_catalog.py`：blocker 9 类（control_flow / call / alloca / struct / int_memory / int_arith / fcmp / ptr_arith / return_value）。
- `cgracc/cgracc/tiled_big.py` 仅是微码链与常量重定位配置，**不是切片核生成器**。
- 缺口：模板生成器、生成核 ≥0.8× 手写、≥3 个核由生成器产出。

### B1–B2（块核微基准 / 子系统部分）

- `docs/bench_ladder.yaml`：E1 = **37 个**块核/微基准目标全覆盖；E2 = **24 个** SoC 子系统目标（dataplane / scheduler / SSB frontend / channel fragments）。
- `docs/TRUTH.md`：LDPC 1 iter 51,621 拍、8 iter 649,804 拍；WiFi LDPC 8 iter 339,667 拍（E1 微基准）。
- 缺口：位域子系统 E2 工作负载（1 PRB / 1 slot）、严格 same-binary A/B、标准向量。
- 说明：V1c 的 3,548,350 拍是 **same-source tiled CGRA-off**，不是严格 same-binary，故 B2 只能算“部分达成”。

## 4. P1 三轨目标与动作

| 轨道 | P1 目标 | 具体动作 | 出口证据 |
|---|---|---|---|
| H | 保持 **H2** | 不新增 RTL 功能；只做 LDPC 稳态效率（82,968→≤60,000 拍/iter），不改 ISA/微任务格式 | `run-wlbench-ldpc-iter` W2 指标 + E1 日志 |
| C | **C0 → C1** | P1.2 最小生成器：CRC24A、scramble、QAM map 3 个核；生成核 ≥0.8× 手写核 | 生成器产物 + E0 同 golden 对拍日志 |
| B | **B1 → B2** | P1.0 严格 same-binary A/B；P1.1 位域子系统 E2（1 PRB / 1 slot）；P1.3 标准向量接入计划 | `ab_harness` 报告 + E2 日志 + `docs/BENCH-LADDER.md` 新目标 |

**P1 出口条件（三轨）**：H2 / C1 / B2，最大差距 1 级，满足规则。

## 5. 与计划的映射

| 计划条目 | 对应动作 | 状态 |
|---|---|---|
| P0.6 三轨看板 | 本文件 + `three_track.json` + `check_three_track.py` | ✅ |
| P1.0 基线定稿 | strict same-binary A/B | P1 待做 |
| P1.1 LDPC 稳态效率 | 82,968 → ≤60,000 拍/iter | P1 待做 |
| P1.2 C1 生成器 | 3 核最小闭环 | P1 待做 |
| P1.3 位域 E2 + 标准向量 | B2 子系统基线 | P1 待做 |
