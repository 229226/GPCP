# P1 验收包（P1 Acceptance，2026-12-25）

> 阶段总结报告：`docs/history/P1-FINAL-REPORT.md`（目标 vs 实际、证据索引、未完成清单）。

> 验收命令：`bash tools/p1_accept.sh`（当前 PASS 9/9，新增 LDPC kernel map 检查）。
> 这不是 P1 全部完成的声明，而是对已交付 P1 工作的证据索引；未完成项在 §3 明列。

## 1. 总结果

| 检查项 | 结果 | 证据 | 命令 |
|---|---|---|---|
| **P1 kernel map** | **PASS（14 项一致）** | `tools/check_ldpc_kernel_map.py` | `python3 tools/check_ldpc_kernel_map.py` |
| **P1.0c strict same-binary A/B** | **PASS（2.959×）** | `docs/history/P1.0c-SAMEBIN-AB.md` / `docs/reports/P1.0c-samebin-ab.md` | `make -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab` |
| **P1.3 LDPC 编码标准向量** | **PASS（8/8）** | `docs/reports/logs/P1.3-ldpc-stdvectors.log` | `make -C GPCP_RTL/sim/soc run-ldpc-enc` / `run-ldpc-enc-cgra` |
| P1.1 LDPC profile | PASS | `docs/reports/logs/P1.1-ldpc-profile.log` / `docs/history/P1.1-LDPC-BACKLOG.md` | `make -C GPCP_RTL/sim/soc run-wlbench-ldpc-prof` |
| P1.2 C1 生成器 | PASS | `docs/reports/logs/P1.2-c1-generator.log` / `docs/history/P1.2-C1-GENERATOR.md` | `python3 tools/check_c1_generator.py` |
| P1.3 位域 E2 A/B | PASS | `docs/reports/P1.3-bitdomain-ab.md` / `docs/history/P1.3-BITDOMAIN.md` | `python3 tools/bitdomain_ab.py <tiled> <cpu>` |
| E0 摘要 | PASS | `docs/reports/E0-summary.md`（7/7，320.3 s） | `python3 tools/check_e0_summary.py` |
| TRUTH | PASS | `docs/TRUTH.md`（44 条、0 冲突） | `python3 tools/check_truth.py` |
| Bench ladder | PASS | `docs/bench_ladder.yaml`（150 目标 100% 分类） | `python3 tools/check_bench_ladder.py` |

## 2. 关键交付

### P1.2 C1（C 轨 C0→C1）

- 4 个切片核由 `tools/gen_slice_kernel.py` 生成并接入产品构建：
  `wl_tslice_scrllr16`、`wl_tslice_map_qpsk`、`wl_tslice_map_qam16`、`wl_tslice_map_qam64`。
- 生成核 cycles：246 / 28 / 64 / 174，均 ≥1.00× 手写核（见日志）。
- 回归：
  - `run-wlbench-tiled-ops` PASS（FFT8 256/256 + 锚点、FIR8 128/128、Viterbi 24×64、QAM 96 电平、复乘 32 字）；
  - `run-wlbench-ldpc-layers` 42/42 + 1/2/1 迭代 0 diff。

### P1.0c 严格同二进制 A/B（2026-12-25）

- 同一 ELF、同一负载，仅 4-byte 运行期开关字不同（bit0 FFT8→CPU、bit1 LDPC→CPU）；
- **CGRA 1,102,257 拍 vs CPU 3,261,592 拍 = 2.959×**；309 结果字指纹一致，golden 296/296 双 PASS；
- 这替代 V1c 的 3.20× proxy，成为 P1.0 主表口径。

### P1.3 B2（B 轨 B1→B2）

- 位域 E2（1 PRB）：**563,888（tiled） vs 1,043,082（CPU）= 1.85×**。
- 分阶段：CRC 4.31×、QAM map 3.88×、QAM demap 1.87×；LDPC encode/RM/加扰/LLR 解扰 1.00×。
- 证据：`docs/reports/P1.3-bitdomain-ab.md`。

### P1.0a FFT8 same-algorithm

- CGRA FFT8 vs CPU FFT8（Q12 同算法）：FFT 相关段 **351,163 vs 441,673**（CGRA 快 90k）；整链总拍 1,106,941 vs 1,203,989（+8.8% CPU 慢）。
- 功能 296/296 PASS；证据 `docs/reports/P1.0a-fft8-ab.md`。

### P1.1 LDPC 证据

- 正式基线：**82,868 拍/iter**（array 40,197；msg gather+scatter ~42.7k）。
- Profile：稳态 89,764（含打点）；gather 27,099 + scatter 28,089 = 61.5%；kernel 6,579 = 7.3%。
- L2 signpack→CPU 负结果：93,219（+10.4k），保留 signpack。

## 3. 未完成（诚实清单）

| 项 | 状态 | 原因/下一步 |
|---|---|---|
| P1.1 L1 msg 16-bit 压缩 | ⬜ | 已设计（backlog L1），牵动 5 个内核 ABI/固定行号，未在夜间冒险实现 |
| P1.1 目标 ≤60k 拍/iter | ❌ 未达 | 需 L1；当前 82,868 |
| 3GPP/802.11be **官方外部**测试向量 | ⬜ | 已有独立模型 8/8（BG1/BG2×Zc20/64）；仍缺官方向量文件 |
| P0 之外的全芯片 SoC/前传 | ⬜ | P3–P5 范围 |

## 4. 结论

P1 当前完成了 **C1 + B2 + FFT8 same-algorithm A/B + LDPC 证据链**；
三轨达到 **H2/C1/B2（差距 1，规则满足）**。
`bash tools/p1_accept.sh` 可复核已交付部分；未完成项不得在论文/作品集中声称完成。
