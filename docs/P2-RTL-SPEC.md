# P2-RTL 微架构规格书：FFT 描述符 / AGU 扩展 / BFP / SCALE（v1.0）

> 依据：`docs/P2-RTL-PLAN.md` v2 §7；契约 `docs/contracts/arch.yaml` v0.2.0。
> 事实基线：`GPCP_RTL/rtl/cgra/cgra_top_tiled.sv`（tiled top，2026-12-25 核对）。
> 定位：P2.R0 的唯一微架构事实源；R1/R2 的 RTL、驱动与 benchmark 都按本文实现。
> 状态：**R0 完成（2026-12-25）**；进入 R1 实现。软件原型证据：
> `docs/reports/P2.R0-fft-cycle-model.md`（周期模型）、`docs/reports/P2.R0-tile-map.json`（tile 映射 SNR PASS）。

## 1. 范围与不变量

本文定义四件事：

1. **FFT 描述符寄存器组（0x0580）**：一条描述符启动整段 64 点 FFT 流水（多符号、双符号乒乓）。
2. **AGU 扩展**：`addr_mode`（线性/stride-8 转置）、多 lane 槽、自动重载。
3. **`FFT_BFP` / `FFT_SCALE` tile 微操作**：把主机侧 f[2] 的 BFP 与 f[4] 的输出缩放搬进阵列。
4. **W64 常量资源账本**：每个 tile 的常量池精确到字。

**不变量（不得破坏）**：

- 64 点 FFT 的**算术逐位一致**：现有 `ph_fft64_fx_core2` 的 Q13/Q15 路径是 golden；
- 现有 LDPC/WiFi 路径**不得回归**：FFT 使用独立的 0x0580 寄存器段与独立 uop RAM，
  不修改 0x0540 `seq_uprog` 的现有语义；
- 每 tile 的 SPAD 只有 **128 字**（2 bank × 64）、IMEM 只有 **512 行**（64-bit）；
- 所有新增寄存器主机侧按 64-bit 成对写（CVA6 写缓冲折叠规则，见 `arch.yaml`）。

## 2. 硬件基线（R0 核对结果）

### 2.1 SPAD（每 tile）

| 项 | 值 | 说明 |
|---|---:|---|
| bank 数 | 2 | `spad_bank_bb64` ×2 |
| 每 bank 字数 | 64 | 6 位字地址 |
| 每 tile 总字数 | 128 | 逻辑地址 `word[6:0]`：bit6=bank，bit5:0=word |
| 数据区 | 逻辑 0..63 | 可 `pe_bank_flip` 在 bank0/bank1 间翻转（双缓冲） |
| 常量池 | 逻辑 64..127 | 固定 bank1（地址 bit6=1），不随 `pe_flank_flip` 翻转 |
| 位宽 | 32 bit | 有符号 int32 |

### 2.2 IMEM（每 tile）

| 项 | 值 | 说明 |
|---|---:|---|
| 行数 | **512** | `logic [63:0] imem [0:511]` |
| PC 位宽 | 9 | `pc_q[8:0]` |
| 指令槽 | 64 bit | 与 `arch.yaml` instruction 一致 |
| 主机 patch | 512 行 | 全部行均可 MMIO 写；无 DMA 扩容通道 |

> **R2 的硬约束**：FFT64 微码链（fft8 + cmul8 + bfp8 + scale8 + 调度）总行数必须 ≤512。
> 超限的第一选项是拆成两条微任务链（stage1|mid 与 stage2|scale），不是先扩 IMEM。

### 2.3 AGU（0x0400 段，现状）

| 寄存器 | 功能 |
|---|---|
| 0x0400 G_CTRL | `[0]` start、`[1]` dir（0=gather/1=scatter）、`[11:6]` lane base、`[14]` 完成后 shift+16 mod 80 |
| 0x0404 G_SRC | RAM 字节地址（4 字节对齐） |
| 0x0408 | 64 位：lo=`G_TILES`（1..16）、hi=`G_LANES`（1..32） |
| 0x0410 | 64 位：lo=`G_TSTEP`（tile 递增，字）、hi=`G_MOD`（取模，0=不取模） |
| 0x0418 | 64 位：lo=`G_TDST`（SPAD 每 tile 步进）、hi=`G_DSTB`（SPAD 基址偏移） |
| 0x0420 + 8l | 32 项 × 64-bit lane：`[15:0]src_off [31]const [30:16]cval [47:32]shift [63:48]dst_off` |

