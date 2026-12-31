# C9c：NR TX FFT64 输出 store 合并探针（A 路线实测排除）

> 承接 `C9b-NR-TXOUT-SLOWDOWN.md`（输出段 65,610 / 84,575 拍 = 77.6% 来自 1,792 次 8B double
> store 的 WT 写穿等 DDR-M）。用户选「减少/合并 store」路线，本轮做 3 组只读变体验证
> **CVA6 WT missunit 能否合并同 cache line 连续 store**、以及**仅重排写地址能否降低写回耗时**。
> **结果：不可行（已排除）**；3 组输出区 `[0..309]` 逐字一致，无功能/RTL 改动，探针已还原。

## 1. 方法（3 组编译期变体，仅临时源码）

| 变体 | 写回策略 | 每调用 store 次数 | 数值 |
|---|---|---:|---|
| V0 | 原版：`k0` 外层、`K` 内层，`dp[8K]` 步长 **128 B**（每次写 16 B 块） | 256 次 double store | 基准 |
| V1 | **仅重排循环**：`K` 外层、`s/k0` 内层，`dp` 地址连续 16 B 递增 | 256 次（不变） | 与 V0 逐位一致 |
| V2 | 先写连续栈缓冲 `tmp[128]`（顺序地址），再 `memcpy` 整块拷到 `s_fx_td_pair` | 512 次（×2） | 与 V0 逐位一致 |

构建：`run-wlbench-cgra-tiled-profile`（`WL_PROFILE=1`，DDR-M），`g_nr_txout_prof[4]` →
`RESULT_BASE[608..611]`（`rdcycle` + `rdinstret`，7 次 TX 调用累计）。

## 2. 结果

| 变体 | out_cyc | vs V0 | out_inst | CPI | TX FFT64 窗口 | AGU busy | bus_busy |
|---|---:|---:|---:|---:|---:|---:|---:|
| V0 原版 | 84,575 | — | 8,883 | 9.52 | 171,339 | 10,248 | 5,204 |
| V1 连续地址写 | **87,379** | **+2,804（+3.3%）** | 22,855（×2.57） | 3.82 | 169,549 | 9,608 | 4,713 |
| V2 缓冲 + memcpy | **180,940** | **+96,365（×2.14）** | 14,077（×1.58） | 12.85 | 264,156 | 9,848 | 4,804 |

- **bit-exact 核对**：V0/V1/V2 结果区 `[0..309]` **逐字完全一致**（`diff = []`）；
  smoke 判据 293/296 与 golden 相同，3 字差异（243/244/245）为 prof 构建的派生浮点统计舍入差，
  三组一致，与 store 策略无关。
- V1 把 store 地址排成完全连续（同一 cache line 相邻 double），写回耗时**不降反升 3.3%**，
  且因循环重排地址计算导致指令数暴涨 2.57× → 无写合并收益。
- V2 让所有 store 顺序命中同 cache line（store 次数 ×2），耗时直接 **×2.14** → 更证实
  **CVA6 WT 每次 8B store 都独立等 DDR-M，无跨 store 合并**。

## 3. 结论

**「减少/合并 store」纯 CPU 路线已被实测排除**：
- CVA6 WT missunit 不合并同 cache line 连续 store（V1 无收益、V2 线性恶化）；
- RISC-V 单次 store 最多 8 B（`fsd`/`sd`），而 `ph_conv_channel` 需要逐位相同的 double 输出，
  1,792 次 8B store 无法再减少（除非改数值链，见 C 路线 bit-exact 冲突）。

因此 TX FFT64 输出写回 65.6k 只能在**硬件/一致性层**解决：
- **B 路线（需批准 RTL/契约）**：减少 `rt_dcache_flush` 次数（M5 整窗口 −20,981 ≈ 整链 −1.5%），
  或为输出缓冲提供非缓存/写合并通道（可潜在消除 65.6k store 阻塞）。当前 `rt_dcache_flush`
  借 CSR `0x7c1` 写 0→1 做 32 KiB 全片失效，无按地址范围失效；CGRA scatter 写 RAM 后
  CPU 必须全刷才能看到新值，纯软件不可省。
- **C 路线（已排除）**：下游 `ph_conv_channel` 改 Q12 省整段输出（~−85k/窗口），
  但会改数值，与 NR 296 字 bit-exact golden 冲突。

## 4. 证据与状态

- 3 组 dump：`docs/reports/data/C9c-store-mode{0..2}-dump.txt`；汇总日志 `docs/reports/logs/C9c-store-modes.log`。
- 探针改动已 `git checkout` 还原；无功能/RTL 改动；门禁数字不变；面板 §2 NR 窗口表仍为 C7 实测。
- 本轮结论登记：A 路线（CPU store 合并）不可行，不再重试；下一轮方向待用户决定。
