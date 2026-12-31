# C7：行组派发计划生成化（WiFi tiled LDPC 整链 −12.06%）

> 日期：2026-12-31；依据 `AGENTS.md` §1 编译器优先（C6 后按面板选链仍为 WiFi：实际运行
> CGRA 利用率 4.48% 最低；tiled LDPC 234,302 / 29.6%，其中 AGU 92,061、内核 8,472、
> 派发/轮询/收尾 ~131k）。**纯编译器/驱动，无 RTL / 微码 / 契约改动**。
> 基线：DDR4-3200 M 档；同树 A/B 仅切 `WL_RG_PLAN=0/1`（同一份生成表、同一编译选项）。

## 1. 结论

| 指标 | 基线（`WL_RG_PLAN=0`） | 计划路径（默认） | 变化 |
|---|---:|---:|---:|
| **WiFi 11be 整链** | **779,286 拍** | **685,285 拍** | **−94,001 / −12.06%** |
| tiled LDPC（N648 实例） | 226,320 拍 | **128,418 拍** | **−97,902 / −43.26%** |
| LDPC 非 AGU/阵列残余 | 122,809 拍 | **25,645 拍** | **−97,164 / −79.1%** |
| LDPC AGU busy | 95,039 拍 | 94,301 拍 | −738 / −0.78%（搬运量不变） |
| LDPC 阵列内核 | 8,472 拍（24×353） | 8,472 拍 | 不变 |
| 整链 AGU 引擎忙 | 463,441 拍（59.5%） | 466,242 拍（68.0%） | 归一化 +8.5 pp（分母变小） |
| 整链 AXI 在途（总线事务） | 59.60%（464,445 拍） | 68.19%（467,305 拍） | +8.59 pp（分母变小） |
| 整链阵列 / DMA | 35,394 / 1,610 拍 | 35,394 / 1,671 拍 | 阵列不变 |
| LDPC 解码加速比 CPU/tiled | 2.87× | **4.84×** | CPU 标量 649,713→621,865（同树布局漂移） |
| 迭代扩展性（每迭代） | 第 2 次 173,450；稳态 165,571~166,375 | **124,206；稳态 119,199~121,669** | −27.8% ~ −28.4%（`C7-wifi-iter.log`） |
| 功能判据 | PASS（`data_diffs=0 cw_diffs=0 sig_cpu_diff=0/42 magic=0x600d stub_err=0`） | 同左 | bit-exact PASS |
| PPA | 242,048 cells / 364,492.086 µm² / 529.66 MHz | **不变** | 无 RTL |

> 11be 各阶段（计划路径）：dmrs..demap 270,791 + Viterbi 286,076 + tiled LDPC 128,418 = 685,285。
> 相对 C6 记录的 790,279 的差含树间布局漂移（基线在同树复跑为 779,286）；本轮 Δ 以同树 A/B 为准。
> 多码长复用（rtdesc 单镜像门禁 9/9 PASS，`C7-rtdesc.log`）：每迭代 —
> 648 121,341 / 120,226 / 120,449；1296 120,275 / 119,805 / 119,726；1944 117,704 / 118,815 / 119,274
> （C6 记录 iter1：648 228,975、1296 325,573、1944 431,437）。

## 2. 先测：131k 到底花在哪（临时探针，已还原）

C6 把 `234,302 − AGU 92,061 − 内核 8,472 = 133,769` 笼统计作「派发/轮询/收尾」。本轮用
**临时 rdcycle 分段探针**（驱动/解码包装各加若干 `rdcycle` 累加，测完 `git checkout` 还原）
在 `wlbench_wifi_ldpc_iter_bm` 上拆开（DDR-M，16 次迭代 / 384 组 / 5 次 decode 调用）：

| 段 | 总拍（采样） | 摊到每次/组 |
|---|---:|---:|
| **decode 入口 `msg` 清零**（2816 字 × 4B store） | 298,623（5 次调用） | **59,724 / 调用** |
| 24 组行组（`wl_tiled_rg_iter`） | 2,463,780（16 迭代） | 153,986 / 迭代 |
| ├ 形状写（`rg_set_shape`） | 22,214 | 58 / 组 |
| ├ lane 表装载（16 条，`rg_load_tabs`） | 212,309 | 553 / 组 |
| ├ post gather | 825,099 | 2,149 / 组 |
| ├ msg gather | 187,507 | 488 / 组 |
| ├ 内核（patch 缓存 + run_row） | 169,772 | 442 / 组 |
| ├ msg scatter | 181,482 | 473 / 组 |
| └ post scatter | 820,459 | 2,136 / 组 |
| `rt_dcache_flush` | 1,217 | 76 / 迭代 |
| **硬判决循环**（648 字 `cw[v]=post[v]<0`） | 310,750 | **19,422 / 迭代** |
| 伴随式检查 | 27,244（11 次） | 2,477 / 次 |

