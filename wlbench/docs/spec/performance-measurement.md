# Spec-P：性能测量规范（Performance Measurement）

> 版本：`v0.2`（定位对齐 · 自参照 + 能效口径）
> 结论 schema：`wlbench-perf/1`
> 定位：回答「**同一工作负载下，本芯片的可编程加速阵列（CGRA）比本芯片的 RISC-V 通用核（CVA6-only）快多少、每比特省多少能量？**」

---

## P0. 测量目标与参照系

- **服务决策**：证明"通用可编程基带 SoC"的**加速比**与**能效**；为商用选型/采购提供数字。
- **参照系（现阶段）**：
  - **自参照（加速比分母）**：**本芯片 CVA6-only** 以软件执行同一工作负载。
  - **行业能效口径**：`pJ/bit`（主）、`Gbps/W`（辅）、`MOPS/W`（组件级），经**仿真 + 综合 PPA** 换算。
  - **外部参照（开源栈 / 竞品 PPA）为后续扩展位**，本版预留但不强制。
- **明确不做**：不定义脱离上下文的"总分"。性能是**一组带工艺/频率/口径声明**的数字。

---

## P1. DUT / 基线定义与计时边界

- **DUT**：同一 SoC 上，工作负载的关键算子**卸载到 CGRA** 执行（CVA6+CGRA）。
- **基线（accelerator speedup 的分母）**：**同一 SoC 上，纯 CVA6 软件执行**同一工作负载（CGRA 旁路）。
  - ⚠️ **禁止用 x86 `host` 当加速比分母**（会混入架构差）。host 只作功能 oracle。若确需 x86 参考，必须显式标为 `not_comparable` 的外部分支。
- **计时边界铁律**：
  1. 初始化/激励生成在计时区外（`wl_state_init`、`wl_bench_prepare`、`wl_phy_prepare`、heavy 建表）。
  2. 计时区只含 DUT（`wl_bench_run/run_mac/run_rx`、heavy `wl_heavy_run`）。
  3. warmup ≥1 次不计；同一镜像完成全部重复；测量期间不重编译。
  4. 记录**仿真器环境**（Verilator 版本、SoC 配置）——仿真周期到实时的换算依赖综合频率。

---

## P2. 仿真 → PPA 换算链（本规范核心）

性能最终量 = **仿真周期** × **综合频率** → 时间；**综合功耗** × 时间 → 能量；能量/比特 → 能效。

### P2.1 时间
```
T = cycles_sim / fmax_syn
```
- `cycles_sim`：仿真计时区周期（`rdcycle` / CGRA perf counter / perf.h 计数器）。
- `fmax_syn`：来自 `GPCP_RTL/syn/*_sta`（`cpu_top_sta` / `cgra_top_sta`），单位 Hz，**须声明工艺角/电压/温度**。

### P2.2 功耗与能量
```
E = P × T           pJ/bit = E / delivered_bits × 1e12 ... （统一单位后）
```
- `P`：来自综合 + 功耗工具（`GPCP_RTL/syn/`：Yosys+slang → Nangate45 / sky130 HD → iEDA/OpenSTA power），含动态 + 泄漏。
- **活动因子 α**：来自仿真统计（CGRA perf counter 的 toggle/事件、`perf.h` 计数），不得用拍脑袋常数；α 的来源必须写入报告。
- 能耗边界：默认**整芯基带**（CPU + CGRA + DSP + 片上存储）；同时报**分解值**（CGRA 阵列占比、CPU 占比）以展示加速器贡献。

### P2.3 强制声明（缺一即 `UNVERIFIED`）
工艺库 + 节点、电压、温度、`fmax`、活动因子来源、功耗工具与版本、仿真器与配置。**开源 PDK（45/130nm）的绝对 pJ/bit 仅作趋势参考，不得宣称"商用先进节点领先"。**

---

## P3. 指标与归一化口径

| 指标 | 定义 | 分母来源 |
|---|---|---|
| `cycles` | 计时区周期中位数 | 仿真实测 |
| `speedup` | `T_base(CVA6-only) / T_dut(+CGRA)` | 自参照，**硬结论** |
| `energy_ratio` | `E_dut / E_base`（<1 表示更省） | 同工艺 PPA，**硬结论** |
| `pJ_per_bit` | `E / delivered_bits` | 吞吐比特（结果字 64 位重组）；**趋势参考** |
| `Gbps_per_W` | `throughput / P` | 同 PPA |
| `cycles_per_op` / `cycles_per_bit` | `cycles / ops` / `cycles / bits` | `ops` 来自 `perf_work` 域 |
| `MOPS_per_W`（组件级） | 算子算力 / P | 组件级佐证 |

