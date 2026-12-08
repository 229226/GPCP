# cgracc 数组/循环内核升级 —— 需求与设计（R&D Spec）

> 状态：立项需求（待 cgracc 团队排期）
> 验收 case：`wlbench_cgra` 的 MMSE（`wl_mmse_run_blk`，n_sc=612）与解调（`wl_demap_*`，n_sym=14）
> 关联证据：`vp/docs/phy-cgra-status.md §5.9`、`vp/tools/probe_blk_sink.sh`、`vp/tools/probe_fixedtrip.sh`

## 1. 背景与动机

`wlbench_cgra` 是 default-only 的 5G NR PHY 基准变体。当前 C GR A下沉已成功覆盖 LDPC 译码（42 层）+ CRC24A/B（47 内核，端到端 2.73×）。但 **MMSE 均衡 / 解调(LLR) 无法有效下沉**，经三次实证：

1. **逐符号内层核下沉**（`wl_mmse_sc_blk`/`wl_demap_qam*_blk`，kernel）：host 每子载波/符号一次 run → run 数 O(n_sc·nsym)，VP slots=16 **>13min 未完成**（run 数量爆炸）。真机上每 run 的启动/DMA 同步开销 ≫ 单符号计算。
2. **块级 `run_blk` + exclude 内层**：cgracc 把 `wl_mmse_run_blk` 编成 **4 输入/2 输出、86 拍的单点核**（等价 `wl_mmse_sc_blk`），`n_sc` 运行期入参导致 trip 不可知 → 未成循环。
3. **固定 trip 批量核**（`n_sc=612`/`nsym=14` 编译期常量、demap 按 qm 拆分去 switch）：`compile-c --auto --hw-loop` 探测 **4 核仍全 `host`、`trip_count=0`**（见 `probe_fixedtrip.sh` 输出）。

**根因**：cgracc 的 hw-loop 无法把“**循环体内含函数调用（`noipa` 子核）+ 数组跨步读写**”的核归纳为硬件循环 kernel；即使 trip 为常量也回退 host。这与业界 CGRA/可重构基带做法（**block-wise 批量 + 定点 + 可重构流水**，见 arXiv:2611.11629）一致——需要“数组/循环内核”这一编译能力。

## 2. 目标

让 cgracc 支持 **“数组/循环内核”**：把一个 `for (i=0;i<N;i++) { 对数组元素做规则计算 }` 的 C 核（N 编译期常量），编译成**微码内单循环**的阵列 kernel —— **host 一次调用 = 阵列一次 run 处理整块 N 个元素**，run 数与块数同阶（O(slots)），而非 O(元素数)。

## 3. 现状与差距（cgracc 代码定位）

- 已有 hw-loop 基础设施：`cgracc/cgracc/cli.py:462`（`--hw-loop` 开关）、`clic.py:56 _hwloop_over_limit`、`clic.py:64/124/257`（`trip_count`）、`loop_idx` 由 imm[14] 驱动地址平移。
- **差距 A（循环体内联）**：核内循环体调用 `wl_mmse_sc_blk` 等 `noipa` 子函数；cgracc 不内联 → 循环体是“函数调用” → 不可作 kernel 循环体。
- **差距 B（数组 GEP 归纳）**：仅支持 `double`/`i32` 的简单归纳 GEP；`yr[i]`、`llr[i*qm+j]`（跨步/多维）不识别 → trip 归纳失败。
- **差距 C（数据类型）**：demap LLR 输出为 `int16_t` 数组；当前数组输出/Q 化只覆盖 double/i32。
- **差距 D（host 桩）**：生成桩按“标量 in/out”逐点；需“数组 in/out + 常量 trip”一次 run 的批量桩。

## 4. 需求（Requirements）

### R1 循环体内联
When 被选为循环 kernel 的函数，其循环体内调用的**同一 TU 内的 `noipa`/`static` 子函数** shall 被内联展开进循环体（消除函数调用），供后续归纳/代码生成。

### R2 数组访问归纳（loop_idx）
When 循环体访问数组（`arr[i]`、`arr[i*qm+j]` 等，步长=q 或 1），系统 shall 将其归纳为 **loop_idx 平移的地址**（`base + loop_idx*stride`），支持 stride ∈ {1, q}、多维（`i*qm+j`）。

### R3 i16/i32 数组输出
When 数组元素类型为 `int16_t`/`int32_t`（含 Q 化），系统 shall 支持其读/写与跨步访问（demap LLR 为 int16）。

### R4 常量 trip + hw-loop 生成“单循环 kernel”
When trip 为编译期常量（如 612/14）且 `--hw-loop` 打开，系统 shall 生成 **微码内单循环** kernel（`trip_count>1`），host 侧**一次 run 处理整块 N**；否则保持现有逐点/host 回退。

### R5 回归不变式
不得破坏既有 47 内核（LDPC+CRC）下沉与 309/309；新增能力仅在“带数组循环”的核上启用（默认不改变其它核行为）。

## 5. 设计（建议方案）

### 5.1 前端：循环体内联（对应 R1）
- 在 `clic.py` 的下沉路径前，对“候选循环核”执行**局部内联 pass**：把循环体内调用的 `wl_*_blk`（`noipa`）在 IR 层展开（或让 cgracc 对该类标注忽略 `noipa` 做内联）。
- 标注机制建议：源码加属性 `__attribute__((cgracc_loop_kernel))` 或 C-SELECT 条目 `extra_args:["--kernel-loop"]`，显式声明“这是可内联循环核”。

