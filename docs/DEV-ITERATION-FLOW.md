# 算子下沉固定开发迭代流程（SOP，v3：实测 β_impl + 算法 β* + 资源四束）

> 适用：任何“把 CPU 算子/内核下沉到 CGRA”的轮次（LDPC、CRC、FFT、demap、channel…）。
> 核心：β 不是经验值，也不是“N_PE=16 就 16×”。它由
> **实测 CPU 指令数 N_cpu** 与 **四束资源下界**（关键路径/访存/寄存器/取指）共同决定；
> 并区分 **当前实现 β_impl** 与 **算法最优 β***。
> 口径：VP 账本 `insn≈cycle`（`calib.ipc_default=1.0`）；Amdahl 用时间（cycles）占比。
>
> ⚠ **2026-12-14 起**：本文的"⑤ VP 实测"只用于趋势/归因；**性能主判据改为 RTL 同负载 A/B + PPA**
> （根 `README.md` §2 R4 / §2.1）。VP 的 `insn≈cycle` 不再作为论文/对外加速比依据。

---

## 0. 六步总览

| 步 | 名称 | 一句话判据 | 工具 |
|---|---|---|---|
| ① | f 与上界分析 | f≥5% 且上界 ≥1.05× 才做 | `op_speedup_ceiling.py` |
| ② | **实测/算法双档 β + 四束** | β_impl = N_cpu/max(T_cp,T_bw,T_reg,T_fetch)；β* 用 L* | cgracc DFG、compile.log、per_kernel |
| ③ | 净收益预估 | 扣 run/DMA/IMEM + T_fixed 后 >1.05× | 本 SOP §3 |
| ④ | 实施 | 数值 IDENTICAL + offload 全覆盖 | cgracc/hostgen |
| ⑤ | VP 实测 | speedup + 五项账本 | `gpcp-vp --cycles` |
| ⑥ | gap 归因/换靶 | 两段 gap + 四束归因量化 | 本 SOP §6 |

---

## 1. 第①步：f 与上界分析

```bash
PYTHONUTF8=1 python vp/tools/op_speedup_ceiling.py --preset default \
  --pes 16 --cpu-ipc 1.0 --eta-mem 0.85 --beta LDPC=3.81 \
  --sweep 0.8,1.0,1.25 --t-fixed 0
# 机器可读
PYTHONUTF8=1 python vp/tools/op_speedup_ceiling.py --preset default --json > ceiling.json
```

**输出**：算子 f（cycles 占比，self 优先/incl 标注）、`β_impl/β*`、资源四束、
Amdahl（时间口径）、sweep 区间、依赖 DAG 组合上界、JSON（schema v3）。

**判据**：`f<2%` 不做；`f≥5%` 且 `S@β_impl≥1.05×` 进②；只有 incl 时只能当上界。

---

## 2. 第②步：实测 β_impl + 算法 β* + 资源四束（核心）

### 2.1 β_impl（当前实现，可校）

```
β_impl = (N_cpu / IPC_cpu) / T_gcra
T_gcra = max(T_cp, T_bw, T_reg, T_fetch)
```

| 束 | 公式 | 数据来源 / 说明 |
|---|---|---|
| `T_cp` | `L_now`（=cycles×trip + runs×32 run） | compile.log 每层“N 拍” × trip + 42×32 |
| `T_bw` | `spad_words / N_PE / η_mem` | `data_words×trip`；**精确值需 DFG LD/ST 访问计数重标定** |
| `T_reg` | `--t-reg` | 16 私有寄存器的 spill 额外周期；**仓库无调度器 spill 统计 → 默认 0，标“需输入”** |
| `T_fetch` | `W_inst_iter / N_PE` | 每拍 16 条发射；`W_inst_iter = Σ(微码字×trip)` |

- `N_cpu` = `per_kernel_insn` 实测（**不乘 κ**），按 `slots×iters/slot` 归一到每迭代；
- `T_gcra` 取四束最大者（绑定项），并显式输出四个 sub-bound；
- `η_mem=0.85` 是**假设**（`--eta-mem` 覆盖），只作用在 T_bw。

### 2.2 β*（算法最优）

```
β* = (N_cpu / IPC_cpu) / max(L*, W_inst_iter / P_max)
L* = max(L_tree, ceil(W_op / N_PE))     # --L-star 可覆盖
L_tree = Σ_L ceil(log2(DEG_L)) × trip_L  # min1/min2 前缀-后缀归约 ≈ log 树
```

- `L*` 是“树化归约 + 吞吐下界”的估计；`P_max` 用发射槽代理 `= N_PE`
  （精确 P_max 需解析逐拍调度，标“需输入”）；
