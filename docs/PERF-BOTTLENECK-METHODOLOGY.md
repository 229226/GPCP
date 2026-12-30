# 性能瓶颈判定方法：硬件天花板 vs 编译器到顶

> 适用范围：GPCP 工作区所有以"加速比 / CGRA 周期"为目标的优化（T53 自主加速、人工调优、架构迭代）。
> 硬件参数以 `GPCP_RTL/compiler/targets/gpcp_4x4/model.yaml` 为准；加速比口径以 `.codeartsdoer/plans/autonomous-speedup.md` §1 为准。
> 目的：把"改不动了，是因为硬件到顶，还是因为编译器/映射没优化好"变成**可量化、可复现**的判定流程，而不是凭"这一轮又没收益"下结论。

## 0. 一句话总纲

- **Roofline** 回答"离硬件天花板多远"（下限 `L_ideal`）。
- **`T − L*`**（实测 vs 带全部离散约束的最优解）才回答"编译器到没到顶"。
- 两者必须结合：Roofline 效率 < 100% **不能**推出"软件还有空间"，因为 gap 里混了"Roofline 没建模的离散硬件墙"。

---

## 1. 加速比模型与两个旋钮

```
S = (cpu_cycles / f_cpu) / (cgra_cycles / f_cgra) = (cpu_cycles / f_cpu) · f_cgra / cgra_cycles
```

灵敏度（对数微分）：

- `∂lnS / ∂ln(cgra_cycles) = −1`
- `∂lnS / ∂ln(f_cgra)     = +1`

即：**降 1% 拍数 ≡ 提 1% 频率** 对加速比的贡献完全相同。所以"瓶颈是不是硬件"本质是问：

> 再要 1% 的加速比，是继续压 `cgra_cycles` 容易，还是提 `f_cgra` / 加硬件资源容易？

当前口径：`f_cgra = 494.348 MHz`（nangate45 实测 STA），`f_cpu = 500 MHz`（固定分母，不随优化变）。

---

## 2. 两层下界框架（核心）

对任一内核定义三个量：

| 符号 | 含义 | 由谁给出 |
|---|---|---|
| `L_ideal` | 无限资源下的理想下界 = `max(⌈N_ops/units⌉, 关键路径)` | Roofline（§3） |
| `L*` | **带全部离散约束**（units / registers / out_port / 切段粒度 / 编码）的最优调度拍数 | 强求解器 oracle 或穷举（§5） |
| `T` | 编译器当前实测拍数 | `measure_cycles.sh` |

分解（把 gap 归因，这是全流程的关键）：

```
硬件离散损失  = L* − L_ideal     # Roofline 看不到的：8 寄存器/PE、mesh 单输出口、切段、编码
纯软件浪费    = T  − L*          # 真正属于"编译器没优化好"的部分
```

**判定规则：**

- `T − L* ≈ 0`（相对误差 < 5~10%） ⇒ **编译器对该内核已到顶**（给定 IR + 硬件约束 + 搜索空间内无更优合法解）。
- `L* − L_ideal` 大 ⇒ 瓶颈是"微架构资源型硬件约束"（加资源/改映射可解），不是算力天花板。

> ⚠️ 严禁用 `L_ideal / T`（即 Roofline 效率）直接当"软件优化空间"。这个比值低，可能全是 `L* − L_ideal`（硬件墙）。必须先把 `L*` 求出来，`T − L*` 才是软件问题。

---

## 3. CGRA Roofline（按 `gpcp_4x4/model.yaml` 参数化）

经典 Roofline 的"算力 vs DRAM 带宽"两条墙**不适用**本 CGRA（数据在片上 spad，无 DRAM 带宽瓶颈）。本项目是**四面墙**：

| 屋顶 | model.yaml 参数 | 本项目的地位 |
|---|---|---|
| 计算墙 | `compute.units=16` × `issue_per_unit_per_cycle=1` = **16 ops/cycle** | 峰值算力上限 |
| spad 端口墙 | `spad.banks=64`，`read/write_ports_per_bank=1`（1R1W），`broadcast: same_word` | **通常非瓶颈**（64 读/拍 ≫ 16 PE 需求） |
| NoC 通信墙 | mesh `out_ports: 1`/边，`hop_latency: 1`，`source: register_only` | ⚠️ 真正的"带宽墙" |
| 寄存器堆墙 | `registers: 8`（r0..r7），`private_registers: true` | ⚠️ 主导约束 |
| 延迟墙 | 所有 op `latency: 1`，关键路径 = DFG 深度 | 延迟下界 |

**下界公式：**

