# 结果字契约（自动生成）

> 本文件由 `tools/gen_contract.py` 生成，禁止手改。
> 唯一权威来源：`include/wlbench.h` / `include/wl_heavy.h` 的 enum 与元数据注释。

## 总览

| 项 | 值 |
|---|---|
| magic | `0x574C4243` |
| schema version | 5 |
| 总字数 | 309 |
| 头部字数 | 24 |
| 数据字段数 | 285 |
| KPI 分区 | offset 24 / 52 字 |
| UE 分区 | offset 76 / 160 字 |
| PHY 分区 | offset 236 / 16 字 |
| CLASS 分区 | offset 252 / 18 字 |
| CC 分区 | offset 270 / 18 字 |
| CELL 分区 | offset 288 / 5 字 |
| LAYER 分区 | offset 293 / 16 字 |

单位还原：`ppm` → value/1e6；`mdb` → (int32)value/1000；`milli` / `mslot` → value/1000；`_lo/_hi` → lo | (hi << 32)。

## 头部字段

| 下标 | 常量 | 字段名 | 单位 | 类别 | 符号 |
|---|---|---|---|---|---|
| 0 | MAGIC | magic | raw | exact | u |
| 1 | VERSION | version | raw | exact | u |
| 2 | LENGTH | length | raw | exact | u |
| 3 | FIELD_COUNT | field_count | raw | exact | u |
| 4 | CONFIG_HASH | config_hash | raw | exact | u |
| 5 | SLOTS | slots | count | exact | u |
| 6 | UES | ues | count | exact | u |
| 7 | FLAGS | flags | raw | exact | u |
| 8 | KPI_OFF | kpi_off | raw | exact | u |
| 9 | KPI_WORDS | kpi_words | raw | exact | u |
| 10 | UE_OFF | ue_off | raw | exact | u |
| 11 | UE_WORDS | ue_words | raw | exact | u |
| 12 | PHY_OFF | phy_off | raw | exact | u |
| 13 | PHY_WORDS | phy_words | raw | exact | u |
| 14 | CLASS_OFF | class_off | raw | exact | u |
| 15 | CLASS_WORDS | class_words | raw | exact | u |
| 16 | CC_OFF | cc_off | raw | exact | u |
| 17 | CC_WORDS | cc_words | raw | exact | u |
| 18 | CELL_OFF | cell_off | raw | exact | u |
| 19 | CELL_WORDS | cell_words | raw | exact | u |
| 20 | LAYER_OFF | layer_off | raw | exact | u |
| 21 | LAYER_WORDS | layer_words | raw | exact | u |
| 22 | SECTION_COUNT | section_count | raw | exact | u |
| 23 | HEAD_RESERVED | head_reserved | raw | exact | u |

## KPI 数据区

