# C15：门禁/面板自动化闭环（panel_collect + FN_PROF 钩子 + 自动归档）

> 日期：2027-01-01；类型：工具/流程自动化（AGENTS §3 落地）。无 RTL 功能改动、无编译器生成物改动；
> 综合顶层 `cgra_top_tiled` 未动（PPA 不变）。

## 0. 结论摘要

1. **面板 §1 表格改为脚本生成 + 校验**：`tools/panel_collect.py` 读归档门禁 dump + 输入清单
   `docs/reports/data/C15-panel-inputs.json` → 生成 `C15-panel.json` 与三块 markdown 自动块
   （表 A / 表 B / 表 B-2），`--update` 重写面板、`--check` 逐字校验；CI 增
   `Check progress panel auto tables` 步骤。
2. **C14 收口**：`fn_prof_report.py` 增 `--json/--md`；三门禁 make 目标加 `FN_PROF=1` 可选钩子
   （自动 syms → `--fn-prof` → report）；校验脚本从 `tmp/` 迁入 `tools/fn_prof_validate.sh`。
3. **旗标 stamp 补齐**：`WCC_FLAGS_SIG` 纳入 `WL_LTE_*PROF/WL_WIFI_*PROF/WL_TURBO_PROF/…`，
   换档自动重编，**不再手删 `.o`**。
4. **门禁自动归档**：三门禁目标日志 `tee` 到 `docs/reports/logs/<TAG>-gate-*.log`，dump 自动
   `cp` 到 `docs/reports/data/<TAG>-*-dump.txt`（`GATE_TAG` 默认 `C15` 可覆盖）。
5. **tmp 清理**：删除 36 个历史一次性 `*.py/*.sh`（probe/patch/panel/archive 脚本）；
   唯一可复用脚本（fn-prof 校验）已迁 `tools/`。
6. **C15 干净门禁基线**：NR **1,302,815**（296/296 PASS）、LTE **3,278,035**
   （crc_ok=1 tb_ok=1 stub_err=0）、WiFi **432,816**（PASS）。面板 §1 已按此自动刷新。

## 1. 改动清单

| 文件 | 改动 |
|---|---|
| `tools/panel_collect.py`（新） | dump+清单 → JSON + 面板自动块；`--json/--md/--update/--check`；内置三链结果字校验（NR marker/magic、LTE crc/tb/stub、WiFi diffs/sig/h_nz 等），校验失败拒绝生成 |
| `docs/reports/data/C15-panel-inputs.json`（新） | 输入清单（schema `C-PANEL-IN@1`）：dump 路径、CPU 基线、剔除段、内部 DMA 忙拍、provenance |
| `tools/fn_prof_report.py` | 增 `--json <out>` / `--md <out>`（全部行结构化 JSON + Top-N markdown 表） |
| `GPCP_RTL/sim/soc/Makefile` | ① `WCC_FLAGS_SIG` 补 prof 宏（§3 清单）；② 新增 `GATE_TAG/GATE_LOG_DIR/GATE_DATA_DIR/FN_PROF/FNPROF_*_FLAGS`；③ 三门禁 recipe：`set -o pipefail; … | tee [-a] <log>`、dump 自动归档、`FN_PROF=1` 自动 syms/CSV/report |
| `tools/fn_prof_validate.sh`（迁自 `tmp/c14/run_validate.sh`） | 三链 plain vs prof dump 逐字节比对 + 可选 `--baseline-bin` 旧二进制比对；支持环境变量覆盖固件 |
| `.github/workflows/ci.yml` | repo-checks 新增 `python3 tools/panel_collect.py --check docs/PROGRESS-PANEL.md` |
| `docs/PROGRESS-PANEL.md` | §1 表 A/B/B-2 改为 `PANEL-AUTO` 自动块；§0/§1 注记、§3、§4、更新行同步 |
| `tmp/` | 删除 36 个一次性脚本；仅留临时数据 dump |

`WCC_FLAGS_SIG` 新增字段：`WL_LTE_STAGE_PROF` `WL_LTE_WIN_PROF` `WL_TURBO_PROF`
`WL_WIFI_STAGE_PROF` `WL_WIFI_WIN_PROF` `WL_FFT256_PROF` `WL_FFT256_HALSTAT`
`WL_WIFI_NO_TILED_FFT` `WL_WIFI_NO_TILED_VIT` `WL_FFT256_TBURST` `WL_FFT256_S2SPAIR`
`WL_FFT256_S1SPAIR`（均在逐对象编译行注入、原先不进 stamp）。

