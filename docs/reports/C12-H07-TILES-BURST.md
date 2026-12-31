# C12：H-07 G_BURST 分段按 TILES（WiFi 整链 −15.3%，LDPC −61%）

> 日期：2026-12-31（H-07 第 3 次会话收尾）；用户批准 H-07（`PENDING-HW-DECISIONS.md`，
> C6 登记的 RTL 小改）。DDR4-3200 M 档。**范围修正**：C11 曾推断"NR LDPC 与 WiFi 共用
> 行组驱动"——实际 NR smoke 的 LDPC 是 BG2/Zc=80 叶核路径（`wl_ldpc_cgra.c`
> `wl_ldpc_decode_cgra_inplace`，不走 `wl_ldpc_tiled_rg`），**H-07 对 NR 整链无收益**
> （NR smoke 复跑 1,294,787 与 C10 完全一致，佐证）；收益集中在 WiFi（N648 11-tile 组）
> 与 N1296/N1944 rtdesc（6-tile/11-tile 组）。

## 1. RTL（H-07，最小改动）

`GPCP_RTL/rtl/cgra/cgra_top_tiled.sv`：lane-major burst（CTRL[13]）的分段参数由
常数 15/16 改为按 TILES 寄存器截断，`tiles=16` 时逐字兼容旧行为：

| 项 | 旧 | 新 |
|---|---|---|
| `g_tlast`（新） | — | `(tiles>16)?15:tiles-1` |
| `g_bwrap` | `shift+16>mod` | `shift+tiles>mod` |
| `g_bend_init`（首段末 tile，无回绕） | 15 | `min(15,tiles-1)`（经 `g_bend0` clamp） |
| `g_t1c`（当前段末 tile） | ti==0?bend_init:15 | ti==0?`g_bend0`:`g_tlast` |
| 段切换 `g_bend_q <= 15`（4 处）/ seg2 `g_t1_q <= 15` | 15 | `g_tlast` |
| 预取组 `g_ovl_bwrap/bend_init/t1c` | 同旧常数 | 同新规则（`g_ovl_bend0`） |

spair/tburst/dpair（`g_dp_new`）与 const broadcast 路径不走此分段逻辑，不受影响。

## 2. 编译器能力项

| 层 | 改动 |
|---|---|
| `cgracc/ldpc_rg.py` `plan_post` | 硬件前提 `tiles==16 && z>=16` → **`2<=tiles<=16 && z>=16`**（H-07；1-tile 组实测 burst 亏，见 §3，保持 element）；代价模型裁决不变 |
| `post_burst_flags`（几何版，rtdesc 用） | 同步 `2<=tiles<=align` |
| 生成表 | `wl_wifi{,_1296,_1944}_lanes.h` `grp_post_burst[]` 与 `rg_step[][4]` bit13、`rtdesc_wifi_ldpc.h` `rd_post_burst_n648` 重生成 |

**三码长最终 burst 组数**：N648 **24/24**（12 个 11-tile 组新 burst）、N1296 **48/48**
（12 个 6-tile 组新 burst）、N1944 **60/72**（12 个 1-tile 组保持 element）。

## 3. 关键实测：1-tile 组 burst 反亏（模型修正依据）

首版全 burst（含 1-tile）的 rtdesc 门禁：N1944 每迭代 125,039 vs C7 ~118k（**+6k**）——
12 个 1-tile 组 × 2 方向 × ~250 拍。原因：1-tile burst 的固定 AR/R/B 握手 + run 开销
超过 element 单拍 1 笔（代价模型 `run_overhead` 摊派低估了 burst 固定成本）。据此把
硬件前提收紧为 `tiles>=2`（模型 151 vs 183 的预测偏差不再放行 1-tile）。N648/N1296
无 1-tile 组，不受影响。

## 4. 同树 A/B（WiFi 11be，DDR-M，bit-exact；同一 emit/新 RTL，只差驱动表版本）

| 配置 | 整链 | tiled LDPC | dmrs..demap | Viterbi | 判据 |
|---|---:|---:|---:|---:|---|
| 驱动旧表（12/24 burst，≈C10 状态） | 509,869 | 127,642 | 155,092 | 227,135 | PASS |
| **H-07 全表（24/24 burst）** | **431,852** | **49,625** | 155,092 | 227,135 | PASS |

