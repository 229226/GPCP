# P1 阶段总结报告（2026-12-25）

> 范围：P1.0–P1.3 的交付与证据；P2.0 为顺带完成的预研。
> 所有数字可复现，证据路径与命令逐条列出；未完成项在 §5 明列，不作完成声明。

## 1. 阶段目标 vs 实际

| 出口项 | 计划目标 | 实际 | 判定 |
|---|---|---|---|
| 三轨成熟度 | H2 / C1 / B2（差距 ≤1） | **H2 / C1 / B2** | ✅ |
| strict same-binary A/B | 前置门 + 主表 | **2.959×**（同 ELF） | ✅ |
| C1 生成器 | ≥3–5 核，≥0.8× 手写 | 4 核，**≥1.00×** 手写，已接入产品 | ✅ |
| 位域子系统 E2 | 有 A/B 表 | **1.85×**（563,888 vs 1,043,082） | ✅ |
| LDPC 标准向量 | 至少编码 | **8/8**（BG1/BG2×Zc20/64，CVA6+CGRA） | ✅（算法级） |
| LDPC 稳态 | ≤60,000 拍/iter | 82,868（L1 未完成） | ❌ |
| P2 预研 | FFT 胶水诊断 | **−6,659 拍（−0.60%）** + 3 条负结果 | ✅（附加） |

## 2. 关键结果

### 2.1 严格同二进制 A/B（P1.0c）

- 机制：同一 ELF 同时含 CGRA/CPU 路径；`0x81E00800` 的 4-byte 开关字（bit0 FFT8→CPU、bit1 LDPC→CPU）；
- **CGRA 1,102,257 vs CPU 3,261,592 = 2.959×**；309 结果字指纹 `33b5de11a8deb786` 两边一致；
- golden 296/296 双 PASS；
- 命令：`make -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab`；
- 证据：`docs/history/P1.0c-SAMEBIN-AB.md`、`docs/reports/P1.0c-samebin-ab.{md,json}`、`tools/samebin_ab.py`。

### 2.2 C1 生成器（P1.2）

| 核 | 手写 cycles | 生成 cycles | 比值 |
|---|---:|---:|---:|
| scrllr16 | 264 | 246 | 1.07× |
| map_qpsk | 28 | 28 | 1.00× |
| map_qam16 | 64 | 64 | 1.00× |
| map_qam64 | 174 | 174 | 1.00× |

- 已 include 进 `wl_tslice.c`（`wl_tslice_scrllr.inc` / `wl_tslice_map.inc`）；
- 回归：`run-wlbench-tiled-ops` PASS；`run-wlbench-ldpc-layers` 42/42 + 1/2/1 迭代 0 diff。

### 2.3 位域 E2（P1.3）

| 阶段 | CGRA | CPU | 比值 |
|---|---:|---:|---:|
| CRC24A | 9,588 | 41,336 | 4.31× |
| LDPC encode | 25,993 | 25,854 | 0.99× |
| 速率匹配（简化） | 24,519 | 24,521 | 1.00× |
| 加扰 | 19,805 | 19,733 | 1.00× |
| QAM map | 46,198 | 179,098 | 3.88× |
| QAM demap | 363,484 | 678,260 | 1.87× |
| LLR 解扰 | 74,301 | 74,280 | 1.00× |
| **合计** | **563,888** | **1,043,082** | **1.85×** |

### 2.4 LDPC 编码标准算法向量（P1.3 补充）

- BG2 Zc20/64、BG1 Zc20/64 共 4 组，CVA6 与 CGRA 各 4 组 = **8/8 逐位一致、syndrome=0**；
- golden 为独立 Python 模型 `GPCP_RTL/tools/models/nr_ldpc.py`（38.212 5.3.2）；
- 编码加速 7.6×~14.6×；证据 `docs/reports/logs/P1.3-ldpc-stdvectors.log`。

### 2.5 P2.0 附加：FFT 胶水

- 倒数表替代 double 除法：f[4] 42,328→38,389，[2]+[9] 351,163→**347,069**，
  整链 1,106,941→**1,100,282（−6,659，−0.60%）**，golden 296/296；
- 否决：maxabs 合并（−0.1%）、core `-O3`（+21.5k）、全局 `-finline-functions`（+235.9k）；
- 证据：`docs/history/P2.0-FFT-GLUE.md`。

## 3. 三轨与证据

| 轨道 | 级别 | 证据 |
|---|---|---|
| H（RTL） | H2 | E0 7/7 PASS（320.3 s）；tiled smoke 1,102,257；ldpc-layers 42/42；samebin 2.959× |
| C（编译器） | C1 | 4 生成核接入产品；`check_c1_generator.py` PASS |
| B（benchmark） | B2 | 位域 E2 1.85×；同二进制 A/B；编码 8/8 标准向量；E1 38 / E2 26 目标 |

## 4. 复现入口

```bash
bash tools/p0_accept.sh          # P0 RESULT: PASS (7/7)
bash tools/p1_accept.sh          # P1 RESULT: PASS (8/8)
make -C GPCP_RTL/sim/soc run-wlbench-tiled-ops
make -C GPCP_RTL/sim/soc run-wlbench-ldpc-layers
make -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab
make -C GPCP_RTL/sim/soc run-wlbench-bitdomain{,-cpu}
make -C GPCP_RTL/sim/soc run-ldpc-enc{,-cgra}
```

## 5. 未完成与风险

| 项 | 原因 | 下一步 |
|---|---|---|
| LDPC 稳态 ≤60k | msg gather+scatter 61.5%；L1 首次尝试因 IMEM base 整体偏移失败并回退 | 按 `docs/history/P1.1-LDPC-BACKLOG.md` §6/§7 排 0.5–1 天，全 kernel base 重排 + `check_stub_contract.py` |
| 3GPP/802.11be 官方外部向量 | 仓库无官方文件 | 引入外部向量文件；现有独立模型 8/8 作为过渡 |
| P2 结构优化 | 需容差 golden 决策 | 按 `docs/history/P2.1-DESIGN.md` 执行方案 A |
| 多 PRB / BG1 译码 | 只有 1 PRB、BG2 Zc80 译码描述表 | P4 范围 |

## 6. 结论

P1 的可交付部分已经形成**闭环证据链**：C1 生成器、B2 子系统 A/B、严格同二进制
端到端 2.959×、LDPC 编码 8/8 标准向量。**LDPC 稳态效率未达标**，这是 P1 唯一的
硬缺口，且路径明确（L1 msg 压缩）。P2 的微优化证明现有 FFT 实现已接近结构极限，
下一步应转入结构级改造。
