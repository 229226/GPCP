# P0 验收包（P0 Acceptance）

> 验收命令：`bash tools/p0_accept.sh`（快速，校验已保存证据）或 `bash tools/p0_accept.sh --full`（重跑 E0，约 5 分钟）。
> 基线 tag：`baseline-2026-12-24`。验收日期：2026-12-24（P0.7）。

## 1. 总结果

```text
P0 RESULT: PASS (7/7)
```

| 检查项 | 结果 | 证据路径 | 复现命令 |
|---|---|---|---|
| P0.1 算子覆盖账本 | PASS | `docs/coverage_ledger.json` / `docs/history/COVERAGE-LEDGER.md` / `docs/reports/logs/P0.1-coverage.log` | `python3 tools/check_coverage_ledger.py` |
| P0.2 评估阶梯标签 | PASS | `docs/bench_ladder.yaml` / `docs/BENCH-LADDER.md` / `docs/reports/logs/P0.2-bench-ladder.log` | `python3 tools/check_bench_ladder.py` |
| P0.3 四份契约 | PASS | `docs/contracts/{arch.yaml,abi.md,bench.md,compiler.md}` / `docs/reports/logs/P0.3-contracts.log` | `python3 tools/check_contracts.py` |
| P0.4 真相表 | PASS | `docs/TRUTH.md` / `docs/reports/logs/P0.4-truth.log` | `python3 tools/check_truth.py` |
| P0.5 E0 复现入口 | PASS | `docs/reports/E0-summary.md` / `docs/reports/data/E0-summary.json` / `docs/reports/E0-logs/` | `python3 tools/check_e0_summary.py`（或 `python3 tools/reproduce_level.py --level E0`） |
| P0.6 三轨看板 | PASS | `docs/THREE-TRACK.md` / `docs/three_track.json` / `docs/reports/logs/P0.6-three-track.log` | `python3 tools/check_three_track.py` |
| P0.7 基线包 | PASS | `tools/p0_accept.sh` / 本文件 / tag `baseline-2026-12-24` | `bash tools/p0_accept.sh` |

## 2. 各检查的关键结果

### P0.1 覆盖账本

- 3 个 workload：NR 1 PRB（12 stages）、WiFi 11be（4 stages）、LTE Turbo（2 stages，block-only 标注 `block_only_unmeasured`）。
- NR：net current **641,195** 拍；CPU 基线（V1c）**3,083,830** 拍；`offload_coverage` **70.3%**；`runtime_share` **8.1%**。
- WiFi：net current **932,002** 拍；CPU 基线 **1,279,607** 拍；offload **31.6%**；runtime **6.1%**。
- 校验：字段完整、share 和 1.00±0.05、无重复 stage。

### P0.2 评估阶梯

- 145 个目标 100% 分类（`run-*` 111 + `soc-run-*` 34），无 unknown / 空标签 / 空预算。
- 分布：E0=11（gate=true 7 + 诊断 4）、E1=37、E2=24、E3=72、E4=1。
- E0 总预算 590 s < 600 s；E0 gate 实测 314.3 s。

### P0.3 四份契约

- arch：16 tile / 每 tile 2×64 字 / 总 SPAD 2048 / IMEM 512×64 / `op[33:30]` 4-bit。
- abi 15/15、bench 13/13、compiler blockers 9/9。
- 已知差异 2 条（P1 前修正）：
  1. `target_tiled.yaml isa.op_bits=5` vs RTL 4-bit；
  2. `model.yaml time_model.max_run_cycles=2048` vs tiled RTL 512 行。

### P0.4 真相表

- P0.4 时为 33 条记录、33 个唯一 id、0 缺失字段、0 冲突、5 条 stale；P1/P2 追加后当前 **44 条**（0 冲突、6 条 stale）。
- `README.md §7.0` 与 `GPCP_RTL/docs/master-roadmap.md` 文件头已加 STALE 指针。

### P0.5 E0 复现

