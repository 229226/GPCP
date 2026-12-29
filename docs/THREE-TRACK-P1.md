# 三轨看板（P1 更新，2026-12-25）

> 基线快照（P0.6）：`docs/THREE-TRACK.md` H2 / C0 / B1–B2。
> 本文件记录 P1 进展；最终论文口径仍以 P0.6 的规则为准（三轨最多领先一级）。

## 1. 当前状态（P1 工作后）

| 轨道 | P0.6 快照 | 当前 | 关键证据 |
|---|---|---|---|
| H（RTL） | H2 子系统 | **H2** | E0 7/7 PASS（320.3s --full）；整链 smoke 1,100,998~1,102,257 拍；LDPC 42/42 层 PASS；严格同二进制 A/B 2.959× |
| C（编译器） | C0 手写切片核 | **C1 模板生成器** | `tools/gen_slice_kernel.py` + 4 个核（scrllr16/QPSK/16QAM/64QAM）已接入产品构建；`tiled-ops` PASS；cycles ≥1.00× 手写 |
| B（Benchmark） | B1–B2（B2 部分） | **B2 子系统** | 位域 E2 1.85×；**同二进制 A/B 2.959×（P1.0c）**；LDPC 编码 8/8 标准向量；E1 38 / E2 26 个目标 |

**差距**：H2 − C1 = **1 级**，满足“三轨最多领先一级”。

## 2. 证据索引

- C1：`docs/history/P1.2-C1-GENERATOR.md`、`docs/reports/logs/P1.2-c1-generator.log`、`run-wlbench-tiled-ops`、`run-wlbench-ldpc-layers`
- B2：`docs/history/P1.3-BITDOMAIN.md`、`docs/reports/P1.3-bitdomain-ab.md`、`run-wlbench-bitdomain{,-cpu}`
- H2：`docs/reports/E0-summary.md`（7/7 PASS）、`docs/TRUTH.md`（P-10 1,102,257，历史 1,100,998）

## 3. P1 收尾状态（2026-12-25 03:00）

1. **P1.0c strict same-binary 已达成**：同 ELF，CGRA 1,102,257 vs CPU 3,261,592 = **2.959×**；
   309 结果字指纹一致（`docs/history/P1.0c-SAMEBIN-AB.md`）。
2. **P1.3 标准向量**：LDPC 编码 BG1/BG2 × Zc=20/64，CVA6+CGRA 8/8 逐位一致
   （`docs/reports/logs/P1.3-ldpc-stdvectors.log`）。
3. **P2.0 FFT 微优化**：倒数表 −6.7k（−0.60%，逐位一致）；maxabs 合并 / O3 /
   `-finline-functions` 均负收益（`docs/history/P2.0-FFT-GLUE.md`）。
4. **未完成**：P1.1 L1 msg 压缩（唯一达标路径，设计见 `docs/history/P1.1-LDPC-BACKLOG.md` §6）；
   P1.1 目标 ≤60k 未达（当前 82,868）。
5. P2 正式启动条件：FFT 结构改动（4 符号批 / 整数输入路径），预期收益见
   `docs/history/P2-FFT-PRECHECK.md`。
