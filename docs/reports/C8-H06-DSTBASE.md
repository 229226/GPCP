# C8：H-06 tburst/spair SPAD word 起始偏移（WiFi 整链 −24.6%）

> 日期：2026-12-31；用户批准 H-06（`PENDING-HW-DECISIONS.md`）。RTL 小改（AGU 地址加法）
> + 编译器/驱动配合（布局变体 + 生成表）。DDR4-3200 M 档；同树 A/B 只切驱动宏
> `WL_FFT256_S1SCT` / `WL_VIT_LLR_SP`（同一 emit 产物、同一编译选项）。

## 1. RTL（H-06，最小改动）

`GPCP_RTL/rtl/cgra/cgra_top_tiled.sv`：

1. **tburst gather 写 SPAD word**：`g_dp_word_new = tburst ? (beat + g_dstbase_q[5:0]) : g_dword[5:0]`
   （spair 原本已由 `g_dword = dstbase + lane_dst` 带偏移，不变）。
2. **tburst scatter 读 SPAD word**：B_AR 预读领先一拍 → `g_rd_word_q = {tile, 0, dstbase[5:0] + 1}`
   （每拍 +1 → 输出 word = dstbase + beat）。

`dstbase=0` 时与旧行为逐字一致（既有 stage3/FFT4096/Viterbi pm tburst 全部 dstbase=0）。

## 2. 编译器能力项

| 层 | 改动 | 生成物 |
|---|---|---|
| 布局层（`cgracc.layout`） | 非仿射逐点映射自动**展开 `for` 小循环**（每份包块作用域，语义等价）：`data[B+k]`/`data[i]` 映射非仿射时展开为常量下标再逐点重映射（`_unroll_simple_loops`） | `wl_tslice_fft4x2_b2`、`wl_tslice_cmul16x8_b2`（a_q 对 @ word 8+2q、b_q 对 @ 8+2q+1；bank1 对应 72+2q/73+2q；输入区 0..7/64..71 不变）；拍数不变（113/129） |
| 搬运表（`cgracc.xfer_gen`） | 新增 stage1 scatter tburst 表：16 lanes × 2 beats、`CTRL[13]|CTRL[20]`、lane t off=4t、dstbase 由生成宏给出（`DSTB0=8`、`DSTB_STEP=2`）；`TableSpec` 支持自定义宏 | `wl_fft256_xfer_gen.inc` `wl_fft256_s1sct_tab[16]` + `WL_FFT256_S1SCT_*` |
| FFT256 驱动（`wl_tiled_fft256.c`） | `WL_FFT256_S1SCT`（默认开，`=0` 回退旧 b1 布局 + 单拍 scatter）：stage1 切 b2 核；scatter 改 4 个平面 q × tburst（dstbase=8+2q，SRC=ws+128q+64b，lane 16..31 装 tburst 表）；每批结束复位 dstbase=0（否则下一批 data/W spair 写偏） | 0 手写 lane 表 |
| Viterbi 搬运（`cgracc.viterbi_xfer`） | llr 单拍 2 lanes×16 tiles → **spair 1 lane × 16 beats**（RAM 128..159 连续；beat t 低/高 = l0/l1 → tile t bank0/1 word 4）；`step_cycles` 模型 −68% | `wl_viterbi_xfer_gen.inc` `vitx_llr_sp_tab[1]` + `VITX_LLR_SP_*`；保留旧表 `vitx_llr_tab[2]` |
| Viterbi 驱动（`wl_tiled_viterbi.c`） | `WL_VIT_LLR_SP`（默认开，`=0` 回退旧单拍/旧 RAM 步长）：CPU 写 `s_vwork[64+t]`（uint64 连续 16 个）；`vit_xfer_llr_run()` helper（3 处调用统一） | — |

**手写兜底**：无新增手写 lane 表/特例；旧路径仅作 A/B 回退。

