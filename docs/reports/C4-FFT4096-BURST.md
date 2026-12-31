# C4：FFT4096 编译器规划 burst 化（LTE 整链 −77.6%）

> 日期：2026-12-31；依据 `AGENTS.md` §1 编译器优先、CB-06；H-04 由编译器方案解决（**无需 RTL 改动**）。
> 基线：DDR4-3200 M 档；同树 A/B 仅切 `WL_FFT4096_XFER=0/1`，同一二进制构建选项其余全同。

## 1. 结论

| 指标 | 基线（单拍，XFER=0） | 生成规划（burst，XFER=1） | 变化 |
|---|---:|---:|---:|
| FFT4096 探针 `t_tiled` | 3,296,999 拍 | **227,903 拍** | **−93.09% / 14.47×** |
| FFT4096 探针精度 | `max_abs=2`, `rel_rms=28664.3 ppm`, `stub_err=0` | `max_abs=2`, `rel_rms=28664.3 ppm`, `stub_err=0` | 一致（门 ≤4 LSB） |
| **LTE PDSCH 整链** | **15,813,135 拍** | **3,536,504 拍** | **−12,276,631 / −77.63%（4.47×）** |
| LTE 功能判据 | `crc_ok=1 tb_ok=1 stub_err=0` | `crc_ok=1 tb_ok=1 stub_err=0` | bit-exact PASS |
| vs CPU-only 20,290,447 | 1.28× | **5.74×** | +4.48× |
| AGU 引擎忙 | 12,774,532 拍（80.7%） | 318,932 拍（9.0%） | −97.50% |
| AGU AR 握手 `agu_ar` | 168,448 | 7,328 | −95.65% |
| DMA bursts（均 beat） | 300,796（1.1 beat） | 14,744（12.3 beat） | 事务数 −95.10% |
| AXI 在途事务占用 | 81.46%（12,887,573 拍） | 12.31%（436,404 拍） | −68.15 pp |
| 总线带宽占用 | 2.09% | 5.11% | +3.02 pp |
| CGRA 阵列 U_time | 2.2%（353,536 拍） | 10.3%（364,544 拍） | +8.1 pp |
| PPA | 242,048 cells / 364,492.086 µm² / 529.66 MHz | **不变**（纯编译器/软件） | — |

根因确认：原先 FFT4096 每批 16 tile 的 8B 复合访存走 AGU 单拍事务（168,448 AR + 131,072 写），在 DDR-M 下每笔都等单拍 DDR 延迟；生成规划把 L0–L2 数据/W 改为 `spair`（8 lanes × tiles beats，8B/beat INCR burst）、L3 改为 `tburst`（16 lanes × 8 beats），AGU 事务数降到 7,328，等待延迟被 burst 摊薄。这与 `docs/history/reports/P4.69-DDR-M-FULL-PROFILE.md` 的瓶颈归因一致。

## 2. 编译器能力项（§1 交付物）

| 层 | 改动 | IR/生成物 |
|---|---|---|
| 规划层（新增） | `cgracc/cgracc/fft4096_xfer.py`：`LevelSpec` / `level_specs(4096,8)` / `level_pairs()` 从访问描述推导 8B 复合元素 `(ram_word,tile,word)`，复用 `cgracc.xfer.plan_pairs` 枚举 single/tburst/spair | `wlbench_cgra/core/wl_fft4096_xfer_gen.inc`（4 级 lane 表 + `fft4096_xfer_desc[]`） |
| 布局层 | `cgracc.layout` 新增 `wl_tslice_fft8_tw_b3` 变体（`8-15:+56,16-23:-8,24-31:+48`）：re/bank0 word 0..7、im/bank1 word 0..7、W/bank0 8..15、W/bank1 72..79 | `wlbench_cgra/core/wl_tslice_gen.inc`（+82 行）；emit 61 核 |
| 编译后端 | `cgracc/clic.py` `_with_route_cap_tries(..., name=)` 支持 `CGRA_LINK_ROUTE_CAP_<KERNEL>` 单核覆盖；仅 b3 用 8（其 data_end=80 挤占段间传递区），其它 60 核逐字不变 | `Makefile` `WLKB_EMIT_ENV += CGRA_LINK_ROUTE_CAP_WL_TSLICE_FFT8_TW_B3_C=8` |
| 常量/驱动 | `gen_fft4096_tw.py` 追加 W-spair 区（32768/40960/41984，旧区不动）；`wl_tiled_fft4096.c` 宏开关 `WL_FFT4096_XFER`（默认开，`=0` 回退旧单拍） | `fft4096_tw.bin` 42,112 words；驱动零手写 lane 表 |