- 注意：当 `W_inst_iter/N_PE`（取指吞吐）成为绑定项时，**树化 L* 不再提升 β**——
  这时瓶颈是“发射/访存”而不是依赖链，必须减指令或减访存。

### 2.3 换靶判据（本步门禁）

- `P_max < 8` 且结构不可改（LFSR/累加链）→ **换靶**（β 封顶 <8×）；
- `W_op/N_PE` 或 `W_inst/N_PE` 是绑定项 → 先减指令/访存（合并微码、2D DMA、去 padding），
  否则换靶；
- `β_impl ≤ 1` → 不实施；
- `β* ≤ β_impl` 且 `T_fetch` 绑定 → 算法已到发射吞吐极限，不要再指望“树化/L*”。

---

## 3. 第③步：净收益预估

```
S_real = 1 / ((1 - f_cycles) + f_cycles/β + T_fixed/T_total + O)

O = (T_dma + T_imem_reload + T_axi_host + T_dcache) / T_total
```

- `f_cycles`：该算子 cycles 占总 cycles（IPC=1 时 insn==cycle；缺 CPI 差异数据**用此近似**）；
- `T_fixed`：固定串行项（`--t-fixed`；默认 0，表示 total 已含非算子工作；
  账本单列时用 267M 级，见 §8）；
- `T_dma/run/IMEM/AXI/D$`：逐项从账本取（run 32+1.0045c、D$ 按 64B 行 8 拍、勿用全片 4096）。

**判据**：现实净上界 >1.05× 且优于现状 → 实施；否则不实施。

---

## 4. 第④步：实施

微码（cgracc compile-c）→ host 桩（gen_mixed）→ offload 记账（self 名单对齐）→
数值对账（`verify_*`/`mixed_check.py`，int 逐字/float 容差）。

判据：数值 IDENTICAL；`offload matched = 计划下沉数`。

---

## 5. 第⑤步：VP 实测

```bash
./vp/build/gpcp-vp      --preset default --slots 4 --seed 1 --quiet --result /tmp/c.txt --cycles /tmp/cc.txt
./vp/build/gpcp-vp-cgra --preset default --slots 4 --seed 1 --quiet --result /tmp/r.txt --cycles /tmp/rc.txt
python vp/tools/mixed_check.py --kind int /tmp/c.txt /tmp/r.txt
```

必记：`cycles`、`cpu_insn_effective`/`cpu_offload_insn`、`perf 1`(array busy)、
`perf 14`(DMA busy)、`perf 2`(runs)、result 索引 248/251（ops/iters）。
判据：实测与预估同量级（±20%），否则先解释。

---

## 6. 第⑥步：gap 归因（两段 + 四束）

```
gap_total = 理论(S)/实测
段1 β 利用率缺口：β_实测/β*（或 β_impl/β*）
段2 overhead 缺口：DMA/IMEM/run/AXI/D$ + T_fixed
```

**四束归因（必须量化）**

| 束 | 判据 | 动作 |
|---|---|---|
| `T_cp`（依赖） | 四束最大且 `W_op/L` 小 | 树化/切链/减长活值 |
| `T_bw`（1R1W 访存） | 最大且 spad 冲突/搬运多 | 布局、双页、2D DMA、去 padding |
| `T_reg`（16 寄存器 spill） | 需 `--t-reg`（调度器统计） | 跨 PE 中转/减长活值 |
| `T_fetch`（发射/取指） | `W_inst_iter/16` 最大 | 合并微码、减指令、CSE |

**门禁**：没有 `gap_total` + 四束量化（证据文件/字段）的轮次不得进下一算子。

---

## 7. 门禁规则

1. ①步固定跑脚本，无 f/上界不写代码；
2. **β 必须双档**：β_impl（实测 N_cpu/T_gcra）与 β*（L*）；P_max<16 的算子按封顶；
3. `N_cpu` 用 per_kernel 实测，**不乘 κ**；κ 只作历史/辅助解释；
4. self≠incl：包含式只能当上界；
5. κ 口径锁死：同一轮 CPU 实现/iter/构建固定（LDPC self 用 730/slot，不用 246）；
6. 口径锁死：preset/seed/slots/IPC/build 同轮固定；跨轮重跑或声明；
7. 数值先行：非 IDENTICAL 前性能数字无效；
8. 单变量、账本齐全、结论三分（继续/换靶/停）。

---

## 8. 本轮 LDPC 案例（v3）

### ① f（cycles 占比）

| 口径 | f | S@β_impl(3.45) | S@β*(3.67) | S@实测(3.81) | S@6.2(35层参考) |
|---|---:|---:|---:|---:|---:|
| **self（42 层 compact）** | **55.710%** | **1.655×** | **1.681×** | **1.697×** | 1.877× |
| incl（decode+encode） | 60.566% | — | — | — | — |