## 2. 用法

```
# 门禁（自动写 logs/<TAG>-gate-*.log 与 data/<TAG>-*-dump.txt；FN_PROF=1 额外产 fnprof）
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke GATE_TAG=C15 FN_PROF=1
# 面板自动表格：生成/刷新/校验
python3 tools/panel_collect.py --json docs/reports/data/C15-panel.json \
    --md docs/reports/C15-PANEL-TABLES.md --update docs/PROGRESS-PANEL.md
python3 tools/panel_collect.py --check docs/PROGRESS-PANEL.md   # CI 同一命令
# 零扰动校验（可选旧二进制对照）
bash tools/fn_prof_validate.sh --baseline-bin <old-Vgpcp_soc>
```

## 3. 验证

- `panel_collect.py --check docs/PROGRESS-PANEL.md`：PASS（三块自动表与重算逐字一致）。
- **NR 门禁端到端**（live）：`make run-wlbench-cgra-tiled-smoke FN_PROF=1 GATE_TAG=C15`
  → PASS；`cycles=1,302,815`；日志 13 KB 自动落 `C15-gate-nr.log`；dump 自动归档刷新
  `C15-nr-dump.txt`；产出 `nr.fnprof.{csv,json,md}`（176 函数；md 归档 `docs/reports/C15-NR-FNPROF.md`）。重编译布局抖动
  −0.23% vs 13:49 构建（1,305,791）。
- **LTE/WiFi 干净门禁值**（独立 BUILD：`sw_c15_lte` / `sw_c15_wifi`，同门禁编译旗标）：
  LTE `cycles=3,278,035`（`crc_ok=1 tb_ok=1 stub_err=0`，checker PASS）；
  WiFi `t_hw=432,816`（checker `[PASS]`，`data_diffs=0 cw_diffs=0 sig_cpu_diff=0/42`）。
  > 注：工作区 `wlbench_cgra/core/wl_turbo_cgra.c` 存在未提交 WIP；LTE 构建临时使用
  > HEAD 版本并在构建后原样还原（sha256 校验一致，未改动他人 WIP）。门禁 recipe 的
  > `tee`/归档对 LTE/WiFi 以 `make -n` 验证展开（NR 已 live 验证）。
- **fn_prof_validate.sh**（干净固件）：`NR/LTE/WiFi plain vs prof dump 逐字节一致`、
  `NR old-bin vs new-bin 一致` → PASS（`logs/C15-fnprof-validate.log`）。
- 契约/布局：`check_contracts.py` PASS、`check_layout.py --refs --strict` 0/0。

## 4. 面板刷新后关键值（自动生成，详见 `data/C15-panel.json`）

| 链 | 含仿真拍数 | 实际运行净拍数 | 加速比（含/实际） | CGRA 利用率（含/实际） | AGU（含/实际） | 总线事务（含/实际） |
|---|---:|---:|---:|---:|---:|---:|
| NR | 1,302,815 | 795,701 | 5.89× / 9.00× | 3.36% / 5.51% | 5.60% / 9.16% | 5.29% / 8.65% |
| LTE | 3,278,035 | 3,278,031 | 6.19× / 6.19× | 11.41% / 11.41% | 13.06% / 13.06% | 17.12% / 17.12% |
| WiFi | 432,816 | 432,816 | 6.04× / 6.04× | 8.18% / 8.18% | 48.23% / 48.23% | 48.54% / 48.54% |

## 5. 限制与后续

- CPU 基线与剔除段仍是清单常量（有 provenance，但未自动重跑 CPU-only/prof 构建）。
- 自动块只覆盖面板 §1 三张表；§0/§2/§3 叙述与算子级 prof 数据仍手写（§2 口径为各轮 prof 快照）。
- 清单按轮次归档（`C15-panel-inputs.json`）；下一轮更新 dump/清单后 `--update` 即可。
- 后续：面板 §2（Top 行/窗口利用率）与双口径剔除段接入自动采集；CPU-only 基线脚本化。
