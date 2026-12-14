# 三数据通路 PPA 对比（int32 / float32 / int64）

- PDK: nangate45（`GPCP_RTL/third_party/pdk/nangate45/lib/NangateOpenCellLibrary_typical.lib`）
- 综合: yosys + slang + ABC，`ABC_D=2`；PE=flat synth，ARRAY flow=`hier`，RETIME=1，ABC_FAST=0
- STA: opensta pre-layout（无布局/CTS/RC、无 buffer 插入/扇出修复），时钟约束 `500.0 MHz`
- 基线: int32；生成时间: 2026-12-14T21:44:29
- ARRAY 逻辑面积取 `synth_stat.txt` 的 `Chip area`（std cell，不含 fakeram45 宏）；spad 为 blackbox，按 64-bank 寄存器堆估算单独记账；fmax 取 STA 最差 setup 路径（OpenSTA `report_checks` / iEDA `report_timing`，logic-only，spad 读延迟未建模）
- fmax 为 compute 口径：L1 填充路径（`l1_filling` / `l1_fill_bank`）已 false-path；原始最差路径约 7.8 MHz（46.8 pF 写 mask 扇出）。

| DP | PE 面积 um² | PE fmax MHz | PE cells | ARRAY 逻辑 um² | ARRAY spad um² | ARRAY 逻辑+spad um² | ARRAY fmax MHz | ARRAY 宏数 | x面积(PE) | xfmax(PE) | x面积(ARR) | xfmax(ARR) |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| i32 | 15,895.6 | 660.2 | 10,736 | 1,239,600.7 | 500,000.0 | 1,739,600.7 | 46.5 | 160 | 1.00x | 1.00x | 1.00x | 1.00x |
| fp32 | 46,903.5 | 59.9 | 32,915 | FAIL:no status.txt (driver did not run) | n/a | n/a | FAIL:no status.txt (driver did not run) | 0 | 2.95x | 0.09x | n/a | n/a |
| i64 | 47,217.1 | 500.1 | 34,682 | FAIL:rtl dir missing: rtl/cgra_i64 | n/a | n/a | FAIL:rtl dir missing: rtl/cgra_i64 | 0 | 2.97x | 0.76x | n/a | n/a |

### ARRAY 面积拆分（um²）

| DP | 逻辑（std cell） | spad（寄存器堆估算） | 逻辑+spad | fakeram45 宏 | 合计 |
|---|---:|---:|---:|---:|---:|
| i32 | 1,239,600.7 | 500,000.0 | 1,739,600.7 | 2,768,230.1 | 4,507,830.8 |
| fp32 | FAIL:no status.txt (driver did not run) | n/a | n/a | 0.0 | n/a |
| i64 | FAIL:rtl dir missing: rtl/cgra_i64 | n/a | n/a | 0.0 | n/a |

spad 默认按 64-bank FF 寄存器堆估算 500,000 um²，可用 `--spad-area-um2` 替换为 memory compiler 数字；fakeram45 宏按 17,301 um²/个计入合计。`x面积(ARR)` 仍基于逻辑面积，spad 为三通路共用，不随 DP 变化。

失败项以 `FAIL:<原因>` 标注，不省略、不填 0。倍率仅在两个数据通路对应项均成功时给出。
