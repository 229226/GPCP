# C5：Viterbi 非 pair 访问模式泛化（WiFi 整链 −26.2%）

> 日期：2026-12-31；依据 `AGENTS.md` §1 编译器优先、CB-06 非 pair 分支；纯编译器/驱动，**无 RTL 改动**。
> 基线：DDR4-3200 M 档；同树 A/B 仅切 `WL_VIT_XFER=0/1`（同一 emit 产物、同一二进制构建选项）。

## 1. 结论

| 指标 | 基线（手写 lane 表，XFER=0） | 生成规划（XFER=1） | 变化 |
|---|---:|---:|---:|
| **WiFi 11be 整链** | **1,220,451 拍** | **901,220 拍** | **−319,231 / −26.16%** |
| Viterbi 阶段 AGU | 543,464 拍（占该阶段 89.4%） | **215,773 拍**（74.7%） | **−60.31%** |
| AGU 引擎忙（整链） | 909,682 拍 / 70.7% | 582,372 拍 / 60.2% | −36.0% |
| AGU AR 握手 `agu_ar` | 9,992 | 5,288 | −47.1% |
| AXI 在途事务占用 | 70.79% | 60.26% | −10.53 pp |
| CGRA 阵列 U_time | 2.9% | 3.9% | +1.0 pp |
| 功能判据 | `sig_cpu_diff=0/42`、`magic=0x600d`、`stub_err=0` | 同左 | bit-exact PASS |
| 代价模型预测 Viterbi AGU | 13,352 拍/step | 5,619 拍/step（−57.9%） | 实测 −60.3%，模型误差 ≤2.4 pp |
| PPA | 242,048 cells / 364,492.086 µm² / 529.66 MHz | **不变** | — |

## 2. 编译器能力项（§1 交付物）

| 层 | 改动 | 生成物 |
|---|---|---|
| 规划层 | `cgracc/cgracc/viterbi_xfer.py`：块布局 spec → `gather_pairs()` 复用 `xfer.plan_pairs`（断言 tburst 16 lanes × 4 beats）+ `SingleGroup`（llr/npm/dec/flags 单拍组）+ `step_cycles()` 代价对比 | `wlbench_cgra/core/wl_viterbi_xfer_gen.inc`（86 行） |
| 布局层 | `cgracc/layout.py` 支持**逐点映射**（`idx=target`）与**仿射 `A*k+B` 下标重映射**（K 取自循环边界，未覆盖保持原样、非仿射报错）；`_map_desc` 渲染 | `wl_tslice_gen.inc` 新增 `wl_tslice_viterbi_acs_b1`（点映射 `0=0,1=64,2=1,…,15=69`）；emit **62 核** |
| 驱动 | `wl_tiled_viterbi.c` 宏开关 `WL_VIT_XFER`（默认开，`=0` 回退）：gather 改 tburst（lane 表零手写）、llr/npm/dec/flags 显式形状单拍 run；`s3_run` 异步钩子同步改造；RAM 布局与原驱动完全一致（pm 平坦 0..63 / llr 128+8t / flags 384+8t / 判决槽 512+64n+4t），回溯不变 | 手写 lane 表清零；`s_tab[32]`/`fft4096_lanes` 式手写不再新增 |

**方案（Design S′）**：pm gather tburst（16 lanes × 4 beats，tile t 读 state 平坦块 8(t mod 8)..+7 的 4 对 8B → bank0/bank1 word 0..3；t/t+8 共块，原 pm2 镜像半区不再需要）；llr 2 lanes × 16 tiles 单拍（→bank0/bank1 word 4）；npm 4 lanes × 16 tiles 单拍（bank0 word 6..9 独立槽，零 WAR）；dec 1 lane × 16 tiles（bank1 word 5）；flags 每帧一次。每 step 事务 304 笔单拍 → 16 burst + 112 单拍。

