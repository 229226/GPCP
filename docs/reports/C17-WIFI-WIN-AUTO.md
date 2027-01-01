# C17：WiFi 4 档 WIN_PROF 重采与面板手工数值清零

> 日期：2027-01-01；类型：工具/流程自动化（AGENTS §3；C16 剩余手工项的收尾）。
> 无 RTL / 固件逻辑 / 编译器生成物改动；仅新增可复用采集脚本、归档 4 档窗口 dump 并更新面板自动解析。

## 0. 结论

1. **WiFi 4 档窗口全部重采**：`tools/wifi_win_collect.py` 一键按
   `WL_WIFI_STAGE_PROF=1 WL_WIFI_WIN_PROF=0..3` 在独立 BUILD 目录重建干净固件、跑仿真并用
   `check_wifi_11be.py` 校验，**4/4 `[PASS]`**。因 `WCC_FLAGS_SIG` 已包含 prof/窗口宏，换档自动重编，
   无需手删 `.o`。
2. **面板手工数值清零**：`C15-panel-sources.json` 删除 `manual_top3`，`wifi.win_prof` 填 4 档归档 dump；
   `tools/panel_prof.py` 改为按窗口拍数降序自动算 WiFi §2 Top3 与 4 行窗口硬件利用率，并校验档位齐全
   `{0,1,2,3}`。面板 8 块 `PANEL-AUTO` 已无任何手工数值常量。
3. **新口径 WiFi Top3（含仿真/实际运行同值，剔除 0，分母 432,816）**：
   `Viterbi` **230,271 / 53.20%**（✓）、`FFT256+前端` **86,194 / 19.91%**（✓）、
   `est+eq+demap` **74,051 / 17.11%**（✗CPU）；`tiled LDPC` 54,128 / 12.51% 列第 4。
   WiFi 最大可优化点仍为 `Viterbi`；面板选链结论（下一轮 NR）不变。

## 1. 采集方法与改动清单

| 文件 | 改动 |
|---|---|
| `tools/wifi_win_collect.py`（新） | `--tag` 一键循环 0..3：make（独立 BUILD、STAGE_PROF=1、WIN_PROF=k）→ 仿真 dump → checker PASS → 输出 `<tag>-wifi-win-collect.json` |
| `docs/reports/data/C16-wifi-win{0..3}-dump.txt`（新 4 份） | 4 档窗口归档原始 dump（`res[64..129]` 66-counter 窗口） |
| `docs/reports/data/C16-wifi-win-collect.json`（新） | 每档 name / dump / 7 项计数器摘要 |
| `docs/reports/logs/C16-wifi-win{0..3}.log`（新 4 份） | 每档编译+仿真+checker 日志 |
| `docs/reports/data/C15-panel-sources.json` | `wifi.win_prof` 填 4 档，删除 `manual_top3`，`round=C17` |
| `tools/panel_prof.py` | `_wifi_top` 按窗口拍数降序自动取 Top3；`render_win_util` 自动渲染 4 行；`collect_ctx` 校验档位齐全 |
| `docs/PROGRESS-PANEL.md` | §2 三表与判定说明、头部更新行、§4 本轮状态同步 |

采集命令（WSL Ubuntu-22.04，仓库根目录）：
```
python3 tools/wifi_win_collect.py --tag C16
python3 tools/panel_collect.py --resolve docs/reports/data/C15-panel-inputs.json \
    --json docs/reports/data/C15-panel.json --md docs/reports/C15-PANEL-TABLES.md \
    --update docs/PROGRESS-PANEL.md
python3 tools/panel_collect.py --check docs/PROGRESS-PANEL.md
```

## 2. 4 档窗口实测（`res[64..129]` 差分，DDR-M）

| 档 | 算子 | 窗口拍数 | 占整链 | CGRA 利用率 | CGRA 运行中 | AGU 占用 | 总线带宽 | 总线事务 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 0 | FFT256+前端（`wifi_ofdm_demodulate_fft`） | 86,194 | 19.91% | 14.88% | 99.2% | 43.12% | 13.44% | 44.64% |
| 1 | Viterbi（`wifi_viterbi`） | 230,271 | 53.20% | 6.11% | 99.7% | 67.48% | 3.07% | 67.54% |
| 2 | tiled LDPC（`wl_wifi_decode_cgra_tiled`） | 54,128 | 12.51% | 15.70% | 98.9% | 28.86% | 9.36% | 28.74% |
| 3 | est+eq+demap（CPU，未下沉） | 74,051 | 17.11% | 0.00% | 未采集（`inst_issued=0`） | 0.00% | 0.00% | 0.00% |

**与 C16 清单旧手工值的差异**：旧值来自不同构建与不同口径的阶段/计时摘抄
（Viterbi 227,135、FFT256+前端 155,092、tiled LDPC 49,625 = `t_hw_ldpc`）；本轮统一改为
`WL_WIFI_STAGE_PROF=1 + WL_WIFI_WIN_PROF=k` 的 66-counter 窗口差分，其中档 2 含 `perf_clear` 与
66 次 `perf_read` 自身开销（故 54,128 高于纯 `t_hw_ldpc` 49,658）。窗口值只用于算利用率占比，
整链拍数仍以 C15 门禁构建（432,816）为准。

## 3. 验证与剩余限制

- 4/4 `check_wifi_11be.py [PASS]`（bit-exact 与门禁一致）；`panel_collect.py --check` 8 块 OK；
  `check_layout.py --refs --strict` 0/0、`check_contracts.py` PASS。
- 剩余标「未采集」的窗口：LTE `Turbo 译码`（C13a 后未重采）；WiFi 档 3 为纯 CPU 段，
  `inst_issued=0` 故「CGRA 运行中利用率」按规则写「未采集」，不估算。
- 面板 §0/§2/§3 的判定叙述与历史结论为手写文本；所有数值表已脚本生成并由 CI 校验。