| 下标 | 字段名 | 单位 | 类别 | 符号 | 还原 |
|---|---|---|---|---|---|
| KPI_OFF + 0 | nr_dl_tb | count | count | u | 整数计数 |
| KPI_OFF + 1 | nr_dl_tb_first | count | count | u | 整数计数 |
| KPI_OFF + 2 | nr_dl_retx | count | count | u | 整数计数 |
| KPI_OFF + 3 | nr_dl_nack | count | count | u | 整数计数 |
| KPI_OFF + 4 | nr_dl_nack_first | count | count | u | 整数计数 |
| KPI_OFF + 5 | nr_rank2 | count | count | u | 整数计数 |
| KPI_OFF + 6 | nr_layers_sum | count | count | u | 整数计数 |
| KPI_OFF + 7 | nr_dl_bits_lo | bits | bits | u | lo | (hi << 32) |
| KPI_OFF + 8 | nr_dl_bits_hi | bits | bits | u | lo | (hi << 32) |
| KPI_OFF + 9 | nr_ul_tb | count | count | u | 整数计数 |
| KPI_OFF + 10 | nr_ul_tb_first | count | count | u | 整数计数 |
| KPI_OFF + 11 | nr_ul_nack | count | count | u | 整数计数 |
| KPI_OFF + 12 | nr_ul_nack_first | count | count | u | 整数计数 |
| KPI_OFF + 13 | nr_ul_retx | count | count | u | 整数计数 |
| KPI_OFF + 14 | nr_ul_drop | count | count | u | 整数计数 |
| KPI_OFF + 15 | nr_ul_bits_lo | bits | bits | u | lo | (hi << 32) |
| KPI_OFF + 16 | nr_ul_bits_hi | bits | bits | u | lo | (hi << 32) |
| KPI_OFF + 17 | nr_pdcch | count | count | u | 整数计数 |
| KPI_OFF + 18 | nr_ssb | count | count | u | 整数计数 |
| KPI_OFF + 19 | nr_sib1 | count | count | u | 整数计数 |
| KPI_OFF + 20 | nr_prach | count | count | u | 整数计数 |
| KPI_OFF + 21 | nr_ra_ok | count | count | u | 整数计数 |
| KPI_OFF + 22 | nr_ra_fail | count | count | u | 整数计数 |
| KPI_OFF + 23 | lte_tb | count | count | u | 整数计数 |
| KPI_OFF + 24 | lte_nack | count | count | u | 整数计数 |
| KPI_OFF + 25 | lte_bits_lo | bits | bits | u | lo | (hi << 32) |
| KPI_OFF + 26 | lte_bits_hi | bits | bits | u | lo | (hi << 32) |
| KPI_OFF + 27 | wifi_att | count | count | u | 整数计数 |
| KPI_OFF + 28 | wifi_coll | count | count | u | 整数计数 |
| KPI_OFF + 29 | wifi_bits_lo | bits | bits | u | lo | (hi << 32) |
| KPI_OFF + 30 | wifi_bits_hi | bits | bits | u | lo | (hi << 32) |
| KPI_OFF + 31 | nr_nack_ppm | ppm | ppm | u | value / 1e6 |
| KPI_OFF + 32 | nr_first_bler_ppm | ppm | ppm | u | value / 1e6 |
| KPI_OFF + 33 | nr_exp_bler_ppm | ppm | ppm | u | value / 1e6 |
| KPI_OFF + 34 | ul_nack_ppm | ppm | ppm | u | value / 1e6 |
| KPI_OFF + 35 | ul_first_bler_ppm | ppm | ppm | u | value / 1e6 |
| KPI_OFF + 36 | ul_exp_bler_ppm | ppm | ppm | u | value / 1e6 |
| KPI_OFF + 37 | lat_mean_mslot | mslot | mslot | u | value / 1000 |
| KPI_OFF + 38 | lat_max_mslot | mslot | mslot | u | value / 1000 |
| KPI_OFF + 39 | ul_lat_mean_mslot | mslot | mslot | u | value / 1000 |
| KPI_OFF + 40 | jain_ppm | ppm | ppm | u | value / 1e6 |
| KPI_OFF + 41 | fs_gain_ppm | ppm | ppm_signed | s | (int32_t)value / 1e6 |
| KPI_OFF + 42 | cce_util_ppm | ppm | ppm | u | value / 1e6 |
| KPI_OFF + 43 | cce_blocked | count | count | u | 整数计数 |
| KPI_OFF + 44 | olla_mean_mdb | mdb | mdb | s | (int32_t)value / 1000 |
| KPI_OFF + 45 | ul_power_mean_mdb | mdb | mdb | s | (int32_t)value / 1000 |
| KPI_OFF + 46 | ul_sinr_mean_mdb | mdb | mdb | s | (int32_t)value / 1000 |
| KPI_OFF + 47 | layers_mean_milli | milli | milli | u | value / 1000 |
| KPI_OFF + 48 | rbg_per_tb_milli | milli | milli | u | value / 1000 |
| KPI_OFF + 49 | spread_mdb | mdb | mdb | s | (int32_t)value / 1000 |
| KPI_OFF + 50 | rbg_spread_mdb | mdb | mdb | s | (int32_t)value / 1000 |
| KPI_OFF + 51 | kpi_reserved | raw | exact | u | 整数 |

## UE 数据区

UE 分区每 UE 固定 10 字，字段下标为分区内偏移。

| 偏移 | 字段名 | 单位 | 类别 | 符号 | 还原 |
|---|---|---|---|---|---|
| 0 | dl_bits_lo | bits | ue_bits | u | lo | (hi << 32) |
| 1 | dl_bits_hi | bits | ue_bits | u | lo | (hi << 32) |
| 2 | ul_bits_lo | bits | ue_bits | u | lo | (hi << 32) |
| 3 | ul_bits_hi | bits | ue_bits | u | lo | (hi << 32) |
| 4 | dl_queue | count | ue_queue | u | 整数计数 |
| 5 | ul_queue | count | ue_queue | u | 整数计数 |
| 6 | dl_nack | count | ue_count | u | 整数计数 |
| 7 | ul_nack | count | ue_count | u | 整数计数 |
| 8 | olla_mdb | mdb | ue_mdb | s | (int32_t)value / 1000 |
| 9 | ul_power_mdb | mdb | ue_mdb | s | (int32_t)value / 1000 |

## PHY 数据区

