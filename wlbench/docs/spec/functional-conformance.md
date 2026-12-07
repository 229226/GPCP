# Spec-F：功能一致性规范（Functional Conformance）

> 版本：`v0.2`（定位对齐）
> 结论 schema：`wlbench-conformance/1`
> 定位：回答「**在给定工作负载下，DUT 的结果与参考实现是否一致？**」——只判对错，**不产出任何性能分**。

---

## F0. 目的与受众

- **受众**：开发者（回归门禁）、集成方（一致性认证）、研究复现者。
- **服务决策**："这次改动有没有改变数值/协议行为？""加了 CGRA 加速后结果是否仍等价于软件参考？"
- **明确不做**：不回答"快不快"（归 Spec-P）。cycles/ops 类指标不在此判定。

---

## F1. 术语与 DUT 边界

- **DUT（被测对象）**：本芯片上的实现——
  - 整机：CVA6 + CGRA 执行 `wl_run`；
  - 分项：MAC 回放 `wl_bench_run_mac`、RX 回放 `wl_bench_run_rx`、单链路 `wl_bench_prepare + wl_bench_run`。
- **REF（功能参考实现 / oracle）**：同一协议的**软件参考实现**。可在 x86 `host` 或 CVA6 软件版上运行，只要两者逐字等价即可互认。**REF 只用于判对错，不作为加速比基线**（后者见 Spec-P）。
- **结果字**：`uint32_t[WL_RESULT_WORDS]`，布局唯一权威定义在 `include/wlbench.h`。

---

## F2. 工作负载与激励契约（同源 + 可插拔制式）

功能与性能报告共用同一份工作负载定义。字段集以 `wl_config` 为准：

| 维度 | 字段 | 约束 |
|---|---|---|
| 规模 | `slots`, `n_ue`, `nr_prb`, `lte_prb`, `wifi_sta` | 均在契约常量上限内 |
| 随机 | `seed`（PCG32 初值） | 同一 seed 必逐值可复现 |
| 制式 | `scenario_mixed`（NR-only / NR+LTE+WiFi） | 见 F2.1 可插拔规则 |
| PHY | `wl_phy_cfg`（Q16/浮点选择） | DUT 与 REF 必须同选项 |
| preset | `default/overload/cell-edge/high-mobility/phy-heavy/nr-full` | 默认值组合，显式参数优先 |

**F2.1 制式可插拔（"通用"核心）**：新增制式（如卫星）**只能**通过新增一组 preset + golden + backend 用例来实现，**不得改动 `core/` 既有协议路径与结果字布局**。每个制式各自维护 conformance golden 与 Spec-P 工作点。

**确定性强约束**：同一 `wl_config` + `seed`，两次运行结果字逐字相同（`--repeat N` 校验）。

**显式上限（禁止静默截断）**：单 TB 信息上限 `62056 bits`（`WL_MAX_CB=80 × 776`）。超限 `wl_config_validate` 直接拒绝；运行期再拒并计入 `wl_phy_stats.cb_clamp_cnt`（返回 NACK）。任何路径不截断后假装跑通。

---

## F3. 结果字字段治理（按 `@cat` 分域）

| 域 | `@cat` 取值 | 归属 | 说明 |
|---|---|---|---|
| **功能域** | `count/bits/ppm/ppm_signed/mdb/milli/mslot/exact/ue_*` | **Spec-F 判定** | KPI + UE + PHY 链路质量量 |
| **perf_work 域** | `perf_work`（新增标记） | **Spec-P 归一化输入** | 现有 `phy_fft_ops / phy_ldpc_ops / phy_ldpc_iters / phy_rate_milli / phy_prb_milli` |

> **重构动作（P1）**：把上述 5 个 PHY 字段 `@cat → perf_work`，`gen_contract.py` 重生成。**不改 244 字布局**。Spec-F 对 `perf_work` 字段只断言"存在且可解析"，**不做数值判定**。

功能域字段类别（详见生成的 `docs/result-contract.md`）：TB/重传/NACK 计数、吞吐比特（64 位拆字）、BLER/BER、时延、Jain、EVM/NMSE/SNR 估计、每 UE 状态。

---

## F4. Oracle：参考模型与跨字段不变量

1. **逐字段参考比对**：DUT 结果字 vs REF 结果字，按 F5 容差比对（`check.py --against`）。
2. **跨字段不变量**（`ref_model.py`，无论 REF 是否可用都必须成立）：
   - `nr_dl_tb == nr_dl_tb_first + nr_dl_retx`
   - `nr_ul_tb == nr_ul_tb_first + nr_ul_retx + nr_ul_drop`
   - `nack_ppm == nack/tb`（NACK 与 BLER 比率一致）
   - 64 位 `*_bits_lo/hi` 重组与累计 bits 一致
   - `phy tb_ok + tb_fail == links`，`phy_bits` 与成功 TB 匹配
   - Jain ∈ `[0, 1000000]`

任一不变量失败 → `FAIL`，不依赖 REF 是否可用。

---

## F5. 容差与分档

| 档位 | 适用 | 带宽 |
|---|---|---|
| `tight` | 整数计数、计数派生量 | 0（逐字） |
| `default` | 定点 dB 量（olla/power/sinr/spread） | ±2 mdb（`TOL_ABS` 显式下标） |
| `loose` | 有限样本统计量 | 显式常量 |

原则：默认逐字；放宽必须显式声明字段下标+带宽；禁止"差不多就算过"。跨平台已知来源（Q13..Q30 vs double ~1e-6 累加压 0.5mdB 边界）只对 `olla_mean_mdb/ul_power_mean_mdb` 等 cfg 驱动 dB 量放 ±2mdb。产物反汇编禁止 `fmadd.*`（`-ffp-contract=off` 契约），否则 FAIL。

