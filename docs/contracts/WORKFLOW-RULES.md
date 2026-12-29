# GPCP 工作流与仓库卫生总规则（唯一权威规则源）

> 生效：2026-12-29。合并自 `README.md` §2/§4.2、`docs/reports/PROGRESS-PANEL.md`、
> `docs/reports/NIGHT-RUN-STATE.md`、`docs/reports/P4.47-OPERATOR-GRANULARITY.md` 及对话中用户逐步下达的规则。
> 冲突时以本文件为准；修改本文件须经用户明确同意。

---

## 1. 平台职责铁律（引自 README §2 R1–R6）

| 编号 | 铁律 | 要点 |
|---|---|---|
| R1 | SoC 正确性 = 自己的测试集 | `GPCP_RTL/sim/soc/suite/` + `GPCP_RTL/tools/verify.sh quick\|full\|slow\|smart`；`run-wlbench*` 仅覆盖/回归 |
| R2 | 编译产物数值正确性 = VP 对账 | `run_vp_cgra.sh` + `mixed_check.py` + `probe_cgra.sh`；VP 是功能参考，不是周期参考 |
| R3 | VP 精度 = 一次性审计 | kernel 级中位误差 ≤10%、p90 ≤20% 才用于趋势；禁止 VP cycles 进论文主表 |
| R4 | 性能主判据 = RTL 同二进制 A/B | 同负载同输入 CGRA on/off；禁止用 VP 标定扣减模型宣称端到端加速比 |
| R5 | wlbench 是代理负载 | 论文主表用 3GPP/802.11 微基准 + RTL 全链，wlbench 只做回归与相对比较 |
| R6 | 架构评价 = cycles/bit + PPA + 覆盖率 + 可编程性 | 单一 workload 加速比不作数 |

算子下沉按 `README.md` §4.2（按允许精度最大化下沉，禁止以"少改、保守"为由不下沉）。

---

## 2. 量化指标白名单与口径（严格约束）

### 2.1 只允许报这 4 项利用率，且一律用表格

| 指标 | 唯一定义 |
|---|---|
| CGRA 利用率 | `array_busy / 拍数` |
| CGRA 运行中利用率 | `(issued − nop) / issued` |
| AGU 占用率 | `perf_agu_busy / 拍数` |
| 总线带宽占用率 | `dma_beats / 拍数` |

- **禁止估算、禁止新增指标、禁止口头报数**；未采集写「未采集」。
- 覆盖 **NR / LTE / WiFi 三整链**，整链归一化与算子窗口两层级都要报。
- 周期与 CPU 基线、最大可优化点分**双口径**：「含仿真」与「实际运行」（剔除仿真台架函数，实测扣减）。
- 仿真台架剔除清单：NR 为 `init / pack / [1] / [3] / mac 信道推进 / 到达 / EVM / info 回写 / ph_conv_channel`；LTE 为 `lte_received + lte_channel`；WiFi 无。
- 同二进制 A/B 判据：`same_results=True`，296 个结果字逐字 + 3 个派生统计字容差。

### 2.2 最大可优化点粒度与防误判

- 粒度为**算子/函数级**，最小到「LDPC 译码」这类可独立计时、可独立优化的功能单元；**禁止捆绑**（「解扰+RM+LDPC 译码+CRC」不合格，必须拆成 4 条）。
- **已下沉 / 部分下沉也算 ✓** 可优化点（例：WiFi FFT256 必须计入）。
- 每链必须单独给出「周期占用前三（函数/算子）」表，分**含仿真**与**实际运行**两套，作为选点的防误判校验。
- 必须区分「易下沉到 CGRA」与「已判定软件平台」两类判定；判定软件平台需给出窗口利用率证据。

### 2.3 仿真真实性标注

- 当前 RTL 仿真的 SoC 主存（64 MiB）是理想零延迟、1 beat/拍的行为级数组，无 DDR 控制器/刷新/行冲突；所有拍数均为「理想存储下的 RTL 周期数」，**不得直接换算板级 ns/ms 或宣称板级加速比**。
- 已建 DDR4-3200 参考模型（`--trace mem` + Ramulator 2 + `tools/ddr/replay_mem_trace.cpp`）与默认关闭的 RTL 快速旋钮（`--mem-rd-base/--mem-wr-base/--mem-single-extra/--mem-tail-add/--mem-tail-pct/--mem-cpu-en/--mem-cgra-en`）。引用 DDR 口径时必须注明「trace-driven 开环参考」或「快速模型档位」，并与 ideal 口径并列。

---

## 3. 循环优化流程（用户 2026-12-28 定规则）

1. **选链**：从 NR / LTE / WiFi 三整链中选「**实际运行口径 CGRA 利用率最低**」者。
2. **选点**：取该链「**实际运行口径最大可优化点**」（算子级 top3 按拍数降序第一个 ✓；先以第 2.2 节前三表校验）。
3. **执行**：软件优先；若涉及硬件架构变更按第 4 节处理。
4. **门禁**：只跑该链门禁，须 bit-exact PASS：
   - NR：`make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke`（296/296 + stub_err/sat=0 + exit 0x600D）
   - LTE：`make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra`
   - WiFi：`make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be`
   - 负结果或整链回归**必须回退**，并记录负结果报告。
