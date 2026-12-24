# 归档区：2026-12-24-stale

> 目的：把**明确过期、重复或已不再被构建/门禁引用**的文档、脚本和临时产物移出活跃目录，避免误导开发。
>
> **本归档不删除任何文件**；所有内容可原样移回。归档项的原路径保留 `MOVED` 指针（文档）或 README 指针（目录）。

## 1. 已归档项

| 原路径 | 归档路径 | 类别 | 归档原因 | 当前替代入口 |
|---|---|---|---|---|
| `docs/arch-upgrade-eval.md` | `archive/2026-12-24-stale/docs/arch-upgrade-eval.md` | 文档 | 自述历史文档（2026-12-03）；1.03×/扩 IMEM 结论被 compact42 LDPC 下沉和 v3.1 计划取代 | `docs/development-plan-2027.md`、`docs/TRUTH.md` |
| `GPCP_RTL/docs/master-roadmap.md` | `archive/2026-12-24-stale/docs/master-roadmap.md` | 文档 | 2026-12-14 旧路线图；“仅信道编码/位域子系统”范围已作废 | `docs/development-plan-2027.md` v3.1 |
| `.wlqa/` | `archive/2026-12-24-stale/artifacts/old-wlqa/` | 脚本/日志 | 2026-11-28 一次性 QA 脚手架，不在当前 verify/P0 链路 | `GPCP_RTL/tools/verify.sh` |
| `syn/`（项目根） | `archive/2026-12-24-stale/artifacts/old-root-syn/` | 生成物/脚本 | 根目录 PPA 临时拷贝；正式脚本与基线在 `GPCP_RTL/syn/ppa/` | `GPCP_RTL/syn/ppa/` |
| `build/base_cpu.sh`、`build/base_cpu2.sh`、`build/vp_closed_loop.sh`、`build/run_widen_sta.sh` | `archive/2026-12-24-stale/scripts/old-build/` | 脚本 | 根 build 下的旧 VP/STA 一次性脚本，无当前 Makefile 引用；根 build 本身为 gitignored 旧产物 | 当前入口：`GPCP_RTL/Makefile` / `GPCP_RTL/tools/verify.sh` |
| `docs/reports/E0-logs/` 中被淘汰的 6 个日志 | `archive/2026-12-24-stale/legacy-e0-logs/` | 日志 | 旧共享架构/已知红门：cgra-smoke 超时、ldpc-cgra/crc-probe/crc-errata/new-kernels FAIL；已从 E0 验收降为 E1 legacy/known-red | `docs/reports/E0-summary.md`（仅保留 7/7 通过门） |

## 2. 已审计但**不归档**的内容（仍被引用，移动会破坏构建/证据链）

| 路径 | 原因 |
|---|---|
| `GPCP_RTL/docs/performance-timeline.md` | 历史性能时间线，但被 `docs/TRUTH.md`/P0 证据和提交记录引用；保留作证据链 |
| `GPCP_RTL/docs/p3-cgra-feasibility.md` | 2026-11-30 容量评估，仍被 README、wlbench spec 引用；虽然旧，但结论仍作容量参考 |
| `GPCP_RTL/docs/rework-session-log.md` | 历史复盘，wlbench spec 附录引用 |
| `GPCP_RTL/docs/changes-2026-12-14-cgra-layout-viterbi.md` | 历史变更记录，但仍记录关键 RTL 修复（page alias） |
| `tmp/` | 2.0 GB 临时工作区；**Makefile/诊断目标仍引用 `tmp/wl_diag.c`、`tmp/wl_cgra_*_probe.c` 等**，移动会破坏 E0 门禁 |
| `build/`、`GPCP_RTL/build/` | 构建/综合产物，`.gitignore` 已忽略，可重建；不属于源码文档 |
| `README.md §7.0` | README 本身是活跃文档，仅该节标 `STALE` 并指向 `docs/TRUTH.md` |

## 3. 归档后使用规则

1. 活跃开发只使用 `docs/development-plan-2027.md`、`docs/TRUTH.md`、`docs/contracts/`、`docs/BENCH-LADDER.md`、`docs/COVERAGE-LEDGER.md`。
2. 归档内容只读；引用时必须标注 `archive/2026-12-24-stale/...` 与 `historical`。
3. 若需恢复某个归档项，将其移回原路径并删除对应 `MOVED` 指针（见 `MANIFEST.tsv`）。
4. 切勿把 `tmp/` 或 `build/` 下的旧文件当作当前指标；它们不在真相表 `active` 记录中。

## 4. 清单

- `MANIFEST.tsv`：逐项路径、类型、大小、sha256（文件）、归档原因。