---

## F6. 变异自检（Meta-check of the checker）

`check.py --selftest` 必须检出全部 9 类变异：version 错、length 错、field_count 错、magic 错、KPI 计数变异、64 位比特变异、UE 变异、PHY 变异、头部预留非零。

---

## F7. Golden 治理

- 每制式一组结果 golden（`testbench/golden/<制式>_<preset>_s<slots>_seed<seed>.txt`）。
- 重负载 golden：`heavy_golden.txt` + `wl_ldpc_golden.h`（Zc=80/208 FNV），改内核须 `make heavy-golden` / `make ldpc-golden` 重建并复核跨 seed 稳定。
- 头部须含 `schema/version/长度` 断言；重建触发条件写入文件头。

---

## F8. 报告规范：`wlbench-conformance/1`

```json
{
  "schema": "wlbench-conformance/1",
  "config": {"preset":"default","scenario":"mixed","slots":200,"seed":1,"ues":8,
             "config_hash":"0x1a2b3c4d"},
  "dut":  {"name":"cva6+cgra","platform":"soc","build":"-O2 -ffp-contract=off","phi":"q16"},
  "ref":  {"name":"software-ref","where":"host|x86|cva6","version":4},
  "result": {"verdict":"PASS","correct":true,"fields_total":232,"exact":230,
             "within_tol":2,"bad":0,
             "bad_fields":[{"index":48,"got":12,"exp":14,"delta":2}]},
  "checks": {"header_ok":true,"invariants_ok":true,"no_fma":true,"determinism_ok":true,
             "tolerance_hits":[{"index":48,"delta":2}]},
  "exit_code": 0
}
```

- `verdict=PASS` 当且仅当 `checks.*` 全 true 且 `result.bad==0`。
- REF 不可用 → `correct=null, verdict=UNVERIFIED`（不默认满分）。
- 退出码 `0=PASS`，`1=FAIL/UNVERIFIED`。
- `perf_work` 域只做"存在可解析"断言。

---

## F9. 门禁矩阵

| 维度 | 取值 |
|---|---|
| 制式/preset | NR（default/overload/cell-edge/high-mobility/phy-heavy/nr-full）；LTE/WiFi 各组 |
| seed | ≥2（如 1, 7） |
| DUT 变体 | host-oracle / vp / cgra / soc（CVA6-only 与 +CGRA 两版都要过账） |
| 检查链 | contract-check → header → invariants → 逐字/容差 → no_fma → 变异自检 → 确定性 |

命令：`make contract-check` / `make test` / `make gate`（补变体维度）；硬件闭环 `tools/checks/check_wlbench.py <dump> --cpu <host>`（`--cpu` 作功能 oracle）。

---

## 附录 A：与现有资产映射

| 条款 | 现有实现 | 状态 |
|---|---|---|
| F2 激励/确定性 | `wl_rng.c`(PCG32)、`--repeat`、`wl_config_validate` | ✅ |
| F2.1 可插拔制式 | 现有多 preset + `sw/soc/bench/*_bm.c` | ⚠️ 需成文治理（新增制式不改核心） |
| F3 字段治理 | `gen_contract.py` `@cat` | ⚠️ 需补 `perf_work`（P1） |
| F4 Oracle | `ref_model.py`、`check.py --against` | ✅ |
| F5 容差 | `result_spec.py`、`TOL_ABS`、no-FMA | ✅ |
| F6 变异 | `check.py --selftest`（9 种） | ✅ |
| F7 golden | `heavy_golden.txt`、`wl_ldpc_golden.h` | ✅（需按制式分目录） |
| F8 报告 | 散落在 `check.py`/`check_wlbench.py` | ⚠️ 需统一 `conformance/1`（P1） |
| F9 门禁 | `make test/gate` | ⚠️ 需补变体+制式维度（P1/P3） |

## 附录 B：重构 TODO

1. [P1] 5 个 PHY 工作量字段 `@cat → perf_work`，重生成契约。
2. [P1] 新增 `testbench/conformance_report.py` 输出 `conformance/1`。
3. [P1] `check_wlbench.py` 的 `RESULT_WORDS` 从 `contract.gen.py` 读，禁硬编码（消除 232/244 分歧）。
4. [P1] golden 按制式分目录，建立新增制式流程。
5. [P3] 门禁矩阵加"变体 + 制式"维度，CVA6-only 与 +CGRA 两版都过账。
## 附录 C：实现状态（2026-11-30，T1–T8 后）

> 本附录反映代码现实，覆盖附录 A / B 中对应条目。详见 `GPCP_RTL/docs/rework-session-log.md`。

- **F3 字段治理**：✅ `perf_work` 域已迁移（5 个 PHY 工作量字段），契约重生成（T1）。
- **F8 统一 `conformance/1` 报告**：⏳ 未做；`check.py` / `check_wlbench.py` 仍各自输出。
- **F9 门禁**：◐ 构建链路已全通、双镜像可编（T3/T5/T6/T7/T8）；"变体 + 制式"维度门禁矩阵待接入。
- **F2.1 可插拔制式**：⏳ 仍待成文治理。

**T1–T8 带来的实现约束（影响本规范落地）**：
- SoC 内存已扩至 32MB，结果/profile/heavy 区迁至 `0x81E00000`/`0x81E80000`/`0x81EC0000`（T5）。
- 宏语义由 `#ifdef WL_*` 改为值判断 `#if WL_*`（T6）：SPLIT=0 真正走非 SPLIT 分支、PROFILE 按值生效。
- CGRA 当前仅 offload **CRC24A**（T8）；CRC24B 微码 890 拍 > 512 拍/ bank，回落 CPU。

**仍 TODO**：`testbench/conformance_report.py`；golden 按制式分目录；门禁"变体/制式"维度。