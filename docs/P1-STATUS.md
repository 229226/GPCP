# P1 进度表（2026-12-24 起）

> 状态：⬜ 未开始 / 🟡 进行中 / ✅ 完成 / ❌ 阻塞（必须写原因）。
> 计划：`docs/development-plan-2027.md` v3.1；P0 基线 tag `baseline-2026-12-24`。

| 编号 | 任务 | 状态 | 证据 | 备注 |
|---|---|---|---|---|
| P1.0 | strict same-binary A/B 前置门 | 🟡 方案完成 | `docs/P1.0-AB-PLAN.md` / `tools/ab_harness.py` / `docs/reports/P1.0-ab-baseline.md` | V1c proxy：总 3.20×、净基带 4.81×；strict 需路径 A/C |
| P1.0a | 路径 C（单宏内核替换）覆盖 FFT8+LDPC6 | 🟡 FFT8 完成 | `docs/reports/P1.0a-fft8-ab.md` / `docs/reports/P1.0a-cpufft.log` / `run-wlbench-cgra-cpufft-profile` | FFT8：CGRA 比 CPU 快 90k 拍（总 8.8%），功能 296/296 PASS；LDPC6 待做 |
| P1.0b | 路径 C 覆盖大层链与全部桩 | ⬜ | — | — |
| P1.0c | 路径 A（运行期开关）strict 主表 | ⬜ | — | 论文主表前置 |
| P1.1 | LDPC 稳态效率（82,868 → ≤60,000 拍/iter） | 🟡 profile 完成 | `docs/P1.1-LDPC-BACKLOG.md` / `docs/reports/P1.1-ldpc-profile.log` / `docs/reports/P1.1-signpack-ab.log` | L2 signpack 否决（+10.4k）；L1 msg 压缩是唯一达标路径 |
| P1.1-L1 | msg 16-bit 压缩设计与原型 | ⬜ | — | 预计 -25k，风险高 |
| P1.1-L3 | 层内 host 优化 | ⬜ | — | 预计 -3~5k |
| P1.2 | C1 生成器最小闭环（3 核 ≥0.8× 手写） | 🟡 原型 PASS | `tools/gen_slice_kernel.py` / `tools/check_c1_generator.py` / `docs/P1.2-C1-GENERATOR.md` / `docs/reports/P1.2-c1-generator.log` | 4 核：scrllr16 246（1.07× 手写）、QPSK 28、16QAM 64、64QAM 174（均 1.00×）；待接入产品构建与 E0 对拍 |
| P1.3 | 位域子系统 E2 + 标准向量 | 🟡 E2 A/B 完成 | `docs/P1.3-BITDOMAIN.md` / `docs/reports/P1.3-bitdomain{,-ab}.md` / `run-wlbench-bitdomain{,-cpu}` | **1.81×**（596,115 vs 1,077,396）；CRC 4.31×、QAM map 3.88×、demap 1.89×；LDPC encode/RM/加扰/LLR 解扰仍 1.00× → P3 清单 |
| P1.4 | 多制式/可编程性后续 | ⬜ | — | P2 后 |

## 当前阻塞

- 无。P0 已 7/7 PASS（tag `baseline-2026-12-24`）。
- P1.0 的 strict 主表依赖路径 C/A 实现；在实现前任何 `B/A` 数字只标 proxy。
