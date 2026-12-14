# SoC 侧 LDPC 层核下沉：HAL 补齐 + RTL 2D-DMA 缺陷（2026-12-13）

> 回答一个问题：**为什么 VP 能沉 47 核、SoC 只沉 5 核？** 以及把它推进到"LDPC 层核在
> RTL 上真跑、逐字正确"要做什么。
>
> 结论：缺口不在编译器、也不在微码，而在 **RTL 侧的 HAL 缺一整套 2D/异步/视图接口**，
> 且补齐后暴露出 **RTL 2D-DMA 跨突发时 RAM 侧与 spad 侧地址脱节**的真实缺陷。
> 两者都已定位并修复（HAL 在 `cgracc_target.c`，2D 缺陷用"按行分段线性搬运"绕开）。

---

## 1. 缺口清单（改前）

`cgracc` 为 42 层 LDPC compact 生成的桩，调用了 14 个 HAL；RTL 侧只实现了 9 个，
**缺的 5 个恰好是 LDPC 层核唯一用到的那套**：

| HAL | 桩调用次数（47 核 emit） | RTL 侧（改前） |
|---|---:|---|
| `upload` / `download` / `load_segment_bank` / `run_row_bank` / `run` … | — | ✅ 已有（CRC 通道够用） |
| **`upload_2d` / `download_2d`** | 168 | ❌ 缺 |
| **`upload_2d_async` / `download_2d_async`** | 84+ | ❌ 缺 |
| **`upload_async` / `download_async`** | 42 | ❌ 缺 |
| **`set_view`** | 210 | ❌ 缺 |
| **`run_row_page_bank_async` / `wait` / `dma_wait`** | 42 | ❌ 缺 |
| **`reg_write`**（硬件循环 REG_LOOP_CTRL=0x7C） | 42 | ❌ 缺 |

这就是"VP 沉 47、SoC 沉 5"的**全部**原因——不是编译不出，是链不上。

## 2. 补齐 HAL 时踩到的三个真实语义分歧

这三条都不是"实现细节"，而是 **VP 与 RTL 行为不同**，照抄 VP 的写法必错：

### 2.1 `cycles` 语义：VP 是"循环体拍数"，RTL 是"总拍数"

- VP（`gpcp_vp.cpp:array_begin`）：`cycles` = 循环体拍数，一次 array 的物理拍数 =
  `cycles + 回跳次数`。LDPC 层传 `cycles=81, count=9` ⇒ 实际 90 拍、循环体跑 10 遍。
- RTL（`cgra_top.sv` busy 分支）：`num_cycles` 是**总拍数上限**——"命中 loop_end 且还有
  剩余次数时回跳，**总拍数 num_cycles 不变**"。

照抄 81 只跑 1 遍循环体就停。指纹：`stub_err=0`、`array_runs=2`、结果全错但程序不崩。
修法：`rtl_total_cycles(body, loop_ctrl) = body + count`（`cgracc_target.c`）。

### 2.2 异步阵列必须先排空 DMA（RTL 没有 DMA→阵列依赖链）

VP 的 `upload_2d_async` 是**在软件里立刻写 spad 数组**、只把"DMA 忙了多久"记账本，
所以 VP 上"先 async upload 再 async run"必然安全。
RTL 的拷贝引擎是**真异步**：`rt_dma_begin` 返回时数据还在 AXI 上飞，立刻启动阵列会让
PE 的 ST 与 DMA 写撞同一物理 bank 的不同字 ⇒ 触发
`cgra_array.sv:546 的 spad 写口冲突` 断言（实测就是这么炸的）。

修法：`run_row_page_bank_async` 启动前 `rt_dma_wait`。代价是这一层失去 VP 上"上传与
计算重叠"的收益（只影响性能、不影响正确性）；要拿回重叠需要硬件加依赖/屏障。

### 2.3 `set_view` 不是"地址加偏移"

VP 的 view = spad 逻辑地址 `+view*2048`（双视图组各 2048 字）。
RTL 的 spad 是 64 bank × 32 = 2048 字物理、**分 2 页每页 1024**，页由 `BUF_PAGE`/
`DMA_PAGE` 选，且逻辑地址 bit10 已经是页位。照抄 `+2048` 必然越界。
修法：RTL 侧 view 只用来选 `DMA_PAGE`，地址保持页内 10 位。

## 3. 关键 RTL 缺陷：2D-DMA 跨突发时两侧地址脱节

补齐 HAL 后，2D 搬运仍然错：`spad[0]` 对、`spad[96]` 是 0、块 2 整块拿不到值。

**根因**（`cgra_top.sv:478/484`）：

```systemverilog
assign dma_baddr = dma_run_src + ({16'b0, dma_idx} << dma_esz_shift);  // RAM 侧：线性
assign dma_nidx  = dma_idx + dma_bw;                                    // 只按突发长度递增
```

