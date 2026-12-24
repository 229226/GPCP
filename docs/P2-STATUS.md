# P2 进度表（FFT 族）

> 计划：`docs/development-plan-2027.md` v3.4；专项：`docs/P2-RTL-PLAN.md`；预研：`docs/P2-FFT-PRECHECK.md`、`docs/P2.0-FFT-GLUE.md`。
> **2026-12-25 08:00 用户决策：继续 FFT 正收益下沉，允许修改 RTL。**

| 编号 | 任务 | 状态 | 证据 | 备注 |
|---|---|---|---|---|
| P2.0 | FFT 胶水诊断 + 微优化 | ✅ 完成 | `docs/P2.0-FFT-GLUE.md` / `docs/reports/P2.0a-fft-glue-profile.log` | 倒数表 −6,659 拍（−0.60%），逐位一致；maxabs 合并 / O3 / inline 均否决 |
| P2.1 | TX 输入整数化（Q12 直存） | ❌ 原型否决 | `docs/P2.0-FFT-GLUE.md` §2.8 | 功能 PASS，但整链 +2.9k（噪声内）；f[0] −3.3k 被段间波动抵消 |
| P2.2 | 4 符号批量 / 中间级下沉 | ❌ P2.2a/b 均否决 | `docs/P2.0-FFT-GLUE.md` §2.6/§2.7 | P2.2a（逐 16 点）+83.7k；P2.2b（cmul16x8 单次搬运）+44.4k；结论：需零拷贝+BFP 下沉的架构级改造，不在本轮 |
| **P2.R0** | RTL 微架构定义 + 软件原型（tile 映射/描述符） | ⬜ 待启动 | `docs/P2-RTL-PLAN.md` | 第一步；产出 `docs/P2-RTL-SPEC.md`、契约 v0.2.0 |
| **P2.R1** | FFT 描述符/定序器 + AGU 多槽 + BFP/SCALE | ⬜ | — | 主方案；目标 `[2]+[9] ≤280k` |
| **P2.R2** | FFT64 单 tile 模式（可选） | ⬜ | — | 冲刺；目标 ≤180k，stretch 150k |
| **P2.R3** | 集成 + E0/E1/E2 + 综合/STA | ⬜ | — | PPA 门：R1 ≤+3%，R2 ≤+15% |
| **P2.R4** | E3 + W1/W2 主表 + 收口 | ⬜ | — | 同二进制开关 bit2/bit3 |
| P2.3 | FFT E2 子系统 A/B | ⬜ | — | 独立 `wlbench_fft` 载体待建 |
| P2 出口 | `[2]+[9] ≤280k`；冲刺 ≤200k | 🟡 当前 347,069 | `docs/TRUTH.md` P-24 | 基线 351,163 |

## 当前口径

- `[2]+[9]` 基线（P1.0a）：351,163 拍；
- P2.0 后：**347,069 拍**；
- 目标：280k（基线）/ 200k（冲刺）；150k 降为 stretch。

## 决策备忘（2026-12-25）

- P2.2a/b 均否决；当前架构 FFT 天花板约 347k；
- 建议 P2 以 347k 收口、280k 降为 stretch，转 P3；详见 `docs/P2-DECISION.md`。

## 验收入口（2026-12-25）

```bash
bash tools/p2_accept.sh            # 已有 profile 日志：FFT gate + same-bin + TRUTH/LADDER
python3 tools/check_fft_gate.py docs/reports/P2.0-final-profile.log --target 280000
```

- `check_fft_gate.py` 解析 `[2]+[9]` 与 f[0..4] 子阶段，输出相对 351,163 基线的 Δ 与目标判定；
- 当前 **347,069 / 目标 280,000（还差 67,069 拍）**；`p2_accept.sh` 的 PASS 只代表"未退化"，不代表 P2 完成。