| 目标 | 耗时 |
|---|---:|
| `run-wlbench-tiled-ops` | 13.1 s |
| `run-wlbench-tiled-phy-ops` | 101.2 s |
| `run-wifi-kernels` | 2.5 s |
| `run-smoke-ops` | 55.0 s |
| `run-wlbench-ldpc-layers` | 95.3 s |
| `run-wlbench-wifi-ldpc` | 29.9 s |
| `run-pbch-pack` | 17.2 s |
| **合计** | **314.3 s < 600 s（P0.5 首跑）** |

- 结果：**PASS 7 / FAIL 0**。
- 注：E0 需在 WSL 下执行（Windows 本机无 GNU make 工具链）；`reproduce_level.py` 默认 `make -C GPCP_RTL/sim/soc`，在 WSL 中运行。
- 4 个纯诊断目标（`run-wl-diag`、`run-wl-spad-probe`、`run-wl-hist-probe`、`run-wl-word-probe`）标记 `gate=false`，不参与 PASS/FAIL。

### P0.6 三轨看板

- H=H2、C=C0、B=B1–B2；最大差距 **2**（上限 1）→ **VIOLATED**。
- P1 目标：H2 / C1 / B2。
- 结论：P0–P1 优先补 C 轨与 B 轨，不新增 RTL 功能。

### P0.7 基线包

- `git status` 干净；
- tag `baseline-2026-12-24` 存在；
- `git diff --stat HEAD -- GPCP_RTL/rtl GPCP_RTL/sw/soc/gen` 为空（无 RTL/微码改动）。

## 3. 零副作用声明

P0 期间修改的源码仅限**软件/构建工具**，不改变现有 tiled 目标行为：

| 文件 | 改动 | 说明 |
|---|---|---|
| `GPCP_RTL/sw/soc/bench/wlbench_cgra_bm.c` | 增加 `WL_CPU_ONLY` 守卫 | 用于 V1/V1b/V1c CPU 基线构建，不影响 tiled 默认构建 |
| `GPCP_RTL/sw/soc/Makefile` | 新增 `wlbench_cgra_cpu_bm` / `wlbench_cgra_sameabi_cpu_bm` / `wlbench_cgra_v1c_cpu_bm` 目标 | 只新增目标，不改旧目标 |
| `GPCP_RTL/sim/soc/Makefile` | 新增 `run-wlbench-cgra-cpu-profile` / `run-wlbench-cgra-sameabi-cpu-profile` / `run-wlbench-cgra-v1c-cpu-profile` 目标 | 只新增目标 |
| `wlbench_cgra/core/wl_ldpc.c` | `#if WL_CGRA_LEAF && !defined(WL_LDPC_CPU_ONLY)` | 新增仅在新构建生效的守卫；默认构建行为不变 |
| `.gitignore` | 忽略归档副产物 / `.workbuddy/` | 无源码影响 |
| `README.md` | §7.0 指向 `docs/TRUTH.md` 的 STALE 提示 | 文档 |
| `GPCP_RTL/docs/master-roadmap.md` / `docs/history/arch-upgrade-eval.md` | 原文件移到 `archive/`，原路径留 MOVED 指针 | 文档 |

`GPCP_RTL/rtl/`、`GPCP_RTL/sw/soc/gen/`（RTL/微码）**无改动**。

## 4. 归档

- 归档区：`archive/2026-12-24-stale/`（`README.md` + `MANIFEST.tsv`，100 条记录，只移动不删除）。
- 已归档：旧评估文档、旧路线图、`.wlqa/`、根 `syn/`、旧 build 脚本、旧 E0 失败日志。
- 未归档（有引用/可重建）：`tmp/`、`build/`、`GPCP_RTL/build/`、`performance-timeline.md` 等。

## 5. 已知遗留（不阻塞 P0，P1 处理）

1. `target_tiled.yaml` 的 `isa.op_bits` 与 `model.yaml` 的 `max_run_cycles` 配置不一致（P0.3 warnings）。
2. strict same-binary A/B 尚未完成（V1c 为 same-source CGRA-off）；P1.0 前置门。
3. E0 的 4 个诊断目标无 PASS/FAIL 判据；保持 `gate=false`。
4. 旧共享架构目标（`cgra-smoke` / `ldpc-cgra` / `crc-probe` / `crc-errata` / `new-kernels`）已降级为 E1 legacy/known-red，不进入 P0 验收。