**结论**：131k 里真正的「派发」只有约 50k（lane 表 13.3k + 各搬运点/轮询/等待 34k + 内核启动 2.1k），
大头是两段 **CPU 侧 WT D$ store 风暴**：入口 `msg` 清零 59.7k（2816 个 4B store，约 21 拍/次）
与硬判决 19.4k（648 个字节 store，约 30 拍/字）。三者一起才是「收尾/派发」全貌。

## 3. 编译器能力项（§1 交付物）

| 层 | 改动 | 生成物 |
|---|---|---|
| 规划/生成层（`cgracc.ldpc_rg`） | ① `dispatch_steps()`：逐组规划 4 个 32-bit 派发控制字（pg/mg/ps/ms），按 **lane 表双 bank** 编码（偶数组 bank0 = lane 0..15，奇数组 bank1 = lane 16..31；post 基址 0/16、msg 基址 8/24；post burst 位按 C6 逐组规划、msg 恒 burst+tstep=1；字域 bit0 start / bit1 dir / [11:6] lane 基址 / bit13 burst / [31:16] tstep）。② 生成 `{pre}msg_zero[msg_words]`（静态零初始化，iter0 的 msg 零源）。③ 描述符新增 `.grp_plan = {pre}rg_step`、`.msg_zero = {pre}msg_zero`（1296/1944 desc 随头生成） | `wl_wifi_lanes.h`（N648）、`wl_wifi_1296_lanes.h`、`wl_wifi_1944_lanes.h`：`rg_step[ngroups][4]` + `msg_zero[msg_words]` + desc 字段 |
| 描述符/驱动（`wl_ldpc_tiled_rg.h/.c`） | 描述符加 `grp_plan` / `msg_zero`；新增 `wl_tiled_rg_plan_ok()`（计划且 msg_burst/lanes=8/tdst=128）、`wl_tiled_rg_iter_ex(d,post,msg,msg_zero_src)`、`wl_tiled_rg_decision()`。`rg_iter_plan()`：**0x0400 64-bit 打包启动** post gather/scatter（高 32 位 SRC + 低 32 位 plan 控制字；`0x0410` 写 (tstep=1,mod=zc) 置于每个 post 搬运前——msg 打包字会把 `tstep_r/mod_r` 置回 1/0）、**0x0520 打包字**启动 msg gather/scatter（内嵌 tstep/mod/burst）、**kernel `run_row_async` + 等待期间把下一组 16 条 lane 表预装到另一 bank**（与 353 拍内核重叠）、`array_wait` 收敛。`wl_tiled_rg_decision()`：8 个 `post[v]<0` 拼一个 64-bit 字写 `cw`（8B 对齐段；头/尾字节兜底，`may_alias`）。`wl_tiled_rg_decode()`：`fast` 时跳过入口清零、iter0 传 `msg_zero`、用向量化硬判决 | 手写 lane 表/参数 0；驱动只读生成计划表；`WL_RG_PLAN=0` 编译期回退旧通用路径（A/B） |
| 调用方（`wl_wifi_ldpc_cgra.c`） | 648 描述符接 `.grp_plan = wl_wifi_rg_step`、`.msg_zero = wl_wifi_msg_zero`；`wl_wifi_decode_cgra_tiled()` 走 `wl_tiled_rg_iter_ex` + `wl_tiled_rg_decision`，`fast` 时不再清零 msg | — |
| 构建（`GPCP_RTL/sw/soc/Makefile`） | `$(WWIFI_RGC)` 规则透传 `WL_RG_PLAN=0`（同树 A/B 用） | — |

**复用证据（≥2 用例）**：一张 `dispatch_steps` 规则覆盖三码长 `648/1296/1944`——rtdesc 单镜像
门禁 9/9 job（3 shape × max_iter 1..3）全 `post_diffs=0 cw_diffs=0` PASS；`wlbench_wifi_ldpc_1296`
与 `wlbench_wifi_ldpc_1944` 专用差分门各 3 case 全 PASS（C7-rtdesc / C7-wifi-1296 / C7-wifi-1944）。

**手写兜底**：无新增特例（旧的通用 `wl_tiled_rg_group` 保留为回退/单组差分台 `wl_wifi_test_group`
路径）。`msg_zero` 的语义等价性由单测 `test_msg_zero_src_covers_msg_layout` 断言（每组 msg gather
与 msg scatter 读/写同一批地址且都落在 `[0, msg_words)` → iter0 零源读 + 真 scatter 写回后，
iter≥1 读到的全是 iter0 写回的值，与入口清零等价，同 LTE 首迭代 const-0 语义）。

## 4. 设计与约束

- **Lane 表双 bank**：lane 寄存器共 32 槽（0..31），原驱动每组用 0..7（post）+ 8..15（msg）。
  本轮把 16..31 作为第二 bank 与 0..15 交替使用（`g` 偶/奇），这样下一组的 16 条表可以在
  当前组 **kernel 执行（353 拍）期间**预装——此时 AGU 空闲、总线无 CGRA 流量，CPU 写可直达。
  AGU 运行期 CPU 写会被 SoC 仲裁（`cg_bus_req` 优先）挡到空闲间隙，所以预装只压在内核窗口。
