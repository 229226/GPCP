# P2 进度表（FFT 族）

> 计划：`docs/development-plan-2027.md` v3.3；预研：`docs/P2-FFT-PRECHECK.md`、`docs/P2.0-FFT-GLUE.md`。

| 编号 | 任务 | 状态 | 证据 | 备注 |
|---|---|---|---|---|
| P2.0 | FFT 胶水诊断 + 微优化 | ✅ 完成 | `docs/P2.0-FFT-GLUE.md` / `docs/reports/P2.0a-fft-glue-profile.log` | 倒数表 −6,659 拍（−0.60%），逐位一致；maxabs 合并 / O3 / inline 均否决 |
| P2.1 | TX 输入整数化（Q12 直存） | 📝 设计完成 | `docs/P2.1-DESIGN.md` | 预计 −30k；需接受容差 golden（决策点 §5） |
| P2.2 | 4 符号批量 / 中间级下沉 | ⬜ | — | 预计 −9k（batch）/ −30k+（下沉） |
| P2.3 | FFT E2 子系统 A/B | ⬜ | — | 独立 `wlbench_fft` 载体待建 |
| P2 出口 | `[2]+[9] ≤280k`；冲刺 ≤200k | 🟡 当前 347,069 | `docs/TRUTH.md` P-24 | 基线 351,163 |

## 当前口径

- `[2]+[9]` 基线（P1.0a）：351,163 拍；
- P2.0 后：**347,069 拍**；
- 目标：280k（基线）/ 200k（冲刺）；150k 降为 stretch。