**复用证据**：`xfer.plan_pairs` 原为 S1.2/S1.3 FFT256 设计，本轮直接复用到 FFT4096（2 个算子）；`cgracc.layout` 生成第 5 个布局变体；`CGRA_LINK_ROUTE_CAP_<KERNEL>` 为通用单核旋钮。手写兜底未新增、未复制 lane 表。

**生成物 diff**：`wl_fft4096_xfer_gen.inc`（74 行新增）、`wl_tslice_gen.inc`（+82 行）、`s3_viterbi_step.h`/`rtdesc_wifi_ldpc.h` 未变；`cgracc/build/wb_cgra_tiled` 61 核（原 60）。

## 3. 修复的两个真问题（WIP 存档未验证的原因）

1. **b3 布局核无法切段**：`wl_tslice_fft8_tw_b3` 数据区到 80 字，link-only 中转区默认上限 16 字使段间传递区 `half<8`，`ResourceInfeasible` → 退回主机（WIP 因此数值刚好但无加速）。解决：单核 `CGRA_LINK_ROUTE_CAP_..._B3_C=8`，b3 编成 334 拍/4 段、61 核全下沉。
2. **W-spair `dstbase` 重复加 8**：W lane 表 `dst_off=8+m` 又设 `gather_dst(..., dstbase=8)` → 落到 bank0 16..23 / bank1 80..87，与 b3 布局不符，`max_abs_diff=68`。改 `gather_dst(..., 0)` 后 `max_abs=2` 与基线一致。
   另补 `#else` 分支的宏/函数定义，使 `WL_FFT4096_XFER=0` 基线也能干净编译做 A/B。

## 4. 验证与证据

| 项 | 结果 | 日志/数据 |
|---|---|---|
| FFT4096 探针 A/B | 基线 PASS（3,296,999 拍 / max_abs=2）；生成 PASS（227,903 拍 / max_abs=2） | `docs/reports/logs/C4-probe-{base,xfer}.log` |
| LTE 门禁 A/B | 基线 PASS（15,813,135）；生成 PASS（3,536,504）；`crc_ok=1 tb_ok=1 stub_err=0` | `docs/reports/logs/C4-lte-{base,xfer}.log`、`docs/reports/data/C4-lte-{base,xfer}-dump.txt` |
| WiFi 11be 回归 | **PASS**（整链 1,217,390 拍、`magic=0x600d`、`sig_cpu_diff=0/42`、`stub_err=0`）；不调用 FFT4096，仅微码布局漂移 −858 拍 | `docs/reports/logs/C4-wifi.log` |
| emit | `PASS: 调用序列满足硬件契约（61 个内核）` | `docs/reports/logs/C4-emit.log` |
| 单测 | `test_fft4096_xfer.py` 9 passed（含规划、生成物一致性、单核 route_cap 覆盖） | — |
| 布局/契约 | `check_layout --refs --strict` 0/0/0；`check_contracts` PASS | — |

## 5. 状态与后续

- **CB-06 的 FFT4096 分支 done**；Viterbi 非 pair 映射分支仍 open（CB-06 保留部分）。
- **H-04 已由编译器方案解决**，不再需要 AGU strided-burst RTL 改动；`PENDING-HW-DECISIONS.md` 标注关闭。
- **TD-05 关闭**（原 orange 红区项：LTE FFT4096 burst 规划未做）。
- 下一轮按规则重选：LTE 利用率已由 2.25% 升至 ~10.3%，实际运行最大点转为 CPU 阶段（86.4%）与 Turbo 译码/FFT 窗口；需重采利用率表后再定。