| 下标 | 字段名 | 单位 | 类别 | 符号 | 还原 |
|---|---|---|---|---|---|
| PHY_OFF + 0 | phy_tb_ok | count | count | u | 整数计数 |
| PHY_OFF + 1 | phy_tb_fail | count | count | u | 整数计数 |
| PHY_OFF + 2 | phy_bits_lo | bits | bits | u | lo | (hi << 32) |
| PHY_OFF + 3 | phy_bits_hi | bits | bits | u | lo | (hi << 32) |
| PHY_OFF + 4 | phy_bler_ppm | ppm | ppm | u | value / 1e6 |
| PHY_OFF + 5 | phy_raw_ber_ppm | ppm | ppm | u | value / 1e6 |
| PHY_OFF + 6 | phy_post_ber_ppm | ppm | ppm | u | value / 1e6 |
| PHY_OFF + 7 | phy_evm_mdb | mdb | mdb | s | (int32_t)value / 1000 |
| PHY_OFF + 8 | phy_nmse_mdb | mdb | mdb | s | (int32_t)value / 1000 |
| PHY_OFF + 9 | phy_snr_est_mdb | mdb | mdb | s | (int32_t)value / 1000 |
| PHY_OFF + 10 | phy_rate_milli | milli | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| PHY_OFF + 11 | phy_fft_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| PHY_OFF + 12 | phy_ldpc_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| PHY_OFF + 13 | phy_links | count | count | u | 整数计数 |
| PHY_OFF + 14 | phy_prb_milli | milli | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| PHY_OFF + 15 | phy_ldpc_iters | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |

## CLASS 数据区

| 下标 | 字段名 | 单位 | 类别 | 符号 | 还原 |
|---|---|---|---|---|---|
| CLASS_OFF + 0 | class_embb_bits_lo | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 1 | class_embb_bits_hi | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 2 | class_embb_lat_mslot | mslot | mslot | u | value / 1000 |
| CLASS_OFF + 3 | class_embb_queue_bits | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 4 | class_embb_tb | count | count | u | 整数计数 |
| CLASS_OFF + 5 | class_embb_nack | count | count | u | 整数计数 |
| CLASS_OFF + 6 | class_urllc_bits_lo | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 7 | class_urllc_bits_hi | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 8 | class_urllc_lat_mslot | mslot | mslot | u | value / 1000 |
| CLASS_OFF + 9 | class_urllc_queue_bits | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 10 | class_urllc_tb | count | count | u | 整数计数 |
| CLASS_OFF + 11 | class_urllc_nack | count | count | u | 整数计数 |
| CLASS_OFF + 12 | class_mmtc_bits_lo | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 13 | class_mmtc_bits_hi | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 14 | class_mmtc_lat_mslot | mslot | mslot | u | value / 1000 |
| CLASS_OFF + 15 | class_mmtc_queue_bits | bits | bits | u | lo | (hi << 32) |
| CLASS_OFF + 16 | class_mmtc_tb | count | count | u | 整数计数 |
| CLASS_OFF + 17 | class_mmtc_nack | count | count | u | 整数计数 |

## CC 数据区

| 下标 | 字段名 | 单位 | 类别 | 符号 | 还原 |
|---|---|---|---|---|---|
| CC_OFF + 0 | cc0_bits_lo | bits | bits | u | lo | (hi << 32) |
| CC_OFF + 1 | cc0_bits_hi | bits | bits | u | lo | (hi << 32) |
| CC_OFF + 2 | cc0_fft_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| CC_OFF + 3 | cc0_ldpc_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| CC_OFF + 4 | cc0_links | count | count | u | 整数计数 |
| CC_OFF + 5 | cc0_reserved | raw | exact | u | 整数 |
| CC_OFF + 6 | cc1_bits_lo | bits | bits | u | lo | (hi << 32) |
| CC_OFF + 7 | cc1_bits_hi | bits | bits | u | lo | (hi << 32) |
| CC_OFF + 8 | cc1_fft_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| CC_OFF + 9 | cc1_ldpc_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| CC_OFF + 10 | cc1_links | count | count | u | 整数计数 |
| CC_OFF + 11 | cc1_reserved | raw | exact | u | 整数 |
| CC_OFF + 12 | cc2_bits_lo | bits | bits | u | lo | (hi << 32) |
| CC_OFF + 13 | cc2_bits_hi | bits | bits | u | lo | (hi << 32) |
| CC_OFF + 14 | cc2_fft_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| CC_OFF + 15 | cc2_ldpc_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| CC_OFF + 16 | cc2_links | count | count | u | 整数计数 |
| CC_OFF + 17 | cc2_reserved | raw | exact | u | 整数 |

## CELL 数据区

| 下标 | 字段名 | 单位 | 类别 | 符号 | 还原 |
|---|---|---|---|---|---|
| CELL_OFF + 0 | cell_own_bits_lo | bits | bits | u | lo | (hi << 32) |
| CELL_OFF + 1 | cell_own_bits_hi | bits | bits | u | lo | (hi << 32) |
| CELL_OFF + 2 | cell_neighbor_power_milli | milli | milli | u | value / 1000 |
| CELL_OFF + 3 | cell_neighbor_count | count | count | u | 整数计数 |
| CELL_OFF + 4 | cell_reserved | raw | exact | u | 整数 |

