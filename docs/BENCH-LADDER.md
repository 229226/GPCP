# 评估阶梯标签（Bench Ladder）

> 机器可读源：`docs/bench_ladder.yaml`（JSON 语法，合法 YAML 1.2）。校验：`python3 tools/check_bench_ladder.py`

> 生成日期：2026-12-24（2026-12-25 v0.2.0 增补 `run-fft64` / `run-wlbench-fft`）。范围：`GPCP_RTL/sim/soc/Makefile` + `GPCP_RTL/Makefile` 的全部 `run-*` / `soc-run-*` 目标，以及 `proto/scenarios/*.py` 对应的 `run-proto-*` 场景名。

> 预算为**首版上限估计**（历史经验 + 目标 max-cycles），P0.5 实测后回填；预算只用于门禁，不作为性能结论。**gate=false 为诊断/legacy，不进入 E0 验收。**


## 1. 级别定义

| 级别 | 名称 | 规模/时长 | 允许的结论 | 禁止的结论 |
|---|---|---|---|---|
| **E0** | 单元定向向量 | 单核 8–256 字，秒级 | 逐位/容差、blocker | 任何性能结论 |
| **E1** | 块核微基准 | 单算子真实尺寸，秒–分钟 | cycles/word、array_util、run 开销 | 端到端加速比 |
| **E2** | 子系统工作负载 | 位域链/数据面 1 PRB/1 slot，分钟 | 子系统 cycles/bit、A/B、CGRA 占比 | 整链/整机结论 |
| **E3** | 整链 PHY | 完整 PHY 或 WiFi 1 frame，分钟–小时 | 端到端加速比、初步 pJ/bit | 多制式覆盖结论 |
| **E4** | 多制式矩阵/回归套件 | 抽样矩阵/套件，小时–隔夜 | 覆盖矩阵、性能包络、pJ/bit 全表 | 无（注明抽样率） |

## 2. 总览

- 目标总数：**157**（`run-*` 123 + `soc-run-*` 34）
- 已分类：**157 / 157 = 100%**，无 unknown。
- E0 总预算：**595 s < 600 s**（P0 验收门槛通过）。
- E0 gate=true：**8 个**；diagnostic/legacy：4 个。

| 级别 | 目标数 | 总预算 (s) |
|---|---:|---:|
| E0 | 12 | 595 |
| E1 | 43 | 5160 |
| E2 | 27 | 5700 |
| E3 | 74 | 46200 |
| E4 | 1 | 3600 |

## 3. 分组清单

### e0_kernel_unit — E0 / kernel-unit

- 默认预算：**20 s/目标**；确定性：逐字 golden diff=0；固定 seed；checker PASS
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-smoke-ops` | 85 | active |
| `run-wifi-kernels` | 20 | active |
| `run-wlbench-tiled-ops` | 20 | active |
| `run-wlbench-tiled-phy-ops` | 180 | active |
| `run-isa-v2` | 10 | active（ISA v2 E0 定向向量） |

### e0_layer_diff — E0 / layer-gate

- 默认预算：**120 s/目标**；确定性：逐层/整解码 golden diff=0；固定 seed；checker PASS
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-wlbench-ldpc-layers` | 120 | active |
| `run-wlbench-wifi-ldpc` | 90 | active |

### e0_diagnostics — E0 / diagnostic

- 默认预算：**10 s/目标**；确定性：诊断 dump；无 PASS/FAIL，不进入 E0 验收
- gate：**false**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-wl-diag` | 10 | active |
| `run-wl-hist-probe` | 10 | active |
| `run-wl-spad-probe` | 10 | active |
| `run-wl-word-probe` | 10 | active |

### e0_soc_kernel_selfcheck — E0 / kernel-selfcheck

- 默认预算：**30 s/目标**；确定性：逐值自检 PASS；固定输入；checker PASS
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-pbch-pack` | 30 | active |

### e1_fft_blocks — E1 / block-kernel

