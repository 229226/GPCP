# GPCP 文档索引（2026-12-25）

> 项目文档已经很多，这个索引只回答一个问题：**要查某类信息，先看哪一份。**

## 0. 开源门户（对外入口）

| 想了解 | 文件 |
|---|---|
| 项目简介与快速开始 | `README.md`（English）/ `README.zh-CN.md`（中文） |
| 许可证 / 贡献指南 / 行为准则 / 安全政策 / 变更记录 | `LICENSE`（Apache-2.0）/ `CONTRIBUTING.md` / `CODE_OF_CONDUCT.md` / `SECURITY.md` / `CHANGELOG.md` |
| 旧版详细 README（历史口径归档） | `docs/history/README-LEGACY-2026-12-31.md` |
| CI 与 Issue/PR 模板 | `.github/workflows/ci.yml` / `.github/ISSUE_TEMPLATE/` / `.github/pull_request_template.md` |
| 开源门面改造记录（2026-12-31） | `docs/reports/OSS-2026-12-31.md` |

## 1. 计划与进度

| 想了解 | 文件 |
|---|---|
| 开发路线（v3.1 骨架 + v3.3 执行状态） | `docs/DEVELOPMENT-PLAN-2027.md` |
| P0 验收合同 / 进度 / 证据索引 | `docs/history/P0-PLAN.md` / `docs/history/P0-STATUS.md` / `docs/history/P0-ACCEPTANCE.md` |
| P1 阶段总结（目标 vs 实际） | `docs/history/P1-FINAL-REPORT.md` |
| P1 任务看板 / 验收包 | `docs/history/P1-STATUS.md` / `docs/history/P1-ACCEPTANCE.md` |
| P2 任务看板 / FFT 预研 / 微优化结论 / P2.1 设计 | `docs/history/P2-STATUS.md` / `docs/history/P2-FFT-PRECHECK.md` / `docs/history/P2.0-FFT-GLUE.md` / `docs/history/P2.1-DESIGN.md` |
| **CGRA 处理 FFT 的外部调研（v2 计划依据）** | `docs/CGRA-FFT-SURVEY.md` |
| **编译器优先路线图（C0–C4：搬运 IR/代价模型/规划器/生成接入）** | `docs/reports/COMPILER-ROADMAP.md` |
| 编译器能力缺口/手写兜底账本（编译器优先规则） | `docs/reports/COMPILER-BACKLOG.md` |
| **P4.73 编译器 C1：搬运代价模型 + burst 规划器（cgracc.xfer）** | `docs/reports/P4.73-COMPILER-XFER-PLANNER.md` |
| **SoC 级规划能力编译器路线图（S0–S6，全程序数据流 + 全 SoC 资源编排）** | `docs/reports/SOC-LEVEL-COMPILER-ROADMAP.md` |
| **S0 Workload 全局图 IR（整链算子图 + 足迹/布局描述符 + 反填 manifest/partition）** | `docs/reports/S0-WORKLOAD-GRAPH-IR.md` |
| **S1 全程序内存/搬运规划器（DDR 复用 + SPAD 分块 staging + 双缓冲预取）** | `docs/reports/S1-MEMPLAN.md` |
| **S1.2 搬运表代码生成（XferPlan → wl_fft256_xfer_gen.inc，驱动切换 + WiFi 11be 门禁）** | `docs/reports/S1.2-XFER-GEN.md` |
| **S1.3 stage1/W 表生成 + AGU run 级代价模型（3 组 stageprof 标定，搬运误差 ≤4.5%）** | `docs/reports/S1.3-XFER-GEN-STAGE1-COST.md` |
| **S1.4 整段级代价模型闭合（FFT256 整链预测 −0.07%）+ MemPlan → C 代码生成（CB-09 首出口）** | `docs/reports/S1.4-MEMPLAN-GEN-KERNEL-MODEL.md` |
| **S2 代价模型升级（带宽/容量/启动开销）+ 代价驱动 offload 划分 + Roofline（held-out 48 验证）** | `docs/reports/S2-COST-PARTITION.md` |
| **S3 全 SoC 任务图调度（多引擎重叠/事件屏障）+ 调度 → C 步骤表/`s3_run`（mock 可执行 A/B 2,512→2,280）** | `docs/reports/S3-SOC-SCHED.md` |
| **S3.1 真链接入（Viterbi 单拍 ∥ `s3_run`，WiFi 11be 门禁 PASS：Viterbi −1,355/整链 −182；FFT256 双缓冲受 IMEM/SPAD 约束不可行）** | `docs/reports/S3.1-VITERBI-ASYNC-SCHED.md` |
| **S4 描述符运行时 + 动态 shape（WiFi LDPC 三码长单镜像、运行期查表 + 任务图调度器；门禁 PASS，查表 15.2 拍/次）** | `docs/reports/S4-RUNTIME-DESC.md` |
| **S5 设计空间探索（DSE）/ auto-tuning + 配置库 + 预测误差报告（FFT256 981,391→210,933；LTE 穷举基线最优；MAPE 1.59%）** | `docs/reports/S5-DSE.md` |
| **S6 验证闭环强化（校准回灌 rtdesc/socsched 生成物；MAPE 1.59%→1.47% 离群 2→0；门禁模板；TECH-DEBT 账本）** | `docs/reports/S6-VERIFY-LOOP.md` |
| **CGRA 编译器功能调研（2023–2026 领域基线 vs cgracc 缺口 G1–G8）** | `docs/reports/COMPILER-SURVEY-2026-12-31.md` |
| **C4 FFT4096 编译器规划 burst 化（LTE 整链 15,813,135→3,536,504，−77.63%，H-04 无需 RTL）** | `docs/reports/C4-FFT4096-BURST.md` |
| **C5 Viterbi 非 pair 访问模式泛化（WiFi 整链 1,220,451→901,220，−26.16%，CB-06 收口）** | `docs/reports/C5-VITERBI-LANES.md` |
| **C6 tiled LDPC post burst 化（WiFi 整链 901,220→789,273，−12.42%，LDPC −32.44%；TD-10 关闭）** | `docs/reports/C6-LDPC-POST-BURST.md` |
| **C7 行组派发计划生成化（WiFi 同树 A/B 779,286→685,285，−12.06%；LDPC −43.26%；CB-14 收口）** | `docs/reports/C7-RG-DISPATCH.md` |
| **S6 校准表 / 校准前后报告（自动生成）** | `cgracc/configs/calibration.json` / `docs/reports/S6-CALIBRATION-REPORT.md` |
| **统一门禁计划（bit-exact + 同二进制 A/B + PPA）/ 报告** | `docs/contracts/gate-plan.json` / `docs/reports/S6-GATES.md` |
| **TECH-DEBT 账本（结构化 + 自动生成 md）** | `docs/reports/TECH-DEBT.json` / `docs/reports/TECH-DEBT.md` |
| **文件与目录组织规范（所有类型文件）+ 布局审计器** | `AGENTS.md` §5 / `tools/check_layout.py`（`--refs --strict`） |
| **编译器优先规则（保留并重编号为 §1）** | `AGENTS.md` §1 |
| **大文件产物登记账本（D4）** | `docs/reports/ARTIFACT-LEDGER.md` |

