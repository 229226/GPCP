# wlbench / GPCP 重构会话记录（2026-11-30）

> 本文件记录本轮"规范建立 + 重构 + 首次性能闭环"的**已做项、关键发现与待办**，便于提交/复盘/接手。
> 关联：`wlbench/docs/spec/`（Spec-F / Spec-P / 总纲）、`GPCP_RTL/docs/p3-cgra-feasibility.md`（P3 评估）。

## 1. 已完成（T1–T8）

| ID | 内容 | 结果 |
|---|---|---|
| T1 | 契约治理：5 个 PHY 工作量字段 `@cat→perf_work`；`check_wlbench.py` 去 232 硬编码（从 `contract.gen.py` 读，`TOL_ABS` 用字段名→{60,61}） | ✅ contract-check 244 通过、selftest 9 变异全捕获 |
| T2 | 性能闭环框架：`wlbench/eval/perf_report.py`（`wlbench-perf/1`，自参照 speedup + 可选 PPA 能效）+ `run-wlbench-perf` 目标 | ✅ selftest 三例通过 |
| T3 | SoC 构建指针漂移：`src/→core/`，8 个 core `.c` 用 `ld -r` 合并成 `wlbench.o`（保留弱符号替换） | ✅ WSL 真编 8 core + 合并成功 |
| T4 | `wlbench_bm.c` 适配新 API（`wl_result_pack`/`wl_state_init`/`wl_run_to_end` 等） | ✅ SPLIT=0/1 均编译通过 |
| T5 | 内存扩容 4M→**32M**，结果区迁 `0x81E00000`/profile `0x81E80000`/heavy `0x81EC0000`、stack `0x82000000`；`inline→static inline`、`wl_rdcycle` 真外部定义 | ✅ `wlbench_bm.elf` 真链出，host 回归通过 |
| T6 | 宏语义 `#ifdef WL_*` → `#if WL_*`（Makefile 传 =0/1） | ✅ SPLIT=0 bss 14.9MB→6.99MB，PROFILE 按值生效 |
| T7 | 自参照改用真实加速点：新增**纯 CPU 镜像** `wlbench_bm_cpu`（不链 stubs/host.o），dut=CGRA 镜像 | ✅ 两镜像真编出；base CRC 全 CPU、dut CRC24A 走 CGRA |
| T8 | 重生成 `wb_mixed`：`--exclude crc24b_step --exclude crc24b_tail`，只 CRC24A 上 CGRA | ✅ `check_stub_contract` **0 违规 PASS** |

## 2. 关键发现（本轮暴露的既有缺陷，均已定位）

1. **构建指针漂移**：GPCP_RTL 构建仍指 `wlbench/src/`，而 wlbench 已重构为 `core/`（`src/` 不存在）。→ T3 修复。
2. **内存装不下**：旧链接脚本 4MB（且结果区卡 3MB 处），新 `wl_state` ~3.8MB/份 + 静态表 → 溢出。RTL 实为 64MB，4M 仅链接脚本限制。→ T5 扩 32MB。
3. **宏语义 bug**：`#ifdef WL_PROFILE/WL_BENCH_SPLIT` 对"=0 也定义"仍成立 → SPLIT=0 竟编 3 份 state、profile=0 仍打点。→ T6 修 `#if`。
4. **CGRA 指令仓装不下**：单 bank **512 拍 × 16 字**、spad 2048 字、只 bank0；CRC24B 微码 **890 拍 > 512**。→ T8 只让 CRC24A 上，CRC24B 回 CPU。
5. **工作点比历史重约 2×**：历史纯 CPU base 52M 周期退出；当前新 core base 走 **100M 仍未退**（稳定推进，非死锁）。原因：schema4 + 更完整 PHY/每 UE 处理 + profile 打点。

## 3. 当前状态

- **构建链路已全通**：`wlbench_bm`（CGRA-CRC24A）与 `wlbench_bm_cpu`（纯 CPU）均可交叉编译并链出。
- **性能闭环可跑**：`run-wlbench-perf` 已越过契约检查，正在 RTL 仿真（base→dut），产出 `wl_perf.json`。
- **RTL 仿真很慢**：约 3.5 万周期/秒（受 CVA6 RTL 逐周期仿真限制）；单版 ~50–130M 周期 → 30–100 分钟。

## 4. 待办

- **[仿真]** 等 `run-wlbench-perf` 出 `wl_perf.json`，得到首份 CRC24A 自参照 speedup。判据：若 base 超 ~150M 仍未退，需查异常。
- **[PPA 缺口]** `GPCP_RTL/syn` 仅有 `area_report.py` 脚本，**无现成面积/fmax/功耗报告**；能效口径（pJ/bit、energy_ratio）需先跑综合/STA/功耗才能填。命令参考 `syn/*_syn.tcl`、`*_sta.tcl`。
- **[P3]** 见 `p3-cgra-feasibility.md`：重算子需分块微核 + spad 中转；先挑一个算子（小 MMSE / 单级蝶形）端到端实测，再决定扩软件还是扩硬件（IMEM>512 拍/spad）。CRC24B 若要上 CGRA 需拆成 ≤512 拍小段。
- **[规范回写]** Spec-F/Spec-P 的"资产映射/TODO"状态需按 T1–T8 实际结果更新（多为已完成）。
- **[提交]** 本轮跨 `wlbench` 与 `GPCP_RTL` 两仓、多文件改动，建议分主题提交（契约/构建/内存/自参照/分区）。

## 5. 风险

- RTL 仿真成本高，不适合频繁回归；建议后续引入"小工作点"或 VP 级快速预检，再上 RTL 确认。
- 当前 CGRA 指令容量（512 拍/2048 字 spad）是"重算子加速"的硬约束，属芯片架构级权衡。