- 默认预算：**180 s/目标**；确定性：结果字逐字/容差；固定工作点；cycles 计数器
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-fft` | 180 | active |
| `run-fft64` | 180 | planned (P2.R2, R0 登记) |
| `run-fft-desc` | 60 | active (P2.R1b 0x0700 骨架) |
| `run-fft-shuffle` | 60 | active (P2.R1d-1 AGU SPAD shuffle) |
| `run-fft-pipeline` | 120 | active (P2.R2.0 FFT64 全流水原型) |
| `run-fft-chain` | 120 | active (P2.R2.1 0x0540 硬件串链) |
| `run-fft-cosim` | 180 | active |
| `run-fft-diff` | 180 | active |
| `run-fft-rfdiff` | 180 | active |
| `run-fftprobe` | 180 | active |
| `run-ifft` | 180 | active |
| `soc-run-fft` | 180 | active |
| `soc-run-fftprobe` | 180 | active |

### e1_ldpc_blocks — E1 / block-kernel

- 默认预算：**120 s/目标**；确定性：逐字 golden diff=0；固定工作点；cycles 计数器
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-ldpc-enc` | 120 | active |
| `run-ldpc-enc-cgra` | 120 | active |
| `run-pdsch` | 120 | active |
| `run-pdsch-bg1-zc64` | 120 | active |
| `run-pdsch-bg2` | 120 | active |
| `run-pdsch-bn1` | 120 | active |
| `run-pdsch-gather` | 120 | active |
| `run-pdsch-iter` | 120 | active |
| `run-wlbench-ldpc-bg1` | 120 | active (P4.1 BG1 CPU ref, 4 Zc) |
| `run-wlbench-ldpc-bg1-tiled` | 600 | active (P4.1b BG1/Zc80 hybrid tiled: 32 small tiles + 14 CPU rows) |
| `run-pdsch-zc64` | 120 | active |
| `run-wlbench-wifi-ldpc-1296` | 120 | active |
| `run-wlbench-wifi-ldpc-1944` | 120 | active |

### e1_lte_turbo — E1 / block-kernel

- 默认预算：**600 s/目标**；确定性：108 hard bits 逐位 0 diff vs proto 模型；固定 seed/sigma；cycles 计数器
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-wlbench-lte-turbo` | 600 | active (P4.2 LTE Turbo K=104 CPU ref) |

### e1_ldpc_perf — E1 / microbench

- 默认预算：**120 s/目标**；确定性：固定工作点 cycles；结果字逐字；同二进制定点重跑
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-wlbench-ldpc-cpu` | 120 | active |
| `run-wlbench-ldpc-iter` | 120 | active |
| `run-wlbench-ldpc-iter-nosign` | 120 | ablation (CPU hard-decision control; slower, keep signpack) |
| `run-wlbench-ldpc-perf` | 120 | active |
| `run-wlbench-ldpc-prof` | 120 | active |
| `run-wlbench-wifi-ldpc-iter` | 120 | active |

### e1_compiler_overhead — E1 / microbench

- 默认预算：**60 s/目标**；确定性：结果字逐字；cycles 计数器；固定输入
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-cgracc-dot` | 60 | active |
| `run-cgracc-dot-cosim` | 60 | active |
| `run-overhead` | 60 | active |

### e1_channel_blocks — E1 / block-kernel

- 默认预算：**60 s/目标**；确定性：结果字逐字；checker PASS；固定工作点
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-polar` | 60 | active |
| `run-sss` | 60 | active |
| `soc-run-polar` | 60 | active |
| `soc-run-sss` | 60 | active |

### e1_legacy_shared — E1 / legacy-shared

- 默认预算：**120 s/目标**；确定性：冻结的共享 4×4 通路；已知红/超时，不进入 E0 验收
- gate：**false**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-new-kernels` | 120 | known_partial (2026-12-26 64-bit regen: QAM/LDPC/Turbo/WiFi-CN pass; WiFi-VN 63/400) |
| `run-wl-ldpc-cgra` | 120 | frozen (shared WLKB channel; FAIL in P0.5) |
| `run-wl-ldpc-cgra-sym` | 120 | frozen (shared WLKB symbol check; passes but not mainline) |
| `run-wlbench-cgra-smoke` | 120 | frozen (shared 4x4 bring-up; timeout in P0.5 2026-12-24) |

### e1_legacy_crc — E1 / legacy-crc

- 默认预算：**120 s/目标**；确定性：旧 CRC 诊断/errata；已知红，不进入 E0 验收
- gate：**false**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-wl-crc-errata` | 120 | frozen (shared errata gate; FAIL in P0.5) |
| `run-wl-crc-probe` | 120 | frozen (shared CRC diagnostic; FAIL in P0.5) |

### e2_dataplane — E2 / soc-subsystem

