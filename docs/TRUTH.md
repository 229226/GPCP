# GPCP 真相表（TRUTH）

> 更新时间：2026-12-26 13:00（条目表为 P0–P3 基线阶段快照；2026-12-31 重定位说明见下）
> **口径定位（2026-12-31）**：当前主指标（三链双口径整链拍数 / 5 项利用率 / 最大可优化点 / 本轮状态）
> 以 `docs/PROGRESS-PANEL.md` 为准；本文件是 **P0–P3 基线条目库**（`A-xx`/`P-xx`/`PPA-xx` 逐条带命令与证据），
> 供追溯使用。表内若与面板冲突（如 P-06/P-07 的 WiFi 932,002、P-10 的 NR 841,827 等为当时基线），以面板为当前值、
> 本表条目视为该阶段 `stale` 快照。`docs/history/README-LEGACY-2026-12-31.md` §7.0、
> `GPCP_RTL/docs/master-roadmap.md`、`GPCP_RTL/docs/performance-timeline.md` 与本表冲突时仍以本表为准。
>
> 状态定义：`active` = 可直接引用；`candidate` = 已测量但还需 strict same-binary/A-B 定稿；`derived` = 由其他记录计算得出；`pending` = 待补；`stale` = 旧口径，不得引用。
>
> 评估级别：E0–E4 为 benchmark 阶梯；`ARCH` = 架构/契约事实；`PPA` = 综合/STA；`STALE` = 历史口径。

## 1. 架构（Architecture）

| id | 类别 | 指标 | 工作点 | 值 | 单位 | 评估级别 | 状态 | commit | 命令 | 日志/证据 |
|---|---|---|---|---|---|---|---|---|---|---|
| A-01 | 架构 | CGRA tile 数 | gpcp_4x4_tiled | 16 | tile | ARCH | active | a86c8df | python3 tools/check_contracts.py | docs/contracts/arch.yaml |
| A-02 | 架构 | 每 tile SPAD | gpcp_4x4_tiled | 128 | 字 | ARCH | active | a86c8df | python3 tools/check_contracts.py | docs/contracts/arch.yaml |
| A-03 | 架构 | 总 SPAD | gpcp_4x4_tiled | 2048 | 字 | ARCH | active | a86c8df | python3 tools/check_contracts.py | docs/contracts/arch.yaml |
| A-04 | 架构 | 每 tile IMEM | gpcp_4x4_tiled | 512×64 | 行×bit | ARCH | active | a86c8df | python3 tools/check_contracts.py | docs/contracts/arch.yaml |

## 2. 性能（Performance）

