# P3 阶段总结报告（EQ / demap / 位域收尾）

> 日期：2026-12-26
> 范围：P3.0–P3.5（P3.4 评估后暂缓）；所有数字可复现，证据/命令逐条列出。
> 入口：`docs/history/P3-STATUS.md`；详细分报告见各节引用。

## 1. 阶段目标 vs 实际

| 出口项 | 计划目标 | 实际 | 判定 |
|---|---|---|---|
| P3.0 [5] 细分 profile | 量清 EQ/demap/EVM 构成 | demap 44,005（62.8%）、硬判+EVM 16,758、EQ 7,184、预计算 638 | ✅ |
| P3.1 64QAM max-log demap | 上 tiled CGRA，bit-exact | 三核 275 拍/3 段；`run-demap64` **1536/1536**；接链后 demap **44,005→18,826（−57.2%）** | ✅ |
| P3.2 LLR 解扰/RM | 降 [6] host 开销 | 解扰 16,382→7,332、RM 单遍、CRC24B 3,408；[6] **90,604→77,102（−14.9%）** | ✅ |
| P3.3 CE/h_fft | 降 [1] | `ph_ch_build` 只清有效抽头 + W64 表常量化；[1] **61,802→24,940（−59.6%）** | ✅ |
| P3.4 位域小批 | [8]/[0] 下沉 | 64QAM map LUT 试验 **+6.3%**，已回退；暂缓 | ⏸ 负结果 |
| P3.5 E3 整链门 | coverage ≥85% 等 | 同源码 CPU-FX 基线 **91.6%**（stage-level，[2]+[6a]+[9]）；smoke 296/296、841,827 拍、samebin **3.714×** | ✅ |

## 2. 关键结果

### 2.1 [5] 均衡 + 解调（P3.1 / P3.1b）

| 子段 | P3.0 | 最终 | Δ |
|---|---:|---:|---:|
| EQ+打包+EVM | 7,184（EQ） | 19,552（其中 EQ ~5.9k / EVM 8,993 / pack 4,664） | — |
| **max-log demap** | **44,005** | **18,826** | **−25,179（−57.2%）** |
| 解包+硬判 | — | 13,244 | 新增 |
| AGU 建立+同步 | — | 393 | 新增 |
| **[5] 合计（含计时）** | **70,029** | **55,616** | **−14,413（−20.6%）** |

- 方案：`wl_phy.c` 三遍——EQ+转置打包 → 核主序批量 demap（144 SC = 9 批×16 tile，
  g0/g1/g2 × 9 次 = 27 次 `_spad` 调用，AGU gather 4 lane / scatter 2 lane）→
  解包 + 硬判；`g_wl_rt_cgra_off&1` 可退回 CPU。
- 核：`wlbench_cgra/core/wl_tslice_demap.c`（三核，235 节点/275 拍/3 段）；
  `run-demap64` 1536/1536 bit-exact；`run-demap64-spad` 2160/2160，核主序 A 17,774 拍/120 SC
  优于批主序 B 33,247。
- P3.1b：EVM 贴近 pass1 EQ 用 32-bit 精确切片 + pass3 解包/6-bit 展开硬判；
  负结果记录：EVM 推迟到 pass3 合并会回升到 63,569 拍。

### 2.2 [6] 解扰 / 解速率匹配 / CB（P3.2）

| 子段 | P3.2 基线 | 最终 |
|---|---:|---:|
| LLR 解扰 | 16,382 | **7,332（−55.2%）** |
| llr_cb 清零 + RM 合并 | 4,272 + 11,534 | **13,999（单遍）** |
| CRC24B 校验 | 5,752 | **3,408（−40.8%）** |
| LDPC 译码 | 51,164 | 50,813（阵列，不动） |
| **[6] 合计** | **90,604** | **77,102（−14.9%）** |

- 解扰：`p->scr` 320 KB→40 KB 位打包；`wl_neg4_sat16` 4 通道 SWAR；
  中间负结果：32-bit 双通道逐元素只降到 13,487（−17.7%）。
- RM：`ph_rm_store_cb` 单遍写 `llr_cb`；CRC24B：8 字节 64-bit 加载 + 字节→位收集乘法。

### 2.3 [1] 信道构建 + h_fft（P3.3）

| 子段 | 优化前 | 优化后 | Δ |
|---|---:|---:|---:|
| `ph_ch_build` | 24,614 | 8,264 | −66.4% |
| h_fft 64 点定点 FFT | 34,278 | 13,782 | −59.8% |
| 其他 | 2,910 | 2,894 | — |
| **[1] 合计** | **61,802** | **24,940** | **−59.6%** |

- `ph_ch_build` 只清 `h[0..lmax)`（原每 slot 清 64 KB）；`ph_fx_w64_init` 的 32 次
  `wl_sin_cos` 换成与 `wl_sin_cos` 逐位一致的 Q15 静态表（`-ffp-contract=off` 生成）。

