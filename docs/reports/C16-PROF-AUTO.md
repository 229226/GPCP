# C16：面板剩余手工项自动采集（CPU 基线 / 双口径剔除段 / §2 prof / §3 能力）

> 日期：2027-01-01；类型：工具/流程自动化（AGENTS §3 落地；C15 的收尾）。
> 无 RTL / 固件 / 编译器生成物改动。`C15-panel-inputs.json` 由脚本生成，不再手工维护常量。
> **后续（C17）**：下文 §4 的「WiFi §2 Top3 手工保留项」已通过重采 4 档 `WL_WIFI_WIN_PROF` 消除，
> 见 `docs/reports/C17-WIFI-WIN-AUTO.md`；面板数值现无手工常量。

## 0. 结论摘要

1. **CPU 基线、剔除段、内部 DMA 忙拍全部自动解析**：`tools/panel_prof.py` 从
   `docs/reports/data/C15-panel-sources.json` 指向的归档 dump 计算；NR 剔除
   **507,114 / 507,607**、内部 DMA 忙拍 **2,289** 与 P4.69/C10 实测逐字一致；
   LTE 剔除 **4**、CPU 基线 **20,299,537**（P4.69 CPU-only 归档）；WiFi CPU **2,615,388**、
   剔除 **0**。
2. **面板自动块扩展到 8 块**：新增 `SEC0-STATE`、`SEC2-TOP-SIM`、`SEC2-TOP-ACTUAL`、
   `SEC2-WIN-UTIL`、`SEC3-COMPILER`；连同 C15 的表 A/B/B-2，面板 §0/§1/§2/§3 的所有数值表与
   选链排序行均由 `tools/panel_collect.py --update` 生成，`--check` 校验；CI 无需改动即已覆盖
   （CI 调用的就是 `--check`）。
3. **§3 指标自动统计**：held-out 35/48 = 72.9%、tiled emit 核 65、覆盖矩阵 26✅/31、
   技术债 open 9/closed 4、编译器账本 done 10/其它 4。
4. **唯一保留的手工数值**：WiFi §2 Top3 三条拍数（Viterbi 227,135 / FFT256+前端 155,092 /
   tiled LDPC 49,625），来源 C8/C12 报告，清单中明标「待重采」并给出迁移触发条件（重采
   WiFi `WL_WIFI_WIN_PROF=0..3`）；占比由脚本按当前整链拍数重算。
5. `docs/PROGRESS-PANEL.md` §0/§1/§2/§3 数值已同步到 C16 自动结果。

## 1. 改动清单

| 文件 | 改动 |
|---|---|
| `tools/panel_prof.py`（新） | `resolve_sources()`、`collect_ctx()` 与 5 个渲染器：从归档 dump/账本解析 CPU 基线、剔除段、内部 DMA 忙拍、§0 选链行、§2 Top3/窗口利用率、§3 编译器能力 |
| `tools/panel_collect.py` | 新增 `--sources`（默认 `C15-panel-sources.json`）与 `--resolve`；默认自动解析输入清单（消除手工常量）；`BLOCKS` 扩到 8 块 |
| `docs/reports/data/C15-panel-sources.json`（新） | 原始证据源清单（`C-PANEL-SRC@1`）：三链 gate/cpu/prof/window dump、编译器账本路径、WiFi Top3 手工保留项及 provenance |
| `docs/reports/data/C15-{nr,lte,wifi}-*dump.txt`（新 10 份） | 从 `GPCP_RTL/sim/soc/build_tiled/` 与 `docs/history/data/`、`C7/C10` 报告数据归档的 CPU/samebin/prof/window 原始 dump，保证 CI 可复现 |
| `docs/reports/data/C15-panel-inputs.json` | 变为脚本生成（由 `--resolve` 写出，含来源与公式 provenance） |
| `docs/PROGRESS-PANEL.md` | §0/§2/§3 插入 5 个 `PANEL-AUTO` 块，手动表格移除；§1 注记与 §4 本轮状态同步 |

## 2. 自动解析公式

| 项 | 来源 dump | 公式 |
|---|---|---|
| NR `deduct_sim` / `deduct_cpu` | `C15-nr-prof-win-dump.txt` / `C15-nr-prof-cpumode-dump.txt` | `init + pack + prof[1] + prof[3] + mac[0] + mac[1] + rx5[6] + rx6[7] + RESULT_BASE[572]` = **507,114 / 507,607** |
| NR `cpu_sim` / `cpu_actual` | `C15-nr-samebin-cpu-dump.txt` + `deduct_cpu` | `7,667,147` / `cpu_sim − deduct_cpu` = **7,159,540** |
| NR 内部 DMA 忙拍 | `C15-nr-prof-dma-dump.txt` | `RESULT_BASE[620]` = **2,289** |
| LTE `deduct_sim` | `C15-lte-stage-dump.txt` | `w[17] (lte_received) + w[24] (lte_channel)` = **4** |
| LTE `cpu_sim` / `cpu_actual` | `C15-lte-cpu-dump.txt` | meta `cycles` = **20,299,537**（P4.69 CPU-only 归档；较旧手工常量 20,290,447 高 0.04%，加速比仍 6.19×） |
| WiFi `cpu_sim` / `deduct_sim` | `C15-wifi-cpu-dump.txt` | meta `cycles` = **2,615,388**；剔除 0 |
| §2 NR Top3 / 窗口 | `C15-nr-prof-win-dump.txt`、`C15-nr-prof-actual-dump.txt` | `pr[3..14]`、`RESULT_BASE[528..587]`、`[598..606]` |
| §2 LTE Top3 / 窗口 | `C15-lte-stage-dump.txt`、`C15-lte-win{1,2}-dump.txt` | `w[16..29]` 阶段拍数、`w[64..129]` 66-counter 窗口 |
| §3 编译器能力 | `S2-heldout-48-costs.json`、`manifest.json`、`coverage_matrix.yaml`、`TECH-DEBT.json`、`COMPILER-BACKLOG.md` | 直接计数（35/48、65、26✅/31、9/4、10/4） |

## 3. 验证

- `python3 tools/panel_collect.py --check docs/PROGRESS-PANEL.md`：8 块全部 OK。
- 自动解析结果与 P4.69/C10 实测逐字对账：NR 剔除 507,114/507,607、内部 DMA 2,289；
  §2 NR 窗口 118,005/120,442/94,475 与 LTE 窗口 958,863/500,387 及利用率均与既有报告一致。
- `check_contracts.py` PASS、`check_layout.py --refs --strict` 0/0、pytest 429 passed / 11 xfailed。

## 4. 限制与迁移触发

- **WiFi §2 Top3 三条拍数**：C8 后未重采 `WL_WIFI_WIN_PROF=0..3`，清单中保留 C8/C12 报告实测值并
  标注「待重采」；一旦重采 4 档窗口，把 `C15-panel-sources.json` 的 `wifi.win_prof` 与
  `manual_top3` 替换为新 dump，按 C15 的 `WCC_FLAGS_SIG` 自动重编即可全自动化。
- §0/§2/§3 的判定叙述与历史结论仍为手写文本；数值均已自动块化并按 CI 校验。
- CPU-only 基线是既有归档 dump 的自动读取，不重新编译 CPU-only 固件（若代码变化需重跑对应基线构建并更新清单路径）。