- **spad 侧**走 `dma_cur`，由 `dma_next()` 在行末跳过 padding（真正的 2D 走位）；
- **RAM 侧**走 `dma_idx`，**每突发只线性加 `dma_bw`，不知道 padding 存在**。

于是只要一次 2D 传输**跨突发**（`DMA_BEATS=32`、spad 每 beat 2 字 ⇒ 单突发 64 字，而
LDPC 每行 80 字，**必然跨**），第二突发就从 `src+64` 继续读，spad 侧却已跳到 96，
两侧从此错位。

**为什么"逐行线性搬运"也救不了**：80 字一行仍然 > 64 字/突发，还是跨。

**修法（软件侧，已落地）**：`cgracc_target.c` 里把每行再按 `CGRACC_DMA_SAFE_WORDS=64`
切段，每段都是纯线性、单突发、src/spad 严格同偏移：

```c
static int dma_linear(...)   /* 按 64 字切段，每段一笔线性 DMA */
int cgracc_target_upload_2d(...)  /* 对每行调 dma_linear */
```

代价：LDPC 一层 4~10 行 ⇒ 8~20 笔 DMA 配置。这是**正确性**必需，不是性能选择。
要拿回真正的单笔 2D，需要 RTL 让 `dma_baddr` 跟随 `dma_cur` 的 2D 走位（或让
`dma_idx` 也按行跳）——属 RTL 改动，未做。

> 另一处小坑：`dma_begin_clean` 每笔 start 前必须写 `CLRDONE`。`gpcp_cgra_dma_start`
> 只写 START 不清 DONE，`rt_dma_begin` 末尾"确认 start 生效"的判据
> `if (BUSY || !DONE) break;` 会在"上一笔 DONE 还挂着、本笔 BUSY 未置位"的几拍里
> 误判已生效直接返回，导致背靠背第三笔静默丢失。

## 3.5 真正的根因：取指把 imm[10]（页位）用 buf_page 覆盖了

前面 §3 的 2D-DMA 缺陷只解释了"搬运错位"。16 个层在阵列计算阶段撞
`spad 读/写口冲突` 则是另一个、也是**更根本**的缺陷。定位过程与结论：

### 证据链

1. 用阵列自带的自检 `+DBG_FETCH=1` 抓取指：`row=729`（= 本层段基址），
   `base=729`，前几拍 `inst_flat` 与 `kernels.h` 的 L9 微码**逐字一致**——
   取指起点与内容本身没问题。
2. 冲突拍打印（本文件新增的诊断）显示 `pe10 ld addr=42 pg=0 imm=42`。
3. 但微码里该拍对应的指令是 `prog[218] = 0x3a942042a`，即 `imm = 1066`
   （= 1024 + 42，**page1 / offset42**）。RTL 却把它当成了 `42`（page0）。
4. `cgra_top.sv` 的取指整形：

   ```systemverilog
   inst_flat_pg[p] = {inst_flat[p][CGRA_INST_W-1:11], buf_page, inst_flat[p][9:0]};
   ```

   **它无条件用 `buf_page` 覆盖指令 imm 的 bit10**。一次 run 只有一个
   `buf_page`，于是所有 page1 操作数（imm≥1024）都被别名回 page0：
   `1066 → 42`。别名后的 42 与 page0 的其他访问撞在同一物理 bank
   （`42` 与 `318` 都落到 bank 4，字 1 vs 9）→ 1R1W 冲突断言。

### 为什么恰好是这些层

| 层的 spad 工作集 | 结果 | 原因 |
|---|---|---|
| ≤ 1023 字（DEG≤4 的 26 层） | PASS | 碰不到 imm[10]，别名不发生 |
| 跨 1024 字（DEG≥5 的 16 层） | FAIL | page1 操作数被别名回 page0 |

### 修法（最小、且同时保留双缓冲语义）

这里其实有**两种**微码约定，必须同时成立：

- **①页相对**（旧约定，双缓冲用）：生成器只产出 0..1023，物理页由运行时
  `buf_page` 决定——同一镜像交替读写 page0/page1；
- **②绝对 11 位**（compact42 LDPC 用）：工作集 >1024，生成器把 page 位直接
  发射进 imm[10]。

旧实现只支持 ①，于是 ② 被静默破坏。改成**按位 OR**：

```systemverilog
inst_flat_pg[p] = {inst_flat[p][CGRA_INST_W-1:11],
                   inst_flat[p][10] | buf_page,
                   inst_flat[p][9:0]};
```

`imm[10]=1` 时保留绝对页（②），`imm[10]=0` 时仍注入 `buf_page`（①）。
小层与双缓冲路径逐位不变（已用 CRC 通道回归确认 128/128、296/296）。

