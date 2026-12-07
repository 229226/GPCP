# 阶段 B 收尾总结（benchmark 真实化 · 规模与多天线 B1/B2/B3）

> 阶段 A（流量/信道/干扰）见 `realism-stage-A.md`；本阶段补齐"规模真实化"三维，均主版+变体两仓落地，默认零回归，遵循 `README.md`（R1/R3）。

## 1. 三个子维度（已落地，两仓）

| 子维度 | 字段 | 入口 | 默认 |
|---|---|---|---|
| **B1 多载波/CA** | `carrier_count`（1..3），每载波独立 PHY+调度，KPI 聚合 | `--carriers N`、`ca-2cc`/`ca-3cc` | 1（旧） |
| **B2 多小区/邻区干扰** | `n_cells` / `cell_isolation_db` / `neighbor_load_pct`；邻区驱动干扰注入 | `--cells/--cell-isolation/--cell-load`、`multi-cell-2/3` | 1 / 40dB / 100 |
| **B3 大规模 MIMO(最小可行)** | `n_tx_ant/n_rx_ant/rank`；rank 层并行+简化预编码 | `--rank/--tx-ant/--rx-ant`、`mimo-2x2`/`mimo-4x4` | 1/1/1 |

## 2. 关键数据（方向正确、两仓一致）
- **B1**：DL bits 随载波单调增（主版 ≈1→3.2→5×；变体 778k→1.13M→1.28M），FFT/LDPC ops 单调增。
- **B2**：n_cells↑ → BLER 41→62→80%（主版）、bits↓；isolation 20→3dB → BLER 8.5→26%（变体）。**preset 选 6dB**（20dB 被 demap LLR 饱和吃掉）。
- **B3**：rank↑ → PHY links/FFT/LDPC ops ≈×rank（2.1×/4.5×）、bits↑、BLER 同量级；LDPC ops 达 2.5B（rank4）。

## 3. 验证证据（每维两仓）
- **默认零回归**：各维默认值下，结果除 `config_hash`(word4) 外逐字一致（B2/B3 在变体 LEAF=0/1 两路径均验）。
- `make check` PASS、`ref_model` 0 failure、契约 244/@cat 未变、确定性（多次逐值一致）、非法参数报错。
- 内存：`wl_state` 9.01 MiB（< 32MB），无动态分配；rank/载波放大计算量（host 秒级~十几秒）。

## 4. 局限（记录）
- **B2** preset isolation 取 6dB（为物理单调）；未实现逐 slot 负载起伏（phy 链路无 slot 上下文）。
- **B3 简化预编码**：无 38.211/214 码本/波束/阵列，各层正交等功率 + 固定 6dB boost；`n_tx_ant/n_rx_ant` 仅校验/定 rank 上限，未建模真实阵列。要"真 MIMO"需后续接码本/阵列。
- 变体 `gen_contract --check` 仍因缺 `docs/result-contract.md` 报 FileNotFound（既有）。
- 变体 VP 的 calib 表 fingerprint 基于旧源码；对 B1/B2/B3 新工作点做 VP 周期需重跑 calibrate（流程已具备）。

## 5. 结论
阶段 B 三维（多载波 / 多小区干扰 / 大规模 MIMO 最小可行）已在主版+变体落地，默认零回归、方向单调、确定性、契约稳定。**benchmark 的"规模与多天线"真实性已具备最小可行版本**。

## 6. 下一步
- **阶段 C**：TCP/RLC/PDCP、QoS/切片、前传 eCPRI + 真实 trace。
- **加厚**：B2 逐 slot 负载、B3 真码本/阵列、TDL 精确逐 tap 表。
- **VP 周期**：对新的组合工作点重跑 calibrate。