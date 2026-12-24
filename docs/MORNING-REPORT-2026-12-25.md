# 早上好：2026-12-24 夜间到 2026-12-25 的工作汇总

> 你睡觉期间按计划推进：先完成 P0.6/P0.7，再进入 P1.0a/P1.1/P1.2/P1.3。
> 所有改动已提交到 `master`，工作区干净；P0 基线 tag 仍是 `baseline-2026-12-24`。

## 1. 一页结论

| 项 | 状态 |
|---|---|
| **P0 全部 7 个工作包** | ✅ `bash tools/p0_accept.sh` → **PASS (7/7)** |
| P1.0a FFT8 同算法 A/B | 🟡 完成（CGRA 比 CPU 快 90k 拍；功能 296/296） |
| P1.1 LDPC 稳态 profile | 🟡 完成（82,868 拍/iter；gather+scatter 61.5%） |
| P1.2 C1 生成器 | ✅ **C0→C1 达成**（4 核，全部 ≥1.00× 手写，已接入产品构建） |
| P1.3 位域 E2 | ✅ **B2 达成**（1.85×，563,888 vs 1,043,082） |
| P1 验收入口 | ✅ `bash tools/p1_accept.sh` → **PASS (6/6)** |
| 三轨 | **H2 / C1 / B2**，差距 1 级，规则满足 |

## 2. 关键数字

### P1.2 C1

| 生成核 | 手写 cycles | 生成 cycles | 比值 |
|---|---:|---:|---:|
| scrllr16 | 264 | 246 | 1.07× |
| map_qpsk | 28 | 28 | 1.00× |
| map_qam16 | 64 | 64 | 1.00× |
| map_qam64 | 174 | 174 | 1.00× |

- 产品构建已 include `wl_tslice_scrllr.inc` / `wl_tslice_map.inc`；
- `run-wlbench-tiled-ops` PASS（FFT8/FIR8/Viterbi/QAM/复乘全逐字）；
- `run-wlbench-ldpc-layers` 42/42 + 1/2/1 迭代 0 diff；整链 smoke 仍 1,100,998 拍 PASS。

### P1.3 位域 E2（生产路径）

| 阶段 | CGRA | CPU | 比值 |
|---|---:|---:|---:|
| CRC24A | 9,588 | 41,336 | 4.31× |
| LDPC encode | 25,993 | 25,854 | 0.99× |
| 速率匹配（简化） | 24,519 | 24,521 | 1.00× |
| 加扰 | 19,805 | 19,733 | 1.00× |
| QAM map QPSK | 46,198 | 179,098 | 3.88× |
| QAM demap QPSK | 363,484 | 678,260 | 1.87× |
| LLR 解扰 | 74,301 | 74,280 | 1.00× |
| **合计** | **563,888** | **1,043,082** | **1.85×** |

### P1.0a FFT8（Q12 同算法，单宏切换）

- FFT 相关段 [2]+[9]（另加 [1] h_fft）：CGRA 351,163 vs CPU 441,673 → CGRA 快 90,510 拍。
- 整链总拍：1,106,941 vs 1,203,989（CPU 慢 8.8%）。
- 功能 296/296 PASS；报告：`docs/reports/P1.0a-fft8-ab.md`。
- **P2 预判**：FFT 的 host 胶水（f[0]+f[2]+f[4]=208,943，占 76%）才是瓶颈；原 `≤150k` 目标需重估为基线 280k/冲刺 200k，见 `docs/P2-FFT-PRECHECK.md`。

### P1.1 LDPC

- 正式基线：82,868 拍/iter；array 40,197；msg gather+scatter ~42.7k。
- Profile 稳态 89,764（含打点）：gather 27,099（30.2%）+ scatter 28,089（31.3%）= 61.5%；kernel 仅 7.3%。
- L2 负结果：去 signpack 反而 93,219（+10.4k）→ 保留。
- 结论：**L1 msg 16-bit 压缩是达到 ≤60k 的唯一现实路径**，已在 `docs/P1.1-LDPC-BACKLOG.md` 设计；夜间未冒险改内核 ABI。

## 3. P0 完成情况

- `docs/TRUTH.md`：39 条记录（P0 33 + P1 6），0 冲突，5 stale。
- `docs/bench_ladder.yaml`：146 个目标 100% 分类，E0 11（gate 7 + 诊断 4）。
- `docs/contracts/`：arch/abi/bench/compiler v0.1.0；2 条 known discrepancy 已在配置中注释。
- `archive/2026-12-24-stale/`：100 条归档记录，只移动不删除。
- E0 最新（`--full` 重跑）：**7/7 PASS，389.9 s < 600 s**（此前缓存摘要 318.1 s）。
- P0 tag：`baseline-2026-12-24`（commit `200c514`）。

## 4. 提交记录（夜间新增）

```text
200c514 docs(p0): mark P0.7 complete — p0_accept PASS 7/7
ac405b0 feat(p1): P1.0 A/B harness + P1.1 LDPC profile/backlog
c45a5c8 feat(p1): FFT8 same-algorithm A/B + C1 generator prototype + bit-domain E2 baseline
04b66e2 feat(p1.3): bit-domain E2 A/B (tiled vs CPU) 1.81x
22bbe9d feat(c1): integrate template-generated slice kernels into product build
0621add docs(p1): v3.2 evidence update + TRUTH P1 records + E0 re-run after C1
0c402d4 feat(p1.3): production-path bit-domain E2 (mask reuse) 1.85x
baf2eb4 docs: sync P0 acceptance counts + LDPC backlog note; WiFi 11be regression PASS
5a4252d docs: point THREE-TRACK snapshot to P1 live status
b2dfe9e docs(config): annotate known tiled config discrepancies from P0.3 contracts
a5e4091 docs(p1): coverage matrix P1 update
5587ce6 docs(p1): P1 acceptance index
b77935a feat(p1): add p1_accept.sh verification entry (PASS 6/6)
e2fd856 docs: add P1 morning report
a4c0c83 test(e0): full E0 reproduce — 7/7 PASS 389.9s
1a9a9ca docs: morning report E0 latest timing
4c29ed6 docs(p0): note full E0 re-run timing after C1
```

## 5. 醒来后建议先做

1. `bash tools/p0_accept.sh` 和 `bash tools/p1_accept.sh` 各跑一遍（一条命令看全貌）；
2. 看 `docs/P1-ACCEPTANCE.md` §3「未完成清单」——那里没有美化；
3. 决定 P1.1 是否投入 L1 msg 压缩（预计 3–5 天，收益 ~25k 拍/iter，是 P1 最大杠杆）；
4. P2 目标按 `docs/P2-FFT-PRECHECK.md` 重定，避免沿用旧的 150k 假设。