### 2.4 P3.4 负结果（QAM map LUT）

- 64QAM 6-bit→复电平 64 项 LUT 试验：[8] **20,434→21,713（+6.3%）**；
  `wl_ph_c` 双精度结构复制 + 索引提取不如现有 Q15 逐 RE 计算，已回退。
- 若后续做整 slot 批量，应把 map 核与 IFFT 输入打包 fused，而不是单纯 LUT 化。

### 2.5 P3.5 整链门与 coverage 口径修正

- smoke **296/296、841,827 拍**（P2.G1b 基线 906,674，**−64,847 / −7.15%**）；
  严格同二进制 A/B **3.714×**（841,827 vs 3,126,268，309 字指纹一致）。
- E0 复现 **8/8 PASS（410.3s）**；TRUTH 校验 PASS。
- coverage **口径修正**：旧 70.3% 基于 2026-12-24 V1c double 基线，已过时且不公平。
  改用同源码 CPU-FX 基线 `run-wlbench-cgra-v1cfx-cpu-profile`：
  - total 3,229,354，net baseband **2,764,374**；
  - CPU-FX `[2]=193,690`、`[9]=169,253` vs CGRA `93,079/57,339` → **2.40× 真实 CGRA 增益**；
  - accelerated=`[2],[6a],[9]`：**pure-CGRA stage-level coverage 91.6%，runtime 53.4%**；
    保守加 `[5] demap` 44,005 → 93.2%；
  - 关键坑：`run-wlbench-cgra-cpufft-profile` **不是** CPU 对照（仍走硬件链），
    有效对照必须 `run-wlbench-cgra-v1cfx-cpu-profile`（runtime switch bit0=1）。
- 详细归因：`docs/reports/P3.5-CGRA-ATTRIBUTION.md`。

## 3. 提交与证据

| 提交 | 内容 |
|---|---|
| `a1fe50a` | P3.0 [5] 细分 profile（demap 44,005） |
| `d179319` | P3.1 64QAM demap 三核原型（1536/1536，275 拍） |
| `aade05d` | P3.1 demap AGU burst 接链（[5] 58,688，smoke 893,952） |
| `28d73ea` | P3.1b EVM/硬判合并（[5] 55,616，892,855） |
| `00cfbd4` | P3.2 [6] 内细分 profile |
| `a51b00a` | P3.2a 位打包解扰 + SWAR（886,679，3.574×） |
| `1ba5985` | P3.2b/c RM 单遍 + CRC24B 字节收集（876,319，3.606×） |
| `a490bdb` | P3.3 信道构建/h_fft（841,827，3.714×） |
| `2042d30` / `7c962de` | P3.5 [2]/[9]/[5] 细分插桩与归因 |
| `c6af439` | P3.5 同源码 CPU-FX 基线 + coverage 91.6% |

主要证据：`docs/reports/P3.1-DEMAP-CHAIN.md`、`P3.2a-DESCRAMBLE-PACKED.md`、
`P3.2b-RM-CRC.md`、`P3.3-CHANNEL-HFFT.md`、`P3.5-CGRA-ATTRIBUTION.md`；
`P3.1-chain-profile.log`、`P3.2-rx6-profile.log`、`P3.3-rx1-profile.log`。

## 4. 复现入口

```bash
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile
make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke
make -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab
make -C GPCP_RTL/sim/soc run-wlbench-cgra-v1cfx-cpu-profile   # coverage 公平基线
make -C GPCP_RTL/sim/soc run-demap64
make -C GPCP_RTL/sim/soc run-demap64-spad
python3 tools/check_truth.py
python3 tools/check_coverage_ledger.py
```

## 5. 未完成与风险

| 项 | 原因 | 建议 |
|---|---|---|
| P3.4 [8]/[0] 位域小批 | QAM map LUT 负结果（+6.3%）；整 slot 需 map+IFFT fused | 暂缓，列入 P4 候选 |
| [5] EQ+EVM 再下沉 | 实测 host 仅 EQ ~5.9k + EVM 8.99k + pack 4.66k，ROI 低 | 不优先；若做需先做新核微基准 |
| coverage 口径 | 已改同源码 CPU-FX；旧 70.3% 仅历史参考 | 后续报告统一引用 91.6% 口径并注明定义 |
| P3 之后的 P4/P1.1-L1 | 未启动 | 由阶段计划决定 |

## 6. 结论

P3 的 EQ/demap + 解扰/RM + 信道/h_fft 三项已完成真实下沉与验证：
整链 **906,674 → 841,827 拍（−7.15%）**，严格同二进制 **3.502× → 3.714×**，
smoke 296/296 / E0 8/8 全 PASS；P3.5 在同源码 CPU-FX 基线下 coverage **91.6%**。
P3.4 因收益为负暂缓，已如实记录，不影响 P3 收口。