| id | 类别 | 指标 | 工作点 | 值 | 单位 | 评估级别 | 状态 | commit | 命令 | 日志/证据 |
|---|---|---|---|---|---|---|---|---|---|---|
| P-01 | 性能 | LDPC 译码 cycles | NR BG2 Zc=80 / 42 层 / 1 iter / 跳过末次 msg scatter | 51,621 | cycles | E1 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-ldpc-perf | GPCP_RTL/sim/soc/build_tiled/wlbench_ldpc_perf_dump.txt |
| P-02 | 性能 | LDPC 译码 8 迭代总拍 | NR BG2 Zc=80 / 42 层 / 8 iter | 649,804 | cycles | E1 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-ldpc-iter | GPCP_RTL/sim/soc/build_tiled/wlbench_ldpc_iter_dump.txt |
| P-03 | 性能 | LDPC 稳态边际 | NR BG2 Zc=80 / 42 层 / 8 iter | 82,968 | cycles/iter | E1 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-ldpc-iter | GPCP_RTL/sim/soc/build_tiled/wlbench_ldpc_iter_dump.txt |
| P-04 | 性能 | WiFi LDPC 8 迭代总拍 | N648_R12 / Z=27 / 8 iter | 339,667 | cycles | E1 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-wifi-ldpc-iter | GPCP_RTL/sim/soc/build_tiled/wifi_ldpc_iter_dump.txt |
| P-05 | 性能 | WiFi LDPC 稳态边际 | N648_R12 / Z=27 / 8 iter | 40,356 | cycles/iter | E1 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-wifi-ldpc-iter | GPCP_RTL/sim/soc/build_tiled/wifi_ldpc_iter_dump.txt |
| P-06 | 性能 | WiFi 11be 整链 CPU 参考 | 7 sym / 256 点 OFDM / MCS0 | 1,279,607 | cycles | E3 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be | GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt |
| P-07 | 性能 | WiFi 11be 整链 tiled | 7 sym / 256 点 OFDM / MCS0 | 932,002 | cycles | E3 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be | GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt |
| P-08 | 性能 | WiFi 11be 整链加速比 | 7 sym / 256 点 OFDM / MCS0 | 1.37 | × | E3 | active | a86c8df | python3 GPCP_RTL/tools/checks/check_wifi_11be.py <dump> | GPCP_RTL/sim/soc/build_tiled/wifi_11be_dump.txt |
| P-09 | 性能 | NR 1 PRB 净基带 cycles（W1） | NR 1 PRB / 1 slot / 1 LDPC iter / seed=1 | 641,195 | cycles | E3 | candidate | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_tiled_prof_dump.txt |
| P-10 | 性能 | NR 1 PRB 整链 smoke 总拍 | NR 1 PRB / 1 slot / 1 LDPC iter / seed=1（P3.3 [1] 优化后，通用基线） | 841,827 | cycles | E3 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke | GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_tiled_dump.txt（运行间噪声 ±0.4%） |
| P-11 | 性能 | NR W2 稳态估算 | NR 1 PRB / 8 LDPC iter | 1,239,378 | cycles | E3 | derived | a86c8df | python3 tools/check_coverage_ledger.py（由 P-09 + P-02 合成） | docs/history/COVERAGE-LEDGER.md |
| P-12 | 性能 | NR CPU 参考 V1c 总拍 | tiled 软件结构 / CGRA off / 1 iter | 3,548,350 | cycles | E3 | candidate | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-cgra-v1c-cpu-profile | GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_v1c_cpu_prof_dump.txt |
| P-13 | 性能 | NR CPU 参考 V1c 净基带 | tiled 软件结构 / CGRA off / 1 iter | 3,083,830 | cycles | E3 | candidate | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-cgra-v1c-cpu-profile | GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_v1c_cpu_prof_dump.txt |
| P-14 | 性能 | NR 候选覆盖率（pure-CGRA stage-level） | 同源码 CPU-FX 基线 2,764,374；accelerated=[2],[6a],[9] | 91.6 | % | E3 | active | n/a | python3 tools/check_coverage_ledger.py | docs/history/COVERAGE-LEDGER.md / docs/history/reports/P3.5-CGRA-ATTRIBUTION.md |
| P-15 | 性能 | NR 参考加速比 | V1c / 非严格 same-binary | 3.20 | × | E3 | candidate | a86c8df | python3 tools/check_coverage_ledger.py | docs/history/COVERAGE-LEDGER.md |
| P-16 | 性能 | FFT 族 [2]+[9] 同算法 A/B（CGRA 侧） | NR 1 PRB / Q12 定点 / single-switch | 351,163 | cycles | E3 | candidate | 22bbe9d | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/reports/P1.0a-fft8-ab.md |
| P-17 | 性能 | FFT 族 [2]+[9] 同算法 A/B（CPU 侧） | NR 1 PRB / Q12 定点 / FFT8 CPU | 441,673 | cycles | E3 | candidate | 22bbe9d | make -C GPCP_RTL/sim/soc run-wlbench-cgra-cpufft-profile | docs/history/reports/P1.0a-fft8-ab.md |
| P-18 | 性能 | 位域子系统 E2（CGRA tiled） | 1 PRB / CRC+LDPC enc+RM+加扰+QAM map/demap+LLR 解扰 | 563,888 | cycles | E2 | active | 22bbe9d | make -C GPCP_RTL/sim/soc run-wlbench-bitdomain | docs/history/reports/P1.3-bitdomain-ab.md |
| P-19 | 性能 | 位域子系统 E2（CPU） | 同 P-18 负载 | 1,043,082 | cycles | E2 | active | 22bbe9d | make -C GPCP_RTL/sim/soc run-wlbench-bitdomain-cpu | docs/history/reports/P1.3-bitdomain-ab.md |
| P-20 | 性能 | 位域子系统 E2 加速比 | 同 P-18 / P-19 | 1.85 | × | E2 | active | 22bbe9d | python3 tools/bitdomain_ab.py <tiled> <cpu> | docs/history/reports/P1.3-bitdomain-ab.md |
| P-21 | 性能 | 严格同二进制 A/B（CGRA 模式） | NR 1 PRB / 同 ELF / 运行期开关 bit0+bit1=0 | 841,827 | cycles | E3 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab | docs/history/reports/P1.0c-samebin-ab.md |
| P-22 | 性能 | 严格同二进制 A/B（CPU 模式） | 同 P-21 ELF / 开关字 bit0+bit1=1 | 3,126,268 | cycles | E3 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab | docs/history/reports/P1.0c-samebin-ab.md |
| P-23 | 性能 | 严格同二进制加速比（CGRA/CPU） | 同 P-21 / P-22；309 结果字指纹一致 | 3.714 | × | E3 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-samebin-ab | docs/history/reports/P1.0c-samebin-ab.md |
| P-24 | 性能 | FFT 族 [2]+[9]（P2.0 倒数表优化后） | NR 1 PRB / Q12 / 1 slot | 347,069 | cycles | E3 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/P2.0-FFT-GLUE.md |
| P-25 | 性能 | AGU SPAD shuffle 8×8 复转置 | dual_bank=1 / 8 tile × 8 复点 | 66 | cycles | E1 | active | 8fa3bbd | make -C GPCP_RTL/sim/soc run-fft-shuffle | GPCP_RTL/sim/soc/build_tiled/wl_fft_shuffle_dump.txt |
| P-26 | 性能 | FFT64 R2.0 全流水数据面 | 2 符号/批 / stage1→copy→shuffle→cmul→stage2 | 995 | cycles/2sym | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-fft-pipeline | docs/history/reports/P2.R2.0-PIPELINE.md |
| P-27 | 性能 | FFT64 R2.1 硬件串链核心（0x0540，一笔描述符/批） | 2 符号/批 / 12 条 uop | 1047 | cycles/2sym | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-fft-chain | docs/history/reports/P2.R2.1-CHAIN.md |
| P-28 | 性能 | FFT 族 [2]+[9]（R2.2 硬件串链 + BFP） | NR 1 PRB / Q12 / 29 符号 / **R2.2 专用扩展配置（G_BFP）** | 151,126 | cycles | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/logs/P2.R2.2-profile.log |
| P-29 | 性能 | FFT 链核心拍数（通用基线，`G_BFP` 关闭） | 2 符号/批 / ISA v2 通用 BFP（max 67 + apply 219） | 1333 | cycles/2sym | E2 | derived | n/a | make -C GPCP_RTL/sim/soc run-bfp16-pure ; run-fft-chain | docs/history/reports/P2.G3-KERNELS.md |
| P-30 | 性能 | [5] max-log demap 拍数（P3.0 细分） | NR 1 PRB / 1 slot / 64QAM / WL_PROFILE 计时（含约 0.9% 开销） | 44,005 | cycles | E2 | candidate | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/logs/P3.0-rx5-profile.log |
| P-31 | 性能 | [5] 硬判+EVM 统计拍数（P3.0 细分） | 同上 | 16,758 | cycles | E2 | candidate | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/logs/P3.0-rx5-profile.log |
| P-32 | 性能 | [5] EQ(ZF) 拍数（P3.0 细分） | 同上 | 7,184 | cycles | E2 | candidate | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/logs/P3.0-rx5-profile.log |
| P-33 | 性能 | [5] sigma2+invp 预计算拍数（P3.0 细分） | 同上 | 638 | cycles | E2 | candidate | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/logs/P3.0-rx5-profile.log |
| P-34 | 性能 | P3.1 demap64 tslice 核单核拍数（16 SC/调用） | 64QAM / 2 轴 × 1 组 / 235 节点 / 3 段 | 275 | cycles | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-demap64 | docs/history/reports/P3.1-DEMAP-PROTO.md |
| P-35 | 性能 | P3.1b [5] 均衡+解调整段拍数（接链后） | NR 1 PRB / 1 slot / 64QAM / WL_PROFILE（含计时开销） | 55,616 | cycles | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/logs/P3.1-chain-profile.log |
| P-36 | 性能 | P3.1b [5] demap 子段拍数（CGRA AGU burst + 三核） | 同 P-35；144 SC = 9 批 × 16 tile，核主序 27 次调用 | 18,826 | cycles | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/reports/P3.1-DEMAP-CHAIN.md |
| P-37 | 性能 | [6] LLR 解扰拍数（P3.2a 位打包 + SWAR sat16） | NR 1 PRB / 1 slot / 64QAM / WL_PROFILE；864 LLR | 7,332 | cycles | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/reports/P3.2a-DESCRAMBLE-PACKED.md |
| P-38 | 性能 | [6] 非 LDPC host 开销（P3.2b/c 后） | 同 P-37；[6] 合计 77,102 去除 LDPC 50,813 | 26,289 | cycles | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/reports/P3.2a-DESCRAMBLE-PACKED.md |
| P-39 | 性能 | [6] LDPC CB 译码拍数（已在 CGRA） | 同 P-37；占 [6] 56.5% | 51,164 | cycles | E2 | candidate | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/reports/P3.2-RX6-PROFILE.md |
| P-40 | 性能 | [1] 信道构建 + h_fft 拍数（P3.3） | NR 1 PRB / 1 slot / 64QAM / WL_PROFILE；含 ch_build 8,264 + h_fft 13,782 | 24,940 | cycles | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-profile | docs/history/reports/P3.3-CHANNEL-HFFT.md |
| P-41 | 性能 | NR BG1 CPU 参考译码 SoC 拍数（4 个 Zc） | BG1 46×68 / Zc 20=1,731,955；64=5,034,957；80=6,241,806；128=9,823,823 / sigma=3.0 / 8 iter 上限 | 9,823,823 | cycles | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-ldpc-bg1 | docs/history/reports/P4.1-BG1-REF.md / P4.1-bg1-soc.log |
| P-42 | 性能 | NR BG1/Zc=80 tiled 译码拍数（46/46 行阵列，deg19 双 bank 批处理） | BG1 46 行原序 / Zc=80 / sigma=3.0 / iters 上限 2（收敛 2） | 416,363 | cycles | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-ldpc-bg1-tiled | docs/history/reports/P4.1b-DEG19-ARRAY.md / P4.1b-bg1-tiled.log |
| P-45 | 性能 | LTE Turbo K=104 tiled CGRA 译码拍数（Q256 定点，S=10 + fwd 直启 + 驱动 -O3 -funroll-loops（P4.24）） | seed=0x1234 / sigma=2.0 / iters=8 / 108 hard bits 0 diff | 766,279 | cycles | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-lte-turbo-cgra | docs/history/reports/P4.24-COMPILER-OPT.md / P4.24-turbo-o3-unroll.log |
| P-46 | 性能 | LTE PDSCH 整链 + tiled CGRA（+ 热点对象 -O3（P4.24）+ FFT4096 lvl1/2 W 常驻复用（P4.26）） | 2 符号 240RE QPSK / E=800 / CRC24A / crc_ok=1 tb_ok=1 | 1,762,951 | cycles | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra | docs/history/reports/P4.26-FFT-W-REUSE.md / P4.26-lte.log |
| P-48 | 性能 | 单次 FFT4096 tiled CGRA（融合核/直启 + 驱动 -O3 -funroll-loops（P4.24）+ lvl1/2 W 常驻（P4.26）） | 随机 LCG 输入（re/im≤2000）/ 4 级 = /4096 / vs fft4096_cpu | 180,548 | cycles | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-fft4096-probe | docs/history/reports/P4.26-FFT-W-REUSE.md / P4.26-fft4096-probe.log |
| P-47 | 性能 | LTE PDSCH 整链 CPU double 基线拍数（同 bench 去掉 CGRA Turbo，默认 double siso） | 2 符号 240RE QPSK / E=800 / CRC24A / crc_ok=1 tb_ok=1 | 21,289,521 | cycles | E2 | active | n/a | 手动：wlbench_lte_pdsch_cgra_bm 去 LTE_TURBO_CGRA_SISO 后同 run-wlbench-lte-pdsch-cgra 仿真命令 | docs/reports/CHAIN-LEVEL-BASELINE.md / chain-lte-cpu-baseline-2026-12-27.txt |
| P-43 | 性能 | WiFi 11be 整链拍数（tiled LDPC；旧缩放退化 LLR 口径，被 P-49 取代） | 7 sym / 256 FFT / Viterbi K=7 / N648 LDPC / proto wifi_11be | 931,698 | cycles | E3 | stale | n/a | make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be | docs/history/logs/P4.3-wifi-11be.log |
| P-44 | 性能 | LTE Turbo (K=104) CPU 参考译码 SoC 拍数 | K=104 / NPOL=108 / E=800 de-rate + 8 iter / sigma=2.0 amp=8 | 3,195,675 | cycles | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-lte-turbo | docs/history/reports/P4.2-LTE-TURBO-REF.md / P4.2-lte-turbo.log |
| P-49 | 性能 | WiFi 11be 整链拍数（tiled FFT256(6符号)+Viterbi+LDPC，-O3 -funroll-loops（P4.25 LDPC 驱动）） | 7 sym / 256 FFT / Viterbi K=7 / N648 LDPC / sig_ok=1 / sig_cpu_diff=0 / h_nz=234 / llr_max=2016 | 181,232 | cycles | E3 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be | docs/history/reports/P4.25-WIFI-LDPC-O3.md / P4.25-wifi.log |
| P-50 | 性能 | WiFi 11be 整链同源码 CPU 基线（关 tiled FFT/Viterbi；同 -O3 -funroll-loops 构建；全 CPU LDPC 口径） | 7 sym / 256 FFT / Viterbi K=7 / N648 LDPC / proto wifi_11be | 1,010,731 | cycles | E3 | active | n/a | 手动：WL_WIFI_NO_TILED_FFT=1 WL_WIFI_NO_TILED_VIT=1 构建 wlbench_wifi_11be | docs/history/reports/P4.24-COMPILER-OPT.md / P4.24-wifi-cpu-baseline.log |
| P-51 | 性能 | WiFi 11be 整链加速比（tiled 181,232 / CPU 同源码 1,010,731） | 同上 | 5.58 | × | E3 | active | n/a | python3 GPCP_RTL/tools/checks/check_wifi_11be.py 派生 | docs/history/reports/P4.25-WIFI-LDPC-O3.md |

