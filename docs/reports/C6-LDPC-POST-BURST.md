# C6：tiled LDPC post burst 化（WiFi 整链 −12.3%）

> 日期：2026-12-31；依据 `AGENTS.md` §1 编译器优先（C5 收口后按面板选链仍为 WiFi 3.93%，最大点
> tiled LDPC 345,209 拍 / 38.3%）；纯编译器/驱动，**无 RTL 改动**。
> 基线：DDR4-3200 M 档；同树 A/B 仅切 `WL_RG_POST_BURST=0/1`（同一 emit 产物、同一二进制构建选项）。

## 1. 结论

| 指标 | 基线（`WL_RG_POST_BURST=0`） | 生成规划（默认） | 变化 |
|---|---:|---:|---:|
| **WiFi 11be 整链** | **901,220 拍** | **790,279 拍** | **−110,941 / −12.31%** |
| tiled LDPC（N648 实例） | 345,209 拍 | **234,302 拍** | **−110,907 / −32.13%** |
| LDPC AGU busy | 211,161 拍（61.2%） | **92,061 拍**（39.3%） | **−119,100 / −56.40%** |
| AGU 引擎忙（整链） | 582,372 拍 / 60.2% | 460,873 拍 / 53.8% | −121,499 / −20.87% |
| AGU AR 握手 `agu_ar` | 5,288 | 3,995 | −24.45% |
| AXI 在途事务占用（整链归一化） | 64.72%（583,242 拍） | 58.44%（461,874 拍） | −6.28 pp |
| CGRA 阵列 U_time（整链） | 3.9%（35,394 拍） | 4.48%（35,394 拍） | +0.58 pp（分母变小） |
| 功能判据 | PASS（`data_diffs=0 cw_diffs=0 sig_cpu_diff=0/42 magic=0x600d stub_err=0`） | 同左 | bit-exact PASS |
| 代价模型预测 post run 墙钟（gather+scatter） | 211,056 拍 | 94,310 拍（−55.3%） | 实测 AGU −56.40%（误差 ≤1.1 pp） |
| PPA | 242,048 cells / 364,492.086 µm² / 529.66 MHz | **不变** | — |

> 首轮 A/B（表修正前）为 901,220→789,273（−12.42%）；改为 `grp_post_burst[]` 字节表后复跑为
> 790,279（±1k 布局漂移；非 LDPC 阶段净 −34 拍）。两轮均 bit-exact PASS，以复跑值为准。

## 2. 编译器能力项（§1 交付物）

| 层 | 改动 | 生成物 |
|---|---|---|
| 规划/生成层 | `cgracc/cgracc/ldpc_rg.py`（新）：基图(12×24, Z) → 层 → 行组(≤16 行/组) → post/msg lane 表 + **每组 post 搬运模式**；`plan_post()` 用 `AguRunCost` 逐组比较 element 单拍 vs `CTRL[13]` lane-major burst（硬件前提 tiles==16 && zc>=16；beats 按段长与起始字奇偶精确计入）；`post_burst_flags(z, mb)` 供 rtdesc 生成外部描述符。原 `wlbench_cgra/tools/gen_wifi_lanes.py` 删除（迁入 cgracc） | `wlbench_cgra/core/wl_wifi_lanes.h`（N648）、`wl_wifi_1296_lanes.h`（N1296）、`wl_wifi_1944_lanes.h`（N1944）：新增 `{pre}grp_post_burst[ngroups]` 表（+ desc 字段） |
| 描述符/驱动 | `wl_ldpc_tiled_rg.h` 增 `const uint8_t *grp_post_burst`；`wl_ldpc_tiled_rg.c` `rg_xfer` post 分支按 `grp_post_burst[g]` 选 `rg_run(RG_BURST=0x80…)`（CTRL[13] lane-major burst，tstep=1 / mod=Zc，跨 mod 自动分两段；const lane 广播/跳过由 RTL 处理）或 element；`WL_RG_POST_BURST=0` 编译期回退（A/B 用）。`wl_wifi_ldpc_cgra.c` 的 648 描述符接表；`cgracc/rtdesc.py` 为无随附描述符的 shape 生成 `rd_post_burst_{id}[]` 回填 `.grp_post_burst` | 手写 lane 表 0；驱动只读生成表（无新增手写特例） |
| 构建 | `GPCP_RTL/sw/soc/Makefile`：三份 lane 表改由 `python3 -m cgracc.ldpc_rg --code {648,1296,1944}` 生成（改基图/规划器自动重生成）；`$(WWIFI_RGC)` 规则加 `WL_RG_POST_BURST=0` 透传 | — |

**复用证据（≥2 用例）**：同一规划器/表机制覆盖 WiFi 三码长——burst 组数 **12/24、36/48、60/72**
（tiles==16 行组；其余 tiles=11/6/1 组保持 element）；rtdesc 单镜像门禁 9/9 job
（648/1296/1944 × max_iter 1..3）全部 `post_diffs=0 cw_diffs=0` PASS。逐 shape iter1 拍数
（S4 原始 → C6）：648 335,178→**228,975**、1296 653,608→**325,573**、1944 979,571→**431,437**
（含 S4→C6 期间布局/微码漂移，仅作量级参考）；代价模型预测三码长 post 墙钟
−55.3% / −83.1% / −92.4%。

