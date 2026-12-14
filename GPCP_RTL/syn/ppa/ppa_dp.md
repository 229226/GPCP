# 三数据通路 PPA 对比（int32 / float32 / int64）

- PDK: nangate45（`third_party/pdk/nangate45/lib/NangateOpenCellLibrary_typical.lib`）
- 综合: yosys + slang + ABC，`ABC_D=2`，flatten 流程
- STA: iEDA pre-layout（无布局/CTS/RC），时钟约束 `500.0 MHz`
- 基线: int32；生成时间: 2026-12-10T19:12:14
- 面积取 `synth_stat.txt` 的 `Chip area`（不含 fakeram45 宏）；fmax 取 `report_timing` 最差 setup 路径的 `Freq(MHz)`

| DP | PE 面积 um² | PE fmax MHz | PE cells | ARRAY 面积 um² | ARRAY fmax MHz | ARRAY 宏数 | x面积(PE) | xfmax(PE) | x面积(ARR) | xfmax(ARR) |
|---|---|---|---|---|---|---|---|---|---|---|
| i32 | 15,895.1 | 685.3 | 10,735 | FAIL:synth (see yosys.log) | FAIL:synth (see yosys.log) | n/a | 1.00x | 1.00x | n/a | n/a |
| fp32 | 46,903.5 | 63.6 | 32,915 | FAIL:no status.txt (driver did not run) | FAIL:no status.txt (driver did not run) | n/a | 2.95x | 0.09x | n/a | n/a |
| i64 | FAIL:rtl dir missing: rtl/cgra_i64 | FAIL:rtl dir missing: rtl/cgra_i64 | n/a | FAIL:rtl dir missing: rtl/cgra_i64 | FAIL:rtl dir missing: rtl/cgra_i64 | n/a | n/a | n/a | n/a | n/a |

失败项以 `FAIL:<原因>` 标注，不省略、不填 0。倍率仅在两个数据通路对应项均成功时给出。