> 注：P-01 的 T 按当前 PPA fmax `51,621 / 531.84 MHz = 97.1 µs`；历史 101.7 µs 对应 507.62MHz、93.39 µs 对应 552.74MHz，不再用于当前主表。P-02 的 8 迭代约 1.18 ms。两者共用同一 LDPC 工作点，不得与 W1 整链混报。

> **v3.9 口径注（2026-12-25 19:34）**：P-10 / P-21..23 / P-28 的当前构建启用 R2.2 `G_BFP`
> 专用扩展。按 v3.9 决策，该配置封存为“专用扩展参考”，不作为通用基线；通用基线
> 待 P2.G3 重测后另行登记，论文/main 表不得混用两者。
>
> **P2.G3 口径（2026-12-26）**：`G_BFP` 与 ISA v2 纯 CGRA BFP 差距 1.03×（≤1.15×
> 门槛），决策为 **`G_BFP` 默认关闭**（封存 `CGRA_DSP_EXT` 可选参考）。通用基线
> FFT 链核心见 **P-29（1333 拍/2 符号 = 1047+286）**；P-28（151,126）仍为专用参考。

## 3. 覆盖与正确性（Coverage / Correctness）

| id | 类别 | 指标 | 工作点 | 值 | 单位 | 评估级别 | 状态 | commit | 命令 | 日志/证据 |
|---|---|---|---|---|---|---|---|---|---|---|
| C-01 | 覆盖 | NR LDPC 分层差分 | BG2 Zc=80 / 42 层 + 1/2/1 迭代 | 42/42 | 层 | E0 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-ldpc-layers | GPCP_RTL/sim/soc/build_tiled/wlbench_ldpc_layers_dump.txt |
| C-02 | 覆盖 | NR 整链功能逐字 | 1 PRB / 1 slot / seed=1 | 296/296 + header 24/24 | 字 | E3 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke | GPCP_RTL/sim/soc/build_tiled/wlbench_cgra_tiled_dump.txt |
| C-03 | 覆盖 | WiFi LDPC 三码长差分 | N648 / N1296 / N1944 | PASS | gate | E0 | active | a86c8df | make -C GPCP_RTL/sim/soc run-wlbench-wifi-ldpc（及 -1296/-1944） | GPCP_RTL/sim/soc/build_tiled/wifi_ldpc_dump.txt |
| C-04 | 覆盖 | held-out 位域函数可直接编译 | wl_bitops.c 9 个函数 | 0/9 | 函数 | E0 | active | a86c8df | python3 wlbench_cgra/tools/probe_catalog.py | wlbench_cgra/build/cgra-gen/catalog_probe.json |
| C-05 | 覆盖 | SoC 基本功能套件（历史） | 6 gates + 14 cases | PASS（2026-12-12 历史） | 套件 | E4 | stale | a86c8df | make -C GPCP_RTL/sim/soc run-soc-suite | 2026-12-25 重跑 **FAIL**（至少 sum16/bitop/clamp8/maxmin8/dot256/matvec4/crc24b_rep 失败）；旧 PASS 不再引用 |
| C-08 | 覆盖 | SoC 基本功能套件（当前树） | 6 gates + 14 cases | FAIL（≥6 case 失败） | 套件 | E4 | candidate | n/a | make -C GPCP_RTL/sim/soc run-soc-suite | docs/history/logs/E4-soc-suite-2026-12-25.log（2026-12-25，115.4s） |
| C-06 | 覆盖 | C1 生成器核 cycles 对比 | scrllr16/QPSK/16QAM/64QAM vs 手写 | 4/4 ≤0.8× 手写 | 核 | E1 | active | 22bbe9d | python3 tools/check_c1_generator.py | docs/history/logs/P1.2-c1-generator.log |
| C-07 | 覆盖 | LDPC 编码标准算法向量 | BG1/BG2 × Zc=20/64，CVA6+CGRA 各 4 组 | 8/8 逐位一致、syndrome=0 | 组 | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-ldpc-enc ; run-ldpc-enc-cgra | docs/history/logs/P1.3-ldpc-stdvectors.log |
| C-09 | 覆盖 | AGU SPAD shuffle 功能 | 4×4 / 8×8 / 乒乓 A→B→A | 全部逐字一致（diff=0） | 组 | E1 | active | 8fa3bbd | make -C GPCP_RTL/sim/soc run-fft-shuffle | docs/history/reports/P2.R1d-1-RTL.md |
| C-10 | 覆盖 | FFT64 R2.0 全流水 bit-exact | 4 批 × 2 符号 / 512 输出字 | diff=0 | 字 | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-fft-pipeline | docs/history/reports/P2.R2.0-PIPELINE.md |
| C-11 | 覆盖 | FFT64 R2.1 硬件串链 bit-exact | 4 批 × 2 符号 / 512 复点 | diff=0（分段自检亦 0） | 复点 | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-fft-chain | docs/history/reports/P2.R2.1-CHAIN.md |
| C-12 | 覆盖 | FFT64 R2.2 硬件串链 bit-exact（含 BFP） | 4 批 × 2 符号 / 512 复点 / BFP 移位回读 | diff=0，sh_diff=0 | 复点 | E2 | active | n/a | make -C GPCP_RTL/sim/soc run-fft-chain | docs/history/reports/P2.R2.2-PIPELINE.md |
| C-13 | 覆盖 | P2.G0 held-out 通用集编译成功率 | 48 函数（17 既有 + 31 新增）/ gpcp_4x4_tiled | 22/48 = 45.8 | % | E0 | active | n/a | python3 tools/p2g0_generality_audit.py | docs/history/reports/P2.G0-GENERALITY-AUDIT.md |
| C-14 | 覆盖 | P2.G1a 原型 held-out 编译成功率 | 48 函数 / T1–T4 后复测 | 25/48 = 52.1 | % | E0 | active | n/a | python3 tools/p2g0_generality_audit.py --label P2.G1a-PROTOTYPE | docs/history/reports/P2.G1a-PROTOTYPE.md |
| C-15 | 覆盖 | P2.G1a T5 held-out 编译成功率 | 48 函数 / T1–T5 后复测 | 28/48 = 58.3 | % | E0 | active | n/a | python3 tools/p2g0_generality_audit.py --label P2.G1a-T5 | docs/history/reports/P2.G1a-T5.md |
| C-16 | 覆盖 | P2.G1a T6 held-out 编译成功率 | 48 函数 / T1–T6 后复测（含 `h_dotn_q15:n=8`） | 29/48 = 60.4 | % | E0 | active | n/a | python3 tools/p2g0_generality_audit.py --label P2.G1a-T6 | docs/history/reports/P2.G1a-T6.md |
| C-17 | 覆盖 | P2.G1b ISA v2 E0 定向向量 | 7 op（ABS/SHLV/SHRV/CLZ/POPC/BSWAP/OR）× 16 例，共 208 检查 | 208/208 bit-exact | 检查 | E0 | active | n/a | make -C GPCP_RTL/sim/soc run-isa-v2 | docs/history/reports/P2.G1b-REGRESSION.md |
| C-18 | 覆盖 | P2.G1b held-out 编译成功率 | 48 函数 / ISA v2 后复测 | 35/48 = 72.9 | % | E0 | active | n/a | python3 tools/p2g0_generality_audit.py --label P2.G1b-ISA | docs/history/reports/P2.G1b-ISA.md |
| C-19 | 覆盖 | P2.G3 BFP16 纯 CGRA 等价性（ISA v2 通用 op） | 8 批 × 16 tile × 17 字（max+apply） | 136/136 | 检查 | E0 | active | n/a | make -C GPCP_RTL/sim/soc run-bfp16-pure | docs/history/reports/P2.G3-KERNELS.md |
| C-20 | 覆盖 | P2.G3 FIR8 运行期增益跨算子（SHRV） | 8 批 × 16 tile × 8 输出 | 1024/1024 | 检查 | E0 | active | n/a | make -C GPCP_RTL/sim/soc run-fir8-var | docs/history/reports/P2.G3-KERNELS.md |
| C-21 | 覆盖 | P2.G4 held-out 编译成功率（通用性验收） | 冻结 48 函数 / ISA v2 + G3 后重测 | 35/48 = 72.9 | % | E0 | active | n/a | python3 tools/p2g0_generality_audit.py --label P2.G4 | docs/history/reports/P2.G4.md |
| C-22 | 覆盖 | P3.1 demap64 原型 tslice 核等价性（g0/g1/g2） | 16 批 × 16 tile × 6 LLR（64QAM） | 1536/1536 | 检查 | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-demap64 | docs/history/reports/P3.1-DEMAP-PROTO.md |
| C-23 | 覆盖 | P3.1 demap 接链整链逐字门（296 字） | NR 1 PRB / 1 slot / 64QAM；stub_err/sat=0、exit 0x600D | 296/296 | 检查 | E0 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke | docs/history/reports/P3.1-DEMAP-CHAIN.md |
| C-24 | 覆盖 | P3.1 AGU burst 三流程微基准（核主序 A / C / 批主序 B） | 3 flow × 720 输出（120 SC），stub_err/sat=0 | 2160/2160 | 检查 | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-demap64-spad | docs/history/reports/P3.1-DEMAP-CHAIN.md |
| C-25 | 覆盖 | P4.1 NR BG1 参考译码逐 bit 等价（i_LS=0/2，Zc 20/64/80/128） | 4 组 TD（nr_ldpc.py dump，sigma=3.0，8 iter 上限）；完整码字 vs Python layered_decode | 4/4 组 0 diff | 检查 | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-ldpc-bg1 | docs/history/reports/P4.1-BG1-REF.md |
| C-26 | 覆盖 | P4.1b BG1/Zc=80 hybrid tiled 逐 bit 等价 | 6 组迭代/噪声配置（iters 1/2/4/8，sigma 3/5）；整码字 5,440 bit vs Python layered_decode | 6/6 组 0 diff | 检查 | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-ldpc-bg1-tiled | docs/history/reports/P4.1b-BG1-TILED.md |
| C-27 | 覆盖 | P4.2 LTE Turbo K=104 参考译码逐 bit 等价 | 3 组（sigma 2/3/4, iters 8/4）108 hard bits vs proto lte_pdsch.turbo_decode | 3/3 组 0 diff | 检查 | E1 | active | n/a | make -C GPCP_RTL/sim/soc run-wlbench-lte-turbo | docs/history/reports/P4.2-LTE-TURBO-REF.md |