```
计算下界   L_cmp  = ⌈N_ops / (units × issue)⌉ = ⌈N_ops / 16⌉
spad 下界  L_spad = ⌈distinct_ld_st / (banks × (R+W))⌉      # broadcast same_word 合并同字多读
延迟下界   L_cp   = DFG 最长依赖链长度（每算 1 拍）
L_ideal_body = max(L_cmp, L_spad, L_cp)
```

**真实拍数含固定开销**（`time_model.run_overhead_cycles`：`T_run ≈ 32 + 1.0045 · body`）。
→ 比较下界与实测时，**必须剥离 run_overhead**（和 `body` 比，或两侧都加 overhead），否则短核（如 fft8：45 拍里 32 拍是开销）会被误判成"软件浪费"。

**Roofline 效率（仅作诊断，不作到顶判据）：** `η = L_ideal_body / T_body`。

**本项目结论**：斜屋顶不是 spad 带宽/DRAM，而是 **NoC `out_port=1` + 每 PE 8 寄存器**。这两条正是标准 Roofline 不画、却是本 CGRA 主导损失项。

---

## 4. 判定"是不是硬件天花板"

两类硬件瓶颈，性质完全不同，策略相反：

- **A. 算力/主频型天花板**：`T ≈ L_cmp`（`η→100%`）或受 `f_cgra` 上限约束。→ 只能提频 / 加 PE。
- **B. 微架构资源型约束**：`T ≫ L_cmp` 但 `关键路径 ≪ T`（如 crc24_step：关键路径 25、实测 126）。→ 寄存器少 / NoC 口少 / 被迫切段中转；**属硬件约束，但可加资源或改映射缓解**，不是死天花板。

**两个证伪实验（比推理更硬）：**

- **实验 A｜加资源**：临时放宽 `model.yaml` 的 `units / registers / out_ports` 等（编译期模型参数）重编译测 `T`。
  - 加资源后 `T` 大降 ⇒ 资源受限（B 类，可加硬件或先靠软件缓解）。
  - 加资源后 `T` 几乎不变 ⇒ 关键路径/延迟受限（接近 A 类，纯硬件延迟）。
- **实验 B｜提频**：改 RTL 关键路径后重综合 STA：
  ```bash
  make -C GPCP_RTL/syn sta DESIGN=cgra_top PDK_NAME=nangate45 CLK_FREQ_MHZ=500
  # PATH 加 GPCP_RTL/third_party/eda/bin；env -u LD_LIBRARY_PATH
  # 读 cgra_top.rpt 的 Freq(MHz) 最小值 = 新 f_cgra
  ```
  - 关键路径 slack 很小、怎么也提不上 ⇒ 主频到工艺极限（A 类坐实）。
  - 能显著提频 ⇒ 提频与降拍等价，是一条硬件优化路。

---

## 5. 判定"编译器是否到顶"的五种手段

按强度从硬到软。目标是得到 `L*` 或证明搜索空间已穷尽。

### ① 强求解器 oracle（最硬，能给最优性证明）
把该内核 DFG + `model.yaml` 全部约束编码成 **CP-SAT / ILP 调度模型**，最小 makespan = `L*`。
- 小核（crc24_parity、fft8）可**分支定界/暴力穷举**直接求最优。
- 大核（crc24_step 937 节点、qam64）用 CP-SAT 限时求下界。
- 判据：`T − L* < 5%` ⇒ 编译器对该图到顶。

### ② 自由度穷举（本项目最实用，成本低）
编译器有多个离散自由度，逐个穷举证明"该维已到顶"：
- **切段点**：`split_into_runs` 的切点是有限离散集。对所有切点组合各编一遍取全局最小；当前 `[43,74,109,46]` = 全局最小 ⇒ 切点维度到顶。（注意：只扫 gap 阈值 ≠ 穷举切点组合。）
- **调度序**：`topo / height / crit` + 随机 K 种，取 min。
- **PE 分配**：coarse_map `capmul` 全档扫描（1.3~2.5 已证饱和即封闭此维）。

### ③ 利用率 / 浪费分解（直接读软件产出质量，无需 oracle）
从 VP 的 `util.txt` / C-LEDGER 读：
- **issue-slot 利用率** `U_slot = N_ops / (units × T) = N_ops / (16 × T)`。
  例：crc24_step `937 / (16×126) = 46.5%`。
- 把其余空槽拆成：**NOP（并行度没填满）/ spill-reload（寄存器 8 个不够=硬件墙）/ 跨 PE 中转边（NoC 墙）/ 切段间隙（离散墙）**。
  - 空槽几乎全是 spill/中转/切段 ⇒ 归因硬件离散墙（软件无空间）。
  - 大量纯 NOP 而图形本有并行 ⇒ 编译器没填满（软件还有空间）。

### ④ 随机扰动收敛（经验饱和）
对 DFG 做等价变换（加法树重平衡、操作重结合、常量重排）+ 调度随机重启，跑大量变体，看拍数分布是否**收敛到同一值、方差→0**。收敛 ⇒ 该等价类到顶。

