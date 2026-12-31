# C12b：est+eq 下沉评估与 0x0530 预挂评估（均不立项）

> 日期：2026-12-31（C12 收尾后跟进）。两项均为**只读评估/临时探针**（探针已还原，
> dump 落盘）；无功能/RTL 改动。

## 1. WiFi est+eq ~70k 下沉评估：不立项

C7 补测口径（prof 构建）：estimate 27,332、equalise 43,308、demap 2（已与 eq 融合）。
实现（`GPCP_RTL/sw/soc/stages/wifi_stages.inc`，P4.13/P4.16/P4.22 已高度优化）：

| 段 | 现状 | 每帧规模 |
|---|---|---|
| estimate | 234 子载波 × {复点积（符号乘已常数化为 ±1、*32 合并为 *64000）+ 2 次 `wifi_est_div`（64-bit 乘常数倒数 `*281474977>>48`，无除法器）+ 2 次 int32 store（WT）} | ~117 拍/点 |
| equalise | 117 对 × 5 符号 × {3 次 64-bit load + 8 次 32-bit 乘 + 2 次 LLR store} | ~74 拍/迭代，访存主导 |

不立项理由：
1. **数值范围超 CGRA 存值**：est 中间量 |acc|≤2^30、乘 64000；eq 乘积和 ~2e5——均远超
   tiled PE 的 16-bit 存值/±32767 乘法区间（`cgracc` 量化约束）。保持与 CPU 逐位一致
   需拆位/分段乘或重设计算式（改 Q 定标），bit-exact 门禁（`data_diffs=0 cw_diffs=0`）
   风险高、验证成本大。
2. **单帧数据量小**（234 点）：搬运/装载开销占比高，净收益估 ≤50%（est ~27k→~8-12k、
   eq ~43k→~15-20k），且需 2 个新内核 + 布局 + hostgen 接入，工作量中-大。
3. CPU 侧剩余空间有限（访存 WT 主导，C9b/C9c 已证无写合并、不可减 store）。

**替代结论**：维持 CPU 实现；若未来整链仍有需要，优先做「est 的 64-bit 乘常数倒数
拆 32-bit 化」等局部微优化（估 −3~5k），不下沉。

## 2. 0x0530 预挂串联评估：不立项（收益缩水至 ~1.1k/迭代）

RTL 0x0530（深度 1 预挂队列）语义：捕获冻结 SRC/TSTEP/MOD/bank/tiles/lanes/tdst，
当前 run 完成当拍自动接续；约束：mod 只能 {0, 80}（`wr_data[15]?80:0`）、tiles/lanes
用当前值、可用接续点需 tiles/lanes/tdst 相同。

**实测 LDPC 派发构成**（临时 rdcycle 探针，`rg_iter_plan` 五段，N648 24 组，
3 case × 6 迭代累计 → dump `docs/reports/data/C12d-ldpc-dispatch-dump.txt`）：

| 段 | 每迭代 | 每组 | 构成 |
|---|---:|---:|---|
| pg（post gather） | 6,628 | 276 | TILES+0x0410+0x0400 打包写（~75）+ wait_done（post burst ~200） |
| mg（msg gather） | 4,736 | 197 | 0x0520 打包写 + wait_done（msg burst） |
| kernel | 10,307 | 429 | run_row_async + **预装 16 条 lane 表（16×19≈304，已与阵列重叠）** + array_wait |
| ps（post scatter） | 5,584 | 233 | 0x0410+0x0400 + wait_done |
| ms（msg scatter） | ~4,300 | ~180 | 0x0520 + wait_done |
| 合计 | ≈31.5k | | 其余 ~18k = decision/syndrome/flush/层内其它（C7 已 64-bit 化） |

可预挂接续点仅 **pg→mg 与 ps→ms**（tiles 同为 16 的组；mg mod=0 可设；11-tile 组
tiles 与 msg 不同不可挂；mg→ps 隔 kernel 有数据依赖）。每接续省主机发射写 + 等待
间隙 ≈ 22 拍 → **24 组 × 2 × 22 ≈ 1,056 拍/迭代（LDPC −2.2%，WiFi 整链 −0.16%）**。

C7 时估 −5~8k 的口径是旧派发路径（每笔 3 次 MMIO 写 + 轮询）；C7 已用 0x0400/0x0520
打包字把发射降到 1 笔，预挂增量收益随之缩水。**不立项**；若后续做 N1296/N1944
rtdesc 门禁优化（48/72 组），预挂收益 ~2-4k/迭代，可再评估。

## 3. S6 校准重标（已实施）

`cgracc.calibrate` 升级 **per-shape 比例模型** 并按 C12 实测重标：

- **模型升级**：H-07 后三码长每组每迭代拍数分叉（648 ≈1,763 / 1296 ≈1,584 / 1944 ≈1,685），
  全局单式混拟合截距为负（a_x10=−255）；组内线性拟合 1296 截距 −66（msg_zero 免清零使
  iter=1 特便宜）且生成物 `est_base_x10` 为 uint32 不可存负 → 改 **比例模型
  `est = groups * b_s * iter`（a=0）**，`fit_rtdesc_est_per_shape` 按码长 OLS。
- **9 点重标**（`docs/reports/logs/C12-rtdesc.log` 实测）：b_s = 17,587 / 16,247 / 17,171
  （×10 拍/组/迭代）；9 点 MAPE **0.745%** / max 2.59%（1296 iter=1 +2.6%，其余 ≤1.9%）；
  校准表 `calibration.json` rev 3。
- **回灌**：`rtdesc_wifi_ldpc.h` 重生成（`rd_shapes[].est_base_x10=0`、
  `est_per_iter_x10=17587/16247/17171` per shape；`apply --check` PASS）；
  `emit_header` 结构字段/`rd_job_est` 分支与 CLI cal_note 支持 per-shape。
- **锚点**：`anchors.json` 的 9-job makespan 锚点 meas 更新为 C12 实测 1,460,936
  （回灌后预测 1,462,949，**+0.14%**）；合并锚点 n=23、MAPE **1.46%**、离群 0。
- 报告 `C12b-CALIBRATION-REPORT.md`（自动生成）+ `data/C12b-calibration-report.json`。

## 4. 结论

- est+eq 下沉：**不立项**（数值超存值 + 已优化 + 数据量小）。
- 0x0530 预挂：**不立项**（实测收益 ~1.1k/迭代 = 整链 −0.16%，约束多）。
- S6 校准重标：**已实施**（per-shape 比例模型，MAPE 0.745%，见 §3）。
- 单测：`test_s6_calibrate.py` 断言随 per-shape 更新（fit/predict/apply/可执行 harness
  42,208 等）；`test_s5_dse.py` makespan 锚点误差断言随 meas 重标更新。