## 4. PPA

| id | 类别 | 指标 | 工作点 | 值 | 单位 | 评估级别 | 状态 | commit | 命令 | 日志/证据 |
|---|---|---|---|---|---|---|---|---|---|---|
| PPA-01 | PPA | cells | cgra_top_tiled / nangate45 / 2 ns / PERF_DISABLE（含 ISA v2 + P4.14 AGU） | 240,454 | cells | PPA | active | n/a | make -C GPCP_RTL/syn syn DESIGN=cgra_top_tiled CLK_FREQ_MHZ=500 | GPCP_RTL/build/syn/cgra_top_tiled-500MHz/synth_stat.txt |
| PPA-02 | PPA | 面积 | cgra_top_tiled / nangate45 / 2 ns / PERF_DISABLE（含 ISA v2 + P4.14 AGU） | 362,378.18 | µm² | PPA | active | n/a | make -C GPCP_RTL/syn syn DESIGN=cgra_top_tiled CLK_FREQ_MHZ=500 | GPCP_RTL/build/syn/cgra_top_tiled-500MHz/synth_stat.txt |
| PPA-03 | PPA | fmax | cgra_top_tiled / nangate45 / 2 ns / OpenSTA 3.2（含 ISA v2 + P4.14 AGU） | 524.91 | MHz | PPA | active | n/a | OpenSTA（见 P4.14-AGU-EARLY-AW.md） | GPCP_RTL/build/syn/cgra_top_tiled-500MHz/sta_opensta.log |
| PPA-04 | PPA | WNS | cgra_top_tiled / nangate45 / 2 ns / OpenSTA 3.2（含 ISA v2 + P4.14 AGU） | +0.0949 | ns | PPA | active | n/a | OpenSTA（见 P4.14-AGU-EARLY-AW.md） | GPCP_RTL/build/syn/cgra_top_tiled-500MHz/sta_opensta.log |

