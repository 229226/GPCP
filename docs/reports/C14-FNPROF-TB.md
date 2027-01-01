# C14：零扰动函数级归因（testbench 侧逐拍 PC + 计数器 taps）

> 日期：2027-01-01（C13b 后新开；分析工具轮，非链路优化）。
> 改动：`GPCP_RTL/rtl/soc/gpcp_soc.sv` 加 `ifndef SYNTHESIS` 只读观测口
> `dbg_perf_o[319:0]`；`GPCP_RTL/sim/soc/tb_soc.cpp` 加 `--fn-prof`；
> 新脚本 `tools/fn_prof_syms.py`、`tools/fn_prof_report.py`。不改固件、不改编译器、
> 综合顶层 `cgra_top_tiled` 未动（PPA 不变）；门禁 make 命令不变。

## 0. 结论摘要

1. **C-FNPROF@1 落地**：tb 每拍读 `dbg_pc_o`（最近提交指令 PC）与 `dbg_perf_o`
   （CGRA 10 个 perf 计数器只读 tap），PC 变化时把「距上次变化的拍数」与「计数器增量」
   结算到上一个 PC 所属的函数桶；跑完一次性写 CSV。函数区间表由 ELF 符号表生成。
2. **零扰动**：改前/改后二进制（NR）、同二进制开/关 `--fn-prof`（三链）**dump 逐字节一致**、
   拍数完全相等（1,305,791 / 3,294,771 / 1,532,314）；墙钟 15→13 s、37→38 s、18→17 s（噪声内）。
3. **一次运行覆盖全部函数**：NR 176 个函数、LTE 27、WiFi 47；未知桶仅 350 拍左右
   （启动前）。`sum(cycles)=header cycles` 守恒；NR `sum(array_busy)=43,805`、LTE
   `sum(array_busy)=373,952` 与门禁 dump 计数器完全一致。
4. **口径**：self（PC 落区间内），不是调用者 inclusive；被内联函数归到宿主（`nm` 无 DWARF）；
   `entries` = 进入区间的次数（近似调用数）。

## 1. 改动清单

| 文件 | 改动 |
|---|---|
| `GPCP_RTL/rtl/soc/gpcp_soc.sv` | 端口 `dbg_perf_o[319:0]`（`ifndef SYNTHESIS`）；generate 的 tiled 分支 assign `u_cgra.perf_*` 10 lanes（0 cgra_cycles, 1 array_busy, 2 inst_issued, 3 inst_nop, 4 dma_beats, 5 shuf, 6 state_dma, 7 state_cpu, 8 agu_busy, 9 bus_busy），非 tiled 置 0。纯只读组合、无状态、无总线事务 |
| `GPCP_RTL/sim/soc/tb_soc.cpp` | `--fn-prof` / `--fn-syms` / `--fn-prof-out`；区间表加载（二分+`FnRange`）；逐拍累加；`C-FNPROF@1` CSV；stderr 打 top-10 |
| `tools/fn_prof_syms.py` | ELF → 函数区间表（`nm -n -S`，类型 tTwWi，同址取最大 size） |
| `tools/fn_prof_report.py` | CSV → 占比/array%/run%/agu%/bus%/entries 表；自动核 `sum(cycles)==header` |

计数器增量：`now >= prev ? now-prev : now`（兼容固件 `0x0068` 清零）。

## 2. 用法

```
python3 tools/fn_prof_syms.py <fw.elf> -o fw.syms
Vgpcp_soc --load ... --dump out.txt --fn-prof --fn-syms fw.syms        # 其余参数同门禁
python3 tools/fn_prof_report.py out.txt.fnprof.csv --top 25
```

## 3. 零扰动证据

| 对照 | 链 | 拍数 | dump | 墙钟 |
|---|---|---|---|---|
| 改前二进制 vs 改后（无 flag） | NR | 1,305,791 = 1,305,791 | 195 行逐字节一致 | 15s / 15s |
| 同二进制 无 flag vs `--fn-prof` | NR | 1,305,791 = 1,305,791 | 195 行逐字节一致 | 15s / 13s |
| 同二进制 无 flag vs `--fn-prof` | LTE | 3,294,771 = 3,294,771 | 68 行逐字节一致 | 37s / 38s |
| 同二进制 无 flag vs `--fn-prof` | WiFi | 1,532,314 = 1,532,314 | 68 行逐字节一致 | 18s / 17s |

规范仿真器 `sim/soc/build_tiled/Vgpcp_soc` 重建后重跑 NR：dump 与 fnprof CSV 均与独立构建
`build_fnprof` 逐字节一致。证据：`data/C14-fnprof-validation.txt`、`data/C14-*-fnprof.csv`、
`logs/C14-fnprof.log`。

> 注：LTE/WiFi 固件为当日 14:19/14:07 重建产物（构建目录含在途实验），只用于证明零扰动与
> 采集功能，不对其门禁拍数作声明；NR 固件为当日 13:49 门禁构建。

## 4. 三链实测 Top（self 口径，占比分母=整链拍数）

**NR（1,305,791 拍）**：phy_run 184,102（14.10%）· ph_fft64_fx_core2 155,086（11.88%）·
ph_conv_channel 129,260（9.90%）· ph_gauss 104,877（8.03%）· ph_zero_i32_fast 69,007（5.28%）·
wl_ldpc_decode_cgra_body 52,674（4.03%，array 35.68% / agu 72.14%）·
ph_fx_chain_run 24,225（1.86%，array 27.51%）· wl_tiled_layer_big 18,285（1.40%，array 42.75%）。

**LTE（3,294,771 拍）**：main 1,235,318（37.49%，内联吸收）·
cgracc_target_gather_run_lb_mode 530,201（16.09%，agu 81.39%）·
cgracc_target_run_row 485,449（14.73%，array 60.88%）· siso_cgra 228,198（6.93%）·
llr_batch_all 217,915（6.61%）· cgracc_target_array_wait 80,029（2.43%，array 95.16%）。

**WiFi（1,532,314 拍，窗口 prof 构建）**：main 842,898（55.01%）·
wifi_viterbi_cpu.constprop.0 320,282（20.90%）· cgracc_target_gather_run_lb_mode 211,657（13.81%）·
wl_tiled_viterbi_k7 33,281（2.17%）· v3_op_cpu 17,942（1.17%，array 72.02%）·
rg_wait_done 15,877（1.04%，agu 93.11%）。

## 5. 限制与下一步

- **self ≠ inclusive**：面板窗口是调用区间（含子调用）。要还原 inclusive 需在 tb 侧记录
  `(from_pc→to_pc)` 跳转边做调用图聚合（下一步）；当前适合驱动/叶核/内联宿主函数的直接归因。
- **内联归属**：`-O3 -funroll-loops` 下小函数被内联进宿主（如 `main`），需 DWARF（`-g`，
  需先确认不改码）才能还原源级函数。
- **接入**：门禁目标目前未改（保基线）；下一步加 `FN_PROF=1` 可选开关自动生成 syms+CSV，
  并用函数表替代手工 `WIN_PROF` 选点。