**设计约束（为什么 llr/npm 不 burst）**：npm 写回按 state 索引（pm[4m..4m+3]，RAM 步长 4 字/tile），与 tburst（每 lane RAM 连续、步长 = 2×beat）和 spair（RAM 步长 2 字/tile）都不匹配；且 SPAD 侧 tburst/spair 的 word 从 beat/lane_dst 起、无起始偏移（H-06）。npm 落独立槽（w6..9）避开与 pm（w0..3）的 WAR（cgracc 不建模反依赖）。H-06 批准后 npm/llr 可升级 tburst（预计再省 ~120k 拍）。

**复用证据**：`xfer.plan_pairs` 第 3 个算子复用（FFT256 stage3 / FFT4096 L3 / Viterbi pm gather）；`cgracc.layout` 第 6 个变体（首个逐点映射）；`AguRunCost` 代价模型预测 −57.9% vs 实测 −60.3%。

## 3. 验证过程中的两个真问题（记录）

1. **生成器 lane 表 48 位掩码清零 dst_off**（`& 0xFFFFFFFFFFFF` 把 bit 48..63 的 SPAD 地址抹掉）→ npm/dec/flags 读错槽（sig_cpu_diff=8）。修复后暴露：
2. **12 字块布局与 npm state 平坦写回矛盾**：首版把 llr 并入 gather 的第 5 beat（块宽 12），但 npm 按 state 索引写 `pm[4m+k]`，第二步起 RAM 里 pm 布局即错位（仿真 `diff bits=17`）。修正为块宽 8（= state 平坦）、llr 独立单拍 run（仿真 0 差异）。两步均由 **Python 全通路仿真**（`tmp/b3test/vit_dp_sim.py`，模型 vs 原算法逐位对比）先于 RTL 定位。
   另：`cgracc.layout` 原 `_remap_body` 不识别 `data[2*k+0]` 仿射下标 → 扩展仿射重映射（见上）。

## 4. 验证与证据

| 项 | 结果 | 日志/数据 |
|---|---|---|
| WiFi 门禁 A/B（异步，默认路径） | 基线 PASS（1,220,451）；生成 PASS（901,220，`sig_cpu_diff=0/42`） | `docs/reports/logs/C5-wifi-{base,xfer}.log` |
| 同步路径 bisect | XFER+NO_ASYNC PASS（200 万拍级，`sig_cpu_diff=0/42`） | `docs/reports/logs/C5-wifi-sync3.log` |
| b1 核等价性（主机 gcc，10000 组随机） | `KERNEL_B1_EQUIVALENT` | `tmp/b3test/vit_eq_check.py` |
| 全通路 Python 仿真 | 修正后 `diff bits: 0` | `tmp/b3test/vit_dp_sim.py` |
| emit | `PASS: 调用序列满足硬件契约（62 个内核）`，b1 核 334 拍/1 段 | `docs/reports/logs/C5-emit.log` |
| 单测 | `test_viterbi_xfer.py` 6 passed + `test_layout_gen.py` 7 passed（layout 回归） | — |
| 布局/契约 | `check_layout --refs --strict` 0/0/0；`check_contracts` PASS | — |

## 5. 状态与后续

- **CB-06 全部 done**（FFT4096 分支 C4、Viterbi 非 pair 分支 C5）；`p4.76-wip` 存档分支彻底无保留价值。
- 下一轮按实际运行 CGRA 利用率排序：**WiFi 3.9% < NR 5.23% < LTE 10.31%** → 仍选 WiFi；WiFi 剩余最大点转为 tiled LDPC（343,844 拍 / 38.2%，AGU 61.2%）与 FFT256 stage1 scatter 129,676（H-06 待批）。C5 后 WiFi 的 AGU 占比降至 64.6%，单拍事务等待仍是主因（总线事务 64.7% vs 纯数据 3.16%）。
- H-06 升级路径：npm（64 笔）与 llr（32 笔）单拍 → tburst 需 word 起始偏移；批准后预计 WiFi 再 −8~10%。
