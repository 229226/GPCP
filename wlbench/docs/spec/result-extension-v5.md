# 结果字 v5 扩展设计：per-dimension KPI（契约演进）

> 用户决策：**全扩** per-class / per-carrier / per-cell / per-layer 细分 KPI（同时改 Spec-F 契约 + 硬件对账）。
> A3 干扰与 B2 邻区：**可叠加**（双源，现状已是叠加，无需改）。
> 原则：**契约先于代码**；`include/wlbench.h` 是唯一来源；生成物由 `gen_contract.py` 产出，禁手改。

## 0. 现状（v4）
- `WL_RESULT_VERSION=4`；head 含 `WL_R_KPI_OFF/WORDS`、`WL_R_UE_OFF/WORDS`、`WL_R_PHY_OFF/WORDS`（自描述分段）。
- 分段：HEAD → KPI（NR/LTE/WiFi 聚合 KPI）→ UE（WL_MAX_UE × WL_UE_STRIDE）→ PHY（tb/bits/bler/evm/... + perf_work）。
- 所有指标是**聚合**的（各 class/carrier/cell/layer 混在一起）。

## 1. 目标：新增 4 个自描述分段（版本 4→5）
在 PHY 段之后**追加** 4 段（旧段偏移不变，仅在末尾追加，向后读取仍可定位旧段）：

| 段 | 内容 | 规模 |
|---|---|---|
| **CLASS** | 3 类：eMBB / URLLC / mMTC，每类 `bits_lo/hi`、`lat_mslot`、`queue_bits`、`tb`、`nack` | 3 × 6 = 18 |
| **CC** | 每载波（WL_MAX_CARRIER=3）：`bits_lo/hi`、`phy_fft_ops`、`ldpc_ops`、`links` | 3 × 6 = 18 |
| **CELL** | 本小区 `own_bits_lo/hi`；邻区 `neighbor_power_milli`（平均干扰功率）、`neighbor_count` | ~5 |
| **LAYER** | 每层（≤ WL_MAX_ANT 用 rank 数）：`bits_lo/hi`、`phy_ops` | 4 × 4 = 16（按 max_layers） |

head 新增：`WL_R_CLASS_OFF/WORDS`、`WL_R_CC_OFF/WORDS`、`WL_R_CELL_OFF/WORDS`、`WL_R_LAYER_OFF/WORDS`（各 2 字自描述）。总新增 ≈ 18+18+5+16 + 8(head) ≈ **65 字** → RESULT_WORDS ≈ **244→309 量级**（以 gen_contract 实算为准）。

## 2. 字段元数据（@unit/@cat）约定
- bits 类 → `@cat:bits`；计数（tb/nack/links）→ `@cat:count`；时延 → `@cat:mslot`；队列/功率 → `@cat:bits`/`@cat:milli`；ops → `@cat:perf_work`。
- 这些是**功能域/perf_work 域**（非 per-class 判定豁免）；Spec-F 正常判定（不加入 NON_CONFORMANCE_CATS）。

## 3. pack 来源（wl_state 需新增细分统计）
需在各维度实现处**累加**到 state 的细分计数器，再由 `wl_result_pack` 写入：
- **per-class**（A1/QoS）：MAC 调度/完成时按 `ue->traffic_class` 累加 bits/tb/nack/lat/queue。
- **per-carrier**（B1）：`wl_schedule_dl/ul(cc)` 内按 cc 累加 bits；PHY 的 fft/ldpc ops 按 cc 归集。
- **per-cell**（A3+B2）：本小区 bits 汇总；邻区注入处累加 `neighbor_power`（A3+B2 合计，与其可叠加一致）。
- **per-layer**（B3）：per-layer PHY 链路返回时按层累加 bits/ops。

> 说明：这些细分计数器在**单维默认（1 class/1 carrier/1 cell/1 layer）时应与总量一致**；多维开启时分类归集。

## 4. 不变量（ref_model 扩展）
- `Σ per-class bits == nr_dl_bits(+ul/lte/wifi 之和口径统一)`；
- `Σ per-carrier bits == 总 bits`；
- `Σ per-layer bits == 总 DL bits`；
- `neighbor_power_milli >= 0`；`class queue == Σ per-UE queue(class)`。
（新增不变量由 `ref_model.py` 实施；精确口径以实现为准并写入生成文档。）

## 5. 硬件对账影响（必须同步，见 T33）
- `RESULT_WORDS` 由 contract 自动变（gen_contract）；SoC `--results --nwords`、dump 大小随之调（32MB 结果区足够，~309 字 = <2KB）。
- `check_wlbench.py` 已从 `contract.gen.py` 动态读 `RESULT_WORDS`（T1），自动跟随；`sim/soc/Makefile` 的 `--nwords` 需放大到覆盖新字数（用于 result+profile 大块 dump 的偏移也需更新）。
- `wlbench_bm.c` 结果区/缓存的 profile 偏移（0x81E80000 等）与 `--nwords` 需重核。
- ASSERT（bss<result 区）仍成立。

## 6. 变体同步（T34）
`wlbench_cgra` 同样加 4 段 + version 5 + 填数 + gen_contract 重生成 + golden 重算 + LEAF=0/1 零回归（对"默认单维"应等于旧聚合值）。

## 7. 破坏性与验收
- 这是 **version 4→5 破坏性契约升级**：旧 golden/旧 dump 失效 → 全量重算 golden、硬件工件同步。
- 验收：`make check` PASS、`ref_model` 0 failure（含新不变量）、新段默认单维时等于聚合、多维时细分自洽、确定性。
- 文档：`gen_contract.py` 重新生成 `result-contract.md` 含新段；Spec-F 补一节 v5 说明。

## 8. 任务分解
- **T32（主版）**：enum 新段 + version 5 + pack + state 细分统计与各维度填数 + gen_contract 重生成 + check/ref_model 适配 + golden 重算 + host check PASS；**汇报新 RESULT_WORDS**。
- **T33（硬件对账）**：SoC/sim Makefile `--nwords`/dump 偏移/check_wlbench 校准，跑 contract-check + 结构对账。
- **T34（变体）**：同步 v5 到 wlbench_cgra。
- 之后：**combo 工作点（小/中/大）** + 架构研究。