5. **落账**：更新 `docs/reports/PROGRESS-PANEL.md`、`docs/reports/CHAIN-LEVEL-BASELINE.md`、`.workbuddy/memory/MEMORY.md` 与当日日志，然后 git 提交。
6. **重算**：重算三链实际 CGRA 利用率，进入下一轮；**无用户叫停不得停下**。
7. **止损**：同一优化点连续 2 轮无收益 → 换点或换链。

### 4. 重大硬件修改决策（需用户确认，不得自行实施）

出现以下情况时：**写入 `docs/reports/PENDING-HW-DECISIONS.md`**（背景 / 收益 / 风险 / 建议），跳过该点继续其它软件可优化点或下一条链：
- RTL 修改（尤其影响 `cgra_top_tiled` 面积 / fmax / 时序，需重综合 + OpenSTA）
- SPAD 容量/端口、AGU 硬件队列/带宽、DMA 位宽、阵列规模等架构变更
- 任何需要改 golden 数值契约、改变 bit-exact 语义的方案

当前待决项：H-01 SPAD 扩容（20–24 KiB）、H-02 AGU 层队列、H-03 FFT64 kernel 首装移入 boot（非硬件）、H-04 FFT4096 burst scatter。

---

## 5. 面板与回复规范

- 面板以文档维护：`docs/reports/PROGRESS-PANEL.md`，四段结构（循环优化状态 / 整链 / 最大可优化点 / 本轮状态），数值一律表格。
- 对话回复**只留一行面板指针**，不重复粘贴大表；答疑类回复可给结论表，末尾仍附指针。
- 夜间状态与轮次记录：`docs/reports/NIGHT-RUN-STATE.md`；硬件决策队列：`docs/reports/PENDING-HW-DECISIONS.md`；整链基准：`docs/reports/CHAIN-LEVEL-BASELINE.md`。
- 夜间运行方式：在**本对话内**连续自动循环，**不设定时任务**；用户授权期限见 `NIGHT-RUN-STATE.md`。

---

## 6. 产物生命周期与仓库卫生铁律（D1–D8）

| 编号 | 规则 | 量化约束（可判定） |
|---|---|---|
| **D1 产物分区** | 生成物只能落在指定目录，禁止散落源码树；**删目录前必须确认无追踪文件** | 允许：`GPCP_RTL/build/`、`GPCP_RTL/sim/*/build*`、`vp/build*`、`cgracc/build/`、`docs/reports/traces/`；一次性实验一律进 `tmp/`。`git ls-files <path>` 非空时**禁止整目录删除**，只能删内部生成物（如 `GPCP_RTL/sim/cgra`、`sim/fp32`、`sim/tiled` 含 Makefile/tb 源码） |
| **D2 索引准入** | 命中 `.gitignore` 的文件不得进入 git 索引 | `git ls-files \| git check-ignore --no-index --stdin` 输出**只能**是白名单（当前 115 个 `GPCP_RTL/sw/soc/gen/*.h`，不可移除，见 `GPCP_RTL/.gitignore` 注释） |
| **D3 留存上限** | 带时间戳的迭代产物只留最近 2 次；PPA 只留 STA 所需最终网表 + 报告 | `*_pwr_*` / `*_sta_*` 目录 ≤2；单次综合网表导出 ≤3 个版本 |
| **D4 大文件门槛** | 单个 ≥50 MB 或单目录 ≥200 MB 的生成物必须登记或删除 | 登记路径/用途/到期轮次到 `docs/reports/ARTIFACT-LEDGER.md`（按需创建）；未登记即删 |
| **D5 工具链单版本** | `third_party/` 每类工具只保留一个版本；下载包解压后即删 | 同族目录 ≤1；`*.tgz`/`*.tar.gz` 数量 = 0 |
| **D6 调试开关默认关** | 写出 GB 级文件的开关默认关，用完即删 | `CVA6_INSTR_TRACE=0`；`*.dasm`、`.gch` 不视为证据，门禁后可清 |
| **D7 夜间循环收尾** | 每轮提交前执行「清理 + 体检」，再进下一轮 | `tmp/` 中 >24h 未访问文件清除；体检三条命令全过才提交 |
| **D8 证据与缓存分离** | 门禁日志/checker 结果属证据永久保留；编译缓存属消耗品可随时删 | 保留 `docs/reports/*.log`、`*_dump.txt`、`DDR4_3200_PROFILES.txt`；可删 `build*/`、`.gch`、`*.trace` |

**每轮体检命令**（输出贴进面板一行）：
```bash
git ls-files | git check-ignore --no-index --stdin | wc -l          # 期望 115（白名单）
git status --short | grep '^ D'                                     # 必须为空（防误删追踪源码）
find . -type f -size +50M -not -path './.git/*'                     # 逐项登记或删除
du -sh GPCP_RTL/build GPCP_RTL/third_party tmp docs/reports         # 超阈值告警
```

**PowerShell 5.1 说明**：不支持 `&&` 与 `rm -rf`，须用 `;` 与 `Remove-Item -Recurse -Force`。

---

## 7. 规则权威与修订

- 本文件是唯一权威规则源；`README.md` §2 保留平台铁律原文并指向本文件。
- 用户新增/修改规则时，先更新本文件再执行；自动循环不得自行修改本文件。