地址公式（现状，逐字）：

```
x   = t * G_TSTEP + shift[l];  x = G_MOD ? x % G_MOD : x
src = G_SRC/4 + src_off[l] + x
dst = t * G_TDST + G_DSTB + dst_off[l]
```

### 2.4 微任务序列器（0x0540，现状）

- 32 个 uop × 16-bit：`op[1:0]`（0=END/1=AGU/2=ROW/3=WAIT_ROW）、`bank[2]`、`dir[3]`、
  `lane_base[9:4]`、`step[10]`、`flip32[11]`；
- 一次写启动：`kcyc[15:0]`、`krow[24:16]`、`lanes[30:25]`、`buf[31]`、
  `post_src[61:32]`、`start[62]`；
- 支持 `seq_lane_off[2]` / `seq_tstep_cfg[2]` / `seq_mod_cfg[2]` 双 buffer 偏移。

**结论**：FFT 的 stage1/mid/stage2/scale 每段都可作为 `SEQ_OP_ROW` 或 `SEQ_OP_AGU` 串进
0x0540——但 32 个 uop 只够"单符号一段"，不够"29 符号整链 + 双符号乒乓"。
因此 R1 新增 **0x0580 FFT 描述符 + 独立 FFT uop RAM**，0x0540 保持原样。

### 2.5 64B 复合描述符（现状）

`GPCP_RTL/rtl/cgra/cgra_desc64.yml`：16 × 32-bit word、28 字段、8B 对齐。
FFT 描述符**不复用** 64B 复合描述符（它是"一次搬运+一次阵列 run"的粒度，
不足以表达 stage 序列）；0x0580 是更上层的**流水描述符**。

## 3. FFT 数据流与数据顺序

### 3.1 64 点分解（不变）

64 = 8 × 8（两级 radix-8，每级内部 3 级 radix-2）。当前 `wl_tslice_fft8` 是 8 点 DIF，
输入自然序、输出自然序（内部完成 3 级基 2 与位反序回写），编译结果 **2 段共 172 拍/调用**，
输入 16 字 @0，常量池 `spad[16..22)`。

### 3.2 数据顺序图（逐级）

| 步骤 | 数据形态 | 地址/顺序变换 | 由谁做 |
|---|---|---|---|
| 输入 | `x[0..63]` 自然序（复数 double 或 Q12） | — | 主机/上游 kernel |
| ① 输入转置 | tile `t = i & 7`，word `w = i >> 3`；`data[0..7]=re[8w+t]`、`data[8..15]=im` | **stride-8 转置**（`addr_mode=1`） | AGU gather（R1/R2） |
| ② stage1 | 每 tile 16 字（8 复点） | 无（tile 内原地） | `wl_tslice_fft8`（172 拍/16 tile） |
| ③ 中间级 | 每 tile `k0` 组：8 复点 = stage1 的 word `n0`（实 0..7/虚 8..15） | 无（tile 内） | `wl_tslice_cmul16x8` + `FFT_BFP` |
| ④ stage2 | tile `k0`，word `n0`（实/虚分开） | 无（tile 内原地） | `wl_tslice_fft8` |
| ⑤ 输出 | `qre[k0 + 8*k1] = scale(tile k0, word k1)` | **stride-8 逆转置**（`addr_mode=1` + dst 交换） | `FFT_SCALE` + AGU scatter |
| ⑥ 输出写回 | 自然序 `X[0..63]` | — | AGU scatter / 主机 |

> **bit-reversal 位置**：**没有单独的 bit-reversal 步骤**——8 点 FFT 内核内部已把
> 位反序结果按自然序回写（见 `wl_tslice.c` 注释：`out[0]=pos0, out[1]=pos4, ...`）。
> 因此 AGU 只需要 `addr_mode=1`（stride-8），不需要 `bitrev-64` 模式。这一点修正了
> P2-RTL-PLAN v2 草案里的"addr_mode=2"设想，R0 正式收敛为两种模式。

