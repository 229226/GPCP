# wlbench 真实化路线图（代表性地基）

> 目标：让 wlbench 从"代表性代理负载"逐步逼近"真实基站基带负载"。
> 用户定的策略：**分阶段**——先让"内部架构相对评估"更贴近真实瓶颈，再逐步提升到"可对外宣称接近真实"；**全维度都要补**；真实参考**自行搜集公开来源**。
> 关联：`README.md`（研究流程 R1–R5）、`wlbench/docs/spec/`（Spec-F/Spec-P）。

## 0. 原则
- 只补"能改变计算量/瓶颈结构"的部分（这是架构研究关心的）；纯展示性的实时性/协议细节优先级低。
- 每个"更真实"的改动都要**可复现 + 可对账**（沿用 Spec-F 确定性/容差；Spec-P 口径不变）。
- 每个 preset / 场景都要标注**来源依据**（哪个标准/数据集/仿真器），杜绝"拍脑袋代表性"。
- 分期推进，每期都要能跑通 `probe → VP 对账 → VP 性能 → (关键算子)SoC 抽样`。

## 1. 现状：哪些已"像真的"、哪些是简化
- 已像真：标准工作点（273 PRB / 4096 FFT / LDPC）、HARQ/OLLA/CQI→MCS/调度/Jain、LTE/NR/WiFi 共存。
- 简化（需补）：① 业务/流量模型（合成，无真实 trace/QoS/到达分布）；② 信道/射频（非 3GPP CDL/TDL，无大规模 MIMO 波束）；③ 规模（单小区/单载波/少 UE）；④ 上层（无 TCP/RLC/PDCP/QoS/切片）；⑤ PHY 更细（信道估计/干扰消除/前传）。

## 2. 可用真实参考来源（已核实/建议）

**3GPP 标准（规范依据）**
- 38.104：RF/带宽配置（PRB 表，273 的出处）。
- 38.211/212/213/214：PHY（帧结构、信道编码、调制、MIMO/码本）。
- **38.901**：信道模型（CDL/TDL，用于信道保真）。
- 38.331（RRC）、38.413（NGAP）、38.473（F1）：协议栈。
- 23.501/23.502：5QI/QoS/切片（业务模型依据）。
- O-RAN / eCPRI：前传（split 7-2x）依据。

**开源系统级/PHY 参考（可作"真实 PHY 形状/调度/信道"对照，非直接搬代码）**
- **srsRAN Project**（https://docs.srsran.com）：ORAN-native 5G CU/DU，完整 PHY，C++/AGPL。
- **OpenAirInterface**（https://openairinterface.org）：3GPP gNB/RU/UE + Core，O-RAN 对齐。
- **NS-3 + 5G-LENA**：系统级仿真（多小区/调度/移动/信道/流量），适合规模与流量参照。
- 信道实现参考：QuaDRiGa / NS-3 5G-LENA 的 CDL/TDL 实现。

**业务/流量**
- 3GPP TR 38.913 / 38.802 / 38.824（ITU IMT-2020 评估业务模型：eMBB/URLLC/mMTC）。
- 公开 5G 流量数据集（需筛选与授权；如学术公开的 RAN traffic traces）。

## 3. 分阶段路线（每期补哪些维度 + 来源 + 落点 + 验收）

### 阶段 A（先做：让"内部相对评估"更真）
补：**业务/流量模型 + 信道(CDL/TDL) + PHY 更细（信道估计/干扰消除）**。理由：这三项最直接改变"计算量与瓶颈结构"。
- 来源：3GPP 23.501 5QI/38.913 业务模型；TR 38.901 CDL/TDL；srsRAN/OAI 的 PHY 算子形状；NS-3 5G-LENA 流量/调度做对照。
- 落点（wlbench）：新增 **traffic model 层**（业务混合/5QI/到达分布/多用户并发）→ 驱动调度与每 UE 码率；新增 **channel model 层**（TDL/CDL、SNR/相关性）→ 驱动 PHY；PHY 增 **信道估计/均衡增强** 算子；preset 绑定来源。
- 验收：同配置下与 srsRAN/NS-3 的"瓶颈排序/计算量量级"对照；VP 对账数值；probe 看新算子可下沉性。

