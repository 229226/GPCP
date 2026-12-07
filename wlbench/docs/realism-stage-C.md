# 阶段 C 收尾总结（benchmark 真实化 · 端到端 C1/C2/C3）

> 阶段 A/B/加厚见 `realism-stage-A.md`、`realism-stage-B.md`；阶段 C 补齐"端到端上层/前传"三维，均主版+变体两仓落地，默认零回归。
> 遵循 `README.md`（R1/R3）；总路线 `GPCP_RTL/docs/master-roadmap.md`。

## 1. 三个子维度（已落地，两仓）

| 子维度 | 字段 | 入口 | 默认 |
|---|---|---|---|
| **C1 QoS 调度** | `qos_profile`、`qos_w_urllc/embb/mmtc`（3/2/1）；按 traffic_class 加权（DL PF×weight、UL 权重降序） | `--qos`、`qos-mix` | 0（旧） |
| **C2 RLC-ARQ + PDCP 排队** | `rlc_arq`（AM 重传/分段近似）、`pdcp_queue`（排队时延系数） | `--rlc-arq`/`--pdcp-queue`、`rlc-pdcp` | 0/0 |
| **C3 前传 eCPRI 开销** | `fronthaul`、`fh_quant_bits`(16)、`fh_rtt_ms`(0.25)；频域 IQ 载荷计入 phy_fft_ops + RTT 计入 lat | `--fronthaul`/`--fh-quant`/`--fh-rtt`、`fronthaul` | 0 |

## 2. 关键数据（方向正确、两仓一致）
- **C1 QoS**：加权类（URLLC）队列↓58%/bits↑、mMTC/eMBB 让位；jain 略降、总 bits/时延合理。
- **C2**：`nr_dl_retx` ↑（AM 重传）、`lat_mean_mslot` ↑22%/`lat_max` ↑50%（PDCP 排队+AM RTT）、有效 bits −~10%（分段开销）。
- **C3**：`phy_fft_ops` ↑（前传 IQ 载荷）、`lat` ↑（`fh_rtt_ms/slot_ms` 折算）。

## 3. 验证证据（每维两仓）
- 默认零回归（除 `config_hash`）；`make check` PASS；`ref_model` 0 failure；确定性（两次逐字一致）；契约 244/@cat 未变。
- **修复记录**：主版 C2 的 AM 重传曾只 `retx++` 破坏 `nr_dl_tb=first+retx`（ref_model 1 failure）；已修为主版 tb、retx **成对 +1**（变体侧先修），现主版 rlc-pdcp `ref_model` 0 failure。

## 4. 局限
- **C4（真实 trace 驱动）未做**：需真实运营商/外场流量数据（外部获取受阻/未到手）——这是阶段 C 唯一缺口。
- C2 为**统计近似**（无真实 RLC PDU 表/分段/ARQ 状态机，用概率+折扣近似）。
- C3 为**统计近似**（不建真实 eCPRI 报文/分段/前传网络）。
- 结果字无 per-class/per-flow 字段（不改布局）；方向证据部分来自临时诊断，若需长期可观测建议后续 Spec-F 契约演进加 per-class KPI。

## 5. 结论
阶段 C 的 **C1/C2/C3（QoS / RLC-ARQ+PDCP / 前传）已在主版+变体落地**，默认零回归、方向正确、确定性、契约稳定。**benchmark 已具备"端到端基站"的主要真实特征**（流量/信道/干扰/规模/多天线/上层/QoS/前传）。C4（真实 trace）待数据。

## 6. 下一步（总目标第二段：架构研究）
- 用当前"真实化 benchmark"在 **VP** 上做架构研究：R1 baseline（CPU-only vs CPU+CGRA）、R2 瓶颈/可下沉、R3 架构参数扫描（载波/rank/小区/阵列）。
- 之后 **架构改进**（8×8 路由/spad 间接寻址/循环硬件）。
- C4 待真实 trace 数据接入。