### 3.3 地址生成模式（AGU 扩展）

| addr_mode | 语义 | 用途 |
|---|---|---|
| 0 | 现行线性：`dst = t*G_TDST + G_DSTB + dst_off[l]` | LDPC / 普通搬运（不变） |
| 1 | stride-8 转置：`src = base + (l&7) + 8*((l>>3) & 7)` 的等价形式；`dst` 按 tile 内 16 字布局 | FFT 输入转置 / 输出逆转置 |
| 2 | 保留（未来非 2 幂/混合基） | 不实现 |

`addr_mode` 放 `G_CTRL[16:15]`（现 bit15 未用；bit14=`step`）。

## 4. FFT 描述符寄存器组（0x0700）

### 4.1 寄存器表（0x0700..0x079F，160 字节）

| 偏移 | 名称 | 位宽 | R/W | 语义 |
|---|---|---:|---|---|
| 0x0700 | FFT_CTRL | 32 | RW | `[0]` start（自清）、`[1]` abort、`[2]` irq_en、`[3]` dir（0=正变换/1=反变换）、`[4]` auto_reload、`[5]` dual_bank |
| 0x0704 | FFT_STATUS | 32 | RO | `[0]` busy、`[1]` done、`[2]` error、`[7:4]` state、`[15:8]` err_code |
| 0x0708 | FFT_SRC | 32 | RW | 输入 RAM 字节地址（32 位） |
| 0x070C | FFT_DST | 32 | RW | 输出 RAM 字节地址（32 位） |
| 0x0710 | FFT_N_SYM + SYM_STRIDE | 32 | RW | lo 16=N_SYM（1..29）、hi 16=SYM_STRIDE（字节） |
| 0x0714 | FFT_OUT_STRIDE + UOP_CNT + TILE_BASE | 32 | RW | `[15:0]` OUT_STRIDE、`[23:16]` UOP_CNT（1..32）、`[27:24]` TILE_BASE（0/8） |
| 0x0718 | FFT_ERR_CODE | 32 | RO | 最近错误码（0=无） |
| 0x071C | FFT_CYCLE_CNT | 32 | RO | 本次描述符实际拍数（性能计数） |
| 0x0720 + 4i | FFT_UOP[i] | 32 | RW | 32 条 uop（格式见 4.2），0x0720..0x079F |

> 地址空间检查：0x0540 微任务、0x0520/0x0530 队列、0x0500 段无冲突；
> 0x0700..0x079F 与现有寄存器（0x0400/0x0420/0x0528）不重叠。
> **注意**：原草案的 0x0580 基址与扩到 64 项的 lane 表（0x0420..0x061F）冲突，
> 正式基址改为 **0x0700**；不再保留别名。

### 4.2 FFT uop 格式（32-bit，独立于 0x0540 的 16-bit uop）

| 位域 | 名称 | 说明 |
|---|---|---|
| `[3:0]` | op | 0=END、1=FFT8、2=CMUL8、3=BFP8、4=SCALE8、5=GATHER、6=SCATTER、7=SYNC、8=ROW |
| `[8:4]` | tile_base | 0 或 8（本 uop 作用的 tile 组） |
| `[14:9]` | lanes | 1..16（参与 tile 数） |
| `[30:15]` | arg | op 参数：IMEM row / lane 槽基址 / 常量池地址 / 等待 mask |
| `[31]` | reserved | 0 |

uop 序列模板（R2，双符号）：

```
0: GATHER   tile_base=0, lanes=8, arg=lane_slot_in_a     ; 符号 A 输入转置
1: GATHER   tile_base=8, lanes=8, arg=lane_slot_in_b     ; 符号 B 输入转置
2: FFT8     tile_base=0, lanes=16, arg=fft8_row          ; stage1（16 tile 并行）
3: CMUL8    tile_base=0, lanes=16, arg=cmul8_row
4: BFP8     tile_base=0, lanes=16, arg=const_w64_base
5: FFT8     tile_base=0, lanes=16, arg=fft8_row2         ; stage2
6: SCALE8   tile_base=0, lanes=16, arg=const_g_base
7: SCATTER  tile_base=0, lanes=8, arg=lane_slot_out_a
8: SCATTER  tile_base=8, lanes=8, arg=lane_slot_out_b
9: SYNC     arg=wait_mask
10: END
```