**原则**：**相对结论（speedup、energy_ratio）是同工艺自参照，可信度高**；**绝对结论（pJ/bit、Gbps/W）依赖开源 PDK，仅趋势**。分母缺乏代表性论证时标 `normalization_confidence:"unvalidated"`。

---

## P4. 统计方法

- 重复：仿真 `reps ≥ 9`（或确定性等价的多种子）；报告 `median/min/max/cv/ci95`。
- 加速比多工作点聚合用**几何均值**。
- 离群剔除 MAD；`cv>0.05` → `verdict=UNSTABLE`。
- `--repeat` 是逐值一致性（功能属性），与统计采样互不替代。

---

## P5. 防过拟合与防作弊

1. **held-out 工作负载**：不参与调参的 preset×seed×制式集合，验收时才启用；开发集 vs held-out 加速比偏离 >20% 判过拟合风险。
2. **多制式不可挑食**：不得只在最有利制式上报告；NR/LTE/WiFi（未来加卫星）须各自给数，或显式说明未覆盖。
3. **编译/仿真锁**：`-ffp-contract=off`、O 级别、`-march`、Verilator 版本写入 `build` 字段；跨报告比较要求一致。
4. **计时作弊检测**：反汇编禁 `fmadd.*`；`--repeat` 逐值一致（防空转）；不同 seed 结果不同（防常量折叠）。
5. **口径不可混合**：Q16 与浮点不可直接比；不同工艺/电压不可比。

---

## P6. 报告规范：`wlbench-perf/1`

```json
{
  "schema": "wlbench-perf/1",
  "workload": {"standard":"NR","preset":"default","scenario":"mixed","slots":200,
               "seed":1,"ues":8,"config_hash":"0x1a2b3c4d"},
  "dut":  {"name":"cva6+cgra","platform":"soc","build":"-O2 -ffp-contract=off"},
  "base": {"name":"cva6-only-software","platform":"soc"},
  "ppa":  {"pdk":"nangate45","voltage_v":1.1,"temp_c":25,
           "fmax_dut_hz":1.2e9,"fmax_base_hz":1.5e9,
           "power_dut_w":0.9,"power_base_w":1.8,
           "activity_source":"cgra_perf_counter + perf.h","tool":"iEDA/OpenSTA @<ver>"},
  "clock": {"source":"rdcycle","unit":"cyc","warmup":1,"reps":9,"sim":"verilator <ver>"},
  "phase": {"prepare_excluded":true,"timed_region":"wl_bench_run"},
  "metrics": {
    "cycles_dut": {"median":1234567,"min":1220000,"max":1260000,"cv":0.012,"ci95":[1215000,1250000]},
    "cycles_base": {"median":3700000,"min":3680000,"max":3720000,"cv":0.008},
    "speedup": 3.00,
    "energy_ratio": 0.42,
    "pJ_per_bit": 12.3,
    "Gbps_per_W": 8.8,
    "normalization_confidence": "relative-valid; absolute-trend-only"
  },
  "comparability": {
    "comparable_to": ["cva6+cgra@nangate45","cva6-only@nangate45"],
    "not_comparable_to": ["q16","x86-host","other-pdk"]
  },
  "verdict": "MEASURED"
}
```

- `verdict` ∈ {`MEASURED`/`UNSTABLE`/`UNVERIFIED`/`NOT_COMPARABLE`}。
- 缺 `ppa`/`clock.source`/`build`/`timed_region` 任一 → `UNVERIFIED`。
- 性能报告**永不**出现 PASS/FAIL（那是功能结论）；退出码 `0=可信`，`1=UNSTABLE/UNVERIFIED`。

---

## P7. 可比性矩阵

| 对比组合 | 可对账 | 性能可比 | 说明 |
|---|---|---|---|
| CVA6-only ↔ CVA6+CGRA（同工艺） | ✅ | ✅ **自参照主体** | 求 speedup / energy_ratio |
| 同 DUT 不同 preset（同工艺） | ✅ | ✅ | 灵敏度/多制式 |
| 同 DUT 换工艺（45↔130） | — | ⚠️ 趋势 | 需显式声明，不可当绝对 |
| CVA6 ↔ x86 host | ✅ 功能 | ❌ | 架构差混入 |
| 浮点 ↔ Q16 | ⚠️ | ❌ | 算法口径不同 |
| 本芯片 ↔ 外部竞品/开源栈（未来） | — | 预留 | 加入后在此登记口径 |