## 5. 历史 / 过期（STALE）

| id | 类别 | 指标 | 工作点 | 值 | 单位 | 评估级别 | 状态 | commit | 命令 | 日志/证据 |
|---|---|---|---|---|---|---|---|---|---|---|
| S-01 | 历史 | 归档 README §7.0 wlbench smoke cycles | 2026-12-14 旧表 / 1 PRB×1 slot | 10,028,046 | cycles | STALE | stale | n/a | 不得引用；以 P-10 1,100,998 为准 | README.md §7.0 |
| S-02 | 历史 | LDPC 1 iter 旧值 | 2026-12 中旬 / 已由 51,621 取代 | 51,738 | cycles | STALE | stale | n/a | 不得引用；以 P-01 51,621 为准 | GPCP_RTL/docs/performance-timeline.md |
| S-03 | 历史 | 旧加速比（VP/模型） | 1.03× / 1.95× / 2.73× | 1.03/1.95/2.73 | × | STALE | stale | n/a | 只能标 model estimate，不得当 RTL A/B | README.md §7.0 |
| S-04 | 历史 | PPA 结论 | 2026-12-10 旧表 | 无有效数据 | — | STALE | stale | n/a | 以 PPA-01..04 为准 | README.md §7.0 |
| S-05 | 历史 | 项目验收范围 | master-roadmap 2026-12-14 | 信道编码/位域子系统 | scope | STALE | stale | n/a | 已被 development-plan-2027 v3.1（加速器 SoC + PHY）取代 | archive（已清理；gitignore） |

## 6. 复现与引用规则

1. 引用任何数字前先查本表 `status`；`stale` 一律不得出现在论文/作品集正文。
2. `candidate` 只能写"候选/待 A/B"，不得写"正式加速比"。
3. `derived` 必须写出推导来源；`pending` 不得当结论。
4. 新增/修改数字必须同时补：工作点、单位、评估级别、commit、命令、日志路径；否则 `python3 tools/check_truth.py` FAIL。
5. 旧文档（`docs/history/README-LEGACY-2026-12-31.md` §7.0、master-roadmap、performance-timeline）保留作历史，不做二次加工；引用时指向本表对应 id。
