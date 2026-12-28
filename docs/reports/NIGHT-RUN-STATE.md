# 夜间自动循环运行状态（至 2026-12-29 09:30）

> 用户授权：2026-12-28 23:43，睡觉期间在本对话内自动连续循环优化，不停（非定时任务）；**重大硬件修改决策**需用户确认。

## 当前状态（每次运行前先读本文件）

- 最新版本：**P4.49**（commit `3acd652`），NR 门禁 652,778 拍 PASS，samebin 4.560×，实际运行 7.91×。
- 三链实际运行 CGRA 利用率：**NR 12.99% < WiFi 19.30% < LTE 20.12%**。
- 循环下一目标：**NR-LDPC 译码 50,595 拍 / 15.0%**（窗口 CGRA 56.5% / 运行中 99.6% / AGU 41.2% / 总线 39.7%）。

## 每轮流程（严格按用户 2026-12-28 23:28 规则）

1. 从 NR/LTE/WiFi 三链中选「实际运行口径 CGRA 利用率」最低者。
2. 取该链「实际运行口径最大可优化点」（算子级 top3 按拍数降序第一个 ✓；已下沉/部分下沉也算 ✓）。
3. 执行优化（软件优先），跑该链门禁：
   - NR：`make -C GPCP_RTL/sim/soc run-wlbench-cgra-tiled-smoke`（296/296 + stub_err/sat=0 + exit 0x600D）
   - LTE：`make -C GPCP_RTL/sim/soc run-wlbench-lte-pdsch-cgra`
   - WiFi：`make -C GPCP_RTL/sim/soc run-wlbench-wifi-11be`
4. 更新 `docs/reports/PROGRESS-PANEL.md`、`docs/reports/CHAIN-LEVEL-BASELINE.md`、`.workbuddy/memory/MEMORY.md`、当日日志；提交 git。
5. 重算三链 CGRA 利用率，继续下一轮（不要停下等待）。

## 重大硬件修改决策（需用户确认，不得自行实施）

出现以下情况时：**写入 `docs/reports/PENDING-HW-DECISIONS.md`，记录背景/收益/风险/建议，跳过该点，继续做其它软件可优化点或下一条链**：
- RTL 修改（尤其影响 cgra_top_tiled 面积/fmax/时序，需要重新综合 + OpenSTA）
- SPAD 容量/端口、AGU 硬件队列/带宽、DMA 位宽、阵列规模等硬件架构变更
- 任何需要改 golden 数值契约、改变 bit-exact 语义的方案

## 夜间轮次记录（自动追加）

| 轮次 | 时间 | 链 | 目标算子 | 结果 | 门禁 | commit |
|---|---|---|---|---|---|---|
| P4.49 | 2026-12-28 23:28-23:40 | NR | TX FFT64 | 54,291→49,046（−9.7%） | 652,778 PASS | 3acd652 |
| P4.50 | 2026-12-29 00:00-00:20 | NR | LDPC 平台验证 → RX 链 scatter 子集 + TX 符号 hoist | RX 47,284→46,958；TX 49,046→48,753 | 650,798 PASS | ba949de |
| P4.51 | 2026-12-29 00:09-00:15 | NR | TX 行指针 + RX gbase（未采纳） | gate 651,091（+293 抖动/回归）→ 已回退 | — | — |
