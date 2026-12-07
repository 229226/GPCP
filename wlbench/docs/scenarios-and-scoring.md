# 场景覆盖与评分口径

## 场景

核心链路以 NR 为主，叠加简化的 LTE 共存在与 WiFi 竞争；场景由 `--scenario`
（nr-only / mixed）与 preset（default / overload / cell-edge / high-mobility /
phy-heavy / **nr-full**）共同决定。preset 只提供默认参数组合，显式 CLI 参数优先。
`nr-full` 是唯一的 NR 满带宽工作点：273 PRB / 4096 点 FFT / LDPC BG2 / rate 0.19 / QPSK，
其余 preset 语义上仍是「简化工作点」，只做对照与灵敏度。

覆盖的 KPI 分为五类：SRB/数据 TB 计数与重传、UL 调度与丢弃、时延与公平性、
PDCCH/CCE 利用率、PHY 链路质量（BLER/BER/EVM/NMSE）。每类字段的下标与单位见
`docs/result-contract.md`。

PHY 段另外给出分项工作量：`phy_fft_ops`（蝶形）、`phy_ldpc_ops`（迭代×边数）、
`phy_ldpc_iters`（迭代次数）、`phy_prb_milli`（平均带宽）。评分器用它们把总周期拆成
「cycles/bit」与「cycles/RE」两个归一化口径，PRB 上界由契约常量 `PHY_MAX_PRB` 给出。

## 评分公式

评分只在 `eval/score.py` 实现，本文给出与实现一致的口径：

- 按时率 `on_time = completed_within_budget / total_jobs`；未提供预算时不计算。
- 归一化吞吐 `throughput = delivered_bits / (slots * slot_ms * bandwidth)`。
- 能效 `energy_per_bit = measured_energy / delivered_bits`，周期/能量必须由运行方提供。
- `cycles_per_bit = measured_cycles / delivered_bits`，benchmark 不内置静态算力账。
- 正确性未知时 `correct = null`、`verdict = UNVERIFIED`、`score = n/a`；不默认满分。

## 多种子聚合

`eval/multiseed.py` 在 preset × seed 网格上运行，汇总均值/极值/方差，并可在
`--gate` 模式下校验吞吐、BLER、LDPC BER 与 MIMO SER 的门限。`--repeat` 用于
逐值一致性检查，而不是统计采样；两类检查互不替代。

## 输出

评分器输出 `wlbench-score/2`，多种子工具输出 `wlbench-multiseed/1`；两者均为
JSON，包含 `correct`、`verdict`、`schema`。退出码 0 = PASS，1 = FAIL。
