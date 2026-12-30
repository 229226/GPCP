# P1 进度表（2026-12-24 起）

> 状态：⬜ 未开始 / 🟡 进行中 / ✅ 完成 / ❌ 阻塞（必须写原因）。
> 计划：`docs/DEVELOPMENT-PLAN-2027.md` v3.1；P0 基线 tag `baseline-2026-12-24`。

| 编号 | 任务 | 状态 | 证据 | 备注 |
|---|---|---|---|---|
| P1.0 | strict same-binary A/B 前置门 | ✅ **达成（P1.0c）** | `docs/history/P1.0c-SAMEBIN-AB.md` / `docs/reports/P1.0c-samebin-ab.md` / `run-wlbench-cgra-samebin-ab` | **same ELF：CGRA 1,102,257 vs CPU 3,261,592 = 2.959×**；309 结果字指纹一致；golden 296/296 双 PASS |
| P1.0a | 路径 C（单宏内核替换）覆盖 FFT8+LDPC6 | 🟡 FFT8 完成 | `docs/reports/P1.0a-fft8-ab.md` / `docs/reports/logs/P1.0a-cpufft.log` / `run-wlbench-cgra-cpufft-profile` | FFT8：CGRA 比 CPU 快 90k 拍（FFT 段 1.26×），功能 296/296 PASS；LDPC6 单宏对照未做（P1.0c 运行期开关已覆盖 LDPC） |
| P1.0b | 路径 C 覆盖大层链与全部桩 | 🟡 主链覆盖 | `docs/history/P1.0c-SAMEBIN-AB.md` §4 | FFT8+LDPC 已 switchable；CRC（共享架构变体）不在 tiled 主链 |
| P1.0c | 路径 A（运行期开关）strict 主表 | ✅ **完成** | `docs/history/P1.0c-SAMEBIN-AB.md` / `tools/samebin_ab.py` / `run-wlbench-cgra-samebin-ab` | **2.959×（strict，同一 ELF）**；替代 V1c 3.20× proxy 作为主表口径 |
| P1.1 | LDPC 稳态效率（82,868 → ≤60,000 拍/iter） | 🟡 profile 完成 | `docs/history/P1.1-LDPC-BACKLOG.md` / `docs/reports/logs/P1.1-ldpc-profile.log` / `docs/reports/logs/P1.1-signpack-ab.log` | L2 signpack 否决（+10.4k）；L1 msg 压缩是唯一达标路径 |
| P1.1-L1 | msg 16-bit 压缩设计与原型 | ⬜ | — | 预计 -25k，风险高 |
| P1.1-L3 | 层内 host 优化 | ⬜ | — | 预计 -3~5k |
| P1.2 | C1 生成器最小闭环（3 核 ≥0.8× 手写） | ✅ C1 达成（4 核） | `tools/gen_slice_kernel.py` / `check_c1_generator.py` / `wl_tslice_scrllr.inc` / `wl_tslice_map.inc` / `docs/history/P1.2-C1-GENERATOR.md` | 4 核全部 ≥1.00× 手写；已接入产品构建；`tiled-ops` PASS、`ldpc-layers` 42/42 PASS |
| P1.3 | 位域子系统 E2 + 标准向量 | ✅ E2 A/B + 编码标准向量完成 | `docs/history/P1.3-BITDOMAIN.md` / `docs/reports/P1.3-bitdomain{,-ab}.md` / `run-wlbench-bitdomain{,-cpu}` | **1.85×**（563,888 vs 1,043,082）；CRC 4.31×、QAM map 3.88×、demap 1.87×；LDPC encode/RM/加扰/LLR 解扰仍 1.00× → P3 清单；**LDPC 编码 BG1/BG2×Zc20/64 8/8 逐位 PASS**（`P1.3-ldpc-stdvectors.log`） |
| P1.4 | 多制式/可编程性后续 | ⬜ | — | P2 后 |

## 当前阻塞

- 无。P0 已 7/7 PASS（tag `baseline-2026-12-24`）。
- P1.0 strict 主表已达成（P1.0c，2.959×）；后续新增算子按同一开关字扩 bit。