## 2. 指标与真相

| 想了解 | 文件 |
|---|---|
| **所有主指标的唯一真相源** | `docs/TRUTH.md` |
| 算子覆盖账本（NR/WiFi/LTE） | `docs/history/COVERAGE-LEDGER.md` / `docs/coverage_ledger.json` |
| 评估阶梯（E0–E4 标签） | `docs/BENCH-LADDER.md` / `docs/bench_ladder.yaml` |
| 三轨成熟度 | `docs/THREE-TRACK.md`（P0 快照）/ `docs/THREE-TRACK-P1.md`（P1 更新） |
| 覆盖矩阵 | `GPCP_RTL/docs/generality-matrix.md` / `docs/history/COVERAGE-MATRIX-P1.md` |
| **技术债与已知红区** | `docs/reports/TECH-DEBT.md`（S6 结构化账本，`TECH-DEBT.json` 生成）；旧版 `docs/history/TECH-DEBT-LEGACY-2026-12-25.md` |
| P2 进度/验收入口 | `docs/history/P2-STATUS.md` / `tools/p2_accept.sh` |
| **P2 决策备忘** | `docs/history/P2-DECISION.md` |
| **P2-RTL 专项计划** | `docs/history/P2-RTL-PLAN.md` |
| **P2.R0 微架构规格（FFT 描述符/AGU/BFP/SCALE）** | `docs/history/P2-RTL-SPEC.md` |
| **P2.R0 周期模型 / tile 映射原型** | `docs/reports/P2.R0-fft-cycle-model.md` / `docs/reports/data/P2.R0-tile-map.json` |
| **P2.R1a/R1b/R1c 证据（内核/描述符/中间级负结果）** | `docs/reports/P2.R1a-KERNELS.md` / `P2.R1b-RTL.md` / `P2.R1c-CMUL8.md` |
| **P2.R1d AGU SPAD shuffle（纯 CGRA 跨 tile 重排）** | `docs/reports/P2.R1d-AGU-SHUFFLE.md` / `docs/reports/P2.R1d-0-shuffle-model.md` / `docs/reports/P2.R1d-1-RTL.md` |
| **P2.R2 全流水计划 / R2.0 原型** | `docs/history/P2-R2-PLAN.md` / `docs/reports/P2.R2.0-PIPELINE.md` |
| **P2.R2.1 硬件串链（0x0540 阶段表）** | `docs/reports/P2.R2.1-CHAIN.md` |
| **P2.G 通用性优先专项计划（v1.0）** | `docs/history/P2-GENERALITY-PLAN.md` |
| **P2.G0 通用性审计（48 函数 / 45.8%）** | `docs/reports/P2.G0-GENERALITY-AUDIT.md` / `.csv` / `.json` |
| **P2.G1a 存储/ABI 设计与原型（T6 后 60.4%）** | `docs/history/P2.G1a-MEMORY-ABI.md` / `docs/reports/P2.G1a-PROTOTYPE.md` / `P2.G1a-T5.md` / `P2.G1a-T6.md` |
| **P2.G1b 通用 ISA v2（ABS/变量移位/CLZ/POPCNT/BSWAP/OR，72.9%）** | `docs/history/P2.G1b-ISA-V2.md` / `docs/reports/P2.G1b-REGRESSION.md` / `P2.G1b-ISA.md` |
| **P2.G3 通用核迁移（BFP16 纯 CGRA 1.03× / FIR8 运行期增益 / G_BFP 去留）** | `docs/reports/P2.G3-KERNELS.md` |
| **P2.G4 通用性验收（held-out 35/48 = 72.9%）** | `docs/reports/P2.G4.md` / `.csv` / `.json` |
| P3 进度/候选清单 | `docs/history/P3-STATUS.md` |
| **P3 阶段总结报告（P3.0–P3.5，841,827 拍、coverage 91.6%）** | `docs/reports/P3-FINAL-REPORT.md` |
| **P4 进度表（P4.0–P4.6 收口）** | `docs/history/P4-STATUS.md` |
| **P4 终版总结报告（P4.0–P4.6；验收 11/11）** | `docs/reports/P4-FINAL-REPORT.md` |
| **P4 中期进展报告（P4.0–P4.3，含剩余 gap）** | `docs/reports/P4-INTERIM-REPORT.md` |
| **P4 覆盖矩阵基线（15 格：7✅/3🟡/1🟠/4❌）** | `docs/COVERAGE-MATRIX-P4.md` / `docs/coverage_matrix.yaml` |
| **P4.1 NR BG1 CPU 参考译码（4 Zc bit-exact，SoC 门）** | `docs/reports/P4.1-BG1-REF.md` / `docs/reports/logs/P4.1-bg1-soc.log` |
| **P4.1b BG1/Zc=80 tiled 46/46 全阵列（deg19 双 bank 两相位链，416k 拍/2iter）** | `docs/reports/P4.1b-DEG19-ARRAY.md` / `docs/reports/P4.1b-BG1-TILED.md` |
| **P4.3 WiFi 11be 全链复跑（931,698 拍，LDPC 7.24× / 整链 1.38×）** | `docs/reports/logs/P4.3-wifi-11be.log` |
| **P4.2 LTE Turbo tiled CGRA + PDSCH 整链（S=8 流水，108 bit 0 diff，854k/8iter = 3.74×；整链 19.36M）** | `docs/reports/P4.2-TURBO-TILED.md` / `docs/reports/logs/P4.2c-lte-pdsch-cgra.log` |
| **整链级基准与阶段分解（LTE 整链 1.10×、WiFi 1.38×、smoke 3.71×；最大可优化点=FFT 18.07M=93.3%）** | `docs/reports/CHAIN-LEVEL-BASELINE.md` |
| **P4.5 FFT4096 下沉 tiled CGRA（16.2×，单次 274k；LTE 整链 2,659,645 拍 = 8.0×；P4.7 后 2,383,632 = 8.93×）** | `docs/reports/P4.5-FFT4096-TILED.md` / `docs/reports/logs/P4.5-lte-fft.log` |
| **P4.26 FFT4096 lvl1/2 W 常驻复用（FFT4096 180,548=24.58×；LTE 1,762,951=12.08×）** | `docs/reports/P4.26-FFT-W-REUSE.md` / `P4.26-lte.log` / `P4.26-fft4096-probe.log` |
| **P4.25 WiFi LDPC 驱动/调度对象 -O3 -funroll-loops（WiFi 181,232=5.58×；tiled LDPC 44,762=8.14×）** | `docs/reports/P4.25-WIFI-LDPC-O3.md` / `P4.25-wifi.log` |
| **P4.24 热点固件 -O3 -funroll-loops（LTE 1,843,618=11.55×；WiFi 190,360；Turbo 766,279；FFT4096 200,630=22.12×）** | `docs/reports/P4.24-COMPILER-OPT.md` / `P4.24-lte.log` / `P4.24-wifi.log` |
| **P4.23 LTE 解扰+解速率匹配 bin 收集（LTE 1,876,324=11.35×）** | `docs/reports/P4.23-DEMAP-COLLECT.md` / `P4.23-lte.log` |
| **P4.22 WiFi 跳过未消费训练符号（STF FFT / equalise；WiFi 205,156=5.60×）** | `docs/reports/P4.22-SKIP-TRAINING.md` / `P4.22-wifi.log` |
| **P4.21 tiled LDPC rg 调度器 packed msg/tstep 缓存（WiFi 224,023=5.56×）** | `docs/reports/P4.21-RG-PACKED.md` / `P4.21-wifi.log` |
| **P4.20 LTE 加扰 Gold 常量表（LTE 1,881,623=11.31×）** | `docs/reports/P4.20-SCRAM-TABLE.md` / `P4.20-lte.log` |
| **P4.19 Gold 序列常量表（WiFi LTF / LTE CRS；WiFi 224,733=5.54×；LTE 1,886,381=11.29×）** | `docs/reports/P4.19-CONST-TABLES.md` / `P4.19-lte.log` / `P4.19-wifi.log` |
| **P4.18 Turbo fwd / Viterbi ACS 内核直启（Turbo 801,374；LTE 1,890,280=11.26×；WiFi 235,394=5.36×）** | `docs/reports/P4.18-TURBO-VITERBI-FAST.md` / `P4.18-lte.log` / `P4.18-wifi.log` |
| **P4.17 Viterbi flags 常驻 + FFT 内核直启（LTE 1,895,312=11.23×；WiFi 236,292=5.34×；FFT4096 202,342=21.93×）** | `docs/reports/P4.17-KERNEL-FASTPATH.md` / `P4.17-lte.log` / `P4.17-wifi.log` / `P4.17-gates.log` |
| **P4.16 CPU 微优化 + WiFi 64B 对齐（ofdm rev8 化简 / estimate 符号化；LTE 1,917,168=11.10×；WiFi 238,961=5.25×）** | `docs/reports/P4.16-CPU-MICRO.md` / `P4.16-lte.log` / `P4.16-wifi.log` / `P4.16-gates.log` |
| **P4.15 驱动收紧（FFT256 stage2 W 常驻 / Viterbi packed start / AGU ready；LTE 1,930,155=11.03×；WiFi 239,877=5.18×；FFT4096 205,947=21.55×）** | `docs/reports/P4.15-DRIVER-TIGHTEN.md` / `P4.15-lte.log` / `P4.15-wifi.log` / `P4.15-gates.log` |
| **P4.14 AGU 单字 scatter 早发 AW（LTE 1,953,441=10.90×；WiFi 254,003=4.92×；FFT4096 211,776=20.95×；PPA 240,454 cells/524.91 MHz）** | `docs/reports/P4.14-AGU-EARLY-AW.md` / `P4.14-lte.log` / `P4.14-wifi.log` / `P4.14-gates.log` |
| **P4.10 LTE 小阶段再压 + 结果区/.bss 重叠修复（LTE 2,083,873 = 10.22×）** | `docs/reports/P4.10-LTE-10X.md` / `P4.10-lte-final.log` |
| **P4.9 Turbo 切片核 S=10（Turbo 810,334=3.94×；LTE 整链 2,083,873=10.22×）** | `docs/reports/P4.9-TURBO-S10.md` / `P4.9-lte-final.log` / `P4.9-turbo-cgra.log` |
| **P4.8 FFT8+twiddle 融合核 + LTE CPU 小阶段（LTE 2,083,873=10.22×；WiFi 272,783=4.58×；FFT4096 244,236）** | `docs/reports/P4.8-FUSED-FFT.md` / `P4.8-lte-final.log` / `P4.8-wifi.log` |
| **P4.7 LTE CPU 阶段优化（Gold 流式/解扰去模/OFDM 64-bit 拷贝；2,383,632 拍 = 8.93×）** | `docs/reports/P4.7-LTE-CPU-STAGES.md` / `docs/reports/logs/P4.7-lte-final.log` |
| **P4.6 WiFi 11be 整链下沉（FFT256+Viterbi；P4.6b 后 284,614 拍 = 4.43×；修复 LLR 缩放退化）** | `docs/reports/P4.6-WIFI-TILED.md` / `docs/reports/logs/P4.6-wifi-tiled.log` |
| **P3.0 [5] 均衡+解调细分 profile（demap 44,005 拍）** | `docs/reports/P3.0-RX5-PROFILE.md` / `docs/reports/logs/P3.0-rx5-profile.log` |
| **P3.1 QAM demap 下沉原型（三组 tslice 核 1536/1536 bit-exact）** | `docs/reports/P3.1-DEMAP-PROTO.md` |
| **P3.1 demap 接链（AGU burst，[5] 70,029→55,616、demap −57.2%）** | `docs/reports/P3.1-DEMAP-CHAIN.md` / `docs/reports/logs/P3.1-chain-profile.log` |
| **P3.2 [6] 内细分 profile（LDPC 51,164 / host 39,440）** | `docs/reports/P3.2-RX6-PROFILE.md` / `docs/reports/logs/P3.2-rx6-profile.log` |
| **P3.2a 位打包解扰 + SWAR sat16（16,382→7,341，[6] −7,808）** | `docs/reports/P3.2a-DESCRAMBLE-PACKED.md` |
| **P3.2b/c RM 单遍 + CRC24B 字节收集（[6] 90,604→77,102）** | `docs/reports/P3.2b-RM-CRC.md` |
| **P3.3 [1] 信道构建 + h_fft（61,802→24,940，−59.6%）** | `docs/reports/P3.3-CHANNEL-HFFT.md` / `docs/reports/logs/P3.3-rx1-profile.log` |
| LDPC 内核布局校验 | `tools/check_ldpc_kernel_map.py` |

