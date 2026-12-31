# P4 中期进展报告（多制式与可编程性覆盖）

> 日期：2026-12-27 凌晨
> 范围：P4.0 入口清理、P4.1 NR BG1、P4.2 LTE Turbo 首步、P4.3 WiFi 11be、覆盖矩阵与验收。
> 状态：**P4 尚未收口**；P4.0/P4.3 完成，P4.1/P4.2 为阶段性完成（hybrid/CPU 参考）。
> 入口：`bash tools/p4_accept.sh`（9 离线 checks PASS）或 `--full`（13 checks PASS，见
> `docs/reports/logs/P4-accept-full.log`）。

## 1. 阶段总览

| 项 | 计划出口 | 当前状态 | 证据 |
|---|---|---|---|
| **P4.0 入口清理** | `run-soc-suite` 绿、账本/矩阵可用 | ✅ 完成 | `run-soc-suite` **5 gates + 14 cases PASS**（102s）；覆盖矩阵 31 格 **23✅/4🟡/1🟠/3❌** |
| **P4.1 NR BG1** | 46 层 + Zc 20/64/80/128 | 🟡 **hybrid**：CPU 参考 4 Zc bit-exact；tiled Zc=80 **42 行阵列 + 4 行 deg19 CPU** | `P4.1-BG1-REF.md`、`P4.1b-BG1-TILED.md` |
| **P4.2 LTE Turbo** | fwd/bwd/交织/硬判 + Viterbi/CRC | 🟡 首步：**解速率匹配 + max-log-MAP 译码** CPU 参考 bit-exact（K=104）；tiled/整链未接 | `P4.2-LTE-TURBO-REF.md` |
| **P4.3 WiFi 11be** | 256 FFT + Viterbi + LDPC 全 PHY | ✅ `run-wlbench-wifi-11be` PASS：整链 **931,698 拍**（LDPC **7.24×**、整链 **1.38×**） | `P4.3-wifi-11be.log` |
| **P4.4 覆盖矩阵** | ≥20 ✅ 格 | 31 格、**23 ✅**（数值门已过），剩余 🟡 集中在 BG1 4 行 deg19 与 LTE Turbo tiled | `docs/COVERAGE-MATRIX-P4.md` |

## 2. P4.0 关键修复

- `run-soc-suite` 13/14 case 曾因共享 `gpcp_4x4` 的 RAM→spad DMA 路径卡死而 `stub_err=1`；
  suite runner 用 `CGRACC_MMIO_UP_WORDS=1024` 全走 MMIO 写口 → **PASS（5g+14c，102s）**。
- `run-parallel` 移出 suite gate（DMA 窗口 ~49 拍小于一次 perf 快照开销，
  `cpu_overlap_dma` 结构为 0）；`run-new-kernels` 重新生成 64-bit 头后 574→63 errors
  （QAM/LDPC/Turbo/WiFi-CN 过；WiFi-VN 63/400 登记 TECH-DEBT）。
- 新增 `tools/coverage_matrix.py` + `docs/coverage_matrix.yaml`（31 格基线），
  补 `docs/bench_ladder.yaml` 未分类目标，P0.2 PASS。

## 3. P4.1 NR BG1

- **CPU 参考**：`wl_ldpc_bg1.c` 分层归一化 min-sum（0.75），i_LS=0/2；
  Zc 20/64/80/128 与 `nr_ldpc.py` 完整码字 0 diff；SoC 门 4 Zc PASS
  （预 mod80 后 1.73M/5.03M/6.24M/9.82M 拍）。
- **hybrid tiled（Zc=80，46 行原序）**：
  - 46 行描述符（deg7/9 补恒等边为有效 8/10；`real_deg` 供伴随式）；
  - 32 小行 deg≤6 → `wl_tiled_layer`；10 big 行 deg7–10 → `wl_tiled_layer_big`；
    4 行 deg19 → CPU 分层 helper；共享转置 msg 布局 + fence/D$ flush 一致性；
  - `run-wlbench-ldpc-bg1-tiled`：`iters=1` 670,026 拍、`iters=2` 1,537,700 拍、
    cap8 早停 2,180,290 拍（CPU 参考 6,241,806 → **2.86–4.06×**）；
  - 6 组迭代/噪声（iters 1/2/4/8，sigma 3/5）全部 5,440 bit 0 diff。
- **未完成**：4 行 deg19 需 degree-20 合并核；Zc 20/64/128 尚无 tiled 表/kernel
  （现有小/大核固定 5 chunk / mod80）。

## 4. P4.2 LTE Turbo

- 新增 `wl_turbo.c`（解速率匹配 + 8 状态 RSC + double max-log-MAP SISO ×8 +
  QPP f1=7/f2=26 交织 + 硬判），逐行对应 `proto/models/lte_pdsch.py`。
- TD 由 `lte_turbo_td.py` 生成（编码/速率匹配/BPSK+AWGN → E=800 LLR）；
  `run-wlbench-lte-turbo`：108 hard bits 0 diff；sigma 2/2.5/3/4、iters 4/8 均 PASS；
  SoC 3,195,675 拍/8 iter。
- **未完成**：未定点化上 tiled CGRA；未接 LTE 整链（`run-proto-lte_pdsch` 仍 Python 模型）；
  Viterbi/CRC 家族复用已有 `wl_viterbi` / `wl_crc`（WiFi 链已用）。

## 5. P4.3 WiFi

- 复跑 `run-wlbench-wifi-11be` PASS：dmrs..demap 593,455、Viterbi K=7 281,595、
  tiled LDPC 56,648（CPU LDPC 410,237，**7.24×**）、整链 **931,698** vs CPU LDPC 1,285,287
  （**1.38×**）。P4.3 判完成。

## 6. 提交索引（P4 起）

| 提交 | 内容 |
|---|---|
| `c66fcb0` | P4.0 soc-suite 修复 + 64-bit 头重生成 + coverage_matrix |
| `058b608` / `c02b05d` | 覆盖矩阵扩至 31 格 / ladder 同步 |
| `0b4734b` | P4.1 BG1 CPU 参考（4 Zc bit-exact） |
| `3583e7c` / `69d7bf8` | BG1 层描述符 / 校验器 |
| `b8305e9` | BG1 解码器去 `%zc`（-40% 拍） |
| `6f6c8ea` / `13af0c4` | BG1 hybrid tiled（32 小行 → +10 big 行） |
| `4bb64ed` | BG1 移位预 mod80 + 位置缓存（1.54M 拍/2iter） |
| `916f632` | P4.3 WiFi 11be 复跑（931,698 拍） |
| `5baded3` / `f2f2035` | P4.2 LTE Turbo CPU 参考 / 解速率匹配 |
| `e6df518` / `3c450db` | `tools/p4_accept.sh` / 全量 13 checks PASS |

## 7. 剩余与建议

1. **P4.1 degree-20 合并核**：把 4 行 deg19 搬到阵列（可复用 big 的 4 边 stats/merge
   思路做 5 块 stats + 2 级 merge），之后做到 46/46 tiled；收益主要是最后 4 行。
2. **P4.1 Zc 变体 tiled**：把 chunk 数/mod（Zc/16、mod=Zc）和 fast-path 序列器参数化，
   生成 Zc 20/64/128 的层表/lane 表。
3. **P4.2 tiled/整链**：SISO 定点化（Q16 8 状态 BCJR）后做 tiled 块核；与 LTE 编码/
   速率匹配/CRC 接成 E2 整链。
4. 收口前建议重跑一次 `bash tools/p4_accept.sh --full` 并刷新 `P4-accept-full.log`。