- **打包启动**：`0x0400` 64-bit 写 = `{SRC[63:32], CTRL[31:0]}`（硬件只在高低半不同才更新 SRC；
  `0x0410` 常驻 q/r 提供 tstep/mod，不要求 fence：SoC 非幂等区（<0x8000_0000）把 NI store
  串行化，P4.68 已修）。msg 用 `0x0520` 打包字（tstep=1、mod=0、burst、lane 基址、dir、start
  一字给全）。每组两次 `0x0410`（post gather 前、post scatter 前）：msg 打包字会把活动
  `tstep_r/mod_r` 改为 (1,0)。
- **首迭代 msg 零源**：iter0 的 msg gather 源指针改指向 `.bss` 静态零数组（`msg_words` 字；
  图里占 0 字节，靠 C 静态零初始化 / 既有 `WL_BSS_CLEAR=0` 仿真假设）；msg gather/scatter 用
  同一张 `msg0` lane 表（同地址集），故 iter0 scatter 把 iter≥1 要读的全部 msg 槽写回。
  省 59.7k 的 4B store 风暴（约 −25% 整 LDPC）。
- **硬判决向量化**：`wl_tiled_rg_decision()` 8 个符号位拼一个 64-bit 字一次 store（648 → 81
  次 store）；读仍为 32-bit（不对齐安全），`cw` 头尾按字节。语义逐字节等价。
- **未改 RTL/微码/契约**；不需要 `fence iorw`（旧 `rg_run` 的 fence 在本路径省去，NI 写序
  由硬件保证）；`WL_RG_PLAN=0` 时 `wl_tiled_rg_plan_ok()` 恒 0，解码回退旧清零 + 旧迭代。

## 5. 验证与过程问题

| 项 | 结果 | 日志/数据 |
|---|---|---|
| WiFi 11be 门禁 A/B（同树） | 基线 PASS 779,286；默认 PASS **685,285**（`data_diffs=0 cw_diffs=0 sig_cpu_diff=0/42 magic=0x600d stub_err=0`）；LDPC 226,320→128,418 | `docs/reports/logs/C7-wifi-{base,plan}.log` |
| WiFi LDPC 差分门（12 层 + 3 case） | PASS（全 0 diff，stub_err=0） | `docs/reports/logs/C7-wifi-ldpc.log` |
| rtdesc 单镜像多 shape 门禁 | 3 shape × 3 iter = 9 job PASS（post/cw diff 全 0），每迭代 ~120k | `docs/reports/logs/C7-rtdesc.log` |
| N1296 / N1944 专用差分门 | 各 3 case PASS（0 diff） | `docs/reports/logs/C7-wifi-{1296,1944}.log` |
| 迭代扩展性基准 | max_iter=1：223,669→119,729；边际 165.6k→120k 量级 | `docs/reports/logs/C7-wifi-iter.log` |
| 单测 | `test_ldpc_rg.py` 新增计划编码/零源覆盖断言；全量 **417 passed, 11 xfailed** | `docs/reports/logs/C7-pytest.log` |
| 布局/契约/门禁模板 | `check_layout --refs --strict` 0/0/0；`check_contracts` PASS；C7-GATES.md 3 门 PASS | `docs/reports/C7-GATES.md`、`data/C7-gates.json` |

**过程问题/观察**：
- `WL_RG_PLAN=1` 首版直接跑通 bit-exact（无需调试），关键是先确认 `0x0400` 64-bit 打包写走
  `wr_data[63:32] != wr_data[31:0]` 才更新 SRC、`0x0410` 必须在**每次** post 搬运前重写。
- AGU busy 略升（95,039→94,301 为降；整链 AGU +2.8k 来自 FFT/Viterbi 布局抖动；LDPC AGU
  94,301 vs 92,061 在 C6 树差 2.2k，属 mem_lat_calc 地址哈希抖动，量级 ~2%）。
- `msg_zero` 数组在多个 TU（header 静态）各有一份 `.bss` 副本（1296 22KB / 1944 33KB 级别），
  仿真无碍；若关注 BSS，可改成单一定义 + extern。

## 6. 状态与后续

- 账本：**CB-14 收口**（行组派发生成化 done；H-07 小 tiles 组 burst 仍待批）；面板同步。
- LDPC 现在 128,418 = AGU 94,301（73.4%）+ 阵列 8,472 + 其它 25.6k：进一步只能压 AGU
  （H-06 单拍升级：Viterbi llr/npm/dec、FFT256 stage1 scatter；H-07 小 tiles 组 post burst）
  ——均为 RTL 小改，待用户批准；残留 25.6k 派发/轮询里可继续做的有 0x0530 预挂队列串联
  （配对 gather/scatter 省一次轮询，预计再 −5~8k）。
- S6 校准（`configs/calibration.json` 的 `rd_job_est` 系数组）按 C6 时代实测拟合，本轮后
  实测约降 2× → 需重标（登记后续）。