### 5.2 归纳：数组 loop_idx 归纳（对应 R2）
- 识别形如 `out[loop_idx*S + k]` 的写与 `in[loop_idx*S + k]` 的读（S 常量，k 为内层固定展开维/常量）。
- 将 `loop_idx` 绑定到 `imm[14]+loop_idx` 的地址平移（现有 hw-loop 机制），支持 S=1 与 S=q（qm）。
- 约束：内层维（j、k 的展开范围）须编译期常量；外层 trip（612/14）须常量。

### 5.3 类型：i16/i32 数组（对应 R3）
- 扩展 Q 化与存储路径，支持 `int16_t` 数组读写与饱和；demap LLR（int16, ±clamp）按 Q 格式落 spad。

### 5.4 代码生成 + host 批量桩（对应 R4）
- 生成“微码内单循环”kernel（一轮微码 + loop_idx 平移）。
- host 桩：`upload_2d` 传整块 in 数组、一次 `run_row_page_bank_async(trip)`、`download_2d` 回整块 out 数组（配合 spad 双视图 / 双缓冲）。
- 与 LDPC/CRC 一致走 `selected_sinkable.json` + weaken + 桩；per_kernel_insn 按核名扣减。

### 5.5 不改项
- 不改 RTL/CGRA 硬件；不改 LDPC/CRC 路径；host 数值口径不变（固定 trip=default 常量 612/14 与运行期一致，变体 default-only）。

## 6. 接口/契约（建议）

- 标注：`__attribute__((cgracc_loop_kernel))` 或 C-SELECT `extra_args:["--kernel-loop"]`（二选一，团队定）。
- 核签名（示例，保持可回退）：
  - `void wl_mmse_run_blk(const double*yr,const double*yi,const double*hr,const double*hi,double sigma2,double*or_,double*oi,int n_sc)`：`n_sc` 常量 612。
  - `void wl_demap_qam16_run(const double*yr,const double*yi,double sigma2,int16_t*llr)`：内部 trip 14、LLR int16 跨步 qm。
- 判定输出：`partition.json` 中该核 `kind=="kernel"` 且 `trip_count>1`；生成物含单循环微码与批量桩。

## 7. 验收与验证（工具已就绪）

1. **可编性/循环**：`vp/tools/probe_fixedtrip.sh`（`compile-c --auto --hw-loop`）→ 4 核 `trip_count>1`（当前=0）。
2. **端到端数值**：`run_vp_cgra.sh 16 1`（`WL_LDPC_CGRA_COMPACT=1`，selected 选固定核+exclude 逐符号）→ **`mixed_check` 309/309、errors=0、无 ARRAY NO-OP**。
3. **run 摊销**：`vp_cycles.txt` 的 `perf2(array_runs)` 从 O(slots·sym) 降到 O(slots) 量级；仿真时间应显著短于逐符号。
4. **墙钟/收益**：`wall` 相比纯 CPU 223.58G 明显下降；`op_cycle_profile/inclusive_profile` 显示 MMSE/demap 从 CPU 移出。
5. **回归**：LDPC+CRC 47 内核 2.73× 不回退。

## 8. 工作量与里程碑（粗估）

- **M1（原型，MMSE）**：循环体内联 + double 数组 GEP 归纳 + 常量 trip hw-loop → `wl_mmse_run_blk` trip>1，跑通 309/309。估算 1–2 周（编译器 IR/emit 改动）。
- **M2（demap）**：i16 数组输出 + 跨步 `i*qm+j` 归纳 + 按 qm 拆分核。估算 1 周。
- **M3（集成/回归）**：桩批量、per_kernel 扣减、全量回归、文档。估算 0.5–1 周。
- 合计 **约 3–4 周**（1 名熟悉 cgracc IR 的工程师）；若内联/归纳需重构 IR，风险上浮。

## 9. 风险与备选

- **风险**：循环体内联可能影响既有核代码生成；数组跨步归纳对复杂下标（动态 qm、边界）仍受限；i16 饱和数值需与 host 逐位对齐。
- **备选（不依赖 cgracc）**：把 host 的 MMSE/demap **切到 max-log 块核 + 向量化/查表**（当前 host 跑原版 `wl_phy_demap` 含 exp/log，实测 16.5G insn），可立即降 CPU，无需阵列。可作为 M0 过渡与 M1 的对照基线。

## 10. 附录：本会话实证数据（复现）

- 逐符号内层核：52 内核构建成功但 slots=16 >13min 未完成（run 爆炸）。
- 块级 run_blk：`gen_mixed` 下沉 48 内核，`wl_mmse_run_blk` 实测 **4in/2out/86 拍单点核**；>9min 未完成。
- 固定 trip：`probe_fixedtrip.sh` → `wl_mmse_run_blk / wl_demap_qpsk/qam16/qam64_run` 全 `host`、`trip_count=0`。
- host 执行路径（slots=16）：`wl_phy_demap=16.5G`、`wl_demap_run_blk=16.6G`；`wl_exp/log/sqrt/sin_cos` 指令归集于 `wl_math.h`（内联）。
- 当前基线：LDPC+CRC 47 内核，wall 82.04G，端到端 **2.73×**，309/309。