> 实际 uop 数取决于 IMEM 行数与常量布局；R2 前置检查 ≤32 条、内核总行数 ≤512。

### 4.3 FFT 描述符状态机

```
IDLE --start--> SETUP（锁存 SRC/DST/N_SYM/TILE_BASE，装载 uop）
     --> RUN（逐条 uop：GATHER/FFT8/CMUL8/BFP8/SCALE8/SCATTER/SYNC）
     --> NEXT（n_sym--；符号地址 += SYM_STRIDE；TILE_BASE 交替）
     --> RUN（直到 n_sym=0）
     --> DONE（置 done，写 CYCLE_CNT）
```

- `abort` 立即回 IDLE，置 error=1、err_code=0x1；
- 任一 uop 参数越界（tile_base+lanes>16、常量地址越界、IMEM row≥512）→ error=1、err_code=0x2。

## 5. AGU 扩展

### 5.1 多 lane 槽与自动重载

现状 lane 表 32 项（0x0420..0x051F，32×8B）。FFT 需要 4 组：
`stage1_in`（8 lane）、`mid`（16 lane）、`stage2`（16 lane）、`scale_out`（8 lane）。
分配：

| 槽 | lane 范围 | 用途 |
|---|---|---|
| 0 | 0..7 | FFT 输入转置（8 tile × 8 word） |
| 1 | 8..23 | 中间级（16 tile × 1 组） |
| 2 | 24..31 | 输出逆转置（8 tile × 8 word） |
| 3 | 32..47 | 预留（第二符号/双缓冲） |

> 注：现行 lane 表只有 32 项；要支持 4 组 × 16 lane 需扩到 **64 项**（0x0420..0x061F），
> 这会影响 0x0580 的地址空间！修正：**lane 表扩到 64 项**时把 FFT 描述符移到
> **0x0700 段**，避开 lane 表。见 §5.3 的最终地址规划。

### 5.2 自动重载

`G_CTRL[14]` 已有"完成后 shift+16 mod 80"。FFT 需要按阶段切换 lane 表基址与
TSTEP/MOD，新增：

- `FFT_CTRL[4]`：`auto_reload`（1=每条 FFT uop 结束后按 uop.arg 自动重载 lane 基址）；
- `FFT_CTRL[5]`：`dual_bank`（1=符号 A/B 双 bank 乒乓）。

### 5.3 最终地址规划（R0 决议）

| 段 | 地址范围 | 说明 |
|---|---|---|
| AGU 配置 | 0x0400..0x041F | 不变 |
| AGU lane 表 | 0x0420..0x061F | **扩到 64 项 × 8B**（现 32 项，新增 32 项） |
| 0x0520/0x0530 队列 | 0x0520/0x0530 | 不变（LDPC 用） |
| 0x0540 微任务 | 0x0540..0x054F | 不变（LDPC 用） |
| 0x0620..0x06FF | 保留 | 不分配 |
| **FFT 描述符** | **0x0700..0x071F** | 8 个 32-bit 控制寄存器（见 §4.1） |
| **FFT uop RAM** | **0x0720..0x079F** | 32 × 32-bit（见 §4.2） |

> 本节是地址空间的最终规划；`arch.yaml` v0.2.0 的 `fft_descriptor.base=0x0700` 与
> `agu.lane_entries=64` 以此为准。

## 6. `FFT_BFP` / `FFT_SCALE` 微操作

> 实现备注（2026-12-25 核查）：`wl_tslice_cmul16x8` 在 P2.2b 回退后**源码未保留**
> （全仓库仅文档提及），R1 需按本文重新生成（目标 129 行、约 144 拍/16 tile）；
> `wl_tslice_cmul16` 已存在于 `wl_tslice.c`（18 拍/单复点），可作为单点算术参考。
> `wl_tslice_bfp16` / `wl_tslice_scale16` 尚未实现，R1 先写 C 参考再生成。