---

## 附录 A：与现有资产映射

| 条款 | 现有实现 | 状态 |
|---|---|---|
| P0/P1 自参照 | `sim/soc` 可跑 CVA6-only 或 +CGRA；`wlbench_bm.c` 混合 | ⚠️ 需构造"纯 CPU 镜像"（P3） |
| P1 计时边界 | `bench_rdcycle`、prepare 外置 | ✅ 设计在 |
| P2 仿真/PPA 换算 | `GPCP_RTL/syn/*_syn`、`*_sta`、`area_report.py`、perf counters | ⚠️ 需统一换算链与功耗流程（P2） |
| P3 归一化 | `eval/score.py`（cycles/bit、RE） | ⚠️ 需补 pJ/bit、energy_ratio、分母论证 |
| P4 统计 | `eval/multiseed.py`（门限硬编码） | ⚠️ 需补中位数/几何均值/CI/离群 |
| P5 防过拟合 | 无 held-out | ❌ 需新增（P2/P4） |
| P6 报告 | `wlbench-score/2`、`wlbench-multiseed/1` | ⚠️ 升级为 `perf/1`（含 PPA 段） |
| P7 可比性 | 无 | ❌ 需新增 |

## 附录 B：重构 TODO

1. [P2] `include/wlbench.h` 增 `wl_perf_clock`/`wl_perf_job`/`wl_perf_run`；`core/` 实现（时钟经 `clk->read` 注入，不直接碰硬件）。
2. [P2] adapter 计时器：`am/host`=`clock_gettime`、`am/vp`=VP 时钟、`soc`=`rdcycle`。
3. [P2] 定义"仿真→PPA 换算"脚本：吃 `syn/` 的 fmax/功耗 + 仿真 cycles/α，产出 `perf/1`。
4. [P3] 构造 **CVA6-only 软件镜像**与 **CVA6+CGRA 镜像**，同工作负载自参照。
5. [P4] `tests/perf/heldout/` 与过拟合检测；`eval/score.py` 归一化口径迁入本规范。
6. [P2] 功耗流程：确认 `syn/` 有可复现的 power 报告（活动因子来自仿真计数）。
## 附录 C：实现状态（2026-11-30，T1–T8 后）

> 本附录反映代码现实，覆盖附录 A / B 中对应条目。详见 `GPCP_RTL/docs/rework-session-log.md`。

- **P0 / P1 自参照**：✅ 纯 CPU 镜像 `wlbench_bm_cpu` vs CGRA 镜像 `wlbench_bm` 已建并可自参照（T7）；真实加速点当前为 **CRC24A**（T8，CRC24B 超 512 拍留 CPU）。
- **P2 换算 / 报告**：◐ `eval/perf_report.py` 已建（T2），产 `wlbench-perf/1`（speedup + 可选 PPA 能效）；但 **`syn/` 无现成 fmax/power 报告**（P2 数据缺口），能效字段暂空。
- **P3 归一化**：◐ `perf_report.py` 计算 speedup / energy_ratio / pJ·bit⁻¹ / Gbps·W⁻¹；分母代表性论证待补。
- **P4 统计**：⏳ 当前单次运行；中位数 / CI / 几何均值 / 离群待补。
- **P6 报告**：✅ `perf_report.py` 输出 `wlbench-perf/1`（含 `comparability` 段）。
- **P7 可比性**：✅ `perf_report.py` 含 `comparable_to` / `not_comparable_to`。

**关键实现口径（已落地）**：
- 计时点 = profile `word[12]`（`wl_run` 周期，prepare/init 在计时区外）。
- `run-wlbench-perf`（`GPCP_RTL/sim/soc/Makefile`）已接入 base（CPU）/ dut（CGRA-CRC）双镜像。

**仍 TODO**：跑 `syn/*_syn.tcl`/`*_sta.tcl` 产出 fmax/power（填能效）；`tests/perf/heldout/` 与统计；重算子接入（P3，见 `GPCP_RTL/docs/p3-cgra-feasibility.md`）。