### ② 双档 β 与四束（每迭代）

| 量 | 值 | 来源 |
|---|---:|---|
| `N_cpu` | **180,705 insn/迭代** | per_kernel 42 层 self @S4 ÷ (4×730) |
| `W_op` / `W_inst(静态)` / `W_inst(每迭代)` | 301,140 / 57,456 / 788,160 | compile.log + trip |
| `spad_words` | 712,320 | layers42_report `data_words×trip` |
| `L_now` / `L_tree` / `L*` | 50,604 / 1,730 / 18,822 | compile.log；L* 含吞吐下界 |
| `T_cp` | **50,604** | L_now + 42×32 run |
| `T_bw` | **52,376** | 712,320/16/0.85 |
| `T_reg` | **0**（默认） | 缺 spill 统计，**需 `--t-reg` 输入** |
| `T_fetch` | **49,260** | 788,160/16 |
| **绑定项** | **T_bw** → **β_impl=3.45** | 四束取最大 |
| **β*** | **3.67**（绑定 T_fetch） | max(L*=18,822, 49,260) |

> 结论：LDPC 的 β 上限由 **访存（T_bw）+ 发射（T_fetch）** 决定，不是纯依赖链；
> 树化把 L_tree 压到 1,730 也不能突破 T_fetch=49,260，所以 β*≈β_impl。
> 实测 3.81/β*=3.67 → 利用率 **103.9%**（模型略保守，可接受）。

### ③ 敏感性（`--sweep 0.8,1.0,1.25`）

| 因子 | β_impl | β* | S_impl | S* | S_impl+267M | S*+267M |
|---:|---:|---:|---:|---:|---:|---:|
| 0.8（乐观） | 3.67 | 3.67 | 1.681 | 1.681 | 1.141 | 1.141 |
| 1.0（中性） | 3.45 | 3.67 | 1.655 | 1.681 | 1.128 | 1.141 |
| 1.25（保守） | 2.76 | 3.67 | 1.551 | 1.681 | 1.079 | 1.141 |

- **端到端区间**：不含 T_fixed **1.55–1.68×**；含 267M 固定项 **1.08–1.14×**。
- 实测 1.035×（T29，42 层真下沉+部分常驻+2D DMA）落在“含固定项”区间内。

### ④/⑤ 实测

| 版本 | slots=1 | slots=4 | 说明 |
|---|---:|---:|---|
| T26 | 0.890× | 0.844× | D$ 全片未修 |
| T27 | 1.094× | 1.179× | 含 7 层未真下沉，作废 |
| T28 | 1.006× | 1.023× | 真实基线 |
| **T29** | **1.013×** | **1.035×** | 可信值 |

- 单算子 β：42 层真下沉 **3.81**（137.0M/35.96M）；S4 3.90；6.2 仅作 35 层口径参考。
- S4 账本（915.3M）：CPU 有效 419.5M、阵列 135.3M、DMA 225.2M、其他 135.3M。

### ⑥ gap 归因

| 口径 | 理论 | 实测 | gap |
|---|---:|---:|---:|
| β_impl（3.45，无 fixed） | 1.655× | 1.035× | **1.60×** |
| β_impl + 267M | 1.128× | 1.035× | 1.09× |
| β*（3.67，无 fixed） | 1.681× | 1.035× | 1.62× |

- **T_bw（1R1W 访存）**是 β_impl 绑定项（52,376 拍，比 T_cp 50,604 还大）；
- **T_fetch** 是 β* 绑定项（49,260 拍）——算法树化也绕不过发射吞吐；
- **overhead**：DMA 225.2M + 其他/run/IMEM/AXI 135.3M ≈ 38% CPU 总周期；
- **T_reg** 未计量（默认 0）——若 spill 显著，β_impl 会进一步下降，**需补调度器统计**。

**结论**：LDPC 的 β 已接近其“访存+发射”上限（β_impl 3.45 / β* 3.67 / 实测 3.81），
端到端受 DMA/IMEM/固定成本压制，实测 1.035×。继续调度的空间 ≤10–20%；
要数量级提升必须 **减指令/减访存**（合并微码、层间复用、2D DMA、去 padding）或换靶。

---

## 9. 算子速查表（v3）

### 9.1 default / slots=4