## LAYER 数据区

| 下标 | 字段名 | 单位 | 类别 | 符号 | 还原 |
|---|---|---|---|---|---|
| LAYER_OFF + 0 | layer0_bits_lo | bits | bits | u | lo | (hi << 32) |
| LAYER_OFF + 1 | layer0_bits_hi | bits | bits | u | lo | (hi << 32) |
| LAYER_OFF + 2 | layer0_phy_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| LAYER_OFF + 3 | layer0_reserved | raw | exact | u | 整数 |
| LAYER_OFF + 4 | layer1_bits_lo | bits | bits | u | lo | (hi << 32) |
| LAYER_OFF + 5 | layer1_bits_hi | bits | bits | u | lo | (hi << 32) |
| LAYER_OFF + 6 | layer1_phy_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| LAYER_OFF + 7 | layer1_reserved | raw | exact | u | 整数 |
| LAYER_OFF + 8 | layer2_bits_lo | bits | bits | u | lo | (hi << 32) |
| LAYER_OFF + 9 | layer2_bits_hi | bits | bits | u | lo | (hi << 32) |
| LAYER_OFF + 10 | layer2_phy_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| LAYER_OFF + 11 | layer2_reserved | raw | exact | u | 整数 |
| LAYER_OFF + 12 | layer3_bits_lo | bits | bits | u | lo | (hi << 32) |
| LAYER_OFF + 13 | layer3_bits_hi | bits | bits | u | lo | (hi << 32) |
| LAYER_OFF + 14 | layer3_phy_ops | count | perf_work | u | 工作量计数（Spec-F 不判定，Spec-P 归一化输入） |
| LAYER_OFF + 15 | layer3_reserved | raw | exact | u | 整数 |

## 容量上限（编译期常量）

> 由 `include/wl_ldpc.h` / `include/wl_phy.h` / `include/wlbench.h` 导出；
> Python 侧一律引用这些常量，禁止硬编码容量数字。

| 项 | 值 |
|---|---|
| PHY 最大 PRB | 273 |
| PHY 最大子载波 | 3276 |
| PHY 最大 FFT | 4096 |
| PHY 最大编码比特 | 320000 |
| PHY 最大信息缓冲 | 64000 |
| 单 TB 最大码块数 WL_MAX_CB | 80 |
| 单 TB 信息上限（不含 CRC24A） | 62056 |
| NR 最大 RB / RBG | 273 / 273 |
| LDPC 提升因子（主链路 / 重负载） | 80 / 208 |
| LDPC 主链路 K / N / E | 800 / 4160 / 15760 |


## 重负载结果字

| 项 | 值 |
|---|---|
| magic | `0x574C4856` |
| version | 2 |
| 总字数 | 32 |
| 字段数 | 27 |

| 下标 | 字段名 | 单位 | 类别 | 符号 |
|---|---|---|---|---|
| 0 | magic | raw | exact | u |
| 1 | version | raw | exact | u |
| 2 | length | raw | exact | u |
| 3 | field_count | raw | exact | u |
| 4 | config_hash | raw | exact | u |
| 5 | seed | raw | exact | u |
| 6 | fft_n | count | count | u |
| 7 | fft_ops | count | count | u |
| 8 | fft_checksum | raw | exact | u |
| 9 | ldpc_blocks | count | count | u |
| 10 | ldpc_iters_lo | bits | bits | u |
| 11 | ldpc_iters_hi | bits | bits | u |
| 12 | ldpc_edges_lo | bits | bits | u |
| 13 | ldpc_edges_hi | bits | bits | u |
| 14 | ldpc_bits_lo | bits | bits | u |
| 15 | ldpc_bits_hi | bits | bits | u |
| 16 | ldpc_checksum | raw | exact | u |
| 17 | ldpc_errors | count | count | u |
| 18 | ldpc_uncorrected | count | count | u |
| 19 | mimo_nrx | count | exact | u |
| 20 | mimo_ntx | count | exact | u |
| 21 | mimo_trials | count | count | u |
| 22 | mimo_ops | count | count | u |
| 23 | mimo_checksum | raw | exact | u |
| 24 | mimo_errors | count | count | u |
| 25 | mimo_syms | count | count | u |
| 26 | schedule | raw | exact | u |

## 容差类别

| 类别 | 容差档位 |
|---|---|
| exact | 逐值相等 |
| count / bits | 相对比例 + 绝对下限 |
| ppm / ppm_signed / mdb / milli / mslot | 绝对下限为主 |
| ue_* | 每 UE 同类容差 |
| perf_work | 不作数值判定（Spec-P 归一化输入，Spec-F 仅断言存在可解析） |

具体数值见 `testbench/result_spec.py::PROFILES`；生成器只描述字段类别。
