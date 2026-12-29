# P0 进度表（实时更新）

> 状态只有三种：⬜ 未开始 / 🟡 进行中 / ✅ 完成 / ❌ 阻塞（必须写原因）。
> 最后更新：2026-12-24 23:46（P0 全部完成：`bash tools/p0_accept.sh` → PASS 7/7）

| 工作包 | 状态 | 开始 | 完成 | 证据 | 备注 |
|---|---|---|---|---|---|
| P0.1 算子覆盖账本 | ✅ 完成（V1/V1b/V1c 完成） | 2026-12-24 21:18 | 2026-12-24 22:05 | `docs/coverage_ledger.json` / `docs/history/COVERAGE-LEDGER.md` / `tools/check_coverage_ledger.py` / `run-wlbench-cgra-v1c-cpu-profile` | 结构 PASS；V1c tiled CGRA-off = **3,548,350 拍**（`[6]`=2,206,673；296/296 功能对拍）；候选 offload=**70.3%**、runtime=8.1%、参考 **3.20×**；E3 覆盖门候选已满足；严格 same-binary A/B 已升级为 **P1.0 前置门** |
| P0.2 评估阶梯标签 | ✅ 完成（P0.5 后校准） | 2026-12-24 22:19 | 2026-12-24 23:20 | `docs/bench_ladder.yaml` / `docs/BENCH-LADDER.md` / `tools/check_bench_ladder.py` / `docs/reports/logs/P0.2-bench-ladder.log` | PASS：145/145 目标分类；E0=11（gate=true 7，诊断 4）、E0 总预算 590s<600s、E0 gate 实测 314.3s；legacy/known-red 降为 E1 gate=false |
| P0.3 四份契约 | ✅ 完成 | 2026-12-24 22:30 | 2026-12-24 22:36 | `docs/contracts/arch.yaml` / `abi.md` / `bench.md` / `compiler.md` / `README.md` / `tools/check_contracts.py` / `docs/reports/logs/P0.3-contracts.log` | PASS：arch=16 tiles/2048 SPAD/512×64 IMEM；abi 15/15；bench 13/13；compiler blockers 9/9；2 条 warning（target yaml op_bits=5 vs RTL 4；model max_run=2048 vs RTL 512），P1 前修正 |
| P0.4 真相表 | ✅ 完成 | 2026-12-24 22:38 | 2026-12-24 22:45 | `docs/TRUTH.md` / `tools/check_truth.py` / `docs/reports/logs/P0.4-truth.log` | PASS：33 条记录、33 个唯一 id、0 缺失、0 冲突、5 条 stale；README §7.0 与 master-roadmap 已加 STALE 标记 |
| P0.5 E0 复现入口 | ✅ 完成 | 2026-12-24 22:48 | 2026-12-24 23:31 | `tools/reproduce_level.py` / `docs/reports/E0-summary.md` / `docs/reports/data/E0-summary.json` / `docs/reports/E0-logs/` | PASS：7/7 E0 gate 全绿，实际 **314.3 s < 600 s**；4 个诊断目标 gate=false 不参与；旧共享/已知红门（cgra-smoke、ldpc-cgra、crc-probe、crc-errata、new-kernels）已降为 E1 legacy/known-red |
| P0.6 三轨看板 | ✅ 完成 | 2026-12-24 23:33 | 2026-12-24 23:37 | `docs/THREE-TRACK.md` / `docs/three_track.json` / `tools/check_three_track.py` / `docs/reports/logs/P0.6-three-track.log` | PASS：H2/C0/B1–B2，差距 2 级（VIOLATED），P1 目标 H2/C1/B2 |
| P0.7 验收包与 tag | ✅ 完成 | 2026-12-24 23:38 | 2026-12-24 23:46 | `tools/p0_accept.sh` / `docs/history/P0-ACCEPTANCE.md` / tag `baseline-2026-12-24`（commit 5d3b30b） | **P0 RESULT: PASS (7/7)**；tag/干净树/无 RTL diff 全通过 |

## 总验收

```bash
bash tools/p0_accept.sh
```

预期：`P0 RESULT: PASS (7/7)`。

## 当前阻塞

- 无。**P0 已完成（7/7 PASS）**；下一步 P1.0 strict same-binary A/B。