- 默认预算：**180 s/目标**；确定性：结果字逐字 + checker PASS；固定 stimulus/seed
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-dma` | 180 | active |
| `run-irq` | 180 | active |
| `run-parallel` | 180 | legacy (removed from E4 suite 2026-12-26: DMA window < perf snapshot latency) |
| `run-ring` | 180 | active |
| `run-rxchain` | 180 | active |
| `run-wlbench-bitdomain` | 180 | active (P1.3 bit-domain E2) |
| `run-wlbench-bitdomain-cpu` | 180 | active (P1.3 bit-domain E2 CPU baseline) |
| `run-tiled-dma` | 180 | active |
| `run-tiled-e2e` | 180 | active |
| `soc-run-dma` | 180 | active |
| `soc-run-irq` | 180 | active |
| `soc-run-ring` | 180 | active |
| `soc-run-rxchain` | 180 | active |

### e2_fft_subsys — E2 / soc-subsystem

- 默认预算：**300 s/目标**；确定性：CPU/tiled/RTL 三模式逐位对比 + [2]+[9]/f[0..4]/AGU 分项；固定工作点
- gate：**false**（R0 登记，P2.R3 实现后启用）

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-wlbench-fft` | 300 | planned (P2.R3, R0 登记) |

### e2_scheduler — E2 / soc-subsystem

- 默认预算：**120 s/目标**；确定性：结果字逐字 + checker PASS；固定 tick 配置
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-slot` | 120 | active |
| `run-sync` | 120 | active |
| `soc-run-slot` | 120 | active |
| `soc-run-sync` | 120 | active |

### e2_ssb_frontend — E2 / soc-subsystem

- 默认预算：**300 s/目标**；确定性：结果字逐字 + checker PASS；固定 SSB 激励
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-pbch-tx` | 300 | active |
| `run-ssb` | 300 | active |
| `run-ssb-fid` | 300 | active |
| `run-ssb-slot` | 300 | active |
| `run-ssbfft` | 300 | active |
| `soc-run-ssb` | 300 | active |
| `soc-run-ssb-slot` | 300 | active |
| `soc-run-ssbfft` | 300 | active |

### e2_channel_fragments — E2 / soc-subsystem

- 默认预算：**180 s/目标**；确定性：结果字逐字 + checker PASS；固定激励
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-mimo-ce` | 180 | active |

### e3_wlbench_chain — E3 / full-chain

- 默认预算：**600 s/目标**；确定性：309 字逐字 + stub_err/sat=0 + exit 0x600D；固定 seed
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-wlbench` | 600 | active |
| `run-wlbench-cgra` | 600 | active |
| `run-wlbench-cgra-chain-smoke` | 600 | frozen (shared 4×4 对照，不日常跑；见 MEMORY) |
| `run-wlbench-cgra-cpu-profile` | 600 | active |
| `run-wlbench-cgra-sameabi-cpu-profile` | 600 | active |
| `run-wlbench-cgra-tiled-profile` | 600 | active |
| `run-wlbench-cgra-tiled-smoke` | 600 | active |
| `run-wlbench-cgra-v1c-cpu-profile` | 600 | active |
| `run-wlbench-cgra-v1cfx-cpu-profile` | 600 | active (P3.5 同源码 CPU-FX 基线) |
| `run-wlbench-cgra-cpufft-profile` | 600 | ablation (无效 CPU 对照：仍走硬件链；改用 v1cfx) |
| `run-wlbench-cgra-samebin-ab` | 900 | active (P1.0c strict same-binary A/B) |
| `run-wlbench-heavy` | 1800 | active |
| `run-wlbench-lite` | 600 | active |
| `run-wlbench-perf` | 600 | active |
| `run-wlbench-profile` | 600 | active |
| `run-wlbench-smoke` | 600 | active |

### e3_wifi_full — E3 / full-chain

- 默认预算：**600 s/目标**；确定性：整帧结果逐字 + checker PASS；固定帧/seed
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-wlbench-wifi-11be` | 600 | active |

### e3_channel_chains — E3 / full-chain

- 默认预算：**600 s/目标**；确定性：结果区逐字 + checker PASS；固定激励/seed
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-csi` | 600 | active |
| `run-dl-mod` | 600 | active |
| `run-link-e2e` | 600 | active |
| `run-mimo` | 600 | active |
| `run-pdcch` | 600 | active |
| `run-pdcch-loop` | 600 | active |
| `run-pdcch-tx` | 600 | active |
| `run-pdsch-16qam` | 600 | active |
| `run-pdsch-64qam` | 600 | active |
| `run-pdsch-full` | 600 | active |
| `run-pdsch-harq` | 600 | active |
| `run-pdsch-loop` | 600 | active |
| `run-prach` | 600 | active |
| `run-prach-cgra` | 600 | active |
| `run-pucch` | 600 | active |
| `run-pusch` | 600 | active |
| `run-pusch-tp` | 600 | active |
| `run-rach` | 900 | active |
| `run-sib1` | 600 | active |
| `run-ssb-tx` | 600 | active |
| `soc-run-pdsch-16qam` | 600 | active |
| `soc-run-prach` | 600 | active |
| `soc-run-pucch` | 600 | active |
| `soc-run-rach` | 600 | active |