- 整链 **509,869 → 431,852（−78,017，−15.3%）**；vs C10 记录基线 514,054 → −82,202（−16.0%，含 emit 抖动）。
- tiled LDPC **127,642 → 49,625（−78,017，−61.1%）**；模型预测 ~76k ✓。
- 其余阶段逐字不变（155,092 / 227,135），H-07 只影响行组 post 搬运 ✓。
- bit-exact：`syndrome_ok=1 iters=1 data_diffs=0 cw_diffs=0`、`sig_cpu_diff=0/42`、`magic=0x600d stub_err=0`。
- 利用率（整链 431,852 分母）：AGU 引擎忙 287,436→**207,234（−27.9%）**、
  AGU 占用 55.92%→**48.0%**、总线事务 56.12%→**48.30%**、`agu_ar` 2,693→**1,835**、
  DMA bursts 8,503→6,787、CGRA 阵列 6.89%→8.20%、带宽 4.85%→5.49%。

**rtdesc 门禁（单镜像三码长，每迭代拍数）**：

| shape | C7（组 burst 12/36/60） | H-07（24/48/60） |
|---|---:|---:|
| N648 | ~120k | **42,314（−65%）** |
| N1296 | ~120k | **76,016（−37%）** |
| N1944 | ~118k | **121,334**（1-tile 组保持 element；较 C7 +3k 为 emit 抖动；首版全 burst +6k 已回退） |

## 5. 门禁与 PPA

- **WiFi 11be** PASS（§4）；**wifi_ldpc / 1296 / 1944 差分门** 3 case 0 diff PASS；
  **rtdesc** 9/9 0 diff PASS；**NR smoke** 1,294,787 与 C10 一致、296/296 PASS、
  LDPC 42/42 层一致（NR LDPC 不走行组，H-07 无影响=回归通过）；**LTE** 3,555,110
  `crc_ok=1 tb_ok=1 stub_err=0` PASS。
- 全量 pytest **420 passed, 11 xfailed**（+2 新断言：tiles>=2 前提 / 1944 60/72）；
  `check_layout --refs --strict` 0/0/0；`check_contracts` PASS。
- **PPA（重综合 + OpenSTA）**：**242,145 cells / 363,769.098 µm²（+0.44% ≤+5% ✓）/
  545.01 MHz（WNS +0.1652，≥500 ✓）**；面积增加来自分段参数的 5 位加法/比较/选择
  逻辑 ×（主路径+预取路径）。证据 `docs/reports/data/C12-synth_stat.txt`、
  `C12-sta_opensta.log`。

## 6. 过程修复

- **Makefile 头依赖缺失**（真 bug）：`WWIFI_CORE2`（wl_wifi_ldpc_cgra.o）与
  `WWIFI_RGC`（wl_ldpc_tiled_rg.o）规则不依赖 lane 表头 → 重生成表后驱动 .o 不重编，
  首次 WiFi 门禁 LDPC 无变化（127,642）。补依赖后重编即生效。1296/1944/rtdesc bench
  对象规则原本已带表头依赖（S4/C6 期）。
- `/tmp` 易失 + Windows bash 引号嵌套导致一次补丁未落盘（第二次显式核对后重放）。

## 7. 状态与后续

- **H-07 完成并关闭**（`PENDING-HW-DECISIONS.md`）；C11 报告的 NR 结论修正见头部说明。
- LDPC post 搬运全部生成化收口：N648/N1296 全 burst、N1944 除 1-tile 组外全 burst；
  剩余小项：N648 11-tile 组 burst 每方向 266 拍（7 笔）；1-tile 组 element（每方向
  12×2×~183 拍 ≈ 4.4k/迭代，仅在 N1944）。
- 下一步候选：S6 校准重标（rtdesc makespan_est 10,800,429 未随各轮重标）；0x0530
  预挂串联（−5~8k）；WiFi est+eq CPU 前端 ~70k 下沉评估；Viterbi npm tburst（32 lane
  表容量）。
