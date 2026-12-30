# 早上好：2026-12-24 夜间 → 2026-12-25 08:00 工作汇总

> 你睡觉期间按计划连续推进：P0 全部完成 → P1.0c 严格同二进制 A/B → P1.3 标准向量
> → P2.0 FFT 诊断/微优化；L1 msg 压缩做过一次原型但触到 IMEM 布局耦合，已回退并留下设计。
> 所有改动已提交 `master`，工作区干净；P0 tag `baseline-2026-12-24`；P1 检查点 tag `p1-checkpoint-2026-12-25`。
> 最终验收日志：`docs/reports/logs/final-acceptance-2026-12-25.log`（P0 7/7、P1 8/8）。

## 1. 一页结论

| 项 | 状态 |
|---|---|
| **P0 全部 7 个工作包** | ✅ `bash tools/p0_accept.sh` → **PASS (7/7)** |
| **P1.0c 严格同二进制 A/B** | ✅ **2.959×**（同一 ELF，CGRA 1,102,257 vs CPU 3,261,592；309 结果字指纹一致） |
| P1.2 C1 生成器 | ✅ C0→C1（4 核，≥1.00× 手写，已接入产品构建） |
| P1.3 位域 E2 | ✅ B2（1.85×，563,888 vs 1,043,082） |
| **P1.3 LDPC 编码标准向量** | ✅ **8/8**（BG1/BG2 × Zc20/64，CVA6+CGRA 均逐位一致、syndrome=0） |
| P1.1 LDPC 稳态 | 🟡 82,868 拍/iter（目标 ≤60k 未达；L1 是唯一路径） |
| **P2.0 FFT 胶水微优化** | ✅ **−6,659 拍（−0.60%）**，逐位一致；其余实验均负收益 |
| `bash tools/p1_accept.sh` | ✅ **PASS (8/8)** |
| 三轨 | **H2 / C1 / B2**，差距 1 级，规则满足 |

## 2. 今晚最重要的三个结果

### 2.1 P1.0c 严格同二进制 A/B（论文主表口径）

- 同一 ELF 同时编入 CGRA 与 CPU 路径；bench 从 `0x81E00800` 读 4-byte 开关字
  （bit0=FFT8→CPU，bit1=LDPC→CPU）；两次运行只有这个开关字不同；
- **CGRA 1,102,257 拍 vs CPU 3,261,592 拍 = 2.959×**；
- 309 个 v5 结果字指纹完全一致，golden 296/296 双 PASS；
- V1c 的 3.20× proxy 退役，`2.959×` 成为可对外引用的严格口径。
- 证据：`docs/history/P1.0c-SAMEBIN-AB.md`、`docs/reports/P1.0c-samebin-ab.md`；
  命令 `make -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab`。

### 2.2 LDPC 编码标准算法向量（BG1 首次有 RTL 逐位证据）

| 码型 | CVA6 cycles | CGRA cycles | 加速比 |
|---|---:|---:|---:|
| BG2 Zc=20 | 98,074 | 7,091 | 13.8× |
| BG2 Zc=64 | 270,965 | 18,588 | 14.6× |
| BG1 Zc=20 | 154,307 | 19,678 | 7.8× |
| BG1 Zc=64 | 429,894 | 56,650 | 7.6× |

- Golden 是 `GPCP_RTL/tools/models/nr_ldpc.py`（38.212 5.3.2 独立 Python 实现），
  不是本项目的 C 代码；检查器另独立重算 syndrome；
- 证据：`docs/reports/logs/P1.3-ldpc-stdvectors.log`（8/8 `[OK]`）；
- 这不能替代 3GPP 官方外部向量，但把"golden 全自建"的缺口缩到只剩官方向量文件。

### 2.3 P2.0 FFT 胶水诊断

- 采纳：`g = K/(sc·2^sh)` 改为 `(K/sc)×精确倒数表` → **f[4] 42,328→38,389**，
  [2]+[9] **351,163→347,069**，整链 **1,106,941→1,100,282（−6,659，−0.60%）**，逐位一致；
- 否决：maxabs 合并（净 −0.1%）、core `-O3`（+21.5k）、全局 `-finline-functions`（+235.9k）；
- 结论：微优化空间基本用尽；P2 目标维持 `[2]+[9] ≤280k 基线 / ≤200k 冲刺`，
  必须做结构改动（TX 输入 Q12 直存 / 4 符号批量 / 中间级下沉）。
- 证据：`docs/history/P2.0-FFT-GLUE.md`。

## 3. P0 完成情况

- `docs/TRUTH.md`：**44 条记录**（P0 33 + P1/P2 11），0 冲突，5 stale；
- `docs/bench_ladder.yaml`：**150 个目标** 100% 分类，E0 11（gate 7 + 诊断 4）；
- `docs/contracts/`：arch/abi/bench/compiler v0.1.0；
- `archive/2026-12-24-stale/`：100 条归档记录，只移动不删除；
- E0 最新 `--full`：**7/7 PASS，320.3 s < 600 s**；P0 tag `baseline-2026-12-24`。

## 4. 未完成（诚实清单）

