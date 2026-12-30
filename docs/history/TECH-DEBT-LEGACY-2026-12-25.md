# 技术债与已知红区（2026-12-25）

> 本文件是"诚实账本"：所有已知失败、口径差异、未实现项集中在这里，避免散落在文档里被误读。
> 任何对外报告引用前必须检查本表状态。

## 1. 当前红区（RTL / 测试）

| 项 | 现象 | 影响 | 处置 |
|---|---|---|---|
| ~~E4 `run-soc-suite`~~ | **2026-12-26 已修复**：根因是共享 `gpcp_4x4` 拷贝引擎 RAM→spad 路径在 `cgra_top.sv` LDPC 微码重构后卡死，所有 >16 字上传（sum16/bitop/clamp8/maxmin8/dot256/matvec4/crc24b_rep）都 `stub_err=1`；suite runner 改用 `CGRACC_MMIO_UP_WORDS=1024` 全走 MMIO 写口后 **RESULT: PASS（5 gates + 14 cases，102s）**。`run-parallel` 已移出 gate 列表（见下行） | 可引用 2026-12-26 PASS；证据 `docs/reports/logs/E4-soc-suite-2026-12-26.log` |
| `run-parallel`（已移出 suite） | “CPU 计算期间 DMA 仍在推进”断言结构性不可观测：DMA 64 字仅 ~49 拍，一次 MMIO perf 快照 + array_start 固定开销已超过 DMA 窗口，`cpu_overlap_dma` 恒 0 | 不阻塞 E4；目标仍可单独跑 | 共享架构冻结不修；若恢复需重设计 bench（拉长 DMA 或事务级计数） |
| 共享架构旧门 `run-wlbench-cgra-smoke` | 超时 | 共享 4×4 对照冻结，不日常跑 | 保持 `gate=false`（E1 legacy） |
| `run-wl-ldpc-cgra` / `run-wl-crc-probe` / `run-wl-crc-errata` | FAIL（2026-12-24 首跑） | 旧共享通道 | 同上，已归档失败日志 |
| `run-new-kernels` | 2026-12-26 重新生成 64-bit 后：QAM×3/LDPC-ACC/Turbo/WiFi-CN 全过（574→63 errors）；**WiFi-VN 63/400 汇值错**，缺 O8/O9/O19/O20（疑同拍同 bank 多写冲突调度，模型未建模） | 共享阵列 E1 legacy | 不在 E0/E4；WiFi-VN 需生成器加 bank 写冲突约束，暂标 known_partial |
| `run-pdsch-bg1-zc64`（共享） | 2026-12-27 复跑 `--iters 1` FAIL：benchmark 报 184 bus/timeout 错误 | 共享分页 CN 路径在 cgra_top 重构后不稳 | 不阻塞；tiled 主线用 `run-wlbench-ldpc-bg1` |
| **`verify.sh smart`** | 2026-12-25 复跑在 `wifi_vn` 独立黄金处失败（392/48 值不一致），随后 `unsupported op 'mac'` 中止 | 87 门 smart 验收不绿 | 先修 wifi_vn 黄金/支持 mac op；在修复前不得引用 verify smart PASS |

## 2. 口径差异（容易误引）

| 项 | 差异 | 当前处理 |
|---|---|---|
| `target_tiled.yaml isa.op_bits` | 配置 5 vs RTL 实际 4 | 合同 `arch.yaml` 按 4；配置注释已标 |
| `model.yaml max_run_cycles` | 2048 vs tiled IMEM 512 行 | 配置注释已标；单 run >512 需分段 |
| V1c 3.20× vs P1.0c 2.959× | V1c 是 same-source proxy（CPU FFT 走 double） | **对外用 2.959× strict**；V1c 仅作 CPU 参考构建 |
| `run-wlbench-ldpc-cpu` 4.07M | 含首次 build、非全链口径 | 不作 coverage 分母 |
| E0 时间 | 320.3s（2026-12-25 全量）vs 318.1/389.9 历史 | 以最新 `docs/reports/E0-SUMMARY.md` 为准 |

## 3. 未实现 / 技术债

| 编号 | 项 | 现状 | 计划 |
|---|---|---|---|
| D1 | LDPC 稳态 ≤60k | 82,868 拍/iter；L1 msg 压缩是唯一路径，首次尝试因 IMEM base 耦合回退 | 0.5–1 天专项，见 `docs/history/P1.1-LDPC-BACKLOG.md` |
| D2 | FFT 结构优化 | 微优化 −0.6% 已尽；方案 A/B 见 `docs/history/P2.1-DESIGN.md` | P2.1/P2.2 |
| D3 | 3GPP/802.11be 官方外部向量 | 只有独立 Python 模型 8/8 | 引入官方文件 |
| D4 | BG1 译码 / 多 PRB | 只有 BG2 Zc=80 1 PRB 的 tiled 译码 | P4 |
| D5 | held-out 可编程性 | 0/9 位域函数可直接编译（存储模型/ABI blocker） | P1.4/P4 |
| D6 | 功耗 / pJ/bit | 完全空白 | P5 前补功耗流程 |
| D7 | `tmp/` 2GB 临时区 | 部分仍被 Makefile 引用 | 逐步清理，需先查引用 |
| D8 | 共享架构 vs tiled 双份代码 | 维护成本高；shared 已冻结 | P5 前决定是否下线 |

## 4. 维护规则

1. 任何人修复表中的项，更新本文件与 `docs/TRUTH.md` 对应条目；
2. 任何对外报告不得引用本表"红区/未实现"项作为已完成；
3. 新增红区必须先登记再修复，不允许"静默转绿"。
