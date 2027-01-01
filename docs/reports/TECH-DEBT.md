# GPCP 技术债账本（TECH-DEBT，自动生成）

> 勿手改本文件：编辑 `docs/reports/TECH-DEBT.json` 后运行 `python3 -m cgracc.techdebt --write` 重新生成；`--check` 校验条目与证据链接。

- 条目总数：13；status：open 9 / mitigated 0 / closed 4；severity：red 2 / orange 4 / yellow 7
- 严重度：`red` 阻塞验收/正确性、`orange` 限制主指标或需硬件决策、`yellow` 已知局限/覆盖空白

| ID | 严重度 | 状态 | 领域 | 标题 | 影响 | 缓解 / 关闭依据 | 关联 |
|---|---|---|---|---|---|---|---|
| TD-01 | red | **closed** | model | Viterbi prep 时长粗估 150 vs 实测 2 拍/步（S3.1 调度模型偏差 75×） | 调度预测每拍省 150、实测净省 2 拍/步（整链仅 −182 拍）→ 重叠决策/收益判断失真 | 关闭：S6：configs/calibration.json（prep=2）+ s3_viterbi_step.h（serial 336/saved 2，prep [117,119]）；校准报告 Viterbi 2 vs 2.0（0%） | backlog=CB-10; ev=`docs/reports/S3.1-VITERBI-ASYNC-SCHED.md`,`docs/reports/data/S6-calibration-report.json`,`wlbench_cgra/core/s3_viterbi_step.h` |
| TD-02 | red | **closed** | model | S4 rtdesc est 未校准（groups*kernel_cycles 算力下界，低估约 34×） | 9-job makespan_est 304,992 vs 实测 10,756,441（−97.2%），运行期负载均衡/排序依据失真 | 关闭：S6：calibration.json rtdesc.wifi_ldpc + rtdesc_wifi_ldpc.h 重生成；9 点 MAPE 97.2%→0.97%（max 1.51%），9-job makespan +0.41% | backlog=CB-11; ev=`docs/reports/data/S4-wifi-ldpc-rtdesc-dump.txt`,`docs/reports/data/S6-calibration-report.json`,`docs/reports/S4-RUNTIME-DESC.md` |
| TD-03 | orange | **open** | model | 预测误差最坏锚点 4.46%（FFT256 stage3 AGU 合计，S1.3 AguRunCost）贴近 5% 阈值 | 合并 23 锚点 max 4.46% 未下降；stage3 AGU 7,987 预测 vs 8,360 实测 | AGU 模型补读/写方向、行命中、burst 边界项；DDR-M 复测重标并通过 calibrate 回灌 | backlog=CB-04; ev=`cgracc/configs/anchors.json`,`docs/reports/S1.3-XFER-GEN-STAGE1-COST.md` |
| TD-04 | orange | **open** | hardware | FFT256 stage2/LDPC 双缓冲不可行：IMEM 512 行装不下 2 套 334/353 行内核、SPAD 单缓冲读写重叠 | AGU∥阵列跨组双缓冲受限；S3.1 整链重叠仅 −182 拍（0.015%） | RTL/内核侧：IMEM 分页或双内核常驻、SPAD 端口仲裁确认；编译器侧：循环级调度（去 s3_run 派发开销） | backlog=CB-10; ev=`docs/reports/S3.1-VITERBI-ASYNC-SCHED.md`,`docs/reports/S3-SOC-SCHED.md` |
| TD-05 | orange | **closed** | compiler | LTE FFT4096 burst 规划（H-04） | 原 LTE ofdm_mod/demod 窗口 AGU 占用 90%+（96.79%/90.44%）；已由编译器规划 burst 解决 | 关闭：C4-FFT4096-BURST | backlog=CB-06; ev=`docs/reports/C4-FFT4096-BURST.md`,`docs/reports/logs/C4-lte-xfer.log`,`docs/history/reports/P4.69-DDR-M-FULL-PROFILE.md` |
| TD-13 | orange | **open** | compiler | cgracc 前端把位技巧 max（x - (d & (d>>31))）误识别为 min（符号差 select 模式方向反） | C13a 探针实测：bitmask tmax32 形式编译成 min（probe_w DFG min=1），三目 max 路径正确；当前 Turbo LLR 核只用三目故 bit-exact 通过 | 修 llvm.py 符号差 max/min 识别方向判定（icmp slt/sub 与 select 分支语义），补位技巧 max/min 单测 | ev=`docs/reports/C13a-TURBO-LLR-SINK.md`,`cgracc/cgracc/turbo_llr_xfer.py` |
| TD-06 | yellow | **open** | hardware | FFT256 stage1 scatter 仍单拍（129,676 拍，占 stage1 82%） | stage1 157,399 拍中 scatter 占 82%，tburst/spair scatter 需 AGU dstbase 小改 | 待 H-06 硬件决策（AGU scatter word 起始偏移）批准后由 xfer 规划器启用 burst scatter | backlog=CB-08; ev=`docs/history/reports/P4.75-C3-FFT256-STAGE1-FULL-SPAIR.md`,`docs/reports/PENDING-HW-DECISIONS.md` |
| TD-07 | yellow | **open** | compiler | MemPlan→C 头（memplan_gen）未接真实链驱动，真实阶段走 AGU 直读 DDR（xfer_gen） | 全程序分块/双缓冲代码生成只经 gcc+mock HAL 验证，真实驱动仍手写分块循环 | 与 hostgen.py 分块桩生成入口合流（页步长对齐 bit10 页） | backlog=CB-09; ev=`cgracc/cgracc/memplan_gen.py`,`docs/reports/S1.4-MEMPLAN-GEN-KERNEL-MODEL.md` |
| TD-08 | yellow | **open** | coverage | LTE 阶段快照 io_included=true 无逐阶段 I/O 拆分 → 存储/搬运/调度 DSE 在 LTE 上无杠杆 | LTE 整链 384 组存储/调度配置全部等于基线 2,115,016；配置空间无法评估搬运优化 | 把阶段 I/O 拆出独立建模（需逐阶段实测拆分数据） | ev=`cgracc/workloads/lte_pdsch_chain.json`,`docs/reports/S5-DSE.md` |
| TD-09 | yellow | **open** | runtime | S4 运行期调度器单线程协同；2-worker 负载均衡仅 host mock 未上 RTL | 多 worker 均衡与依赖事件排队未在 RTL 验证；无抢占/异步运行时 | 第二真实引擎/多核 + 异步运行时接入；est 已由 S6 校准回灌（TD-02） | backlog=CB-11; ev=`docs/reports/S4-RUNTIME-DESC.md`,`wlbench_cgra/core/rtdesc_wifi_ldpc.h` |
| TD-10 | yellow | **closed** | compiler | WiFi LDPC 三份 lane 表生成已迁入 cgracc（原 wlbench_cgra/tools/gen_wifi_lanes.py） | 表生成与描述符注册表曾分属两处（shape 表变更需手工同步）；C6 已合一 | 关闭：C6-LDPC-POST-BURST | backlog=CB-11; ev=`docs/reports/C6-LDPC-POST-BURST.md`,`cgracc/cgracc/ldpc_rg.py`,`docs/reports/logs/C6-rtdesc-gate.log` |
| TD-11 | yellow | **open** | tests | cgracc 全量 pytest 既有 11 failed → 已标 xfail（待按现行行为重写） | 回归信号被噪声污染，需人工区分既有失败 | 2026-12-31 治理：11 项逐项归因后标 pytest.mark.xfail(strict=False, reason=TD-11: ...)（bitwise 1/hostgen 2/intmem 1/loops 1/outline 2/route 3/targets 1）；CI 去掉 deselect 跑全量（393 passed, 11 xfailed）；仍待按现行 emit/route/stub 行为逐项重写并移除 xfail | ev=`docs/reports/S5-DSE.md`,`docs/reports/OSS-2026-12-31.md` |
| TD-12 | yellow | **open** | model | SoC 代价模型外推依赖 DDR-M 标定（burst 参数随突发长度/读写方向/行命中变化） | S5 仅两场景（WiFi FFT256 子链 / LTE 整链）锚定；跨链新算子需重标 | 跨链 RTL A/B 复测后用 calibrate fit/apply 回灌并留 revision 记录 | ev=`docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md`,`cgracc/configs/calibration.json` |