## 3. 架构与契约

| 想了解 | 文件 |
|---|---|
| tiled 架构契约（几何/ISA/微任务/描述符） | `docs/contracts/arch.yaml` / `docs/contracts/README.md` |
| 主机 ↔ 内核 ABI | `docs/contracts/abi.md` |
| benchmark/结果字契约 | `docs/contracts/bench.md` |
| 编译器（cgracc）契约与 blocker | `docs/contracts/compiler.md` |
| 设计/验证细节 | `GPCP_RTL/docs/`（soc-ldpc-cgra-sink.md、tiled 相关） |

## 4. 关键结果（2026-12-25）

| 指标 | 当前值 | 证据 |
|---|---:|---|
| 严格同二进制 A/B（tiled CGRA vs CPU） | **3.714×**（841,827 vs 3,126,268，P3.3 通用基线） | `docs/reports/P1.0c-samebin-ab.md` |
| 位域子系统 E2 | **1.85×**（563,888 vs 1,043,082） | `docs/history/P1.3-BITDOMAIN.md` |
| LDPC 编码标准向量 | **8/8**（BG1/BG2 × Zc20/64） | `docs/reports/logs/P1.3-ldpc-stdvectors.log` |
| FFT 族 [2]+[9] | **151,126 拍**（R2.2 专用参考，`G_BFP` 已封存）；通用基线链核心 **1333 拍/2 符号**（`docs/reports/P2.G3-KERNELS.md`） | `docs/reports/logs/P2.R2.2-profile.log` / `P2.G3-KERNELS.md` |
| LDPC 稳态 | 82,868 拍/iter（目标 ≤60k） | `docs/history/P1.1-LDPC-BACKLOG.md` |
| PPA | 226,839 cells / 346,133 µm² / 531.84 MHz | `docs/TRUTH.md` |

## 5. 验收命令

```bash
bash tools/p0_accept.sh        # P0 7/7
bash tools/p1_accept.sh        # P1 8/8
```

## 6. 历史与归档

- `archive/2026-12-24-stale/`：过期文档/脚本/旧日志（100 条，只移动不删除，含恢复说明）。
- `GPCP_RTL/docs/performance-timeline.md`：性能演进时间线（历史，当前主指标用 TRUTH）。
- `docs/reports/`：所有门禁/实验日志。