> 教训：注释里写的"生成器只会产出 0..1023"是**假设而非契约**。契约应该是
> "imm[10] 是页位"，两侧（emitter / RTL）必须同源。这类"默认假设"一旦被
> 某个生成器打破，表现是数据静默错误 + 看似随机的 bank 冲突，极难定位。

## 4. 通道与判定（WLLB@1）

新增 `GPCP_RTL/sw/soc/bench/wl_ldpc_kbm.c`（同一份源三种编译）+ 
`tools/checks/check_wl_ldpc_kb.py`（判定器）+ `sim/soc` 的
`run-wl-ldpc-cgra` 目标 + `tools/sweep_ldpc_layers.sh`（逐层扫描）。

契约 68 字：header（MAGIC/SCHEMA/NWORDS/LAYER/DEG/DATA_WORDS/RC/STUB_ERR…）
+ post 前 32 字快照 + perf 8 字 + minstret + 8 字诊断（不参与判定）。
判定：header+快照 **48 字逐字一致**（整数核 bit-exact，无容差）+ `RC==0` +
`stub_err/sat==0` + `array_busy/runs/inst_issued>0` + `cycles<=4e6`。

**为什么可以 bit-exact**：层核是整数核（int32 定点），host 侧链变体真实 C 核
（`WL_LDPC_COMPACT_HOST_REF`），SoC 侧链 cgracc 强桩 → RTL CGRA；两侧吃同一份
确定性 PRBS 激励，结果必须逐字相同。

### 4.1 两个 bench 侧的坑（都不是 RTL 问题）

- **`post` 数组不是 `DEG*ZC`**：pack 用 `post[col[k]*ZC + (r+sh[k])%ZC]`，col 是列号表
  （layer 18 是 `(0,6,7,28)`），42 层最大 `max(col)=51` ⇒ 需要 **4160 字**。按 320 分配
  会越界读（指纹：post 全错、msg 对、stim 对——因为 stim 在 pack 之前算）。
- **`msg` 是 42 层共享的大数组**：索引 `lbase + r*DEG + k`，lbase 是每层偏移（layer 0
  从 0 起、layer 41 到 15760）。按单层 `ZC*DEG=320` 分配会越界写（指纹：只有 msg 相关
  的两个字错、post 全对）。

## 5. 覆盖范围（全 42 层实测：42/42 PASS）

`bash GPCP_RTL/tools/sweep_ldpc_layers.sh` 逐层跑完 42 层，**全部 PASS、48/48 逐字一致**：

| 结果 | 层数 | spad 工作集 | 说明 |
|---|---:|---|---|
| **PASS** | **42** | 559 ~ 1930 字 | 含需要跨 spad 双页的 layer 0–3（DEG=8/10，1930 字） |

### 5.1 曾经的两类"缺口"，以及它们其实同一个根因

定位过程中一度看到 26 层过、16 层挂，且挂的层按 DEG 分层（DEG≤4 全过、DEG≥5 全挂），
很像"bank 冲突只能靠切小/扩容解决"。实际**不是**：两类现象都源于 §3.5 的页位别名。

| 现象 | 曾以为是 | 实际是 |
|---|---|---|
| 16 层 spad 读写口冲突 | 调度器没避开物理 bank | page1 操作数被别名回 page0，撞上 page0 同 bank 的另一字 |
| layer 0–3/5–7 "装不下" | spad 只有单页 1024 | 同上；数据其实装得下 2048，是**寻址**被截页 |

所以：**没有扩 spad、没有改布局、没有加调度约束、没有 RTL stall**，只把取指的
页位覆盖改成按位 OR，42 层全通。之前那些"绕开"的方案（重映射 word 978、
stall 而非 assert、bank 着色）都不必要了。

### 5.2 为什么之前所有静态分析都"差 1024"

编译器的 `phys_bank` 模型（`cgracc/ir/model.py`）是 11 位页感知的，和 RTL
`cgra_array.sv` 的 `{page, swz(lb,lw)}` 完全一致——模型本身没错。
错在**取指那一刻**把 imm[10] 换成了 buf_page，于是 RTL 实际访问的地址比模型
算的少 1024。这也是为什么"模型算无冲突、硅上冲突"：两边算的不是同一地址。

## 6. 回归

改完 HAL 后必须确认三条既有通道逐字不变（都实测 PASS）：

| 通道 | 结果 |
|---|---|
| `run-wlbench-cgra`（WLKB，5 CRC 核 ×2） | PASS，128/128 |
| `run-wlbench-cgra-smoke`（WLKB，CRC24A 3 核） | PASS，128/128 |
| `run-wlbench-cgra-chain-smoke`（B0 整链 309 字） | PASS，296/296 |
| `run-wl-ldpc-cgra`（WLLB，layer 18） | PASS，48/48 |
