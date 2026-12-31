# C9b：NR TX FFT64 输出缩放慢因定性（6 组只读诊断变体）

> 承接 `C9-NR-TXF-GLUE.md` 首测（输出缩放写回 87,236 拍 / 56.1%）。本轮用临时诊断变体把输出段
> 拆成「读 `s_fx_fft_blk2` / 算术含 `ph_fx_invp2` 查表 / 写 `s_fx_td_pair`」，并检验 D$ 冷失效
> 假设。**所有探针已 `git checkout` 还原；无功能/RTL 改动，门禁数字不变。**

## 1. 方法

- 输出段：`ph_fft64_fx_core2` TX 分支（`s_fx_fft_blk2` int32 × `g` → double 写回
  `s_fx_td_pair[j][cp..]`；128 复数/次 × 7 次 = 896 复数 = **1,792 次 double store**）。
  加 `rdcycle` + `rdinstret` 探针 `g_nr_txout_prof[4]`（bench 输出 `RESULT_BASE[608..611]`）。
- 6 组编译期变体（仅临时源码，各自 `run-wlbench-cgra-tiled-profile`，DDR-M，独立 dump）：

| MODE | 变体 | 目的 |
|---|---|---|
| M0 | 原版（读 blk + 算 + 写 td） | 基准 |
| M1 | 读 blk + 算，**不写 td**（结果喂 asm 防优化） | 分离写回成本 |
| M2 | **只读 blk**（不算不写，结果喂 asm） | 分离读 blk 成本 |
| M3 | **不读 blk**（常数 `1.0*g`），算 + 写 td | 验证无读时写回是否仍主导 |
| M4 | 输出前顺序预读 `s_fx_fft_blk2` 整块（预热另计），再原版 | 验证冷 D$ 读假设 |
| M5 | 跳过 `ph_fx_chain_run` 末尾 `cgracc_target_dcache_sync`（诊断用，功能会错，只看拍数） | 验证 `rt_dcache_flush` 影响 |

## 2. 结果（7 次调用累计；CPI = out_cyc / out_inst）

| MODE | out_cyc | out_inst | CPI | warmup | TX FFT64 窗口 | p2[2] scatter+sync |
|---|---:|---:|---:|---:|---:|---:|
| M0 原版 | **84,575** | 8,883 | 9.52 | 0 | 171,339 | 15,120 |
| M1 不写 td | **18,965** | 6,951 | 2.73 | 0 | 101,936 | — |
| M2 只读 blk | **13,584** | 3,927 | 3.46 | 0 | 95,801 | — |
| M3 不读 blk（算+写） | 74,705 | 3,325 | 22.46 | 0 | 159,915 | — |
| M4 预热 + 原版 | 80,104 | 8,876 | 9.03 | 16,500 | 183,832 | 14,666 |
| M5 跳过末尾 flush | 77,071 | 8,883 | 8.68 | 0 | 150,358 | 11,845 |

**三段分解（M0 = 84,575 拍）**：

| 段 | 拍数 | 占输出段 | 说明 |
|---|---:|---:|---|
| **写 `s_fx_td_pair`（double store）** | **65,610** | **77.6%** | = M0 − M1；1,792 次 store → **36.6 拍/store**，与 DDR-M 写延迟同量级 |
| 读 `s_fx_fft_blk2`（int32 跨 64B 步长） | 13,584 | 16.1% | = M2；256 次 4B load/次 × 7 = 1,792 次 load |
| 算术 + `ph_fx_invp2[sh+13]` 查表 | 5,381 | 6.4% | = M1 − M2；**查表不是主因** |
| 未归（探针/计时零头） | 0 | 0% | — |

- **指令数佐证**：写回只增加 8,883 − 6,951 = 1,932 条指令（128 复数/次 × 15 条/复数），
  却增加 65,610 拍 → CPI 由 2.73 飙至 9.52；M3 去掉读后 CPI 高达 22.46（74,705/3,325）。
  这就是访存停顿，不是算力/指令数问题。
- **D$ 假设被排除**：M4 预热整块 `s_fx_fft_blk2` 仅省 4,471 拍（−5.3%），但预热自身就要 16,500；
  M5 跳过每次 `rt_dcache_flush()`（32 KiB 全失效）只让输出段降 7,504（−8.9%）、
  `p2[2]` 降 3,275、整窗口降 20,981。即使完全不刷，输出仍需 77,071 拍。

## 3. 结论

**慢因已定性：CVA6 D$ 为 WT（写穿，`gpcp_cgra_rt.h`），CPU 逐 8B double store 写回
`s_fx_td_pair` 会等 DDR-M（~36 拍/store），1,792 次串行 store 构成 65.6k 拍（77.6%）。**
既不是 `ph_fx_invp2` 查表，也不是 `rt_dcache_flush` 导致的冷 cache 读（后者合计只解释 ~12k）。

纯 CPU 侧改循环/预取/查表**无法消除主因**（M4/M5 已证）。有效路径只有三条：

1. **减少/合并 store（推荐先测）**：把 double 写回改为按 cache line 连续写（64-bit/128-bit store、
   或 CGRA AGU burst scatter 写回 RAM），把 1,792 次 8B WT store 合并成更少的突发事务；
   可先做一个「连续缓冲 + 宽 store」只读探针验证 CVA6 WT missunit 是否合并同 cache line 连续写。
2. **消除写回 double**：下游 `ph_conv_channel` 改 Q12 定点输入，直接消费 `s_fx_fft_blk2`，
   省掉整段输出缩放 + 写回（~85k/窗口 ≈ 整链 −5%），但需改数值链并全门禁。
3. **减少 `rt_dcache_flush()` 次数**（M5 整窗口 −20,981 ≈ 整链 −1.5%）：当前 RTL 契约下
   CGRA scatter 写 RAM 后 CPU 必须全刷 D$ 才能看到新值，不能省；需独立一致性方案（硬件/契约改动，待批）。

复用性：同一 `ph_fft64_fx_core2` 输出路径也被 RX FFT64 使用（`qre1 != 0` 输出 Q12 int32 到
`s_fft_qre/qim`），故 store 合并思路可泛化；但 RX 输出为 4B store、数量不同，需独立评估。

## 4. 证据与状态

- 6 组 dump：`docs/reports/data/C9-nr-txout-mode{0..5}-dump.txt`；汇总日志 `docs/reports/logs/C9-nr-txout-modes.log`。
- 探针改动已还原；面板 §2 NR 窗口表仍保持 C7 实测（165,469）；本轮 171,339 为 prof 构建值，仅记于本报告与 `C9-NR-TXF-GLUE.md`。
- 复现坑：Windows Python `Path.write_text` 会把 `.c` 写成 CRLF，导致 WSL `sed` 行尾 `$` 失配；
  诊断变体脚本须用 Python 二进制读写（统一 LF）后再重编 `.o`，否则 6 组都会跑同一变体。