### e3_protocol — E3 / full-chain

- 默认预算：**600 s/目标**；确定性：场景报告 PASS + 阶段表/判据；固定 seed
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-proto-lte_cell_search` | 600 | active |
| `run-proto-lte_pdsch` | 600 | active |
| `run-proto-lte_prach` | 600 | active |
| `run-proto-lte_pusch` | 600 | active |
| `run-proto-nr_csi` | 600 | active |
| `run-proto-nr_mimo` | 600 | active |
| `run-proto-nr_pdcch` | 600 | active |
| `run-proto-nr_pdsch` | 600 | active |
| `run-proto-nr_pdsch_16qam` | 600 | active |
| `run-proto-nr_pdsch_64qam` | 600 | active |
| `run-proto-nr_pdsch_harq` | 600 | active |
| `run-proto-nr_prach` | 600 | active |
| `run-proto-nr_pucch` | 600 | active |
| `run-proto-nr_pusch` | 600 | active |
| `run-proto-nr_pusch_tp` | 600 | active |
| `run-proto-nr_ssb` | 600 | active |
| `run-proto-wifi_11be` | 600 | active |
| `soc-run-proto-lte_cell_search` | 600 | active |
| `soc-run-proto-lte_pdsch` | 600 | active |
| `soc-run-proto-lte_prach` | 600 | active |
| `soc-run-proto-lte_pusch` | 600 | active |
| `soc-run-proto-nr_csi` | 600 | active |
| `soc-run-proto-nr_mimo` | 600 | active |
| `soc-run-proto-nr_pdcch` | 600 | active |
| `soc-run-proto-nr_pdsch` | 600 | active |
| `soc-run-proto-nr_pdsch_16qam` | 600 | active |
| `soc-run-proto-nr_pdsch_64qam` | 600 | active |
| `soc-run-proto-nr_pdsch_harq` | 600 | active |
| `soc-run-proto-nr_prach` | 600 | active |
| `soc-run-proto-nr_pucch` | 600 | active |
| `soc-run-proto-nr_pusch` | 600 | active |
| `soc-run-proto-nr_pusch_tp` | 600 | active |
| `soc-run-proto-nr_ssb` | 600 | active |
| `soc-run-proto-wifi_11be` | 600 | active |

### e4_matrix — E4 / matrix-suite

- 默认预算：**3600 s/目标**；确定性：矩阵逐格 PASS；汇总报告；抽样率注明
- gate：**true**

| 目标 | 预算 (s) | 状态 |
|---|---:|---|
| `run-soc-suite` | 3600 | active |


## 4. 使用规则

1. **P0/P1 只跑 gate=true 的 E0/E1 目标**；E2 只在 P2 及以后跑；E3 只在 P3 覆盖门通过后跑；E4 只在 P4 多制式矩阵跑。
2. 任何目标都必须带级别运行；新增 `run-*` 目标若不进本文件，`check_bench_ladder.py` 直接 FAIL。
3. E0 gate=true 总预算 550 s；加诊断后总预算仍 <600 s；超过上限必须拆分/降级，不能改口径。
4. `gate=false` 的诊断/legacy 目标不进入 `reproduce_level.py` 的 PASS/FAIL，只保留排障入口。
5. 同一目标有两个入口（`soc-run-*` 包装）时，级别与预算跟随底层 `run-*`。

## 5. 当前关键门映射

| 用途 | 目标 | 级别 |
|---|---|---|
| tiled 单元核正确性 | `run-wlbench-tiled-ops` | E0 |
| LDPC 42 层差分门 | `run-wlbench-ldpc-layers` | E0 |
| WiFi LDPC 核自检 | `run-wifi-kernels` | E0 |
| LDPC 1 iter 最好点 | `run-wlbench-ldpc-perf` | E1 |
| LDPC 8 iter 稳态 | `run-wlbench-ldpc-iter` | E1 |
| tiled 整链 smoke（296/296 门） | `run-wlbench-cgra-tiled-smoke` | E3 |
| tiled 整链 profile（12 段） | `run-wlbench-cgra-tiled-profile` | E3 |
| WiFi 11be 整链 | `run-wlbench-wifi-11be` | E3 |
| SoC 套件（13+5 case） | `run-soc-suite` | E4 |