## 闭环记录

- **TD-01**（red，2026-12-29）：Viterbi prep 时长粗估 150 vs 实测 2 拍/步（S3.1 调度模型偏差 75×） —— 关闭依据：S6：configs/calibration.json（prep=2）+ s3_viterbi_step.h（serial 336/saved 2，prep [117,119]）；校准报告 Viterbi 2 vs 2.0（0%）
- **TD-02**（red，2026-12-30）：S4 rtdesc est 未校准（groups*kernel_cycles 算力下界，低估约 34×） —— 关闭依据：S6：calibration.json rtdesc.wifi_ldpc + rtdesc_wifi_ldpc.h 重生成；9 点 MAPE 97.2%→0.97%（max 1.51%），9-job makespan +0.41%
- **TD-05**（orange，2026-12-30）：LTE FFT4096 burst 规划（H-04） —— 关闭依据：C4-FFT4096-BURST
- **TD-10**（yellow，2026-12-30）：WiFi LDPC 三份 lane 表生成已迁入 cgracc（原 wlbench_cgra/tools/gen_wifi_lanes.py） —— 关闭依据：C6-LDPC-POST-BURST

## 关联账本

- 编译器能力缺口/手写兜底：`docs/reports/COMPILER-BACKLOG.md`（CB-xx，本账本的 `linked_backlog` 必须存在）
- 预测 vs 实测校准报告：`docs/reports/S6-CALIBRATION-REPORT.md`
- 统一门禁计划/报告：`docs/contracts/gate-plan.json`、`docs/reports/S6-GATES.md`

