# E0 复现摘要

- 开始：2026-12-24 23:25:45
- 时限：**600 s**
- 总耗时：**314.3 s**
- 结果：**PASS 7 / FAIL 0 / 共 7**

| 目标 | 状态 | 实际(s) | 预算(s) | 日志 |
|---|---|---:|---:|---|
| `run-wlbench-tiled-ops` | PASS | 13.1 | 20 | `docs/reports/E0-logs/run-wlbench-tiled-ops.log` |
| `run-wlbench-tiled-phy-ops` | PASS | 101.2 | 180 | `docs/reports/E0-logs/run-wlbench-tiled-phy-ops.log` |
| `run-wifi-kernels` | PASS | 2.5 | 20 | `docs/reports/E0-logs/run-wifi-kernels.log` |
| `run-smoke-ops` | PASS | 55.0 | 90 | `docs/reports/E0-logs/run-smoke-ops.log` |
| `run-wlbench-ldpc-layers` | PASS | 95.3 | 120 | `docs/reports/E0-logs/run-wlbench-ldpc-layers.log` |
| `run-wlbench-wifi-ldpc` | PASS | 29.9 | 90 | `docs/reports/E0-logs/run-wlbench-wifi-ldpc.log` |
| `run-pbch-pack` | PASS | 17.2 | 30 | `docs/reports/E0-logs/run-pbch-pack.log` |

> E0 总预算必须 <600 s；实际耗时以本表为准。本次为已有构建缓存的实测；冷检出的首次 Verilator/固件构建不计入门禁逻辑（可用并行/缓存）。4 个诊断目标 `gate=false`，不进入 PASS/FAIL。
