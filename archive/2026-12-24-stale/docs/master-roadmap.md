# GPCP 总路线图（2026-12-14 修订：论文口径）

> ⚠ **STALE（2026-12-24）**：本文件已被 `docs/development-plan-2027.md` **v3.1**（加速器 SoC + PHY 软件范围）和 `docs/TRUTH.md`（当前指标真相表）取代。本文仅保留作历史路线对照；其中的"信道编码/位域子系统"验收范围和旧数字不再作为当前口径。
>
> 目标：**体系结构论文**——基站 DU 的信道编码/位域子系统；真实性 = RTL + PPA + 多制式 + 可复现。
> A（int32）优先，B（fp32）并存作扩展；不再以"商用通用通信处理器"的整芯片指标为当前验收。
> 规则以根 `README.md` §2 / §2.1 / §4 为准；本文只排阶段与验收。

## 0. 论文主张（一句话）

在 CVA6 + 4×4 CGRA 上，用 compact 单缓冲 ABI 把 NR/WiFi LDPC、LTE Turbo、CRC 等信道编码算子
做到 bit-exact；以 **RTL 同二进制 A/B** 给 cycles/bit 与 PPA；同一模板换 fp32 PE 覆盖 MMSE/demap（扩展验证）。

**主张边界**：不覆盖整颗 DU 的 MAC/调度/前传/实时性；不覆盖 RF/RU。

## 1. 非目标（本轮明确不做）

- 不做整颗 DU 的协议栈、实时性承诺、商用 pJ/bit 宣称。
- 不用 VP 周期、标定扣减或单时间轴模型作性能结论（只能标 `model estimate`）。
- 不为"通用"去追 64 项算子全覆盖；用 G1+G2 的可验证子集说话。

## 2. 阶段与验收

### P0 冻结基线（1 周）

- 统一口径：以 `README.md §7.0` 真相表为准；把 1.03×/1.95×/2.73×/69.9M 全部标 `model estimate` 或 `stale`。
- 入库：当前 RTL/VP/编译器在途改动分批 commit，打 `baseline-2026-12-14`。
- 验收：`git status` 干净；从 tag 复现 309/309 + 42/42。

### P1 RTL 性能与 PPA（2–3 周）

- 同负载 A/B（能同二进制则同；否则同编译选项、只切运行期开关）：CRC、LDPC 1 CB、Viterbi 16 批、FFT 4096、LTE 1 slot、WiFi 1 frame。
- 主指标：cycles、cycles/bit、array_runs；辅助：CPU 加速比（写清 baseline 与编译选项）。
- PPA：i32 先出面积/fmax/功耗；fp32 后补；45nm 开源 PDK 声明局限。
- 验收：一张 RTL 表 + 一张 PPA 表；误差、仿真窗口、局限写清。

### P2 多制式覆盖（1–2 月）

- NR LDPC **BG1 译码 46 层**（编码 Zc20/Zc64 已有）。
- **WiFi LDPC 接链**（VN/CN24 台架已有，`wifi_stages.inc` 仍 CPU）。
- LTE Turbo 逐字/覆盖/PPA 整理（proto 已用 CGRA fwd/bwd）；CRC 家族（16/11/6/32/8）。
- 验收：G1+G2 覆盖矩阵，每格至少一个 RTL 用例；失败格写 blocker。

### P3 B 扩展（1 月，可并行）

- fp32 MMSE/demap 整链 309；fp32 PPA；与 i32 的面积/频率/精度对比。
- 验收：design-space 一节的数据；不阻塞主 claim，未闭环就标 `future work`。

### P4 写作与复现包（1 月）

- 图表：架构、compact ABI、RTL A/B、PPA、覆盖矩阵、VP 误差表。
- 复现：tag + 一条命令出表 + artifact 附录。
- 验收：投稿前所有数字能从 tag 复现；每个数字有日志路径。

## 3. 依赖与风险

- **BG1 译码**：46 层、Kb=22，工作集比 BG2 更紧；先算 spad/分段预算，再生成。
- **WiFi LDPC 接链**：host 桩/ABI 与 stage 改造；先做一个码字（648/1296/1944）打通。
- **PPA 工具链**：yosys/slang/ABC + iEDA 的 driver 当前 FAIL；先修流程，再谈功耗。
- **RTL A/B 时间**：只跑微基准与短窗口，不做全量；用 `--max-cycles` 与 trace 控制。

## 4. 历史

- 2026-12-01 的 "W0 → C1–C4 → R1–R3 → A1–A3" 产品路线已被本文件取代；C1–C3 的
  QoS/RLC/eCPRI 仅作为 wlbench 的模型能力保留，不再作为开发主线。
- 2026-12-03 的 `docs/arch-upgrade-eval.md` 中 1.03× 基线与"扩 IMEM 首选"为历史结论，
  已被 compact42 LDPC 端到端下沉（42/42 RTL）取代。