**未做项（Viterbi npm tburst）**：npm 仍单拍（4 lanes×16）。原因：① 32 项 lane 表容量——pm gather 16 + npm tburst 16 已占满，dec/flags 无槽；② npm 字全在 bank0 word 6..9，tburst 落 bank0/1 配对需 kernel npm 布局改 b2（非仿射映射已支持，但 lane 容量仍不足）。预留后续（需扩 lane 表或重构 gather/dec）。

## 3. 同树 A/B（WiFi 11be，DDR-M，bit-exact）

| 配置 | 整链 | dmrs..demap | Viterbi | tiled LDPC | 判据 |
|---|---:|---:|---:|---:|---|
| base（`S1SCT=0` + `LLR_SP=0`） | 681,734 | 269,394 | 284,520 | 127,820 | PASS |
| Viterbi-only（`S1SCT=0` + `LLR_SP=1`） | 627,048 | 269,650 | **229,250** | 128,148 | PASS |
| **H-06 全开（默认）** | **514,054** | **156,088** | **230,715** | 127,251 | PASS |

- 整链 **681,734 → 514,054（−167,680，−24.60%）**；Viterbi 284,520→230,715（−53,805，−18.9%）；
  FFT256+前端 269,394→156,088（−113,306，−42.1%）。
- 功能判据：`sig_ok=1`、`data_diffs=0 cw_diffs=0`、`iters=1`、`sig_cpu_diff=0/42`、
  `h_nz=234/234`、`magic=0x600d stub_err=0`。
- 利用率变化（整链归一化，分母=整链拍）：AGU 67.59%→55.92%（忙拍 460,802→287,436，−37.6%）；
  总线事务 67.74%→56.12%；带宽 3.98%→4.85%；CGRA 阵列 5.19%→6.89%（分母变小）；
  `agu_ar` 3,995→2,693（−32.6%）；DMA bursts 12,109→8,503（均 burst 2.2→2.9 beat）。

## 4. PPA（RTL 小改，重综合 + OpenSTA）

| 项 | 本轮 | 前值（P4.72 记录） | 门限 |
|---|---:|---:|---|
| cells | **240,927** | 241,222 | — |
| 面积 | **362,175.492 µm²** | 362,723.98 µm² | ≤+5%（−0.15%） |
| fmax（OpenSTA，WNS） | **545.48 MHz（+0.1667 ns）** | 525.81 MHz（+0.0982 ns） | ≥500 MHz ✅ |

差异在 ABC 映射噪声量级内（面积降、fmax 升）；无面积/时序退化。证据
`docs/reports/data/C8-synth_stat.txt`、`C8-sta_opensta.log`。

## 5. 验证与证据

- 门禁 A/B 日志：`docs/reports/logs/C8-wifi-{base,vit,h06}.log`；dump：`docs/reports/data/C8-wifi-{base,vit,h06}-dump.txt`。
- 编译：emit PASS 契约（65 调用/64 kernels；新增 `wl_tslice_fft4x2_b2`、`wl_tslice_cmul16x8_b2`）。
- 单测：`test_layout_gen.py`（+2：非仿射展开 / Viterbi b2 配对布局）、`test_viterbi_xfer.py`、`test_xfer_gen.py` 28 passed。
- 结构/契约：`check_layout --refs --strict` 0/0/0；`check_contracts` PASS。

## 6. 状态与后续

- **H-06 完成并关闭**（`PENDING-HW-DECISIONS.md` 更新）；面板 WiFi 数字更新：
  514,054 拍 / vs 同源码 CPU-only 2,615,388 = **5.09×**；实际运行 CGRA 利用率 6.89%
  → 按选链规则 **WiFi 6.89% > NR 5.23%**，下一轮改选 **NR**。
- 未做/待批：H-07（CTRL[13] 分段按 TILES，小 tiles 组 post burst）；Viterbi npm tburst（lane 表容量）；
  WiFi 窗口 prof 未按 C8 重采（面板窗口表标未采集）。