### 6.1 `FFT_BFP`（8 复点/组/tile）

**语义**（与 `wl_phy.c` 的 `PH_FXM_MB` + `ph_fx_lshift` 逐位一致）：

```
输入：16 个 int32（data[0..7]=re, data[8..15]=im）
mb = max(|re_i|, |im_i| for i=0..7)
bl = bitlen(mb)            # mb==0 -> bl=0
sh = (bl>0) ? (13 - bl) : 0
输出：data[0..15] 左移 sh；sh 写入本 tile 常量池 [81]（或专用寄存器）
```

**时序（目标 ≤40 拍/组）**：

| 拍 | 动作 |
|---:|---|
| 0–15 | 读 16 字（1 字/拍，bank 1R1W） |
| 16–22 | 3 级 max 树（8 复点 → 4 → 2 → 1），每级 2 拍 |
| 23–25 | bitlen + sh 计算（组合，2 拍寄存） |
| 26–41 | 16 次左移 + 写回（1 字/拍） |

> 若实际 >40 拍/组，先优化读端口（bank0/bank1 并行读 2 字/拍），不增加新硬件。

### 6.2 `FFT_SCALE`（8 复点/组/tile）

**语义**：

```
输入：16 个 int32 + 常量池 gq（Q16，int32）
输出：16 个 int32：
  re' = (int64)re * gq + 32768 >> 16
  im' = (int64)im * gq + 32768 >> 16   （inverse 时先取负）
```

**时序**：16 读 + 16 乘加写 ≈ 36 拍/组（≤40 目标）。

### 6.3 逐位一致性要求

- BFP 的 `sh` 与主机 `sh = (bl>0)?(13-bl):0` 完全一致；
- SCALE 的 `gq` 由定序器用 `g = (inverse?1.0:64.0)/sc * 2^-sh`、`gq = (int32)(g*2^28+0.5)` 预计算；
- 任何不一致必须在 E0 用 `wl_tslice_bfp16` / `wl_tslice_scale16` 向量先拦住。

## 7. W64 常量资源账本

### 7.1 每 tile 常量池布局（逻辑地址 64..127，64 字）

| 地址 | 内容 | 字数 |
|---|---|---:|
| 64..79 | W64 子表（本 tile 对应 k0 的 8 个复点） | 16 |
| 80 | Q16 比例 `gq`（每符号更新） | 1 |
| 81 | BFP `sh`（每符号写回） | 1 |
| 82..127 | 预留（BFP 阈值表 / 双符号第二份） | 46 |

> k0=0 的 tile 不需要 W 表（全 1 特化），常量池可全部留作预留。

### 7.2 tile × k0 → W64 映射

| tile | k0 | m = n0*k0（n0=0..7） | W64 来源 | 字数 |
|---:|---:|---|---|---:|
| 0 | 0 | 0,0,... | 全 1 | 0 |
| 1 | 1 | 0..7 | W64[0..7] | 16 |
| 2 | 2 | 0,2,4,...14 | W64[0..14] 偶数 | 16 |
| 3 | 3 | 0,3,6,...21 | W64[0..21] | 16 |
| 4 | 4 | 0,4,8,...28 | W64[0..28] | 16 |
| 5 | 5 | 0,5,...35 | W64[0..31] + -W64[3] | 16 |
| 6 | 6 | 0,6,...42 | W64[0..31] + -W64[10] | 16 |
| 7 | 7 | 0,7,...49 | W64[0..31] + -W64[17] | 16 |

> W64 全表定义：`W64[k]=round(cos(-2πk/64)*2^15) + j*round(sin(...)*2^15)`，k=0..31；
> k=32..63 由 `-W64[k-32]` 得到（与 `ph_fx_w64_init` 一致）。

### 7.3 常量池冲突

