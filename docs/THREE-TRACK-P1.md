# 三轨看板（P1 更新，2026-12-25）

> 基线快照（P0.6）：`docs/THREE-TRACK.md` H2 / C0 / B1–B2。
> 本文件记录 P1 进展；最终论文口径仍以 P0.6 的规则为准（三轨最多领先一级）。

## 1. 当前状态（P1 工作后）

| 轨道 | P0.6 快照 | 当前 | 关键证据 |
|---|---|---|---|
| H（RTL） | H2 子系统 | **H2** | E0 7/7 PASS（318.1s）；整链 smoke 1,100,998 拍；LDPC 42/42 层 PASS |
| C（编译器） | C0 手写切片核 | **C1 模板生成器** | `tools/gen_slice_kernel.py` + 4 个核（scrllr16/QPSK/16QAM/64QAM）已接入产品构建；`tiled-ops` PASS；cycles ≥1.00× 手写 |
| B（Benchmark） | B1–B2（B2 部分） | **B2 子系统** | 位域 E2 1.81×（596,115 vs 1,077,396）；E1 37 个微基准；E2 目标 26 个 |

**差距**：H2 − C1 = **1 级**，满足“三轨最多领先一级”。

## 2. 证据索引

- C1：`docs/P1.2-C1-GENERATOR.md`、`docs/reports/P1.2-c1-generator.log`、`run-wlbench-tiled-ops`、`run-wlbench-ldpc-layers`
- B2：`docs/P1.3-BITDOMAIN.md`、`docs/reports/P1.3-bitdomain-ab.md`、`run-wlbench-bitdomain{,-cpu}`
- H2：`docs/reports/E0-summary.md`（7/7 PASS）、`docs/TRUTH.md`（P-10 1,100,998）

## 3. P1 下一步

1. P1.0a 补 LDPC6 CPU 回退（当前只有 FFT8）；
2. P1.1 L1 msg 压缩（gather+scatter 61.5%，是 LDPC ≤60k 的唯一路径）；
3. P1.0c strict same-binary（路径 A）留到 P1 末；
4. P2 预研见 `docs/P2-FFT-PRECHECK.md`（FFT 胶水占 76%，150k 目标需重估）。