**手写兜底**：无新增（驱动仅按生成表选择模式）。N648 剩余 LDPC 派发/轮询/收尾 ~131k 拍仍为通用库
代码 → 记 CB-14 剩余项（见 §5）；RTL 侧小 tiles 组 burst 记 H-07（待批）。

## 3. 设计与约束

- **RTL 既有能力（无需改 RTL）**：`cgra_top_tiled.sv` 的 `CTRL[13]` lane-major burst（`G_BURST`）
  按 lane 连续字打 8B beat（每拍写 tile 对的同一 SPAD 字；SPAD 字取 lane 表 `dst_off`，TDST 低 7 位 0
  即 128 满足），**跨 mod 回绕自动分两段**（`g_bend/g_seg2`），const lane 在 gather 广播写 / scatter
  跳过；`m_axi_arsize/awsize=3`（8B beat）。LTE 大层驱动 `wl_ldpc_cgra.c` 早已用它对 post 全程 burst
  （mod=80）；通用行组调度器 `wl_ldpc_tiled_rg.c` 仅给 msg 开了 burst（P4.21 后 RTL 才补跨 mod 分段，
  tiled_rg 未回补）——这就是 WiFi 最大点 AGU 211k 的来源。
- **硬件约束（为何仅 16-tile 组 burst）**：`G_BURST` 分段写死 16 tiles（`g_bend_init`/`g_t1c` 用常数
  15/16，不看 `TILES`）→ 只有 `tiles==16 && z>=16` 的组满足；N648 的 11-tile 组、N1296 的 6-tile 组、
  N1944 的 1-tile 组保持 element 单拍。解锁需 RTL 小改（分段按 `TILES`），登记为待批项 **H-07**：
  N648 预计再 −~40k（LDPC 234k→~194k，WiFi ~750k）。
- **代价模型**：element `= n_valid·tiles·single_cyc + run_overhead(140)`；
  burst `= n_burst·burst_issue(9.6) + beats·burst_beat(1.4) + 140`；
  `beats = Σ ceil((段长 + 起始字奇偶)/2)`（每个非 const lane 按 mod 回绕最多拆 2 段）。
- **描述符**：`post_burst_flags` 决定逐组模式，写入描述符 `const uint8_t *grp_post_burst`（[ngroups] 字节表）；
  CLI `--check` 同时打印位图 mask 摘要与逐组预测（单测断言与几何规则一致）。

## 4. 验证与过程问题

| 项 | 结果 | 日志/数据 |
|---|---|---|
| WiFi 门禁 A/B（同树，`WL_RG_POST_BURST=0`） | 基线 PASS 901,220；`=1` PASS 790,279（`data_diffs=0 cw_diffs=0 sig_cpu_diff=0/42 magic=0x600d stub_err=0`） | `docs/reports/logs/C6-wifi-{base,burst}.log` |
| rtdesc 单镜像多 shape 门禁 | 3 shape × 3 iter = 9 job 全 **PASS**（`post_diffs=0 cw_diffs=0`、`stub_err=0 rt_err=0 magic=0x600d`、查表 15.8 拍/次） | `docs/reports/logs/C6-rtdesc-gate.log` |
| 单测 | `test_ldpc_rg.py` 7 passed（行组/模式/模型/生成物/CLI） | — |
| 布局/契约 | `check_layout --refs --strict` 0/0/0；`check_contracts` PASS | — |
| 门禁模板复判 | `C6-GATES.md`（wifi_11be、wifi_ldpc_rtdesc 均 PASS 2/2） | `docs/reports/C6-GATES.md`、`docs/reports/data/C6-gates.json` |

**过程问题（真 bug，记录）**：首版把每组模式写成 `uint32_t post_burst_mask` 位图并 `>> g` 取位。
N648（24 组）与 N1296（48 组，但周期 4 与 32 对齐）复跑通过，**N1944（72 组）失败**：C 里移位量
≥32 是未定义行为（RV64 实际掩到 `g&31`）→ 1-tile 组误命中 burst 位，`post_diffs=1122`。改为生成
`const uint8_t grp_post_burst[ngroups]` 字节表（无位数上限，N1944 72 组也安全），复跑 9/9 PASS。

**观察项**：`G_BURST` 未做 AXI 4KB 边界切分（线性 DMA 有 `to4k`）；本轮 648/1296/1944 与 LTE 大层
post 实测均未触发问题，留观察。

## 5. 状态与后续

- 账本：**CB-14 新增（部分 done）**、CB-11 注记、**TD-10 closed**（表生成已迁入 cgracc）；**H-07 新登记**
  （RTL burst 分段按 TILES，待批）；`wlbench_cgra/tools/gen_wifi_lanes.py` 删除。
- WiFi 790,279 拍构成（C6 门禁）：Viterbi 286,400（36.2%，AGU 211,373 = llr/npm/dec 单拍，需 H-06）；
  FFT256+前端 269,577（34.1%，其中 stage1 scatter 129,676 需 H-06）；tiled LDPC 234,302（29.6%，
  其中 AGU 92,061、内核 8,472、派发/轮询/收尾 ~131k）。
- 下一步候选：① 行组派发/调度生成化（packed start/异步发射、对接 `socsched`；LDPC 剩余 ~131k 空间，
  纯编译器）；② H-07（RTL 小改，解锁小 tiles 组 post burst，预估 −40k）；③ H-06（FFT256 panel
  scatter −121k + Viterbi npm/llr 单拍升级）。