LDPC 使用常量池 `80..121`（`wl_ldpc_tiled_rg.c`）；FFT 的常量池布局与之重叠。
**两者不在同一 run 内并发**（LDPC 与 FFT 是不同 benchmark/阶段），按 run 复用即可；
若未来同 run 混跑，必须把 FFT 的 W64 子表移到 122..127 之外（不可行）→ 需要一个
64 字共享 W ROM（R2-alt 再评估）。

## 8. 周期预算

### 8.1 分项（每符号，双符号并行时折半）

| 阶段 | 理想拍/符号 | 说明 |
|---|---:|---|
| 输入转置 gather（128 字 = 64 beats） | 70 | 1 beat=2 words（64-bit AXI） |
| stage1 FFT8（172 拍/16 tile） | 86 | 172/2 |
| 中间级 CMUL8（144 拍/16 tile） | 72 | 144/2 |
| BFP8（40 拍/16 tile） | 20 | 40/2 |
| stage2 FFT8 | 86 | 172/2 |
| SCALE8（40 拍/16 tile） | 20 | 40/2 |
| 输出 scatter（128 字 = 64 beats） | 70 | |
| 调度/同步（每符号） | 20 | FFT 描述符内部 |
| **合计** | **444** | |

### 8.2 `[2]+[9]` 预测

- 29 符号 × 444 = **12.9k 拍**（FFT 核心，全硬件）；
- 非 FFT 部分（CP/卷积/其他）= **约 78k 拍**（P2-FFT-PRECHECK 差额，本阶段不动）；
- **理想 R2 ≈ 91k**；按 1.75× 工程保守系数 → **160k**（R2 基线目标）；
- R1 比 R2 多保留：输入 double→int（约 1.0k/符号）、输出 int→double（约 1.0k/符号）、
  每阶段 32 拍启动 ×4（128/符号）→ 572 拍/符号 → 16.6k + 78k ≈ **95k 理想**；
  再按主机残留与工程余量 2.5× → **250k 作为 R1 门**（保守，确保可达）。

> 结论：模型保守值 **R1 243.6k / R2 158.4k**，与 250k/160k 目标吻合（余量 2.6%/1.0%）；
> 理想值 152k/91k 说明实现顺利时可以更好，但**目标没有再收紧的空间**。R0 决策点是
> 确认这些分项能否在 R1/R2 实现，而不是目标是否激进。

## 9. 兼容性与回退

| 场景 | 策略 |
|---|---|
| FFT 描述符与 LDPC 同 run 冲突 | 0x0700 独立段；FFT 描述符只在显式 start 后占用 lane 表槽 0..47（扩 64 项后） |
| BFP 逐位不一致 | 保留旧主机路径，FFT 描述符 `dir` 位选择"硬件 BFP / 主机 BFP" |
| 新 uop 破坏 0x0540 | 0x0540 完全不动；FFT uop RAM 独立 |
| 扩 lane 表 64 项影响时序 | lane 表读口仍是单次 64-bit 索引；只增加 mux 输入，PPA 预算 +≤3% 内 |
| IMEM 512 行不够 | 拆两条微任务链（stage1|mid 与 stage2|scale）；仍不够才扩 1024 行 |

## 10. 开放问题（R0 决策清单）

1. **uop RAM 归属**：放 CGRA 顶部（与 0x0540 同级）还是放 tile 内？建议顶部（共享，省面积）。
2. **BFP 读端口**：16 字/组是 1 字/拍读，40 拍目标紧张；若 bank0/bank1 双读可到 ~24 拍。
3. **双符号乒乓的 TILE_BASE 语义**：建议 `tile_base` 每符号翻转（0↔8），由描述符 FSM 自动做。
4. **输入直通**：TX 映射 kernel 能否直接写 tile SPAD？这决定 R2 的 f[0] 是否归零（R2 stretch）。
5. **W64 表生成**：由主机预计算一次写入常量池，还是由 tile 内 CORDIC 生成？R0 先选主机预装（简单）。
6. **PPA 预算**：新增 32×32 uop RAM + FFT 描述符 FSM + lane 表扩 32 项，估计 <1% 面积；
   BFP/SCALE 微操作复用现有 ALU，不新增乘法器（先按 +≤3% 报）。