### 阶段 B（规模真实化）
补：**多小区 / 多载波 / 载波聚合 / 更多 UE**。
- 来源：38.104 载波/聚合；NS-3 5G-LENA 多小区场景。
- 落点：cell/multi-carrier 维度、干扰（邻区）模型；UE 规模扩展（注意 VP 运行代价）。
- 验收：多小区 VP 性能与利用率随规模的趋势合理（R5），与 NS-3 趋势对照。

### 阶段 C（对外宣称级）
补：**上层协议（TCP/RLC/PDCP）+ QoS/切片 + 前传 eCPRI**；并用**真实 trace 校准**。
- 来源：OAI/srsRAN 协议栈、23.501 5QI、O-RAN/eCPRI、真实 trace（需获取）。
- 落点：加入上层排队/重排、QoS 调度、前传开销模型；preset 用真实 trace 驱动。
- 验收：与真实数据/系统级仿真的端到端指标（吞吐/时延/BLER/利用率）对照。

## 4. 落地设计（改 wlbench 的结构）
- 新增"**场景 profile 层**"，按维度拆分：`traffic_model` / `channel_model` / `mimo_beam` / `cell_topology` / `upper_layer` / `fronthaul`。每个 profile 记录来源依据。
- 与现有 `wl_config`/preset 机制对接：preset = 一组 profile 组合；保留既有 default/overload/nr-full 兼容。
- 不改判定与计时口径（Spec-F/Spec-P 不变），新算子仍走 `probe → VP 对账`。
- 分阶段 gate：每期结束用 **VP 对账 + VP 性能 + 外部对照** 三件套验收。

## 5. 各维度 → 来源 → 落点 对照表
| 维度 | 真实来源 | wlbench 落点 | 阶段 |
|---|---|---|---|
| 业务/流量 | TR 38.913 / 38.802 / 38.824、23.501 5QI、公开 trace | traffic_model（业务混合/5QI/到达） | A |
| 信道 | TR 38.901 CDL/TDL（QuaDRiGa/NS-3） | channel_model | A |
| PHY 更细 | 38.211-214、srsRAN/OAI PHY | 信道估计/干扰消除/前传算子 | A |
| 规模 | 38.104 载波聚合、NS-3 多小区 | cell_topology/multi-carrier | B |
| MIMO/波束 | 38.214 码本、38.802 波束管理 | mimo_beam | B（与规模联动） |
| 上层协议 | 38.331/38.413、OAI/srsRAN 栈 | upper_layer（TCP/RLC/PDCP/QoS） | C |
| 前传 | O-RAN / eCPRI | fronthaul | C |

## 6. 风险 / 待确认
- **真实 trace 获取与授权**（阶段 C 需要）；目前无，需向外找公开数据集或合作获取。
- **集成工作量**：srsRAN/OAI/NS-3 只能作"对照/形状参考"，不宜整包搬入；主要以标准模型 + 对照校准落地。
- **运行代价**：大规模 MIMO/多小区会让 VP/仿真爆炸，需增量与裁剪（与 R1 的"VP 做探索"一致，控制规模）。
- **全维度同时做不现实**：按 A→B→C 分期；每期只做能影响瓶颈的 1–2 项。

## 7. 建议的第一步（阶段 A 内再排个序）
1. **业务/流量模型**（对"相对负载结构"影响最大、易落地、不需外部 trace 即可用标准业务模型起步）→ 先做；
2. **信道 CDL/TDL**（影响 PHY 计算与链路自适应行为）；
3. **PHY 更细（信道估计/干扰消除）**（补真实热点算子，顺带检验可下沉性）。