| 算子 | f_cycles | β_impl | β* | 四束绑定 | S@β_impl | 实测/参考 | 障碍 |
|---|---:|---:|---:|---|---:|---:|---|
| **LDPC** | **55.710%**（incl 60.566%） | **3.45** | **3.67** | T_bw 52,376 / T_fetch 49,260 | **1.655×**（+267M 1.128×） | 3.81（6.2 参考） | 访存+发射、DMA/IMEM |
| util | 17.708% | — | — | — | — | — | 非计算 |
| chan_est | 10.885% | 需 DFG | 需 DFG | — | — | — | 未探 |
| driver | 2.369% | — | — | — | — | — | 不可下沉 |
| demap | 1.634% | 需 DFG | 需 DFG | — | — | — | 变长/动态表 |
| FFT | 1.263% | 需 DFG | 需 DFG | — | — | — | 收益<2% |
| map | 1.075% | 需 DFG | 需 DFG | — | — | — | 收益<2% |
| **CRC** | 0.317% | 需 DFG（P_max≈1*） | 需 DFG | 结构封顶 ~1–2× | — | combo-s 1.046× | LFSR 串行 |
| **q16** | 0（未入 top10） | 需 DFG（P_max≈1*） | 需 DFG | 结构封顶 ~1–2× | — | — | 乘累加链 |

> `*` P_max≈1 为结构推断，需 DFG 确认；其它“需 DFG”的算子不参与 β 组合。

**组合（依赖 DAG，不简单 Σf）**：候选 Σf=70.886%，分组
`FFT+demap+LDPC`（同链串行）/ `chan_est` / `map` / `CRC`：
- β_impl：**1.655×**；β*：1.681×；β=3.81 现实：**1.697×**；β=6.2（35 层参考）：1.877×；
- 现实 + T_fixed=267M：**1.148×**。
- 同链按 `Σ(f/β)` 保守（理想流水可到 max(f/β)，但 LDPC 占链 95%，串行/流水差异 <2%）。

### 9.2 nr-full / slots=16

| 算子 | f_cycles | β_impl/β* | 备注 |
|---|---:|---|---|
| LDPC | 30.424%（incl） | 需 DFG（该表无 self） | 占比低 |
| driver | 16.850% | — | 不可下沉 |
| chan_conv | 13.069% | 需 DFG | 大算子 |
| chan_est | 9.761% | 需 DFG | |
| demap | 8.187% | 需 DFG | |
| FFT | 6.252% | 需 DFG | |
| map | 5.452% | 需 DFG | |
| q16 | 3.366% | 结构封顶 ~1–2× | 乘累加链 |

- nr-full 表 `low_confidence=true`（R²=0.999716），仅锚点 slots 可查。

---

## 10. 每轮 checklist

- [ ] ① 已跑 `op_speedup_ceiling.py`，记录 f_cycles、β_impl、β*、S；
- [ ] ① self/incl 已标注；目标 `f≥5%` 且 `S@β_impl≥1.05×`；
- [ ] ② 已给 N_cpu、W_op、W_inst_iter、spad_words、L_now、L*；
- [ ] ② 四束 T_cp/T_bw/T_reg/T_fetch 与绑定项已列；缺 T_reg/spill 已标“需输入”；
- [ ] ② `P_max<8` 或 T_fetch/T_bw 绑定 → 已判“减指令/换靶”；
- [ ] ③ 用时间口径 Amdahl（含 T_fixed/overhead）算出现实区间；
- [ ] ③ 现实 >1.05× 且优于现状（否则不实施）；
- [ ] ④ 数值 IDENTICAL；offload matched=n/n；
- [ ] ⑤ 五项账本齐全；实测 vs 预估 ≤20%（或已解释）；
- [ ] ⑥ gap_total + 两段 + 四束归因量化；
- [ ] ⑥ 结论落在 `继续/换靶/停`。

### 数据来源与假设

| 数据 | 来源 | 备注 |
|---|---|---|
| f_cycles / self / incl | `cpu_insn_table.json` + 脚本 | default S4 / nr-full S16 |
| N_cpu | per_kernel 42 层 self ÷ (slots×730) | 730/slot 来自 T28/T29 构建；**不用 246** |
| W_op/W_inst/L_now | `_all42/compile.log`（nodes/拍/微码） | trip=DEG→10/20/80 |
| spad_words | `layers42_report.json` data_words×trip | 需 DFG LD/ST 计数重标定 |
| L*/L_tree | 树化归约 + W_op/N_PE | 可 `--L-star` 覆盖 |
| T_reg | `--t-reg` | 缺调度器 spill 统计，**默认 0=需输入** |
| β=3.81 | T28/T29（137.0M/35.96M） | 现实档；6.2 仅 35 层参考 |
| 实测 1.013/1.035 | T29 | 42 层+部分常驻+2D DMA |
| 硬约束 | `gpcp_4x4/model.yaml` | 16 PE/spad 2048/IMEM 16,384/40-bit/max_run 512 |

> 未标定：其它算子 DFG、逐拍 P_max、T_reg(spill)、真机 CPI、RTL fmax/功耗；
> 引用一律标“需构建 DFG/需重标定”，不得拍数。