### ⑤ 人工最优微码对照（ground truth，最贵）
对规整算子（CRC 等）手工/脚本生成最优 microcode 与编译器输出比。人工都压不动 ⇒ 编译器到顶。

---

## 6. "到顶"判定标准（三条同时满足才算，缺一即"启发式饱和"）

1. 与 oracle 下界差距 `T − L*` < 5~10%（有最优性证据）；
2. 多个独立自由度（切点 / 调度序 / PE 分配 / 中转阈值）各自穷举或 oracle 都不再有 >1% 改善；
3. 利用率指标不再随优化提升（`U_slot` 触顶、spill / 中转不再下降）。

只满足 2、3 而无 1 ⇒ 只能称"**启发式搜索饱和**"，**不得**对外称"编译器到顶"。

---

## 7. 标准 SOP（每轮优化 / 每个里程碑执行）

1. **测现状**：`bash vp/build/t53-hwloop/measure_cycles.sh` → 各核拍数、总拍数。
2. **算下界**：对最大 2~3 个核，从 DFG 取 `N_ops / 关键路径 / ld-st 数 / 跨 PE 边`，算 `L_cmp / L_spd / L_cp` → `L_ideal`。
3. **求 oracle**：CP-SAT 求 `L*`（或对目标核做切点穷举）→ 算 `T − L*` 与 `L* − L_ideal`。
4. **归因**：读 `util.txt` / C-LEDGER 的 `U_slot` 与浪费构成，判定是"硬件离散墙"还是"软件可压"。
5. **决策**：
   - `T − L*` 大 ⇒ 软件还有空间，继续优化（优先攻 `T − L*` 最大的核）。
   - `T − L*` 已 <5%、且加资源实验 A 大降 ⇒ 转"加硬件资源"或"结构性软件改进"。
   - `T − L*` 小、实验 A 无变化、实验 B 也提不上频 ⇒ **真硬件天花板，停止软件微调**。
6. **记录**：把 `L_ideal / L* / T / U_slot / 结论` 追加到 `.codeartsdoer/plans/autonomous-speedup-state.md` 对应轮次。

---

## 8. 工具与资产映射

| 用途 | 命令 / 文件 |
|---|---|
| 测拍数 | `bash vp/build/t53-hwloop/measure_cycles.sh` |
| 利用率 / 周期账本 | `util.txt`（`vp/tools/report_cgra_util.py`）、C-LEDGER `vp_cycles.txt` |
| 硬件参数（四面墙） | `GPCP_RTL/compiler/targets/gpcp_4x4/model.yaml` |
| 编译单核 | 见 `.codeartsdoer/plans/autonomous-speedup.md` §5 |
| 灵敏度/区分度 | `python3 wlbench_cgra/eval/sensitivity.py` |
| STA 提频 | `make -C GPCP_RTL/syn sta DESIGN=cgra_top PDK_NAME=nangate45 CLK_FREQ_MHZ=500` |
| RTL 回归（改 RTL 时必跑） | `make -C GPCP_RTL/sim/cgra && rot_test.py && bank_smoke.py && loop_smoke.py` |
| 建议新增工具 | `tools/oracle_bounds.py`（CP-SAT 求 `L*`）、`tools/cutpoint_enumerate.py`（切点穷举） |

---

## 9. 反模式（常见误判，务必避免）

- ❌ 用 Roofline 效率低 ⇒ 断言"编译器还有空间"（gap 可能全是硬件离散墙）。
- ❌ 用"这一轮/几轮没收益" ⇒ 断言"编译器到顶"（这只是启发式饱和，需 oracle 证最优）。
- ❌ 只扫参数阈值（gap/capmul）就宣称"切点已最优"（要穷举切点组合）。
- ❌ 把 `run_overhead`（32 拍起）算进软件浪费（短核尤其致命）。
- ❌ 忽略 `broadcast: same_word` 免费特性，把 spad 多读误算成带宽瓶颈。
- ❌ 把"能编译/能链接"当作"优化到位"（正确性另由 VP 对账与契约校验保证，见 `docs/contracts/`）。

---

## 10. 公式速查

```
S            = (cpu_cycles/f_cpu) / (cgra_cycles/f_cgra)
L_ideal      = max(⌈N_ops/16⌉, ⌈ld_st/(banks·(R+W))⌉, 关键路径)
L*           = 带全部离散约束的最优调度拍数（CP-SAT / 穷举）
纯软件浪费   = T − L*          （→0 即编译器到顶）
硬件离散损失 = L* − L_ideal    （Roofline 未建模的墙）
U_slot       = N_ops / (16·T)
T_run ≈ 32 + 1.0045·body（run_overhead）
```