| 项 | 状态 | 说明 |
|---|---|---|
| P1.1 L1 msg 16-bit 压缩 | ❌ 未完成 | 5 内核改写 + emit 已做通，但改内核尺寸导致大层链 IMEM 入口偏移、层差分 0/42；已回退。设计见 `docs/history/P1.1-LDPC-BACKLOG.md` §6/§7，需 0.5–1 天专门排期 |
| P1.1 目标 ≤60k/iter | ❌ 未达 | 当前 82,868；只有 L1 能达标 |
| 3GPP/802.11be 官方外部向量 | ⬜ | 已有独立模型 8/8，仍缺官方文件 |
| P2 结构级 FFT 优化 | ❌ 两条路线均否决 | P2.2a/b 中间级下沉实测 +83.7k / +44.4k；见 `docs/history/P2-DECISION.md` |
| E4 SoC 套件（共享架构） | ❌ 当前树 FAIL | 2026-12-25 重跑至少 6 个 case 失败；旧 PASS 已标 stale，见 `docs/history/TECH-DEBT-LEGACY-2026-12-25.md` §1 |

## 5. 醒来后建议先做

1. `bash tools/p0_accept.sh` 和 `bash tools/p1_accept.sh` 各跑一遍（一条命令看全貌）；
2. 看 `docs/history/P1-ACCEPTANCE.md` §3「未完成清单」——没有美化；
3. 决定 L1 msg 压缩是否投入（0.5–1 天，收益约 −23k 拍/iter，直接决定 P1 能否达标）；
4. **先看 `docs/history/P2-DECISION.md` 并拍板**：继续攻 FFT（2–3 周，300–320k）还是 P2 以 347k 收口转 P3（推荐）。

## 6. 本次夜间提交（最新在前，完整见 `git log`）

```text
0729485 docs: development plan v3.3 execution status + P2 status board
508e8a5 docs(p1.1): record first L1 msgpack attempt and rollback reason (IMEM base coupling)
e927142 docs: update three-track P1 status (2.959x, 8/8 std vectors, P2.0 micro-opt)
4970394 docs(p1.1/p2.0): L1 packing implementation notes + inline experiment negative result
ee967ef feat(p1.3): LDPC encoder standard vectors BG1/BG2 x Zc20/64 — 8/8 bit-exact
44e10aa perf(p2.0): FFT reciprocal-table optimization — full chain -6,659 cycles (-0.60%), bit-exact
df90505 feat(p1.0c): strict same-binary A/B — 2.952x (single ELF, runtime switch)
ba67a39 docs: update morning report commit list
```


## 7. 05:00 追加进展（第二轮夜间）

### 7.1 新增验收工具

- `tools/check_ldpc_kernel_map.py`：把 `wl_ldpc_cgra.c` 的 14 个硬编码内核行/周期常量
  与 cgracc emit 布局自动比对；`p1_accept.sh` 已接入，**P1 RESULT: PASS 9/9**。
- `tools/check_fft_gate.py` + `tools/p2_accept.sh`：解析 `[2]+[9]` 与 f[0..4]，
  自动报告相对基线/目标的差距；当前 **347,069 / 280,000（差 67,069）**。

### 7.2 P2.2 两轮下沉实验（均否决）

| 方案 | 实现 | 结果 |
|---|---|---|
| P2.2a 逐 16 点 cmul16 | `WL_FFT_MID_ARR` | 整链 **1,184,000（+7.6%）**，f[2] 107k→189k |
| P2.2b cmul16x8 单次搬运 | `WL_FFT_MID_ARR2`，新内核 129 行 | 整链 **1,144,678（+4.0%）**，功能布局未对齐 |

结论：在"主机准备 → AGU → 阵列 → AGU → 主机 BFP"结构下，中间级下沉无正收益。
详见 `docs/history/P2.0-FFT-GLUE.md` §2.6/§2.7 与 `docs/history/P2-DECISION.md`。

### 7.3 P2 决策备忘

`docs/history/P2-DECISION.md` 给出 A/B/C 三个选项与建议：
- **B（推荐）**：P2 以 347k 收口、280k 降为 stretch，转 P3（EQ/demap + 位域，
  已有 1.85× 子系统证据）。

### 7.4 追加的 P2 小实验（均不保留）

| 实验 | 结果 | 判定 |
|---|---|---|
| P2.1 TX Q12 直存 | 功能 296/296 PASS；f[0] −3.3k，但整链 +2.9k（噪声内） | 否决 |
| 中间级循环 s/k0 重排 | 整链 −672（−0.06%） | 不保留（噪声级） |

### 7.5 最新提交

见 `git log --oneline -8`；工作区干净，master 为唯一开发分支。

### 7.5 重 emit 后全量回归（05:15–05:25）

| 门禁 | 结果 |
|---|---|
| `run-wlbench-tiled-ops` | **PASS**（FFT8/FIR8/Viterbi/QAM/复乘逐字） |
| `run-wlbench-ldpc-layers` | **PASS 42/42 + 1/2/1 迭代 0 diff** |
| `run-wlbench-cgra-tiled-smoke` | **PASS**（1,102,257 拍，296/296） |
| `run-wlbench-ldpc-iter` | **PASS**（稳态 82,803/82,890 拍/iter） |
| `run-wlbench-wifi-ldpc` | **PASS**（12 层 0 diff） |

日志：`docs/reports/logs/regression-2026-12-25-0515.log`。
